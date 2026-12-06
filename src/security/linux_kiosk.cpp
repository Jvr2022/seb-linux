#include "linux_kiosk.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>

#include <cerrno>
#include <cstring>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sock_diag.h>
#include <linux/unix_diag.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace seb::security {
namespace {

// Kiosk compositors that run a single fullscreen application and refuse VT switching by default.
const QStringList kSupportedCompositors{QStringLiteral("cage")};

constexpr int kTcpEstablished = 1;
constexpr int kTcpListen = 10;

struct UnixSocket
{
    quint32 inode = 0;
    quint32 peer = 0;
    int state = 0;
    QString name;
};

bool fail(QString *error, const QString &message)
{
    if (error) *error = message;
    return false;
}

QString readLink(const QString &path)
{
    QByteArray buffer(4096, Qt::Uninitialized);
    const ssize_t length = ::readlink(QFile::encodeName(path).constData(), buffer.data(), buffer.size() - 1);
    return length > 0 ? QFile::decodeName(buffer.left(length)) : QString();
}

QByteArray readProcFile(qint64 pid, const char *name)
{
    QFile file(QStringLiteral("/proc/%1/%2").arg(pid).arg(QLatin1String(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QHash<QString, QString> processEnvironment(qint64 pid)
{
    QHash<QString, QString> environment;
    for (const auto &entry : readProcFile(pid, "environ").split('\0')) {
        const int separator = entry.indexOf('=');
        if (separator > 0) environment.insert(QString::fromLocal8Bit(entry.left(separator)), QString::fromLocal8Bit(entry.mid(separator + 1)));
    }
    return environment;
}

QStringList processArguments(qint64 pid)
{
    QStringList arguments;
    const QByteArray data = readProcFile(pid, "cmdline");
    for (const auto &argument : data.split('\0')) arguments.append(QString::fromLocal8Bit(argument));
    if (!arguments.isEmpty() && arguments.constLast().isEmpty()) arguments.removeLast();
    return arguments;
}

qint64 parentPid(qint64 pid)
{
    const QByteArray stat = readProcFile(pid, "stat");
    const int end = stat.lastIndexOf(')');
    if (end < 0) return -1;
    const QList<QByteArray> fields = stat.mid(end + 2).split(' ');
    return fields.size() > 1 ? fields.at(1).toLongLong() : -1;
}

bool isAncestor(qint64 ancestor, qint64 pid)
{
    for (int depth = 0; pid > 1 && depth < 64; ++depth) {
        pid = parentPid(pid);
        if (pid == ancestor) return true;
    }
    return false;
}

// Maps socket inodes to the processes holding them. Processes of other users cannot be inspected
// and are therefore missing from the map, which callers treat as "unknown process".
QHash<quint32, QList<qint64>> socketOwners()
{
    QHash<quint32, QList<qint64>> owners;
    const QDir proc(QStringLiteral("/proc"));
    for (const auto &entry : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool numeric = false;
        const qint64 pid = entry.toLongLong(&numeric);
        if (!numeric) continue;
        const QDir fds(QStringLiteral("/proc/%1/fd").arg(pid));
        for (const auto &fd : fds.entryList(QDir::System | QDir::NoDotAndDotDot)) {
            const QString target = readLink(fds.filePath(fd));
            if (!target.startsWith(QStringLiteral("socket:["))) continue;
            const quint32 inode = target.mid(8, target.size() - 9).toUInt();
            if (inode && !owners.value(inode).contains(pid)) owners[inode].append(pid);
        }
    }
    return owners;
}

bool holdsPrimaryDrmNode(qint64 pid)
{
    const QDir fds(QStringLiteral("/proc/%1/fd").arg(pid));
    for (const auto &fd : fds.entryList(QDir::System | QDir::NoDotAndDotDot))
        if (readLink(fds.filePath(fd)).startsWith(QStringLiteral("/dev/dri/card"))) return true;
    return false;
}

// Lists all Unix domain sockets of the network namespace through the sock_diag netlink interface.
bool listUnixSockets(QList<UnixSocket> *sockets, QString *error)
{
    const int fd = ::socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
    if (fd < 0) return fail(error, QStringLiteral("Unable to open the socket diagnostics interface: %1").arg(QString::fromLocal8Bit(std::strerror(errno))));

    struct {
        nlmsghdr header;
        unix_diag_req request;
    } message{};
    message.header.nlmsg_len = sizeof(message);
    message.header.nlmsg_type = SOCK_DIAG_BY_FAMILY;
    message.header.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    message.request.sdiag_family = AF_UNIX;
    message.request.udiag_states = ~0u;
    message.request.udiag_show = UDIAG_SHOW_NAME | UDIAG_SHOW_PEER;

    sockaddr_nl address{};
    address.nl_family = AF_NETLINK;
    if (::sendto(fd, &message, sizeof(message), 0, reinterpret_cast<sockaddr *>(&address), sizeof(address)) < 0) {
        ::close(fd);
        return fail(error, QStringLiteral("Unable to query Unix sockets."));
    }

    alignas(nlmsghdr) char buffer[32768];
    bool done = false;
    bool ok = true;
    while (!done) {
        ssize_t length = ::recv(fd, buffer, sizeof(buffer), 0);
        if (length <= 0) { ok = false; break; }
        for (auto *header = reinterpret_cast<nlmsghdr *>(buffer); NLMSG_OK(header, length); header = NLMSG_NEXT(header, length)) {
            if (header->nlmsg_type == NLMSG_DONE) { done = true; break; }
            if (header->nlmsg_type == NLMSG_ERROR) { done = true; ok = false; break; }
            const auto *diag = static_cast<const unix_diag_msg *>(NLMSG_DATA(header));
            UnixSocket socket;
            socket.inode = diag->udiag_ino;
            socket.state = diag->udiag_state;
            int attributesLength = int(header->nlmsg_len) - int(NLMSG_LENGTH(sizeof(*diag)));
            for (auto *attribute = reinterpret_cast<rtattr *>(const_cast<unix_diag_msg *>(diag) + 1);
                 RTA_OK(attribute, attributesLength); attribute = RTA_NEXT(attribute, attributesLength)) {
                if (attribute->rta_type == UNIX_DIAG_NAME) {
                    QByteArray name(static_cast<const char *>(RTA_DATA(attribute)), int(RTA_PAYLOAD(attribute)));
                    while (name.endsWith('\0')) name.chop(1);
                    if (!name.startsWith('\0')) socket.name = QFile::decodeName(name);
                } else if (attribute->rta_type == UNIX_DIAG_PEER && RTA_PAYLOAD(attribute) >= sizeof(quint32)) {
                    std::memcpy(&socket.peer, RTA_DATA(attribute), sizeof(quint32));
                }
            }
            sockets->append(socket);
        }
    }
    ::close(fd);
    return ok || fail(error, QStringLiteral("Unable to read the Unix socket list."));
}

QString waylandSocketPath()
{
    const QString display = qEnvironmentVariable("WAYLAND_DISPLAY", QStringLiteral("wayland-0"));
    if (display.startsWith(QLatin1Char('/'))) return QDir::cleanPath(display);
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return runtime.isEmpty() ? QString() : QDir::cleanPath(runtime + QLatin1Char('/') + display);
}

// cage refuses VT switching unless it is started with -s.
bool cageAllowsVtSwitching(const QStringList &arguments)
{
    for (int i = 1; i < arguments.size(); ++i) {
        const QString &argument = arguments.at(i);
        if (argument == QStringLiteral("--") || !argument.startsWith(QLatin1Char('-')) || argument.size() < 2) break;
        for (int c = 1; c < argument.size(); ++c) {
            if (argument.at(c) == QLatin1Char('s')) return true;
            if (argument.at(c) == QLatin1Char('m')) {   // -m takes a value, attached or as the next argument.
                if (c == argument.size() - 1) ++i;
                break;
            }
        }
    }
    return false;
}

QVariant logindProperty(const QString &path, const QString &name, QString *error)
{
    QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.login1"), path,
        QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    call << QStringLiteral("org.freedesktop.login1.Session") << name;
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 2000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        if (error) *error = QStringLiteral("Unable to query the login session: %1").arg(reply.errorMessage());
        return {};
    }
    return reply.arguments().constFirst().value<QDBusVariant>().variant();
}

QString logindSessionForPid(qint64 pid, QString *error)
{
    QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.login1"),
        QStringLiteral("/org/freedesktop/login1"), QStringLiteral("org.freedesktop.login1.Manager"), QStringLiteral("GetSessionByPID"));
    call << quint32(pid);
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 2000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        if (error) *error = QStringLiteral("The kiosk compositor does not belong to a login session: %1").arg(reply.errorMessage());
        return {};
    }
    return reply.arguments().constFirst().value<QDBusObjectPath>().path();
}

bool isSystemOwned(const QString &path)
{
    struct stat info {};
    if (::stat(QFile::encodeName(path).constData(), &info) != 0) return false;
    return info.st_uid == 0 && (info.st_mode & (S_IWGRP | S_IWOTH)) == 0;
}

QString inheritedTheme(const QString &themeDirectory)
{
    QFile file(themeDirectory + QStringLiteral("/index.theme"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith(QStringLiteral("Inherits"), Qt::CaseInsensitive) && line.contains(QLatin1Char('=')))
            return line.section(QLatin1Char('='), 1).section(QLatin1Char(','), 0, 0).trimmed();
    }
    return {};
}

// Mirrors the libXcursor search order used by wlroots, Qt and GTK.
bool verifyCursorTheme(const QString &theme, const QString &origin, QString *error, int depth = 0)
{
    if (theme.isEmpty() || depth > 8) return true;
    if (theme.contains(QLatin1Char('/')) || theme == QStringLiteral("..") || theme == QStringLiteral("."))
        return fail(error, QStringLiteral("The cursor theme \"%1\" set by %2 is not a valid theme name.").arg(theme, origin));

    const QString home = QDir::homePath();
    for (const auto &directory : {home + QStringLiteral("/.local/share/icons"), home + QStringLiteral("/.icons"), home + QStringLiteral("/.cursors")}) {
        const QString candidate = directory + QLatin1Char('/') + theme;
        if (QFileInfo::exists(candidate + QStringLiteral("/cursors")) || QFileInfo::exists(candidate + QStringLiteral("/index.theme")))
            return fail(error, QStringLiteral("The cursor theme \"%1\" (%2) is installed in the user directory %3. Exams require a system cursor theme; remove or rename it.")
                .arg(theme, origin, candidate));
    }

    const QStringList systemDirectories = QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, QStringLiteral("icons"), QStandardPaths::LocateDirectory)
        + QStringList{QStringLiteral("/usr/share/pixmaps"), QStringLiteral("/usr/share/cursors/xorg-x11")};
    for (const auto &directory : systemDirectories) {
        if (directory.startsWith(home + QLatin1Char('/'))) continue;
        const QString candidate = directory + QLatin1Char('/') + theme;
        if (!QFileInfo(candidate).isDir()) continue;
        for (const auto &path : {directory, candidate, candidate + QStringLiteral("/cursors")}) {
            if (QFileInfo::exists(path) && !isSystemOwned(path))
                return fail(error, QStringLiteral("The cursor theme \"%1\" (%2) at %3 is not owned by root or is writable by other users.").arg(theme, origin, path));
        }
        return verifyCursorTheme(inheritedTheme(candidate), origin, error, depth + 1);
    }
    return true; // Unknown themes fall back to the built-in cursor.
}

bool verifyCursorEnvironment(const QHash<QString, QString> &environment, const QString &origin, QString *error)
{
    if (!environment.value(QStringLiteral("XCURSOR_PATH")).isEmpty())
        return fail(error, QStringLiteral("%1 uses a custom cursor search path (XCURSOR_PATH). Exams require the system cursor search path.").arg(origin));
    return verifyCursorTheme(environment.value(QStringLiteral("XCURSOR_THEME"), QStringLiteral("default")), origin, error);
}

} // namespace

