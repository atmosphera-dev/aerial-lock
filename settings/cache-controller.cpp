#include "cache-controller.h"
#include "service-text.h"
#include <QSet>
#include <QDateTime>
#include <algorithm>
#include <limits>
#include <tuple>

namespace Aerial::Settings {
namespace {
QString localTime(const QVariant &seconds)
{
    return seconds.toLongLong() > 0 ? QDateTime::fromSecsSinceEpoch(seconds.toLongLong()).toLocalTime().toString("ddd h:mm AP") : "Not yet";
}
QString outcome(const QVariantMap &result, bool preview)
{
    return (preview ? "Can remove " : "Removed ") + CacheController::bytes(result.value("removedBytes").toULongLong())
        + " in " + result.value("removedFiles").toString() + " files."
        + (result.value("protected").toBool() ? " Videos in use are protected." : " Videos in use stay.");
}
QString sumBytes(qulonglong a, qulonglong b)
{
    if (b <= std::numeric_limits<qulonglong>::max() - a) return CacheController::bytes(a + b);
    // Aggregates beyond uint64 are already in the decimal-GB display range.
    return QString::number(double((static_cast<long double>(a) + b) / 1000000000.L), 'f', 1) + " GB";
}
struct ActivityEvent {
    QVariantMap job, details;
    QString path, kind, state, reason;
    qlonglong completed;
    int downloaded;

    explicit ActivityEvent(const QVariant &entry) : job(entry.toMap()), details(job.value("Details").toMap()),
        path(job.value("path").toString()), kind(job.value("Kind").toString()), state(job.value("State").toString()),
        reason(job.value("ErrorCode").toString()), completed(details.value("finishedAt").toLongLong()), downloaded(details.value("downloaded").toInt()) {}

