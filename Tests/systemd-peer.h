#pragma once

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusVirtualObject>

// Stands in for the user manager on a private test bus. It never starts a unit:
// it refuses the request with `error`, or leaves it unanswered if that is empty.
class SystemdPeer : public QDBusVirtualObject {
public:
    explicit SystemdPeer(const QString &refusal = {}) : error(refusal) {}

    ~SystemdPeer() override
    {
        m_bus.unregisterService(Service);
        m_bus.unregisterObject(Path);
        QDBusConnection::disconnectFromBus(Service);
    }

    bool claim()
    {
        return m_bus.registerVirtualObject(Path, this)
            && m_bus.interface()->registerService(Service, QDBusConnectionInterface::DontQueueService).value()
                == QDBusConnectionInterface::ServiceRegistered;
    }

    QString introspect(const QString &) const override { return {}; }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        if (message.member() != QLatin1String("StartTransientUnit")) return false;
        ++requests;
        if (!error.isEmpty()) connection.send(message.createErrorReply(error, QStringLiteral("fixture")));
        return true;
    }

    const QString error;
    int requests = 0;

private:
    static inline const QString Service = QStringLiteral("org.freedesktop.systemd1");
    static inline const QString Path = QStringLiteral("/org/freedesktop/systemd1");
    QDBusConnection m_bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, Service);
};
