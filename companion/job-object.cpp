#include "job-object.h"
#include "job_adaptor.h"
#include "job-object.moc"
#include <QDBusMessage>

namespace Aerial {
namespace {
QVariantMap jobDetails(QJsonObject record)
{
    auto results = record.value("scopedResults").toObject();
    for (auto it = results.begin(); it != results.end(); ++it) {
        auto result = it.value().toObject();
        if (!result.contains("sourceAnswered")) continue;
        result.remove("sourceAnswered");
        it.value() = result;
    }
    if (record.value("scopedResults").isObject()) record["scopedResults"] = results;
    return record.toVariantMap();
}
}

QVariantMap JobObject::details() const { return jobDetails(latest()); }

JobObject::JobObject(QString path, QDBusConnection bus, std::function<QJsonObject()> latest, QObject *parent)
    : QObject(parent), path(std::move(path)), bus(std::move(bus)), latest(std::move(latest))
{
    new Job1Adaptor(this);
}
void JobObject::update(const QJsonObject &value)
{
    if (record == value) return;
    const bool finished = value.contains("finishedAt") && !record.contains("finishedAt");
    QVariantMap changed{{"Details", jobDetails(value)}};
    const auto add = [&](const char *key, const char *property, auto convert) {
        const auto next = value.value(key);
        if (record.value(key) != next) changed.insert(property, QVariant::fromValue(convert(next)));
    };
    const auto text = [](const QJsonValue &v) { return v.toString(); };
    const auto bytes = [](const QJsonValue &v) { return qulonglong(v.toInteger()); };
    add("state", "State", text); add("kind", "Kind", text); add("sourceId", "SourceId", text);
    add("assetId", "AssetId", text); add("assetKey", "AssetKey", text); add("errorCode", "ErrorCode", text);
    add("outcome", "Outcome", text);
    add("scope", "OutcomeScope", [](const QJsonValue &v) { return v.toVariant().toStringList(); });
    add("received", "ReceivedBytes", bytes); add("total", "TotalBytes", bytes);
    add("totalKnown", "TotalKnown", [](const QJsonValue &v) { return v.toBool(); });
    add("ready", "ReadyClips", [](const QJsonValue &v) { return uint(v.toInt()); });
    if (record.isEmpty() || finished) changed.insert("Cancellable", !value.contains("finishedAt"));
    record = value;
    auto signal = QDBusMessage::createSignal(path, "org.freedesktop.DBus.Properties", "PropertiesChanged");
    signal << QString("org.aeriallock.Aerial1.Job1") << changed << QStringList{};
    bus.send(signal);
    if (finished) emit Finished(state(), errorCode());
}
}
