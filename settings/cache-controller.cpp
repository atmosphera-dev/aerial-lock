#include "cache-controller.h"
#include "activity-model.h"
#include "../common/format-settings.h"
#include "service-text.h"
#include <limits>
#include <sys/statvfs.h>
#include <QFile>
#include <QRegularExpression>

namespace Aerial::Settings {
namespace {
constexpr qint64 GB = 1000000000;
constexpr qint64 TB = 1000 * GB;
QString sumBytes(qulonglong a, qulonglong b, const FormatSettings &format)
{
    if (b <= std::numeric_limits<qulonglong>::max() - a) return format.bytesText(a + b);
    const auto unit = format.bytesParts(std::numeric_limits<qulonglong>::max()).second;
    const long double divisor = unit == "GiB" ? (1ULL << 30) : 1000000000ULL;
    return format.numberText(double((static_cast<long double>(a) + b) / divisor), 1) + ' ' + unit;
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
    return Aerial::FormatSettings().bytesText(value);
}
QVariantList CacheController::storageChoices()
{
    QVariantList values;
    for (qint64 gb : {2, 5, 10, 20, 50, 100, 200, 500, 1000}) values << gb * GB;
    return values;
}

QString CacheController::storageSize(quint64 value, const FormatSettings &format)
{
    if (value >= TB)
        return format.numberText(double(value) / TB, value % TB ? 1 : 0) + " TB";
    return format.bytesText(value, "decimal");
}

// Reads on from the used number. The limit's unit serves both unless they differ.
QString CacheController::usedLabel(quint64 used, quint64 limit, const FormatSettings &format)
{
    const auto unit = format.bytesParts(used).second;
    const QString label = "of " + format.bytesText(limit) + " used";
    return unit == format.bytesParts(limit).second ? label : unit + ' ' + label;
}

QVariantMap CacheController::limitFacts(quint64 saved, const FormatSettings &format, bool compact)
{
    QVariantList presets;
    int selected = -1;
    for (const auto &choice : storageChoices()) {
        const auto bytes = choice.toULongLong();
        if (compact && bytes > 100 * GB) continue;
        if (bytes == saved) selected = presets.size();
        presets << QVariantMap{{"token", QString::number(bytes)}, {"label", storageSize(bytes, format)}};
    }
    return {{"presets", presets}, {"selected", selected < 0 ? int(presets.size()) : selected},
        {"customText", selected < 0 ? storageSize(saved, format) : QString()},
        {"wholeGb", saved >= GB && saved % GB == 0 ? QString::number(saved / GB) : QString()}};
}

std::optional<qint64> CacheController::storageLimitBytes(const QString &decimalGb)
{
    static const QRegularExpression digits("\\A[0-9]+\\z");
    const auto trimmed = decimalGb.trimmed();
    if (!digits.match(trimmed).hasMatch()) return std::nullopt;
    bool ok = false;
    const auto gb = trimmed.toLongLong(&ok);
    if (!ok || gb < 1 || gb > std::numeric_limits<qint64>::max() / GB) return std::nullopt;
    return gb * GB;
}

std::optional<quint64> CacheController::cacheDriveFree(const QString &path)
{
    struct statvfs stats{};
    if (path.isEmpty() || statvfs(QFile::encodeName(path).constData(), &stats) != 0 || !stats.f_frsize)
        return std::nullopt;
    return quint64(stats.f_bavail) * stats.f_frsize;
}

QVariantMap CacheController::driveFacts(std::optional<quint64> available, bool usageKnown,
    quint64 usage, quint64 limit, const FormatSettings &format)
{
    if (!available) return {};
    const auto amount = storageSize(*available, format);
    const bool cannotFit = usageKnown && limit > usage && limit - usage > *available;
    return {{"cacheDriveFree", QVariant::fromValue(*available)},
        {"driveFreeText", tr("%1 free on this drive").arg(amount)},
        {"driveWarning", cannotFit
            ? tr("This drive has room for about %1 more. Videos stop downloading when the drive is full.").arg(amount) : QString()}};
}

QVariantMap CacheController::driveFacts(quint64 limit) const
{
    const auto &snapshot = service.snapshot();
    const auto &properties = snapshot.properties;
    return driveFacts(driveAvailable, properties.value("UsageKnown").toBool(),
                      properties.value("ManagedBytes").toULongLong(), limit, snapshot.formats);
}
QVariantMap CacheController::transfer() const
{
    return StatusModel::transfer(service.snapshot());
}
QVariantMap CacheController::storageFacts(const QVariantMap &p, const FormatSettings &format)
{
    const auto bytes = [&format](qulonglong value) { return format.bytesText(value); };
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
    const auto overage = !over ? QString() : managed > limit ? sumBytes(managed - limit, reserved, format) : bytes(reserved - remaining);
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
    return ActivityModel::projectJobs(std::move(jobs));
}
QVariantMap CacheController::cleanupFacts(const QVariantMap &receipt, const FormatSettings &formats, bool preview)
{
    if (receipt.isEmpty()) return {};
    const auto count = receipt.value("removedFiles").toUInt();
    const auto countText = formats.numberText(count);
    const auto size = formats.bytesText(receipt.value("removedBytes").toULongLong());
    const bool protectedVideos = receipt.value("protected").toBool();
    const auto heading = countText + (count == 1 ? " video, " : " videos, ") + size;
    const auto policy = QString("One video stays for the lock screen. Nothing is removed while the screen is locked.")
        + (protectedVideos ? " Videos in use are protected." : "");
    auto removed = receipt.value("removed").toList();
    for (auto &entry : removed) {
        auto clip = entry.toMap();
        clip["size"] = formats.bytesText(clip.value("bytes").toULongLong());
        clip["poster"] = clip.value("posterPath").toString().isEmpty() || !preview ? QString() : "image://posters/" + clip.value("key").toString();
        entry = clip;
    }
    // The shipped pre-Viewfinder dialog still consumes the legacy sentence.
    const auto message = (preview ? "Can remove " : "Removed ") + size + " in " + countText + " files."
        + (protectedVideos ? " Videos in use are protected." : " Videos in use stay.");
    return {{"count", count}, {"size", size}, {"heading", preview ? heading : "Removed " + heading},
        {"policy", policy}, {"removed", removed}, {"message", message}};
}
QVariantMap CacheController::cleanup() const
{
    auto result = cleanupFacts(pruneResult, service.snapshot().formats, preview);
    result.insert("state", cleanupState);
    result.insert("visible", cleanupVisible);
    result.insert("error", problem);
    result.insert("canConfirm", canConfirmCleanup());
    if (!result.contains("message")) result.insert("message", QString());
    return result;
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
bool CacheController::canConfirmCleanup() const
{
    return cleanupVisible && cleanupState == "confirm" && service.uniqueOwner() == jobOwner && cleanupReason().isEmpty();
}
void CacheController::confirmCleanup() { if (canConfirmCleanup()) prune(false); }
void CacheController::dismissCleanup() { if (cleanupVisible) { cleanupVisible = false; emit changed(); } }
void CacheController::sampled()
{
    driveAvailable = cacheDriveFree(service.snapshot().properties.value("Paths").toMap().value("cache").toString());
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
            } else if (job.value("State") != "succeeded" || !pruneResult.contains("dryRun")
                       || pruneResult.value("dryRun").toBool() != preview
                       || !pruneResult.contains("removedFiles") || !pruneResult.contains("removedBytes")) {
                pruneResult.clear(); cleanupState = "error"; problem = "The service did not return a cleanup result.";
            } else { cleanupState = preview ? "confirm" : "result"; problem.clear(); }
            break;
          }
          if (!found) { jobPath.clear(); cleanupState = "error"; problem = "The cleanup result is no longer available. Check Recent activity before trying again."; }
        }
    } else if (cleanupState == "confirm" && service.uniqueOwner() != jobOwner) {
        cleanupState = "error";
        pruneResult.clear();
        problem = "The service changed. Run a new cleanup preview.";
    }
    emit changed();
}
}
