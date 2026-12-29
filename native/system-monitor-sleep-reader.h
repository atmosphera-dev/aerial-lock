#pragma once

#include "../common/system-monitor-sleep.h"
#include <QFutureWatcher>
#include <QObject>
#include <functional>

namespace Aerial {

// The worker owns only its read function and promise, never this QObject.
class SystemMonitorSleepReader : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged)
public:
    using Read = std::function<std::optional<SystemMonitorSleep>(bool)>;
    explicit SystemMonitorSleepReader(QObject *parent = nullptr, Read read = scanSystemMonitorSleep);
    bool checking() const { return active; }
    Q_INVOKABLE void check(bool onBattery);
signals:
    void checkingChanged();
    void checked(const QString &tool);
private:
    void finish();
    QFutureWatcher<std::optional<SystemMonitorSleep>> watcher;
    Read read;
    bool active = false;
};

}
