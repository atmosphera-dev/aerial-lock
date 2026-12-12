#pragma once
#include "../common/config-document.h"
#include <QDBusConnection>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <optional>

// Optional notifications and asynchronous scenery observation. No proxy,
// introspection, or waiting belongs on the lock/auth/readiness path.
class CompanionContentClient : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString power READ power NOTIFY powerChanged)
public:
    explicit CompanionContentClient(QObject *parent = nullptr) : QObject(parent) {}
    explicit CompanionContentClient(QDBusConnection bus, QObject *parent = nullptr)
        : QObject(parent), bus(std::move(bus)) {}
    Q_INVOKABLE void ensureContent(const QString &bundle, const QString &profile, int height, const QStringList &topics);
    Q_INVOKABLE void reportPlayback(const QString &profile, const QString &assetKey);
    Q_INVOKABLE void observePower();
    QString power() const { return currentPower; }
signals:
    void powerChanged();
private slots:
    void observationsChanged(const QString &interface, const QVariantMap &changed,
                             const QStringList &invalidated, const QDBusMessage &message);
    void disconnected();
private:
    void adoptPowerOwner(const QString &owner);
    void samplePower();
    void publishPower(const QVariantMap &observations);
    QDBusConnection connection() const { return bus ? *bus : QDBusConnection::sessionBus(); }
    std::optional<QDBusConnection> bus;
    bool ensured = false;
    bool observingPower = false;
    quint64 observationSerial = 0;
    QString powerOwner, currentPower = QStringLiteral("unknown");
};
