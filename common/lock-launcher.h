#pragma once

#include <QByteArray>
#include <QDBusConnection>
#include <QString>
#include <functional>

class QObject;

namespace Aerial {

// Keep the lock independent of the caller's lifetime. Report whether systemd
// accepted the launch or the detached wrapper was exec'd, not lock engagement.
void launchLock(QObject *context, const QDBusConnection &bus, QByteArray commandPath,
                const QString &shellDir, bool shellOverride, QString logPrefix,
                std::function<void(bool)> finished);

}