KioskEnvironment LinuxKiosk::detect()
{
    KioskEnvironment kiosk;
    auto reject = [&kiosk](const QString &reason) { kiosk.reason = reason; return kiosk; };

    if (QGuiApplication::platformName() != QStringLiteral("wayland"))
        return reject(QStringLiteral("Safe Exam Browser is not running as a Wayland client (platform \"%1\").").arg(QGuiApplication::platformName()));
    if (!qEnvironmentVariableIsEmpty("WAYLAND_SOCKET"))
        return reject(QStringLiteral("Inherited Wayland connections (WAYLAND_SOCKET) are not supported."));

    kiosk.waylandSocketPath = waylandSocketPath();
    if (kiosk.waylandSocketPath.isEmpty()) return reject(QStringLiteral("Unable to determine the Wayland socket."));

    QList<UnixSocket> sockets;
    QString error;
    if (!listUnixSockets(&sockets, &error)) return reject(error);
    const auto owners = socketOwners();

    // The process listening on the Wayland socket is the compositor.
    for (const auto &socket : sockets) {
        if (socket.state != kTcpListen || socket.name != kiosk.waylandSocketPath) continue;
        const auto pids = owners.value(socket.inode);
        if (pids.size() == 1) kiosk.compositorPid = pids.constFirst();
    }
    if (kiosk.compositorPid <= 0) return reject(QStringLiteral("Unable to identify the Wayland compositor that owns %1.").arg(kiosk.waylandSocketPath));

    kiosk.compositorExecutable = readLink(QStringLiteral("/proc/%1/exe").arg(kiosk.compositorPid));
    const bool replaced = kiosk.compositorExecutable.endsWith(QStringLiteral(" (deleted)"));
    if (replaced) kiosk.compositorExecutable.chop(10);
    const QString compositorName = QFileInfo(kiosk.compositorExecutable).fileName();
    if (!kSupportedCompositors.contains(compositorName))
        return reject(QStringLiteral("The desktop compositor \"%1\" is not a supported kiosk compositor. Start the exam with safe-exam-browser-kiosk from a text console.")
            .arg(compositorName.isEmpty() ? QStringLiteral("unknown") : compositorName));
    if (replaced)
        return reject(QStringLiteral("The kiosk compositor was updated after it started. Restart it and try again."));
    if (!isSystemOwned(kiosk.compositorExecutable))
        return reject(QStringLiteral("The kiosk compositor %1 is not a system-installed program.").arg(kiosk.compositorExecutable));
    if (!isAncestor(kiosk.compositorPid, ::getpid()))
        return reject(QStringLiteral("Safe Exam Browser was not started by the kiosk compositor."));
    if (cageAllowsVtSwitching(processArguments(kiosk.compositorPid)))
        return reject(QStringLiteral("The kiosk compositor was started with VT switching enabled (-s)."));

    // A nested compositor runs as a window inside another desktop, which defeats the isolation.
    kiosk.compositorEnvironment = processEnvironment(kiosk.compositorPid);
    for (const auto &variable : {QStringLiteral("WAYLAND_DISPLAY"), QStringLiteral("WAYLAND_SOCKET"), QStringLiteral("DISPLAY")})
        if (!kiosk.compositorEnvironment.value(variable).isEmpty())
            return reject(QStringLiteral("The kiosk compositor runs inside another desktop session (%1 is set). Start it from a text console.").arg(variable));
    const QString backends = kiosk.compositorEnvironment.value(QStringLiteral("WLR_BACKENDS"));
    if (!backends.isEmpty() && (backends.contains(QStringLiteral("wayland")) || backends.contains(QStringLiteral("x11")) ||
                                backends.contains(QStringLiteral("headless"))))
        return reject(QStringLiteral("The kiosk compositor uses the \"%1\" backend instead of driving the display directly.").arg(backends));
    if (!holdsPrimaryDrmNode(kiosk.compositorPid))
        return reject(QStringLiteral("The kiosk compositor does not drive the display directly."));

    kiosk.logindSessionPath = logindSessionForPid(kiosk.compositorPid, &error);
    if (kiosk.logindSessionPath.isEmpty()) return reject(error);
    if (logindProperty(kiosk.logindSessionPath, QStringLiteral("Remote"), &error).toBool())
        return reject(QStringLiteral("The kiosk compositor runs in a remote login session."));
    if (!sessionActive(kiosk, &error)) return reject(error);

    const QStringList clients = foreignClients(kiosk, &error);
    if (!error.isEmpty()) return reject(error);
    if (!clients.isEmpty())
        return reject(QStringLiteral("Other programs are connected to the kiosk compositor: %1.").arg(clients.join(QStringLiteral(", "))));

    kiosk.verified = true;
    return kiosk;
}

