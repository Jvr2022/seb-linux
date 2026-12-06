#include "security_service.h"

#include <QDBusConnection>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <csignal>
#include <QElapsedTimer>
#include <QSet>
#include <unistd.h>

namespace seb::security {
namespace {
QString readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

bool internalDisplay(const QString &name)
{
    return name.startsWith(QStringLiteral("eDP"), Qt::CaseInsensitive) ||
        name.startsWith(QStringLiteral("LVDS"), Qt::CaseInsensitive) ||
        name.startsWith(QStringLiteral("DSI"), Qt::CaseInsensitive);
}

bool reject(QString *error, const QString &message)
{
    if (error) *error = message;
    return false;
}
}

SecurityService::SecurityService(QObject *parent) : QObject(parent)
{
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this] { if (timerId_ != -1) performCheck(); });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this] { if (timerId_ != -1) performCheck(); });
}

bool SecurityService::isVirtualMachine() const
{
    const QString cpu = readFile(QStringLiteral("/proc/cpuinfo"));
    if (QRegularExpression(QStringLiteral("\\bhypervisor\\b"), QRegularExpression::CaseInsensitiveOption).match(cpu).hasMatch()) return true;
    const QString hardware = readFile(QStringLiteral("/sys/class/dmi/id/sys_vendor")) + QLatin1Char(' ') +
        readFile(QStringLiteral("/sys/class/dmi/id/product_name"));
    for (const auto &vendor : {"VMware", "VirtualBox", "QEMU", "KVM", "Bochs", "Xen", "Parallels", "Virtual Machine"})
        if (hardware.contains(QString::fromLatin1(vendor), Qt::CaseInsensitive)) return true;
    return false;
}

bool SecurityService::isDebuggerAttached() const
{
    const QString status = readFile(QStringLiteral("/proc/self/status"));
    const auto match = QRegularExpression(QStringLiteral("(?:^|\\n)TracerPid:\\s*(\\d+)")).match(status);
    return match.hasMatch() && match.captured(1).toULongLong() != 0;
}

bool SecurityService::validateDisplay(const seb::settings::monitoring::DisplaySettings &settings, QString *error) const
{
    if (settings.AllowedDisplays < 1) return reject(error, QStringLiteral("The allowed display count must be positive."));
    int count = 0;
    int external = 0;
    const QDir drm(QStringLiteral("/sys/class/drm"));
    for (const auto &connector : drm.entryList({QStringLiteral("card*-*")}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (readFile(drm.filePath(connector + QStringLiteral("/status"))) != QStringLiteral("connected") ||
            readFile(drm.filePath(connector + QStringLiteral("/enabled"))) != QStringLiteral("enabled")) continue;
        ++count;
        const QString name = connector.mid(connector.indexOf(QLatin1Char('-')) + 1);
        if (!internalDisplay(name)) ++external;
    }
    const auto screens = QGuiApplication::screens();
    if (count == 0) {
        for (const auto *screen : screens) {
            ++count;
            if (!internalDisplay(screen->name())) ++external;
        }
    } else if (screens.size() > count) {
        external += screens.size() - count;
        count = screens.size();
    }
    if (count == 0) return settings.IgnoreError || reject(error, QStringLiteral("Unable to validate the display configuration."));
    if (count > settings.AllowedDisplays)
        return reject(error, QStringLiteral("Detected %1 active displays; this exam allows %2.").arg(count).arg(settings.AllowedDisplays));
    if (settings.InternalDisplayOnly && external > 0)
        return reject(error, QStringLiteral("This exam permits internal displays only."));
    return true;
}

namespace {
// Core Linux programs whose names collide with prohibited applications of other platforms
// (for example the macOS documentation browser "Dash" and the dash shell).
const QStringList kSystemProgramNames{
    QStringLiteral("sh"), QStringLiteral("dash"), QStringLiteral("bash"), QStringLiteral("zsh"), QStringLiteral("fish"),
    QStringLiteral("systemd"), QStringLiteral("dbus-daemon"), QStringLiteral("dbus-broker"), QStringLiteral("pipewire"),
    QStringLiteral("wireplumber"), QStringLiteral("cage"), QStringLiteral("xwayland")};

// Windows names end in .exe and macOS names may contain wildcards; Linux program names have neither.
QString normalizedProgramName(const QString &name)
{
    QString base = name.section(QLatin1Char('\\'), -1).section(QLatin1Char('/'), -1).trimmed();
    if (base.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) base.chop(4);
    return base.toLower();
}

// Safe Exam Browser itself and the processes that started it (shell, kiosk compositor) are never prohibited.
QSet<qint64> ownAncestry()
{
    QSet<qint64> pids{getpid()};
    qint64 pid = getpid();
    for (int depth = 0; pid > 1 && depth < 64; ++depth) {
        QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
        if (!stat.open(QIODevice::ReadOnly)) break;
        const QByteArray data = stat.readAll();
        const QList<QByteArray> fields = data.mid(data.lastIndexOf(')') + 2).split(' ');
        pid = fields.size() > 1 ? fields.at(1).toLongLong() : 0;
        if (pid > 0) pids.insert(pid);
    }
    return pids;
}

bool processExists(qint64 pid)
{
    QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!stat.open(QIODevice::ReadOnly)) return false;
    const QByteArray data = stat.readAll();
    const int end = data.lastIndexOf(')');
    return end < 0 || data.size() <= end + 2 || data.at(end + 2) != 'Z'; // Zombies have already exited.
}
}

