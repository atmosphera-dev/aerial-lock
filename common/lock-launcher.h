#pragma once

#include <QByteArray>
#include <QDBusConnection>
#include <QString>
#include <functional>

class QObject;

namespace Aerial {

// How far a launch was observed. None of these says that the lock engaged.
enum class LaunchResult {
    Started,     // systemd accepted the unit, or the detached wrapper was exec'd.
    Unconfirmed, // No answer in time. The launch was not cancelled and may still lock.
    Failed,      // A definite error: this launch will not lock.
};

// Keep the lock independent of the caller's lifetime.
// The detached wrapper inherits raw environment bytes, with the shell override
// normalized or omitted as directed by shellOverride.
void launchLock(QObject *context, const QDBusConnection &bus, QByteArray commandPath,
                const QString &shellDir, bool shellOverride, QString logPrefix,
                std::function<void(LaunchResult)> finished);

}