QStringList LinuxKiosk::foreignClients(const KioskEnvironment &kiosk, QString *error)
{
    if (error) error->clear();
    QList<UnixSocket> sockets;
    if (!listUnixSockets(&sockets, error)) return {};
    const auto owners = socketOwners();
    const qint64 self = ::getpid();

    // Accepted server-side sockets carry the listening socket's path; their peers are the clients.
    QStringList clients;
    QSet<qint64> reported;
    for (const auto &socket : sockets) {
        if (socket.state != kTcpEstablished || socket.name != kiosk.waylandSocketPath || !socket.peer) continue;
        if (!owners.value(socket.inode).contains(kiosk.compositorPid)) continue;
        const auto pids = owners.value(socket.peer);
        if (pids.isEmpty()) {
            if (!reported.contains(-1)) clients.append(QStringLiteral("a process of another user"));
            reported.insert(-1);
            continue;
        }
        for (const qint64 pid : pids) {
            if (pid == self || reported.contains(pid)) continue;
            reported.insert(pid);
            const QString name = QFileInfo(readLink(QStringLiteral("/proc/%1/exe").arg(pid))).fileName();
            clients.append(QStringLiteral("%1 (pid %2)").arg(name.isEmpty() ? QStringLiteral("unknown") : name).arg(pid));
        }
    }
    return clients;
}