QStringList SecurityService::runningProhibitedApplications(const seb::settings::applications::ApplicationSettings &settings) const
{
    QStringList names;
    for (const auto &name : findProhibitedProcesses(settings)) if (!names.contains(name)) names.append(name);
    return names;
}

QStringList SecurityService::terminateProhibitedApplications(const seb::settings::applications::ApplicationSettings &settings, int graceMs) const
{
    const auto processes = findProhibitedProcesses(settings);
    if (processes.isEmpty()) return {};
    for (auto it = processes.cbegin(); it != processes.cend(); ++it) ::kill(pid_t(it.key()), SIGTERM);
    const auto waitForExit = [&processes](int timeoutMs) {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < timeoutMs) {
            bool remaining = false;
            for (auto it = processes.cbegin(); it != processes.cend() && !remaining; ++it) remaining = processExists(it.key());
            if (!remaining) return;
            QThread::msleep(100);
        }
    };
    waitForExit(graceMs);
    for (auto it = processes.cbegin(); it != processes.cend(); ++it)
        if (processExists(it.key())) ::kill(pid_t(it.key()), SIGKILL);
    waitForExit(1000);
    return runningProhibitedApplications(settings);
}

QMap<qint64, QString> SecurityService::findProhibitedProcesses(const seb::settings::applications::ApplicationSettings &settings) const
{
    QStringList prohibited;
    QList<QRegularExpression> patterns;
    for (const auto &rule : settings.Blacklist) {
        for (const auto &name : {rule.ExecutableName, rule.OriginalName}) {
            const QString normalized = normalizedProgramName(name);
            if (normalized.isEmpty() || kSystemProgramNames.contains(normalized)) continue;
            if (normalized.contains(QLatin1Char('*')))
                patterns.append(QRegularExpression(QRegularExpression::wildcardToRegularExpression(normalized, QRegularExpression::UnanchoredWildcardConversion).prepend(QLatin1Char('^')).append(QLatin1Char('$'))));
            else if (!prohibited.contains(normalized)) prohibited.append(normalized);
        }
    }
    if (prohibited.isEmpty() && patterns.isEmpty()) return {};
    const auto isProhibited = [&](const QString &candidate) {
        const QString name = candidate.toLower();
        if (name.isEmpty() || kSystemProgramNames.contains(name)) return false;
        if (prohibited.contains(name)) return true;
        for (const auto &pattern : patterns) if (pattern.match(name).hasMatch()) return true;
        return false;
    };
    QMap<qint64, QString> detected;
    const QSet<qint64> own = ownAncestry();
    const QDir proc(QStringLiteral("/proc"));
    for (const auto &pid : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool valid = false;
        const auto number = pid.toLongLong(&valid);
        if (!valid || number <= 0 || own.contains(number)) continue;
        const QString executable = QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget();
        if (executable.isEmpty()) continue;
        QString path = executable;
        if (path.endsWith(QStringLiteral(" (deleted)")) && !QFileInfo::exists(path)) path.chop(10);
        const QString name = QFileInfo(path).fileName();
        // The kernel's short process name catches programs started through a wrapper or symlink.
        QFile commFile(QStringLiteral("/proc/%1/comm").arg(pid));
        const QString comm = commFile.open(QIODevice::ReadOnly) ? QString::fromUtf8(commFile.readAll()).trimmed() : QString();
        const QString match = isProhibited(name) ? name : (isProhibited(comm) ? comm : QString());
        if (!match.isEmpty() && processExists(number)) detected.insert(number, match);
    }
    return detected;
}

