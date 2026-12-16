#include "activity-model.h"
#include "common/acquisition-outcome.h"
#include "service-text.h"
#include <algorithm>
#include <limits>
#include <QSet>
#include <tuple>

namespace Aerial::Settings {
namespace {
// Preserve the pre-Viewfinder Recent activity projection for the shipped
// window until cutover. New surfaces project the durable service records.
QString legacyTime(const QVariant &seconds)
{
    return seconds.toLongLong() > 0 ? QDateTime::fromSecsSinceEpoch(seconds.toLongLong()).toLocalTime().toString("ddd h:mm AP") : "Not yet";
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

QVariantMap legacyActivityRow(const ActivityEvent &event)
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
        {"count", 1}, {"completedAt", event.completed}, {"time", legacyTime(event.completed)}, {"glyph", failed ? "alert" : "checkcircle"}};
}

QString activityTitle(const QString &kind, qsizetype clips, const FormatSettings &formats)
{
    if (kind == "download") return clips == 1 ? QString("Downloaded one video") : QString("Downloaded %1 videos").arg(formats.numberText(clips));
    if (kind == "check") return "Checked sources";
    if (kind == "cleanup") return "Cleaned up storage";
    return "Activity"; // An older service did not identify a durable outcome.
}

QVariantMap activityRow(QVariantMap row, const ClipsModel &inventory, const FormatSettings &formats, const QDate &today)
{
    const auto kind = row.value("kind").toString();
    const auto first = QDateTime::fromSecsSinceEpoch(row.value("firstAt").toLongLong());
    const auto last = QDateTime::fromSecsSinceEpoch(row.value("lastAt").toLongLong());
    const auto count = row.value("count").toUInt();
    auto clips = row.value("clips").toList();
    for (auto &item : clips) {
        auto clip = item.toMap();
        clip["poster"] = inventory.byKey(clip.value("key").toString()).value("poster", QString());
        clip["sizeText"] = formats.bytesText(clip.value("bytes").toULongLong());
        item = clip;
    }
    row["source"] = row.value("sourceNames").toStringList().join(", ");
    const auto outcome = outcomeFromId(row.value("outcome").toString());
    const bool known = outcome != Outcome::Ready;
    const auto descriptor = describeOutcome(outcome, row.value("reason").toString(), row.value("source").toString(),
        outcome == Outcome::CleanedUp ? row.value("removedCount").toUInt() : clips.size(),
        row.value("manifestChanged").toBool(), row.value("operation") == "refresh" || row.value("operation") == "observation");
    row["title"] = known ? descriptor.title : activityTitle(kind, clips.size(), formats);
    row["time"] = formats.timeText(last.time());
    const auto time = formats.timeText(first.time());
    const auto since = first.date() == today ? time
        : formats.effectiveLocale().toString(first.date(), QLocale::ShortFormat) + ", " + time;
    row["repeat"] = count > 1 ? QString("%1 times since %2").arg(formats.numberText(count), since) : QString();
    row["detail"] = kind == "cleanup" ? formats.bytesText(row.value("removedBytes").toULongLong()) + " freed"
        : !known && kind == "check" ? describeOutcome(Outcome::CatalogueChecked, {}, {}, 0, row.value("manifestChanged").toBool()).guidance
        : descriptor.guidance;
    row["glyph"] = known ? descriptor.glyph : QString("history");
    row["severity"] = outcomeSeverityId(descriptor.severity);
    row["actionId"] = outcomeActionId(descriptor.action);
    row["actionLabel"] = outcomeActionLabel(descriptor.action);
    row["clips"] = clips;
    return row;
}

bool activityLater(const QVariant &left, const QVariant &right)
{
    return left.toMap().value("lastAt").toLongLong() > right.toMap().value("lastAt").toLongLong();
}

}

QVariantList ActivityModel::projectJobs(QVariantList jobs)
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
            result << legacyActivityRow(event);
            previous = identity;
        }
    }
    return result;
}

QVariantMap ActivityModel::project(const QVariantList &records, const ClipsModel &clips, const FormatSettings &formats,
                                  const QString &filter, const QDateTime &now)
{
    QVariantList groups, recent, rows;
    quint64 downloads = 0, checks = 0, problems = 0, freed = 0;
    const auto today = now.date();
    const auto week = today.addDays(-((7 + today.dayOfWeek() - formats.effectiveLocale().firstDayOfWeek()) % 7));
    QDate day;
    const auto flushDay = [&] {
        if (!rows.isEmpty()) groups.append(QVariantMap{{"day", day.toString(Qt::ISODate)}, {"label", formats.dayLabel(day, today)}, {"rows", rows}});
        rows.clear();
    };
    // Cursor order is by insertion ID. A repeated incident can have an
    // older ID but the latest timestamp, so sort only the display copy.
    auto ordered = records;
    std::stable_sort(ordered.begin(), ordered.end(), activityLater);
    for (const auto &value : ordered) {
        const auto record = value.toMap();
        const auto date = QDateTime::fromSecsSinceEpoch(record.value("lastAt").toLongLong()).date();
        const auto outcome = outcomeFromId(record.value("outcome").toString());
        const auto severity = describeOutcome(outcome).severity;
        const auto kind = severity == OutcomeSeverity::Action ? QString("problem")
            : record.value("kind") == "problem" ? QString("legacy") : record.value("kind").toString();
        const auto count = record.value("count").toUInt();
        if (date == today) {
            if (kind == "download") downloads += record.value("clips").toList().size();
            if (kind == "check") checks += count;
            if (kind == "problem") ++problems;
        }
        if (kind == "cleanup" && date >= week && date <= today) {
            const auto removed = record.value("removedBytes").toULongLong();
            freed += std::min(removed, std::numeric_limits<quint64>::max() - freed);
        }
        if (recent.size() >= 3 && !filter.isEmpty() && filter != kind) continue;
        const auto row = activityRow(record, clips, formats, today);
        if (recent.size() < 3) recent.append(row);
        if (!filter.isEmpty() && filter != kind) continue;
        if (date != day) { flushDay(); day = date; }
        rows.append(row);
    }
    flushDay();
    const auto size = formats.bytesParts(freed);
    return {{"groups", groups}, {"recent", recent}, {"downloads", formats.numberText(downloads)}, {"checks", formats.numberText(checks)},
        {"problems", formats.numberText(problems)}, {"freed", size.first}, {"freedUnit", size.second}};
}
}
