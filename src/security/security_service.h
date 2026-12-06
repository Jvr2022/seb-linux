#pragma once

#include <QMap>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QTimerEvent>
#include "settings/AppSettings.h"
#include "security/linux_kiosk.h"

namespace seb::security {

class SecurityService : public QObject
{
    Q_OBJECT

public:
    explicit SecurityService(QObject *parent = nullptr);

    bool validateSettings(const seb::settings::AppSettings &settings, QString *error = nullptr) const;
    bool configure(const seb::settings::AppSettings &settings, QString *error = nullptr);
    bool isVirtualMachine() const;

    // Names of running prohibited applications.
    QStringList runningProhibitedApplications(const seb::settings::applications::ApplicationSettings &settings) const;
    // Asks prohibited applications to quit, kills those that do not, and returns the names still running.
    QStringList terminateProhibitedApplications(const seb::settings::applications::ApplicationSettings &settings, int graceMs = 3000) const;
    bool isDebuggerAttached() const;

    void startMonitoring();
    void stopMonitoring();

protected:
    void timerEvent(QTimerEvent *event) override;

signals:
    void secureViolationDetected(const QString &reason);

private slots:
    void handleLoginSessionChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    static bool requiresKiosk(const seb::settings::AppSettings &settings);
    void reportViolation(const QString &reason);
    void performCheck();
    bool validateDisplay(const seb::settings::monitoring::DisplaySettings &settings, QString *error) const;
    QMap<qint64, QString> findProhibitedProcesses(const seb::settings::applications::ApplicationSettings &settings) const;
    seb::settings::monitoring::DisplaySettings display_;
    seb::settings::security::SecuritySettings security_;
    seb::settings::applications::ApplicationSettings applications_;
    bool alwaysOnRequired_ = false;
    bool violationReported_ = false;
    bool kioskRequired_ = false;
    KioskEnvironment kiosk_;
    int timerId_ = -1;
    QProcess idleInhibitor_;
};

} // namespace seb::security