bool SecurityService::validateSettings(const seb::settings::AppSettings &settings, QString *error) const
{
    if (isDebuggerAttached()) return reject(error, QStringLiteral("A debugger is attached to Safe Exam Browser."));
    if (settings.Security.VirtualMachinePolicy == seb::settings::security::VirtualMachinePolicy::Deny && isVirtualMachine())
        return reject(error, QStringLiteral("This exam does not permit virtual machines."));
    if (!settings.Service.IgnoreService && settings.Service.Policy == seb::settings::service::ServicePolicy::Mandatory)
        return reject(error, QStringLiteral("This exam requires a privileged SEB service, which is unavailable on Linux."));
    if (!settings.Service.IgnoreService && settings.Service.Policy == seb::settings::service::ServicePolicy::Optional &&
        (settings.Service.DisableUserLock || settings.Service.DisableUserSwitch || settings.Service.DisableChromeNotifications ||
         settings.Service.DisableEaseOfAccessOptions || settings.Service.DisableFindPrinter || settings.Service.DisableNetworkOptions ||
         settings.Service.DisablePasswordChange || settings.Service.DisablePowerOptions || settings.Service.DisableRemoteConnections ||
         settings.Service.DisableSignout || settings.Service.DisableTaskManager || settings.Service.DisableVmwareOverlay ||
         settings.Service.DisableWindowsUpdate || settings.Service.SetVmwareConfiguration))
        return reject(error, QStringLiteral("This exam requests privileged system restrictions that the Linux client cannot apply or restore."));
    KioskEnvironment kiosk;
    if (requiresKiosk(settings)) {
        kiosk = LinuxKiosk::detect();
        if (!kiosk.verified)
            return reject(error, QStringLiteral("This exam requires an isolated exam desktop that blocks other applications and screen capture. "
                "Log in on a text console (for example Ctrl+Alt+F3) and start the exam with safe-exam-browser-kiosk. Reason: %1").arg(kiosk.reason));
    }
    if (settings.Security.VerifyCursorConfiguration) {
        QString cursorError;
        if (!LinuxKiosk::verifyCursorConfiguration(kiosk.verified ? &kiosk : nullptr, &cursorError))
            return reject(error, QStringLiteral("Cursor verification failed: %1").arg(cursorError));
    }
    if (settings.Security.DisableSessionChangeLockScreen)
        return reject(error, QStringLiteral("This exam requires control of the session-change lock screen, which is unavailable on Linux."));
    if ((settings.Display.AlwaysOn || settings.System.AlwaysOn) &&
        QStandardPaths::findExecutable(QStringLiteral("systemd-inhibit")).isEmpty())
        return reject(error, QStringLiteral("This exam requires the display and system to stay awake, but systemd-inhibit is unavailable."));
    if (!validateDisplay(settings.Display, error)) return false;
    const QStringList running = runningProhibitedApplications(settings.Applications);
    if (!running.isEmpty())
        return reject(error, QStringLiteral("Prohibited applications are running: %1. Close them before starting this exam.").arg(running.join(QStringLiteral(", "))));
    return true;
}

bool SecurityService::configure(const seb::settings::AppSettings &settings, QString *error)
{
    stopMonitoring();
    display_ = settings.Display;
    security_ = settings.Security;
    applications_ = settings.Applications;
    alwaysOnRequired_ = display_.AlwaysOn || settings.System.AlwaysOn;
    violationReported_ = false;
    kioskRequired_ = requiresKiosk(settings);
    if (kioskRequired_) {
        kiosk_ = LinuxKiosk::detect();
        if (!kiosk_.verified) return reject(error, QStringLiteral("The isolated exam desktop could not be verified: %1").arg(kiosk_.reason));
        // React immediately when the exam session stops being the active session, instead of waiting for the next check.
        QDBusConnection::systemBus().connect(QStringLiteral("org.freedesktop.login1"), kiosk_.logindSessionPath,
            QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("PropertiesChanged"),
            this, SLOT(handleLoginSessionChanged(QString,QVariantMap,QStringList)));
    }
    if (alwaysOnRequired_) {
        const QString executable = QStandardPaths::findExecutable(QStringLiteral("systemd-inhibit"));
        if (executable.isEmpty()) return reject(error, QStringLiteral("Unable to keep the Linux session awake because systemd-inhibit is unavailable."));
        idleInhibitor_.start(executable, {
            QStringLiteral("--what=idle:sleep"), QStringLiteral("--mode=block"),
            QStringLiteral("--who=Safe Exam Browser"), QStringLiteral("--why=Exam session"),
            QStringLiteral("sleep"), QStringLiteral("infinity")});
        if (!idleInhibitor_.waitForStarted(2000))
            return reject(error, QStringLiteral("Unable to activate the Linux idle and sleep inhibitor: %1").arg(idleInhibitor_.errorString()));
        QThread::msleep(100);
        if (idleInhibitor_.state() != QProcess::Running)
            return reject(error, QStringLiteral("The Linux idle and sleep inhibitor exited before the exam started."));
    }
    return true;
}

