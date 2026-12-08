#include "appearance-portal.h"
#include "async-dbus.h"
#include <QDBusArgument>
#include <QDBusServiceWatcher>

namespace Aerial {
namespace {
constexpr auto Portal = "org.freedesktop.portal.Desktop";
constexpr auto Path = "/org/freedesktop/portal/desktop";
constexpr auto Interface = "org.freedesktop.portal.Settings";
constexpr auto Group = "org.freedesktop.appearance";
constexpr auto SchemeKey = "color-scheme";
constexpr auto AccentKey = "accent-color";
constexpr auto ReadTimeout = 5000;

QVariant unwrapAppearanceValue(const QVariant &value)
{
    if (value.metaType() == QMetaType::fromType<QDBusVariant>())
        return value.value<QDBusVariant>().variant();
    return value;
}

std::optional<std::array<double, 3>> decodeAccent(const QVariant &value)
{
    if (value.metaType() != QMetaType::fromType<QDBusArgument>()) return std::nullopt;
    const auto arg = value.value<QDBusArgument>();
    if (arg.currentSignature() != "(ddd)") return std::nullopt;
    std::array<double, 3> rgb{};
    arg.beginStructure(); arg >> rgb[0] >> rgb[1] >> rgb[2]; arg.endStructure();
    for (const auto channel : rgb)
        if (!(channel >= 0 && channel <= 1)) return std::nullopt;
    return rgb;
}
}

AppearancePortal::AppearancePortal(QDBusConnection bus, bool readAccent, QObject *parent)
    : QObject(parent), bus(std::move(bus)), readAccent(readAccent)
{}

void AppearancePortal::start()
{
    if (started) return;
    started = true;
    auto *watcher = new QDBusServiceWatcher(Portal, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &next) { adopt(next); });
    const auto epoch = generation;
    AsyncDBus::discoverOwner(this, bus, Portal, [this, epoch] { return epoch == generation; },
        [this](const QDBusMessage &message) {
            const QDBusPendingReply<QString> reply(message);
            if (!reply.isError()) adopt(reply.value());
            else if (reply.error().name() == "org.freedesktop.DBus.Error.NameHasNoOwner"
                     || reply.error().type() == QDBusError::ServiceUnknown || reply.error().type() == QDBusError::Disconnected)
                setScheme(0, true);
        });
}

void AppearancePortal::adopt(const QString &next)
{
    ++generation;
    const auto slot = SLOT(settingChanged(QString,QString,QDBusVariant,QDBusMessage));
    if (!owner.isEmpty()) bus.disconnect(owner, Path, Interface, "SettingChanged", this, slot);
    owner = next;
    serials = {};
    colorScheme = 0;
    accentRgb.reset();
    colorSchemeReady = owner.isEmpty() || !bus.connect(owner, Path, Interface, "SettingChanged", this, slot);
    emit changed();
    if (colorSchemeReady) return;
    read(Scheme, false, QDeadlineTimer(ReadTimeout));
    if (readAccent) read(Accent, false, QDeadlineTimer(ReadTimeout));
}

void AppearancePortal::read(Key key, bool legacy, QDeadlineTimer deadline)
{
    const auto epoch = generation, serial = serials[key];
    const auto remaining = deadline.remainingTime();
    if (remaining <= 0) { accept(key, {}); return; }
    auto call = QDBusMessage::createMethodCall(owner, Path, Interface, legacy ? "Read" : "ReadOne");
    call << QString(Group) << QString(key == Scheme ? SchemeKey : AccentKey);
    call.setAutoStartService(false);
    AsyncDBus::watch(this, bus.asyncCall(call, int(remaining)), [this, epoch, serial, key, legacy, deadline](const QDBusMessage &message) {
        if (epoch != generation || serial != serials[key]) return;
        const QDBusPendingReply<QDBusVariant> reply(message);
        if (!legacy && reply.error().type() == QDBusError::UnknownMethod) read(key, true, deadline);
        else accept(key, reply.isError() ? QVariant() : reply.value().variant());
    });
}

void AppearancePortal::settingChanged(const QString &group, const QString &key, const QDBusVariant &value, const QDBusMessage &message)
{
    if (message.service() != owner || group != Group) return;
    if (key != SchemeKey && (key != AccentKey || !readAccent)) return;
    const auto id = key == SchemeKey ? Scheme : Accent;
    ++serials[id];
    accept(id, value.variant());
}

void AppearancePortal::accept(Key key, const QVariant &value)
{
    const auto decoded = unwrapAppearanceValue(value);
    if (key == Scheme) {
        setScheme(decoded.metaType().id() == QMetaType::UInt && decoded.toUInt() <= 2 ? decoded.toUInt() : 0, true);
    } else {
        const auto next = decodeAccent(decoded);
        if (accentRgb == next) return;
        accentRgb = next;
        emit changed();
    }
}

void AppearancePortal::setScheme(uint scheme, bool ready)
{
    if (colorScheme == scheme && colorSchemeReady == ready) return;
    colorScheme = scheme;
    colorSchemeReady = ready;
    emit changed();
}
}