bool LinuxKiosk::sessionActive(const KioskEnvironment &kiosk, QString *error)
{
    QString queryError;
    const QVariant active = logindProperty(kiosk.logindSessionPath, QStringLiteral("Active"), &queryError);
    if (!active.isValid()) return fail(error, queryError);
    return active.toBool() || fail(error, QStringLiteral("The exam session is no longer the active session on this computer."));
}

bool LinuxKiosk::verifyCursorConfiguration(const KioskEnvironment *kiosk, QString *error)
{
    QHash<QString, QString> own;
    for (const auto &variable : {QStringLiteral("XCURSOR_PATH"), QStringLiteral("XCURSOR_THEME")})
        if (qEnvironmentVariableIsSet(variable.toLatin1().constData())) own.insert(variable, qEnvironmentVariable(variable.toLatin1().constData()));
    if (!verifyCursorEnvironment(own, QStringLiteral("Safe Exam Browser"), error)) return false;
    if (kiosk && !verifyCursorEnvironment(kiosk->compositorEnvironment, QStringLiteral("the kiosk compositor"), error)) return false;

    // GTK and Qt's GNOME integration read the theme from GSettings.
    const QString gsettings = QStandardPaths::findExecutable(QStringLiteral("gsettings"));
    if (!gsettings.isEmpty()) {
        QProcess process;
        process.start(gsettings, {QStringLiteral("get"), QStringLiteral("org.gnome.desktop.interface"), QStringLiteral("cursor-theme")});
        if (process.waitForFinished(2000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) {
            QString theme = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
            if (theme.size() >= 2 && theme.startsWith(QLatin1Char('\'')) && theme.endsWith(QLatin1Char('\''))) theme = theme.mid(1, theme.size() - 2);
            if (!verifyCursorTheme(theme, QStringLiteral("the desktop settings"), error)) return false;
        }
    }
    return true;
}

} // namespace seb::security
