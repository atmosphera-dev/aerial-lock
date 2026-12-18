#include "activity-log.h"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <fcntl.h>
#include <limits>
#include <sys/file.h>
#include <unistd.h>

namespace Aerial {
namespace {
constexpr auto marker = ".seeded";
constexpr auto pending = ".pending";
constexpr auto stateFile = "state.json";

quint64 stateCounter(const QJsonObject &object, const QString &json, const QString &name)
{
    // QJsonValue can round integers outside the signed range through double.
    // Decode the exact decimal token after validating the surrounding JSON.
    if (!object.value(name).isDouble()) return 0;
    const QRegularExpression member("\"" + name + "\"\\s*:\\s*([1-9][0-9]*)\\s*(?=[,}])");
    auto matches = member.globalMatch(json);
    if (!matches.hasNext()) return 0;
    const auto value = matches.next().captured(1).toULongLong();
    return matches.hasNext() ? 0 : value;
}

quint64 cursor(const QJsonObject &record)
{
    return record.value("id").toString().toULongLong();
}

QString month(qint64 timestamp)
{
    return QDateTime::fromSecsSinceEpoch(timestamp).date().toString("yyyy-MM") + ".json";
}

QStringList strings(const QJsonValue &values)
{
    QStringList result;
    for (const auto &v : values.toArray()) result.append(v.toString());
    return result;
}

QStringList uniqueStrings(QStringList values)
{
    values.removeAll(QString());
    values.removeDuplicates();
    std::sort(values.begin(), values.end());
    return values;
}

bool isOverCap(const QJsonObject &record)
{
    // Both conditions use storage-limit for presentation; only the
    // over-cap observation is resolved by clearing the over-cap target.
    return record.value("outcome") == "storage-limit" && record.value("reason") == "OverCap";
}

bool validRow(const QJsonObject &row)
{
    const auto id = row.value("outcome").toString();
    const auto scope = strings(row.value("scope"));
    const auto descriptor = describeOutcome(outcomeFromId(id), {}, {}, 1);
    const auto first = row.value("firstAt").toInteger(-1);
    const auto events = strings(row.value("events"));
    const auto targets = strings(row.value("targets"));
    return cursor(row) && first >= 0 && row.value("lastAt").toInteger(-1) >= first
        && row.value("count").toInteger() > 0 && !events.isEmpty() && uniqueStrings(events).size() == events.size()
        && row.value("scope").isArray() && scope == canonicalOutcomeScope(scope)
        && (!row.contains("targets") || (row.value("targets").isArray() && targets == uniqueStrings(targets)))
        && descriptor.activity && outcomeId(outcomeFromId(id)) == id && row.value("open").isBool()
        && row.value("severity") == outcomeSeverityId(descriptor.severity)
        && (!row.value("open").toBool() || descriptor.severity == OutcomeSeverity::Action);
}
}

ActivityLog::ActivityLog(const QString &stateRoot) : activity(stateRoot + "/activity", true) {}

int ActivityLog::lock() const
{
    if (!activity.attached()) return -1;
    const int fd = activity.open(".lock", O_RDWR | O_CREAT);
    if (fd < 0) return -1;
    if (flock(fd, LOCK_EX) == 0) return fd;
    close(fd);
    return -1;
}

std::optional<ActivityLog::State> ActivityLog::loadState() const
{
    struct stat identity{};
    switch (activity.inspect(stateFile, identity)) {
    case OwnedDirectory::Entry::Unsafe: return {};
    case OwnedDirectory::Entry::File: {
        bool ok = false;
        const auto bytes = activity.read(stateFile, 4096, &ok);
        if (!ok) return {};
        const auto object = QJsonDocument::fromJson(bytes).object();
        const auto id = object.value("historyId").toString();
        if (object.size() != 4 || object.value("schema") != 1 || QUuid(id).isNull()) return {};
        const auto json = QString::fromUtf8(bytes);
        const auto generation = stateCounter(object, json, "generation");
        const auto nextCursor = stateCounter(object, json, "nextCursor");
        if (!generation || !nextCursor) return {};
        return State{QUuid(id).toString(QUuid::WithoutBraces), generation, nextCursor};
    }
    case OwnedDirectory::Entry::Absent: break;
    }
    State state{QUuid::createUuid().toString(QUuid::WithoutBraces)};
    QSet<quint64> seen;
    for (const auto &name : segments()) {
        bool ok = false;
        const auto rows = readSegment(name, ok);
        if (!ok) continue;
        QJsonArray retained;
        for (const auto &row : rows) {
            const auto id = cursor(row.toObject());
            if (id == std::numeric_limits<quint64>::max()) return {};
            state.nextCursor = std::max(state.nextCursor, id + 1);
            if (!seen.contains(id)) retained.append(row);
        }
        for (const auto &row : retained) seen.insert(cursor(row.toObject()));
        // Legacy coalescing left stale copies in older months. Keep the
        // newest readable copy, as legacy paging did, before sealing state.
        if (retained.size() != rows.size() && !writeSegment(name, retained)) return {};
    }
    if (!writeState(state)) return {};
    return state;
}

bool ActivityLog::writeState(const State &state) const
{
    const auto json = QStringLiteral(R"({"schema":1,"historyId":"%1","generation":%2,"nextCursor":%3})")
        .arg(QUuid(state.historyId).toString(QUuid::WithoutBraces)).arg(state.generation).arg(state.nextCursor);
    return activity.replace(stateFile, json.toUtf8());
}

bool ActivityLog::advanceGeneration(State &state) const
{
    if (state.generation == std::numeric_limits<quint64>::max()) return false;
    ++state.generation;
    // Fence older pages before changing a segment, including on interrupted writes.
    return writeState(state);
}

bool ActivityLog::reconcileCursor(State &state, quint64 highest) const
{
    if (highest < state.nextCursor) return true;
    if (highest == std::numeric_limits<quint64>::max()) return false;
    // A legacy writer can add rows without updating state.json. Fence cached
    // pages and reserve beyond the observed rows before using this history.
    state.nextCursor = highest + 1;
    return advanceGeneration(state);
}

QStringList ActivityLog::segments() const
{
    static const QRegularExpression segment(R"(\A[0-9]{4}-(?:0[1-9]|1[0-2])\.json\z)");
    QStringList names;
    for (const auto &name : QDir(activity.path()).entryList({"*.json"}, QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name))
        if (segment.match(name).hasMatch()) names.prepend(name);
    return names;
}

QJsonArray ActivityLog::readSegment(const QString &name, bool &ok) const
{
    struct stat identity{};
    switch (activity.inspect(name, identity)) {
    case OwnedDirectory::Entry::Absent: ok = true; return {};
    case OwnedDirectory::Entry::Unsafe: ok = false; return {};
    case OwnedDirectory::Entry::File: break;
    }
    // OwnedDirectory bounds reads by allocating the requested limit up front.
    // Use the observed file length, not the largest representable JSON size.
    auto bytes = activity.read(name, identity.st_size, &ok);
    if (!ok) return {};
    const auto document = QJsonDocument::fromJson(bytes).object();
    const auto rows = document.value("records");
    ok = document.value("schema") == 1 && rows.isArray();
    if (ok) for (const auto &row : rows.toArray()) {
        if (!validRow(row.toObject())) { ok = false; break; }
    }
    return ok ? rows.toArray() : QJsonArray{};
}

bool ActivityLog::writeSegment(const QString &name, const QJsonArray &rows) const
{
    return activity.replace(name, QJsonDocument(QJsonObject{{"schema", 1}, {"records", rows}}).toJson(QJsonDocument::Compact));
}

bool ActivityLog::preserveUnreadable(const QString &name, State &state) const
{
    struct stat identity{};
    if (!activity.identity(name, identity)) return false;
    const auto retained = name + ".unreadable-" + QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss-zzz");
    if (!advanceGeneration(state) || !activity.rename(name, retained, &identity)) return false;
    qWarning("Unreadable Activity segment preserved as %s", qPrintable(retained));
    return true;
}

QJsonObject ActivityLog::coalesceIncident(const QJsonObject &open, const QJsonObject &next)
{
    if (!open.value("open").toBool() || next.value("severity") != "action"
        || open.value("outcome") != next.value("outcome") || open.value("scope") != next.value("scope")
        || isOverCap(open) != isOverCap(next)) return {};
    auto combined = next;
    combined["id"] = open.value("id");
    combined["firstAt"] = open.value("firstAt");
    combined["lastAt"] = std::max(open.value("lastAt").toInteger(), next.value("lastAt").toInteger());
    combined["count"] = std::min<qint64>(std::numeric_limits<uint>::max(), open.value("count").toInteger(1) + 1);
    auto events = open.value("events").toArray();
    for (const auto &event : next.value("events").toArray()) events.append(event);
    combined["events"] = events;
    combined["targets"] = QJsonArray::fromStringList(uniqueStrings(strings(open.value("targets")) + strings(next.value("targets"))));
    const auto names = combined.value("sourceNames").toArray();
    auto display = open.value("sourceNames").toArray();
    for (qsizetype i = 0; i < names.size(); ++i) {
        if (i >= display.size()) display.append(names.at(i));
        else if (!names.at(i).toString().isEmpty()) display.replace(i, names.at(i));
    }
    combined["sourceNames"] = display;
    return combined;
}

ActivityLog::Page ActivityLog::page(quint64 before, uint limit) const
{
    const int fd = lock();
    if (fd < 0) return {{}, {}, 0, false, "StorageError"};
    const auto release = qScopeGuard([fd] { close(fd); });
    auto state = loadState();
    Page result;
    result.ok = state.has_value();
    quint64 highest = 0;
    QMap<quint64, QJsonObject> selected;
    for (const auto &name : segments()) {
        bool ok = false;
        const auto month = readSegment(name, ok);
        if (!ok) { result.ok = false; continue; }
        for (qsizetype i = month.size(); i > 0; --i) {
            const auto record = month.at(i - 1).toObject();
            const auto id = cursor(record);
            highest = std::max(highest, id);
            if (!id || (before && id >= before) || selected.contains(id)) continue;
            selected.insert(id, record);
            if (selected.size() > limit) selected.erase(selected.begin());
        }
    }
    if (state) {
        if (!reconcileCursor(*state, highest)) result.ok = false;
        result.historyId = state->historyId;
        result.generation = state->generation;
    }
    for (auto i = selected.cend(); i != selected.cbegin();) result.rows.append(*--i);
    if (!result.ok) result.error = "StorageError";
    return result;
}

bool ActivityLog::append(const QJsonObject &record, bool *changed)
{
    const int fd = lock();
    if (fd < 0) return false;
    const auto release = qScopeGuard([fd] { close(fd); });
    auto state = loadState();
    return state && appendRecord(record, *state, changed);
}

bool ActivityLog::appendRecord(const QJsonObject &record, State &state, bool *changed)
{
    if (record.value("outcome").isUndefined()) return false;
    const auto at = record.value("lastAt").toInteger();
    const auto name = month(at);
    QSet<quint64> visited;
    QList<QPair<QString, QJsonObject>> matching;
    const auto events = record.value("events").toArray();
    bool replay = false;
    quint64 highest = 0;
    for (const auto &segment : segments()) {
        bool ok = false;
        const auto rows = readSegment(segment, ok);
        if (!ok) continue;
        for (auto it = rows.constEnd(); it != rows.constBegin();) {
            const auto row = (*--it).toObject();
            const auto id = cursor(row);
            highest = std::max(highest, id);
            if (visited.contains(id)) continue;
            visited.insert(id);
            const auto prior = row.value("events").toArray();
            for (const auto &event : events)
                if (prior.contains(event) && !record.value("recovery").toBool()) replay = true;
            if (row.value("open").toBool() && row.value("scope") == record.value("scope")) matching.append({segment, row});
        }
    }

    if (!reconcileCursor(state, highest)) return false;
    if (replay) return true;
    if (record.value("recovery").toBool()) {
        for (auto [segment, row] : matching) {
            const auto resolved = strings(record.value("targets"));
            auto remaining = strings(row.value("targets"));
            if (row.value("lastAt").toInteger() > at) continue;
            if (record.contains("recoveredOutcome") && row.value("outcome") != record.value("recoveredOutcome")) continue;
            if (remaining.isEmpty() && row.value("scope") == QJsonArray{"cache"}
                && !record.contains("recoveredOutcome") && !resolved.isEmpty()) continue;
            if (!remaining.isEmpty()) {
                const auto priorSize = remaining.size();
                for (const auto &target : resolved) remaining.removeAll(target);
                if (remaining.size() == priorSize) continue;
                row["targets"] = QJsonArray::fromStringList(remaining);
            }
            row["open"] = !remaining.isEmpty();
            if (!writeRecord(segment, row, state, true)) return false;
            if (changed) *changed = true;
        }
        return true;
    }
    for (const auto &match : matching) {
        const auto &row = match.second;
        const auto merged = coalesceIncident(row, record);
        if (!merged.isEmpty()) {
            if (!writeRecord(match.first, merged, state, true)) return false;
            if (changed) *changed = true;
            return true;
        }
    }
    if (state.nextCursor == std::numeric_limits<quint64>::max()) return false;
    auto next = record;
    next["id"] = QString::number(state.nextCursor);
    if (!validRow(next)) return false;
    ++state.nextCursor;
    // Reserve the cursor durably before it can appear in any segment.
    if (!writeState(state) || !writeRecord(name, next, state, false)) return false;
    if (changed) *changed = true;
    return true;
}

bool ActivityLog::writeRecord(const QString &name, const QJsonObject &record, State &state, bool rewrite)
{
    if (!validRow(record)) return false;
    bool ok = false;
    auto records = readSegment(name, ok);
    if (!ok && !preserveUnreadable(name, state)) return false;
    if (rewrite && ok && !advanceGeneration(state)) return false;
    for (qsizetype i = records.size(); i > 0; --i)
        if (cursor(records[i - 1].toObject()) == cursor(record)) records.removeAt(i - 1);
    records.append(record);
    return writeSegment(name, records);
}

bool ActivityLog::clear()
{
    const int fd = lock();
    if (fd < 0) return false;
    const auto release = qScopeGuard([fd] { close(fd); });
    auto state = loadState();
    if (!state) return false;
    state->historyId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!advanceGeneration(*state) || !activity.replace(marker, "1\n") || !removeStaged()) return false;
    bool cleared = true;
    for (const auto &name : segments()) {
        struct stat identity{};
        if (!activity.identity(name, identity) || !activity.remove(name, identity)) cleared = false;
    }
    return cleared;
}

