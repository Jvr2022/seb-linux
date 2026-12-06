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
    QString reason;
    qint64 compositorPid = -1;
    QString compositorExecutable;
    QString waylandSocketPath;
    QString logindSessionPath;
    QHash<QString, QString> compositorEnvironment;
};

class LinuxKiosk
{
public:
    static KioskEnvironment detect();
    static QStringList foreignClients(const KioskEnvironment &kiosk, QString *error = nullptr);
    static bool sessionActive(const KioskEnvironment &kiosk, QString *error = nullptr);

    // Linux counterpart of the Windows cursor verification: the cursor theme used by this process,
    // the compositor and GTK must come from root-owned system directories, never from user directories.
    static bool verifyCursorConfiguration(const KioskEnvironment *kiosk, QString *error = nullptr);
};

} // namespace seb::security