    bool terminal() const
    {
        return !job.value("Cancellable").toBool() && (state == "succeeded" || state == "failed" || state == "deferred" || state == "cancelled");
    }
    bool automaticNoWork() const
    {
        // Some older no-work receipts were marked failed. CacheFull alone is
        // ambiguous: only the typed deferred automatic receipt is healthy.
        if (kind != "automatic") return false;
        if (state == "succeeded" || reason == "NoRemoteSources" || reason == "NoEligibleAssets") return true;
        const auto disposition = outcome();
        return state == "deferred" && (disposition == ServiceText::Outcome::Ready || disposition == ServiceText::Outcome::Waiting
            || reason == "CacheTooSmall");
    }
    bool visibleOutcome() const
    {
        // Opening a confirmation is a preview, not a cleanup performed.
        const bool preview = kind == "prune" && state == "succeeded" && details.value("dryRun").toBool();
        return terminal() && !preview && (downloaded || !automaticNoWork());
    }
    ServiceText::Outcome outcome() const { return ServiceText::classify(reason, kind == "automatic" && state == "deferred"); }
    bool groupable() const { return kind == "automatic" && !downloaded; }
    QVariantList identity() const
    {
        return {kind, state, reason, job.value("SourceId"), job.value("AssetId"), job.value("AssetKey"),
            details.value("sources"), details.value("errors")};
    }
};

QPair<QString, QString> publishedClips(const ActivityEvent &event)
{
    QString summary = QString("Downloaded %1 videos").arg(event.downloaded);
    QStringList titles;
    QMap<QString, QString> sources;
    for (const auto &value : event.details.value("downloadedClips").toList()) {
        const auto clip = value.toMap();
        const auto title = clip.value("title").toString();
        if (!title.isEmpty()) titles << title;
        sources.insert(clip.value("sourceId").toString(), clip.value("sourceName").toString());
    }
    // Old receipts have the count, but did not record every title or source.
    if (titles.size() == event.downloaded) {
        if (sources.size() > 1) summary += " from multiple sources";
        else if (!sources.first().isEmpty()) summary += " from " + sources.first();
    }
    if (titles.isEmpty()) {
        const auto title = event.details.value("assetTitle").toString();
        if (!title.isEmpty()) titles << "Last recorded title: " + title;
    }
    return {summary, titles.join('\n')};
}

QVariantMap activityRow(const ActivityEvent &event)
{
    const auto clips = event.details.value("downloadedClips").toList();
    const auto published = event.downloaded == 1 && clips.size() == 1 ? clips.first().toMap() : QVariantMap{};
    const auto title = published.value("title", event.details.value("assetTitle")).toString();
    const auto source = published.value("sourceName", event.details.value("sourceName")).toString();
    const auto outcome = event.outcome();
    const bool completedDownload = event.downloaded && event.automaticNoWork();
    const bool failed = !completedDownload && (event.state == "failed" || ServiceText::isProblem(outcome));
    const auto action = failed ? ServiceText::action(outcome, event.kind == "prune" ? "open-about" : "open-sources") : QString();
    const auto subject = !title.isEmpty() ? title : event.kind == "refresh" ? QString("Check sources")
        : event.kind == "prune" ? QString("Clean up storage") : QString("Download videos");
    const auto message = failed && !event.reason.isEmpty() ? ServiceText::reason(event.reason) : QString();
    const auto state = ServiceText::state(completedDownload ? QString("succeeded") : event.state);
    const bool multiple = event.downloaded > 1;
    const auto [label, clipTitles] = multiple ? publishedClips(event) : qMakePair(subject, QString());
    return {{"title", label}, {"source", multiple ? QString() : source}, {"clipTitles", clipTitles},
        {"outcome", message}, {"error", failed}, {"path", event.path}, {"state", state},
        {"actionId", action}, {"actionLabel", ServiceText::actionLabel(action)}, {"sourceId", event.job.value("SourceId")},
        {"count", 1}, {"completedAt", event.completed}, {"time", localTime(event.completed)}, {"glyph", failed ? "alert" : "checkcircle"}};
}
}
CacheController::CacheController(Client::ServiceConnection &service, QObject *parent) : QObject(parent), service(service), statusProjection(service)
{
    connect(&statusProjection, &StatusModel::changed, this, &CacheController::changed);
    connect(&service, &Client::ServiceConnection::changed, this, &CacheController::sampled);
    connect(&service, &Client::ServiceConnection::mutationFinished, this, [this](quint64 id, const QVariant &result, const QString &error) {
        if (id == action) { action = 0; problem = error.isEmpty() ? QString() : error.endsWith(".AcceptedResultUnavailable")
            ? "The previous service accepted the download change. Check Recent activity before trying again." : "Couldn't change download: " + error.section('.', -1); emit changed(); }
        if (id != pending) return;
        pending = 0;
        if (!error.isEmpty()) { cleanupState = "error"; problem = error.endsWith(".AcceptedResultUnavailable")
            ? "The previous service accepted cleanup, but its result is unavailable. Check Recent activity before trying again."
            : "Couldn't clean up: " + error.section('.', -1); }
        else jobPath = qvariant_cast<QDBusObjectPath>(result).path();
        sampled();
    });
}
QString CacheController::bytes(qulonglong value)
{
    if (value >= 1000000000ULL) return QString::number(value / 1000000000.0, 'f', 1) + " GB";
    if (value >= 1000000ULL) return QString::number(value / 1000000.0, 'f', 1) + " MB";
    if (value >= 1000ULL) return QString::number(value / 1000.0, 'f', 1) + " kB";
    return QString::number(value) + " bytes";
}
QVariantMap CacheController::transfer() const
{
    return StatusModel::transfer(service.snapshot());
}
QVariantMap CacheController::storageFacts(const QVariantMap &p)
{
    const auto managed = p.value("ManagedBytes").toULongLong();
    const auto partial = qMin(managed, p.value("PartialBytes").toULongLong());
    const auto reserved = p.value("ReservedBytes").toULongLong(), limit = p.value("MaxBytes").toULongLong();
    // ManagedBytes already includes partial files and metadata. Split that
    // whole once; only the remaining reservation adds to total allocation.
    const auto stored = managed - partial;
    const long double used = static_cast<long double>(managed) + reserved;
    const auto remaining = managed <= limit ? limit - managed : 0ULL;
    const bool over = managed > limit || reserved > remaining;
    const auto free = over ? 0ULL : remaining - reserved;
    const auto overage = !over ? QString() : managed > limit ? sumBytes(managed - limit, reserved) : bytes(reserved - remaining);
    const bool known = p.value("UsageKnown").toBool();
    const long double denominator = qMax(static_cast<long double>(limit), used);
    QVariantList segments, legend;
    for (const auto &entry : {qMakePair(QString("stored"), stored), qMakePair(QString("partial"), partial), qMakePair(QString("reserved"), reserved)}) {
        segments << QVariantMap{{"kind", entry.first}, {"fraction", denominator > 0 ? double(entry.second / denominator) : 0.0}};
        const QString label = entry.first == "stored" ? "Stored data " : entry.first == "partial" ? "Partial download " : "Reserved ";
        legend << QVariantMap{{"kind", entry.first}, {"label", label + bytes(entry.second)}};
    }
    legend << QVariantMap{{"kind", "free"}, {"label", "Free " + bytes(free)}};
    const auto usage = known ? bytes(managed) + " of " + bytes(limit) + " used" : QString("Cache usage unavailable");
    return {{"usage", usage}, {"usageKnown", known},
        {"storageFraction", known && denominator > 0 ? double(used / denominator) : 0.},
        {"storageDescription", usage + (known && partial > 0 ? ", " + bytes(partial) + " in the current download" : QString())
            + (known && reserved > 0 ? ", " + bytes(reserved) + " reserved" : QString())
            + (known && over ? "; " + overage + " over limit" : QString())},
        {"free", known ? (over ? overage + " over limit" : bytes(free) + " free") : ""},
        {"segments", known ? segments : QVariantList{}}, {"legend", known ? legend : QVariantList{}}};
}
QVariantMap CacheController::facts() const
{
    return statusProjection.facts();
}
QVariantList CacheController::activity() const
{
    return projectActivity(service.snapshot().jobs);
}
QVariantList CacheController::projectActivity(QVariantList jobs)
{
    QList<ActivityEvent> events;
    for (const auto &job : jobs) {
        ActivityEvent event(job);
        if (event.visibleOutcome()) events << std::move(event);
    }
    std::sort(events.begin(), events.end(), [](const ActivityEvent &a, const ActivityEvent &b) {
        return std::tie(a.completed, a.path) > std::tie(b.completed, b.path);
    });
    QVariantList result;
    QSet<QString> seen;
    QVariantList previous;
    for (const auto &event : events) {
        if (!event.path.isEmpty() && seen.contains(event.path)) continue;
        if (!event.path.isEmpty()) seen.insert(event.path);
        const auto identity = event.groupable() ? event.identity() : QVariantList{};
        if (!identity.isEmpty() && identity == previous) {
            auto row = result.last().toMap();
            row["count"] = row.value("count").toInt() + 1;
            result.last() = row;
        } else {
            result << activityRow(event);
            previous = identity;
        }
    }
    return result;
}
QVariantMap CacheController::cleanup() const
{
    return {{"state", cleanupState}, {"visible", cleanupVisible}, {"message", pruneResult.isEmpty() ? QString() : outcome(pruneResult, preview)}, {"error", problem}};
}
QString CacheController::actionReason() const
{
    if (!service.ready()) return "Service is reconnecting.";
    if (!service.jobsFresh()) return "Download status is not up to date.";
    if (transfer().isEmpty() && !service.sourcesFresh()) return "Source status is not up to date.";
    return {};
}
QString CacheController::cleanupReason() const
{
    if (!service.ready()) return "Service is reconnecting.";
    return service.jobsFresh() ? QString() : "Activity is not up to date.";
}
void CacheController::fetchOrStop()
{
    if (!actionReason().isEmpty() || action) return;
    const auto current = transfer(); problem.clear();
    action = current.isEmpty() ? service.acquire() : service.cancel(QDBusObjectPath(current.value("path").toString())); emit changed();
}
void CacheController::prune(bool dryRun)
{
    if (!cleanupReason().isEmpty() || pending || !jobPath.isEmpty()) return;
    preview = dryRun; jobOwner = service.uniqueOwner(); pruneResult.clear(); problem.clear(); cleanupState = "pending"; cleanupVisible = true;
    pending = service.prune(dryRun); emit changed();
}
void CacheController::prepareCleanup() { if (pending || !jobPath.isEmpty()) { cleanupVisible = true; emit changed(); } else prune(true); }
void CacheController::confirmCleanup() { if (cleanupVisible && cleanupState == "confirm") prune(false); }
void CacheController::dismissCleanup() { if (cleanupVisible) { cleanupVisible = false; emit changed(); } }
void CacheController::sampled()
{
    if (!jobPath.isEmpty()) {
        if (service.uniqueOwner() != jobOwner) {
            jobPath.clear(); cleanupState = "error"; problem = "The service changed while cleaning up. Check Recent activity before trying again.";
        } else if (!service.jobsFresh()) {
            cleanupState = "error";
            problem = "Cleanup was accepted, but its result could not be read. Retry the service connection to check its result; do not repeat cleanup.";
        } else {
          bool found = false;
          for (const auto &entry : service.snapshot().jobs) {
            const auto job = entry.toMap();
            if (job.value("path").toString() != jobPath) continue;
            found = true;
            if (job.value("Cancellable").toBool()) { cleanupState = "pending"; problem.clear(); break; }
            jobPath.clear(); pruneResult = job.value("Details").toMap().value("prune").toMap();
            if (!job.value("ErrorCode").toString().isEmpty() || pruneResult.isEmpty()) {
                cleanupState = "error"; problem = ServiceText::reason(job.value("ErrorCode").toString());
            } else { cleanupState = preview ? "confirm" : "result"; problem.clear(); }
            break;
          }
          if (!found) { jobPath.clear(); cleanupState = "error"; problem = "The cleanup result is no longer available. Check Recent activity before trying again."; }
        }
    }
    emit changed();
}
}