bool ActivityLog::stage(const QString &jobId, const QJsonArray &records)
{
    const int fd = lock();
    if (fd < 0) return false;
    const auto release = qScopeGuard([fd] { close(fd); });
    struct stat identity{};
    const auto status = activity.inspect(pending, identity);
    if (status == OwnedDirectory::Entry::Unsafe) return false;
    const auto data = QJsonDocument(QJsonObject{{"schema", 1}, {"job", jobId}, {"records", records}}).toJson(QJsonDocument::Compact);
    if (status == OwnedDirectory::Entry::File) return activity.read(pending, identity.st_size) == data;
    return activity.replace(pending, data);
}

bool ActivityLog::removeStaged()
{
    struct stat identity{};
    switch (activity.inspect(pending, identity)) {
    case OwnedDirectory::Entry::Absent: return true;
    case OwnedDirectory::Entry::File: return activity.remove(pending, identity);
    case OwnedDirectory::Entry::Unsafe: return false;
    }
    return false;
}

bool ActivityLog::recoverStaged(const QJsonObject &jobs)
{
    const int fd = lock();
    if (fd < 0) return false;
    const auto release = qScopeGuard([fd] { close(fd); });
    struct stat identity{};
    switch (activity.inspect(pending, identity)) {
    case OwnedDirectory::Entry::Absent: return true;
    case OwnedDirectory::Entry::Unsafe: return false;
    case OwnedDirectory::Entry::File: break;
    }
    const auto staged = QJsonDocument::fromJson(activity.read(pending, identity.st_size)).object();
    const auto jobId = staged.value("job").toString();
    auto state = loadState();
    if (!state) return false;
    if (jobId.isEmpty() || staged.value("schema") != 1 || !staged.value("records").isArray())
        return preserveUnreadable(pending, *state);
    if (jobs.value(jobId).toObject().contains("finishedAt"))
        for (const auto &row : staged.value("records").toArray()) if (!appendRecord(row.toObject(), *state)) return false;
    return removeStaged();
}