void SecurityService::startMonitoring()
{
    if (timerId_ == -1) timerId_ = startTimer(5000);
}

bool SecurityService::requiresKiosk(const seb::settings::AppSettings &settings)
{
    return settings.Security.KioskMode != seb::settings::security::KioskMode::None || !settings.Security.AllowWindowCapture;
}

void SecurityService::handleLoginSessionChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated)
{
    if (interface != QStringLiteral("org.freedesktop.login1.Session")) return;
    if ((changed.contains(QStringLiteral("Active")) && !changed.value(QStringLiteral("Active")).toBool()) ||
        invalidated.contains(QStringLiteral("Active")))
        performCheck();
}

void SecurityService::reportViolation(const QString &reason)
{
    if (violationReported_) return;
    violationReported_ = true;
    emit secureViolationDetected(reason);
}

void SecurityService::stopMonitoring()
{
    if (timerId_ != -1) { killTimer(timerId_); timerId_ = -1; }
    if (kioskRequired_ && !kiosk_.logindSessionPath.isEmpty()) {
        QDBusConnection::systemBus().disconnect(QStringLiteral("org.freedesktop.login1"), kiosk_.logindSessionPath,
            QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("PropertiesChanged"),
            this, SLOT(handleLoginSessionChanged(QString,QVariantMap,QStringList)));
    }
    kioskRequired_ = false;
    if (idleInhibitor_.state() != QProcess::NotRunning) {
        idleInhibitor_.terminate();
        if (!idleInhibitor_.waitForFinished(1000)) {
            idleInhibitor_.kill();
            idleInhibitor_.waitForFinished(1000);
        }
    }
}

void SecurityService::performCheck()
{
    if (violationReported_) return;
    QString error;
    if (alwaysOnRequired_ && idleInhibitor_.state() != QProcess::Running)
        error = QStringLiteral("The Linux idle and sleep inhibitor stopped during the exam.");
    else if (isDebuggerAttached()) error = QStringLiteral("A debugger was attached to Safe Exam Browser.");
    else if (security_.VirtualMachinePolicy == seb::settings::security::VirtualMachinePolicy::Deny && isVirtualMachine())
        error = QStringLiteral("Virtual machine detected during an exam that forbids it.");
    else if (!validateDisplay(display_, &error)) {
        if (error.isEmpty()) error = QStringLiteral("Display configuration validation failed.");
    }
    else if (const QStringList started = runningProhibitedApplications(applications_); !started.isEmpty()) {
        // Like SEB on Windows and macOS, close the application and continue the exam.
        qWarning().noquote() << "Closing prohibited application started during the exam:" << started.join(QStringLiteral(", "));
        const QStringList survivors = terminateProhibitedApplications(applications_, 1000);
        if (!survivors.isEmpty())
            error = QStringLiteral("A prohibited application was started and could not be closed: %1.").arg(survivors.join(QStringLiteral(", ")));
    }
    else if (kioskRequired_ && !LinuxKiosk::sessionActive(kiosk_, &error)) {
        if (error.isEmpty()) error = QStringLiteral("The exam session is no longer the active session on this computer.");
    }
    else if (kioskRequired_) {
        const QStringList clients = LinuxKiosk::foreignClients(kiosk_, &error);
        if (error.isEmpty() && !clients.isEmpty())
            error = QStringLiteral("Another program connected to the exam desktop: %1.").arg(clients.join(QStringLiteral(", ")));
    }
    if (!error.isEmpty()) reportViolation(error);
}

void SecurityService::timerEvent(QTimerEvent *event)
{
    if (event->timerId() == timerId_) performCheck();
}

}
