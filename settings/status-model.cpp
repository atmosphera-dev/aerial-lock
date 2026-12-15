#include "status-model.h"
#include "cache-controller.h"
#include "service-text.h"
#include "common/acquisition-outcome.h"
#include <QDateTime>

namespace Aerial::Settings {
namespace {
QString localTime(const QVariant &seconds)
{
    return seconds.toLongLong() > 0 ? QDateTime::fromSecsSinceEpoch(seconds.toLongLong()).toLocalTime().toString("ddd h:mm AP") : "Not yet";
}
ServiceText::Outcome currentOutcome(const QVariantMap &p)
{
    // The old service could also advertise a deferred CacheFull when the cache
    // was disabled. A healthy fill has a nonzero cap and something to play.
    const bool healthy = p.value("State") == "deferred" && p.value("ReadyClips").toULongLong() > 0
        && p.value("MaxBytes").toULongLong() > 0;
    return ServiceText::classify(p.value("DeferReason").toString(), healthy);
}
bool sourceFault(const QVariantMap &p, ServiceText::Outcome outcome)
{
    const auto reason = p.value("DeferReason");
    return outcome == ServiceText::Outcome::Source && p.value("State") == "error"
        && reason != "NoRemoteSources" && reason != "NoEligibleAssets";
}
}
StatusModel::StatusModel(Client::ServiceConnection &service, QObject *parent) : QObject(parent), service(service)
{
    connect(&service, &Client::ServiceConnection::changed, this, &StatusModel::sample);
    sample();
}
void StatusModel::sample()
{
    auto snapshot = service.snapshot();
    if (automaticIntent) {
        auto acquisition = snapshot.effective.value("acquisition").toObject();
        auto automatic = acquisition.value("automatic").toObject(); automatic["enabled"] = *automaticIntent;
        acquisition["automatic"] = automatic; snapshot.effective["acquisition"] = acquisition;
    }
    const auto next = project(snapshot, service.hasSnapshot());
    if (next != current) { current = next; emit changed(); }
}
void StatusModel::setAutomaticIntent(bool on, bool pending)
{
    const auto next = pending ? std::optional<bool>(on) : std::nullopt;
    if (next == automaticIntent) return;
    automaticIntent = next; sample();
}
QVariantMap StatusModel::transfer(const Client::ServiceConnection::Snapshot &snapshot)
{
    for (const auto &entry : snapshot.jobs) {
        const auto job = entry.toMap();
        if (job.value("Cancellable").toBool() && job.value("State") == "downloading") return job;
    }
    return {};
}
bool StatusModel::needsAttention(const QVariantMap &p)
{
    if (p.contains("Outcome")) return describeOutcome(outcomeFromId(p.value("Outcome").toString())).severity == OutcomeSeverity::Action;
    const auto outcome = currentOutcome(p);
    if (outcome == ServiceText::Outcome::Storage || outcome == ServiceText::Outcome::Configuration || sourceFault(p, outcome)) return true;
    for (const auto &entry : p.value("SettingsDiagnostics").toList()) if (entry.toMap().value("severity") == "error") return true;
    return false;
}
QString StatusModel::badge(const QVariantMap &p, bool downloading, bool paused)
{
    if (needsAttention(p)) return "problem";
    if (downloading) return "downloading";
    if (p.contains("Outcome")) {
        const auto outcome = outcomeFromId(p.value("Outcome").toString());
        return paused || outcome == Aerial::Outcome::Waiting || outcome == Aerial::Outcome::Unrecognized ? "paused" : "ready";
    }
    if (paused || currentOutcome(p) != ServiceText::Outcome::Ready) return "paused";
    return "ready";
}
QVariantMap StatusModel::project(const Client::ServiceConnection::Snapshot &snapshot, bool available)
{
    const auto &p = snapshot.properties;
    const auto job = transfer(snapshot), details = job.value("Details").toMap();
    const bool downloading = !job.isEmpty();
    const bool paused = !snapshot.effective.value("acquisition").toObject().value("automatic").toObject().value("enabled").toBool();
    const auto total = job.value("TotalBytes").toULongLong(), received = job.value("ReceivedBytes").toULongLong();
    const bool known = downloading && job.value("TotalKnown").toBool() && total > 0;
    const double progress = known ? double(qMin(1.L, static_cast<long double>(received) / total)) : 0.;
    const auto count = p.value("ReadyClips").toULongLong();
    const auto ready = QString::number(count) + (count == 1 ? " video ready" : " videos ready");
    const auto reason = p.value("DeferReason").toString();
    const auto outcome = currentOutcome(p);
    const bool classified = p.contains("Outcome");
    const auto operation = p.value("OutcomeOperation").toString();
    const auto descriptor = describeOutcome(outcomeFromId(p.value("Outcome").toString()), reason, {}, count,
        false, operation == "refresh" || operation == "observation");
    const bool sourceWarning = sourceFault(p, outcome);
    const QMap<QString, QString> reasons{{"Metered", "metered connection"}, {"ConnectionTypeDisallowed", "connection not allowed"},
        {"PowerDisallowed", "power source not allowed"}, {"Offline", "offline"}, {"Initializing", "checking connections"},
        {"NoAllowedResolution", "no quality allowed"}, {"NoRemoteSources", "no online sources"}, {"CacheOff", "storage is turned off"}, {"PlaybackProtected", "videos in use"}};
    using ServiceText::Outcome;
    const auto heading = !available ? QString("Service not running") : !classified && outcome == Outcome::Configuration ? "Settings need attention"
        : downloading ? "Downloading " + details.value("assetTitle", "video").toString()
        : classified ? descriptor.title
        : outcome == Outcome::Storage ? "Cache needs attention" : sourceWarning ? "Sources need attention" : paused ? "Paused"
        : outcome != Outcome::Ready ? "Waiting: " + reasons.value(reason, "checking download conditions") : "Up to date";
    const auto headline = heading == "Up to date" ? heading + ", " + ready : heading;
    auto summary = headline;
    if (available && downloading && known && !needsAttention(p)) summary += ", " + QString::number(int(qMin(100.L, 100.L * received / total))) + "%";
    const auto &format = snapshot.formats;
    const auto receivedText = format.bytesText(received), totalText = known ? format.bytesText(total) : QString("unknown size");
    bool editable = available;
    for (const auto &entry : p.value("SettingsDiagnostics").toList()) if (entry.toMap().value("severity") == "error") editable = false;
    const auto destination = classified ? outcomeActionId(descriptor.action)
        : outcome == Outcome::Storage || sourceWarning ? ServiceText::action(outcome) : QString();
    QVariantMap result{{"headline", headline}, {"statusHeading", heading}, {"title", headline}, {"summary", summary},
        {"detail", available && downloading ? receivedText + " of " + totalText
            : classified ? descriptor.guidance
            : available && !destination.isEmpty() && reason != "StorageError" ? ServiceText::reason(reason) : QString()},
        {"downloading", available && downloading}, {"source", details.value("sourceName").toString()},
        {"progressKnown", available && known}, {"progress", available ? progress : 0.}, {"received", receivedText}, {"total", totalText},
        {"readyCount", QVariant::fromValue(count)}, {"ready", ready}, {"readyCountText", QString::number(count) + (count == 1 ? " video" : " videos")},
        {"nextCheck", "Next check: " + localTime(p.value("NextCheck"))},
        {"nextCheckText", localTime(p.value("NextCheck"))}, {"lastCheck", "Last check: " + localTime(p.value("LastCheck"))}, {"reason", reason},
        {"attention", available && needsAttention(p)}, {"badge", available ? badge(p, downloading, paused) : "ready"},
        {"outcomeSeverity", classified ? outcomeSeverityId(descriptor.severity) : QString()},
        {"outcomeAction", classified && !downloading ? destination : QString()}, {"outcomeScope", p.value("OutcomeScope")},
        {"primaryActionId", editable || (available && classified && !destination.isEmpty())
            ? (downloading ? "stop-download" : destination.isEmpty() ? QString("fetch-videos") : destination) : ""},
        {"primaryActionLabel", editable || (available && classified && !destination.isEmpty())
            ? (downloading ? "Stop download" : destination.isEmpty() ? QString("Fetch videos now")
                : classified ? outcomeActionLabel(descriptor.action) : ServiceText::actionLabel(destination)) : ""},
        {"secondaryActionId", editable ? (paused ? "resume-downloads" : "pause-downloads") : ""},
        {"secondaryActionLabel", editable ? (paused ? "Resume automatic downloads" : "Pause automatic downloads") : ""}};
    const auto storage = CacheController::storageFacts(p, format);
    for (auto it = storage.cbegin(); it != storage.cend(); ++it) result.insert(it.key(), it.value());
    return result;
}
}
