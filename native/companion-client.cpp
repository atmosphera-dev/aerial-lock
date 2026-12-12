#include "companion-client.h"
#include "companion-client.moc"
#include "../common/async-dbus.h"
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QDir>
#include <unistd.h>

#ifndef AERIAL_COMPANION_DATADIR
#define AERIAL_COMPANION_DATADIR "/usr/share/aerial-lock"
#endif

namespace {
const auto Service = QStringLiteral("org.aeriallock.Aerial1");
const auto Object = QStringLiteral("/org/aeriallock/Aerial1");
const auto Properties = QStringLiteral("org.freedesktop.DBus.Properties");
const auto Observations = QStringLiteral("Observations");
}

void CompanionContentClient::ensureContent(const QString &bundle, const QString &profile, int height, const QStringList &topics)
{
    if (ensured || profile.isEmpty()) return;
    ensured = true;
    auto message = QDBusMessage::createMethodCall("org.aeriallock.Aerial1", "/org/aeriallock/Aerial1",
                                                  "org.aeriallock.Aerial1", "EnsureContent");
    const auto paths = Aerial::ConfigPaths::environment(bundle);
    // Activation inherits the manager's environment, never this caller's.
    // A custom/private profile may only notify an already running owner;
    // the service checks the opaque profile before doing anything.
    message.setAutoStartService(Aerial::isDefaultProfile(paths, QStringLiteral(AERIAL_COMPANION_DATADIR), QDir::homePath(),
                                             "/run/user/" + QString::number(getuid())));
    QVariantMap hints{{"profile", profile}, {"topics", topics}};
    if (height > 0) hints.insert("height", height);
    message << hints;
    (bus ? *bus : QDBusConnection::sessionBus()).send(message);
}

void CompanionContentClient::reportPlayback(const QString &profile, const QString &assetKey)
{
    if (profile.isEmpty() || assetKey.isEmpty()) return;
    auto message = QDBusMessage::createMethodCall("org.aeriallock.Aerial1", "/org/aeriallock/Aerial1",
                                                  "org.aeriallock.Aerial1", "ReportPlayback");
    message.setAutoStartService(false); // recency never starts acquisition
    message << profile << assetKey;
    (bus ? *bus : QDBusConnection::sessionBus()).send(message);
}

void CompanionContentClient::observePower()
{
    if (observingPower) return;
    observingPower = true;
    auto link = connection();
    if (!link.isConnected()) return;
    if (!link.connect({}, Object, Properties, "PropertiesChanged", this,
                      SLOT(observationsChanged(QString,QVariantMap,QStringList,QDBusMessage)))) return;
    link.connect({}, "/org/freedesktop/DBus/Local", "org.freedesktop.DBus.Local", "Disconnected", this, SLOT(disconnected()));
    auto *watcher = new QDBusServiceWatcher(Service, link, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &next) { adoptPowerOwner(next); });
    const auto serial = observationSerial;
    Aerial::AsyncDBus::discoverOwner(this, link, Service,
        [this, serial] { return observationSerial == serial; }, [this](const QDBusMessage &message) {
            const QDBusPendingReply<QString> reply(message);
            if (!reply.isError() && !reply.value().isEmpty()) adoptPowerOwner(reply.value());
        });
}

void CompanionContentClient::adoptPowerOwner(const QString &owner)
{
    powerOwner = owner;
    if (powerOwner.isEmpty()) disconnected();
    else {
        publishPower({});
        samplePower();
    }
}

void CompanionContentClient::samplePower()
{
    const auto serial = ++observationSerial;
    auto get = QDBusMessage::createMethodCall(powerOwner, Object, Properties, "Get");
    get.setAutoStartService(false);
    get << Service << Observations;
    Aerial::AsyncDBus::watch(this, connection().asyncCall(get, 5000), [this, serial](const QDBusMessage &message) {
        if (serial != observationSerial) return;
        const QDBusPendingReply<QDBusVariant> reply(message);
        publishPower(reply.isError() ? QVariantMap{} : qdbus_cast<QVariantMap>(reply.value().variant()));
    });
}

void CompanionContentClient::observationsChanged(const QString &interface, const QVariantMap &changed,
    const QStringList &invalidated, const QDBusMessage &message)
{
    if (powerOwner.isEmpty() || message.service() != powerOwner || interface != Service) return;
    if (changed.contains(Observations)) {
        ++observationSerial;
        publishPower(qdbus_cast<QVariantMap>(changed.value(Observations)));
    } else if (invalidated.contains(Observations)) {
        samplePower();
    }
}

void CompanionContentClient::disconnected()
{
    ++observationSerial;
    powerOwner.clear();
    publishPower({});
}

void CompanionContentClient::publishPower(const QVariantMap &observations)
{
    const auto value = observations.value("power").toString();
    const auto next = value == "ac" || value == "battery" ? value : QStringLiteral("unknown");
    if (next == currentPower) return;
    currentPower = next;
    emit powerChanged();
}