QJsonArray ActivityLog::fromJob(const QString &receipt, const QJsonObject &job, const QJsonObject &sourceNames, bool legacySeed)
{
    if (!job.contains("finishedAt") || job.value("state") == "cancelled" || job.value("dryRun").toBool()) return {};
    const auto reason = job.value("errorCode").toString();
    const auto jobKind = job.value("kind").toString();
    const auto downloads = job.value("downloadedClips").toArray();
    const auto outcomes = job.value("sourceResults").toObject();
    auto results = job.value("scopedResults").toObject();
    if (results.isEmpty()) for (auto it = outcomes.begin(); it != outcomes.end(); ++it) {
        auto value = it.value().toObject();
        value["sourceId"] = it.key();
        results.insert(it.key(), value);
    }
    auto sources = strings(job.value("sources"));
    if (sources.isEmpty()) sources = outcomes.keys();
    if (sources.isEmpty()) sources.append(job.value("sourceId").toString());
    sources.removeAll(QString());
    sources = sources.isEmpty() ? sources : canonicalOutcomeScope(sources);
    QJsonArray clips, rows;
    QStringList downloadedSources;
    for (const auto &value : downloads) {
        const auto clip = value.toObject();
        downloadedSources.append(clip.value("sourceId").toString());
        clips.append(QJsonObject{{"key", clip.value("key").toString()}, {"name", clip.value("name").toString(clip.value("title").toString())},
            {"bytes", clip.value("bytes").toInteger()}, {"sourceName", clip.value("sourceName").toString()}});
    }
    const auto at = job.value("finishedAt").toInteger();
    const auto prune = job.value("prune").toObject();
    auto add = [&](Outcome outcome, const QString &kind, const QString &blocker, const QStringList &ids,
                   const QStringList &scope, const QJsonArray &media, bool changed = false, const QStringList &targets = {}) {
        const auto count = outcome == Outcome::CleanedUp ? prune.value("removedFiles").toInt() : media.size();
        const auto descriptor = describeOutcome(outcome, blocker, {}, count, changed, jobKind == "refresh" || jobKind == "observation");
        if (!descriptor.activity) return;
        QJsonArray names;
        for (const auto &id : ids) names.append(sourceNames.value(id).toString());
        const auto discriminator = outcomeId(outcome) + ':'
            + QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(scope)).toJson(QJsonDocument::Compact));
        rows.append(QJsonObject{{"kind", kind}, {"outcome", outcomeId(outcome)}, {"reason", blocker},
            {"scope", QJsonArray::fromStringList(scope)}, {"severity", outcomeSeverityId(descriptor.severity)},
            {"open", descriptor.severity == OutcomeSeverity::Action}, {"events", QJsonArray{receipt + ':' + discriminator}},
            {"firstAt", at}, {"lastAt", at}, {"count", 1}, {"sourceIds", QJsonArray::fromStringList(ids)},
            {"sourceNames", names}, {"actionId", outcomeActionId(descriptor.action)}, {"clips", media}, {"operation", jobKind},
            {"removedBytes", prune.value("removedBytes").toInteger()}, {"removedCount", prune.value("removedFiles").toInt()},
            {"manifestChanged", changed}, {"targets", QJsonArray::fromStringList(uniqueStrings(targets))}});
    };
    auto recover = [&](const QStringList &scope, const QStringList &targets, const QString &outcome = {}) {
        QJsonObject row{{"outcome", "ready"}, {"recovery", true}, {"lastAt", at}, {"scope", QJsonArray::fromStringList(scope)},
            {"targets", QJsonArray::fromStringList(targets)}};
        if (!outcome.isEmpty()) row["recoveredOutcome"] = outcome;
        rows.append(row);
    };
    const bool succeeded = reason.isEmpty() && job.value("state") == "succeeded";
    if (succeeded && (jobKind == "manual" || !downloads.isEmpty() || prune.value("removedFiles").toInt() > 0)) {
        recover({"cache"}, {}, "storage-error"); // No unqualified recovery of individual media failures.
        recover({"cache"}, {}, "storage-limit");
        if (jobKind == "manual" || !downloads.isEmpty()) recover({"cache"}, {}, "storage-off");
    }
    if (!downloads.isEmpty()) {
        recover({"cache"}, {}, "disk-full");
    }
    QStringList checked, catalogueChanges;
    QMap<QString, QMap<QString, QStringList>> failures;
    QMap<QString, QString> blockers;
    for (auto it = results.cbegin(); it != results.cend(); ++it) {
        const auto value = it.value().toObject();
        const auto id = value.value("sourceId").toString();
        if (id.isEmpty()) continue;
        if (value.value("code") == "Success") {
            recover({id}, {it.key()});
            recover({"cache"}, {it.key()});
            if (value.contains("manifestChanged")) {
                checked.append(id);
                if (value.value("manifestChanged").toBool()) catalogueChanges.append(id);
            }
        } else if (!legacySeed && describeOutcome(outcomeFromId(value.value("outcome").toString())).severity == OutcomeSeverity::Action) {
            const auto outcome = value.value("outcome").toString();
            const auto scope = outcome == "storage-error" || outcome == "disk-full" || outcome == "storage-limit" ? QString("cache") : id;
            failures[scope][outcome].append(it.key());
            blockers[outcome] = value.value("code").toString();
        }
    }
    if (!checked.isEmpty()) {
        recover({"cache"}, {}, "no-sources");
        recover({"cache"}, {}, "config-invalid");
    }
    if (!downloads.isEmpty()) {
        const auto ids = uniqueStrings(downloadedSources);
        add(Outcome::Downloaded, "download", {}, ids.isEmpty() ? sources : ids, canonicalOutcomeScope(ids.isEmpty() ? sources : ids), clips);
    }
    if (jobKind == "prune") add(Outcome::CleanedUp, "cleanup", {}, {}, {"cache"}, {});
    if (jobKind == "refresh" && (!checked.isEmpty() || (succeeded && results.isEmpty()))) {
        const auto ids = checked.isEmpty() ? sources : uniqueStrings(checked);
        add(Outcome::CatalogueChecked, "check", {}, ids, canonicalOutcomeScope(ids), {}, !catalogueChanges.isEmpty());
    } else if (!legacySeed && !catalogueChanges.isEmpty()) {
        const auto ids = uniqueStrings(catalogueChanges);
        add(Outcome::CatalogueChecked, "check", {}, ids, canonicalOutcomeScope(ids), {}, true);
    }
    for (auto source = failures.cbegin(); source != failures.cend(); ++source) {
        const auto sourceFailures = source.value();
        for (auto it = sourceFailures.cbegin(); it != sourceFailures.cend(); ++it) {
            const QStringList scope{source.key()};
            add(outcomeFromId(it.key()), "problem", blockers.value(it.key()), source.key() == "cache" ? QStringList{} : scope, scope, {}, false, it.value());
        }
    }
    if (!reason.isEmpty() && (!legacySeed || jobKind == "refresh" || jobKind == "manual" || jobKind == "prune")) {
        const auto outcome = !legacySeed && job.contains("outcome") ? outcomeFromId(job.value("outcome").toString())
            : classifyOutcome({jobKind, reason, true, job.value("ready").toInt()});
        auto scope = strings(job.value("scope"));
        if (legacySeed && (outcome == Outcome::SourceIncompatible || outcome == Outcome::SourceUntrusted
                          || outcome == Outcome::ConnectionFailed || outcome == Outcome::VideoInvalid)) {
            scope = job.value("errors").toObject().keys();
            if (scope.isEmpty()) scope = sources;
        }
        scope = canonicalOutcomeScope(scope);
        const bool synthetic = reason == "TransferFailed" || reason == "NoEligibleAssets" || job.contains("reportedScopedResult");
        if ((!synthetic || failures.isEmpty()) && !(scope.size() == 1 && failures.value(scope.first()).contains(outcomeId(outcome))))
            add(outcome, "problem", reason, scope == QStringList{"cache"} ? sources : scope, scope, {});
    }
    return rows;
}

