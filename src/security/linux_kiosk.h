#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

namespace seb::security {

// Linux counterpart of the Windows "new desktop" kiosk mode: Safe Exam Browser runs as the only
// client of a dedicated kiosk compositor (cage) that drives the display directly from a text console.
struct KioskEnvironment
{
    bool verified = false;
    QString reason;                 // Why the environment is not a verified kiosk (empty when verified).
    qint64 compositorPid = -1;
    QString compositorExecutable;
    QString waylandSocketPath;
    QString logindSessionPath;      // D-Bus object path of the compositor's logind session.
    QHash<QString, QString> compositorEnvironment;
};

class LinuxKiosk
{
public:
    // Inspects the Wayland connection of this process and the compositor that serves it.
    static KioskEnvironment detect();

    // Describes every Wayland client of the kiosk compositor other than this process.
    // A non-empty result means another program could capture or overlay the exam.
    static QStringList foreignClients(const KioskEnvironment &kiosk, QString *error = nullptr);

    // Returns false when the logind session of the compositor is no longer the active session
    // (for example after a switch to another virtual terminal).
    static bool sessionActive(const KioskEnvironment &kiosk, QString *error = nullptr);

    // Linux counterpart of the Windows cursor verification: the cursor theme used by this process,
    // the compositor and GTK must come from root-owned system directories, never from user directories.
    static bool verifyCursorConfiguration(const KioskEnvironment *kiosk, QString *error = nullptr);
};

} // namespace seb::security
