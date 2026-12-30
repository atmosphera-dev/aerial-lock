#include "system-monitor-sleep-reader.h"

#include <QPromise>
#include <QThreadPool>
#include <utility>

namespace Aerial {

SystemMonitorSleepReader::SystemMonitorSleepReader(QObject *parent, Read read)
    : QObject(parent), read(std::move(read))
{
    connect(&watcher, &QFutureWatcherBase::finished, this, &SystemMonitorSleepReader::finish);
}

void SystemMonitorSleepReader::check(bool onBattery)
{
    if (active) return;
    active = true;
    QPromise<std::optional<SystemMonitorSleep>> promise;
    promise.start();
    watcher.setFuture(promise.future());
    QThreadPool::globalInstance()->start([promise = std::move(promise), read = read, onBattery]() mutable {
        promise.addResult(read(onBattery));
        promise.finish();
    });
    emit checkingChanged();
}

void SystemMonitorSleepReader::finish()
{
    const auto result = watcher.result();
    active = false;
    // Let the consumer decide what this result means before another due check.
    emit checked(result ? result->tool : QString());
    emit checkingChanged();
}

}