bool ActivityLog::seedFrom(const QJsonObject &jobs, const QJsonObject &names)
{
    struct stat identity{};
    const int fd = lock();
    if (fd < 0) return false;
    const auto release = qScopeGuard([fd] { close(fd); });
    auto state = loadState();
    if (!state) return false;
    const auto namesOnDisk = segments();
    bool readable = false;
    for (const auto &name : namesOnDisk) {
        bool ok = false;
        readSegment(name, ok);
        if (!ok) { if (!preserveUnreadable(name, *state)) return false; }
        else readable = true;
    }
    if (activity.identity(marker, identity)) {
        if (readable || namesOnDisk.isEmpty()) return true;
        // All segments were quarantined. A failed reseed must be resumable too.
        if (!activity.remove(marker, identity)) return false;
    }
    if (!jobs.isEmpty() && !advanceGeneration(*state)) return false;
    auto ordered = jobs.keys();
    std::stable_sort(ordered.begin(), ordered.end(), [&](const QString &a, const QString &b) {
        return jobs.value(a).toObject().value("finishedAt").toInteger() < jobs.value(b).toObject().value("finishedAt").toInteger();
    });
    for (const auto &id : ordered) {
        for (const auto &row : fromJob(id, jobs.value(id).toObject(), names, true))
            if (!appendRecord(row.toObject(), *state)) return false;
    }
    return activity.replace(marker, "1\n");
}
}
