#include "activity-log.h"
#include "../common/content-snapshot.h"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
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
constexpr auto legacyPending = ".pending"; // The single batch of releases up to 0.5.3.
constexpr auto pendingPrefix = ".pending-";
constexpr auto committedPrefix = ".committed-";
constexpr auto receiptsFile = "planner-v1.json";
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

// The records of a usable document, whether or not each record is valid.
std::optional<QJsonArray> documentRecords(const QByteArray &bytes)
{
    const auto document = QJsonDocument::fromJson(bytes).object();
    const auto records = document.value("records");
    if (document.value("schema") != 1 || !records.isArray()) return {};
    return records.toArray();
}

// A batch also carries recoveries, and its rows have no cursor yet.
bool validBatchRow(QJsonObject row)
{
    if (!row.value("recovery").toBool()) {
        row["id"] = "1";
        return validRow(row);
    }
    const auto scope = strings(row.value("scope"));
    return row.value("outcome").isString() && row.value("lastAt").toInteger(-1) >= 0
        && row.value("scope").isArray() && scope == canonicalOutcomeScope(scope)
        && (!row.contains("targets") || row.value("targets").isArray());
}

// Receipts of releases before 0.5.0 list the keys beside the clips, in the same order.
QString downloadedKey(const QJsonArray &clips, const QJsonArray &keys, qsizetype index)
{
    const auto key = clips.at(index).toObject().value("key").toString();
    return key.isEmpty() && keys.size() == clips.size() ? keys.at(index).toString() : key;
}

// The sources an incident still names after a recovery. A job can fail for
// several sources at once, but each of them recovers on its own. Incidents with
// targets, and those of the whole cache, are resolved by other rules. A
// source-only recovery treats "cache" as a source ID, not the cache scope.
QStringList unresolvedScope(const QJsonObject &incident, const QJsonObject &recovery)
{
    auto scope = strings(incident.value("scope"));
    if (!incident.value("targets").toArray().isEmpty() || recovery.contains("recoveredOutcome")) return scope;
    for (const auto &id : strings(recovery.value("scope")))
        if (id != "cache" || recovery.value("sourceOnly").toBool()) scope.removeAll(id);
    return scope;
}

QSet<QString> eventsOf(const QJsonArray &records)
{
    QSet<QString> events;
    for (const auto &record : records)
        for (const auto &event : strings(record.toObject().value("events"))) events.insert(event);
    return events;
}

QString batchName(const char *prefix, const QString &jobId)
{
    return prefix + contentDigest(jobId.toUtf8());
}

// Pending batch names of the jobs that have not ended.
QSet<QString> unfinishedBatches(const QJsonObject &jobs)
{
    QSet<QString> names;
    for (auto it = jobs.begin(); it != jobs.end(); ++it)
        if (!it.value().toObject().contains("finishedAt")) names.insert(batchName(pendingPrefix, it.key()));
    return names;
}

// Pending batches that no saved receipt stands for. A cancelled job owes nothing,
// so a batch under its name is from an earlier ending that was never saved.
QSet<QString> unsavedBatches(const QJsonObject &jobs)
{
    auto names = unfinishedBatches(jobs);
    for (auto it = jobs.begin(); it != jobs.end(); ++it)
        if (it.value().toObject().value("state") == "cancelled") names.insert(batchName(pendingPrefix, it.key()));
    return names;
}

QJsonArray validRows(const QJsonArray &rows)
{
    QJsonArray valid;
    for (const auto &row : rows) if (validRow(row.toObject())) valid.append(row);
    return valid;
}
}

ActivityLog::ActivityLog(const QString &stateRoot)
    : root(stateRoot), activity(std::make_unique<OwnedDirectory>(stateRoot + "/activity", true)) {}

// The entry step of every operation: directory attached, lock held, and
// metadata loaded or repaired. No state means the log cannot be changed.
struct ActivityLog::Session {
    explicit Session(const ActivityLog &log) : fd(log.lock())
    {
        if (fd >= 0) state = log.loadState();
    }
    ~Session() { if (fd >= 0) close(fd); }
    Q_DISABLE_COPY(Session)
    const int fd;
    std::optional<State> state;
};

int ActivityLog::lock() const
{
    if (!activity->attached()) activity = std::make_unique<OwnedDirectory>(root + "/activity", true);
    const int fd = activity->open(".lock", O_RDWR | O_CREAT);
    if (fd < 0) return -1;
    // The directory may have been replaced while another process held the lock.
    if (flock(fd, LOCK_EX) == 0 && activity->attached()) return fd;
    close(fd);
    return -1;
}

ActivityLog::File ActivityLog::classify(const QString &name, const std::function<bool(const QByteArray &)> &valid) const
{
    File file;
    switch (activity->inspect(name, file.identity)) {
    case OwnedDirectory::Entry::Absent: return file;
    case OwnedDirectory::Entry::Unsafe: file.state = FileState::Unsafe; return file;
    case OwnedDirectory::Entry::File: break;
    }
    // OwnedDirectory bounds reads by allocating the requested limit up front.
    // Use the observed file length, not the largest representable JSON size.
    bool ok = false;
    file.bytes = activity->read(name, file.identity.st_size, &ok);
    // A read that fails part way can return the earlier bytes without an error.
    if (!ok || file.bytes.size() != file.identity.st_size) file.state = FileState::Unavailable;
    else file.state = valid(file.bytes) ? FileState::Valid : FileState::Damaged;
    return file;
}

std::optional<ActivityLog::State> ActivityLog::parseState(const QByteArray &bytes)
{
    const auto object = QJsonDocument::fromJson(bytes).object();
    const auto id = object.value("historyId").toString();
    if (object.size() != 4 || object.value("schema") != 1 || QUuid(id).isNull()) return {};
    const auto json = QString::fromUtf8(bytes);
    const auto generation = stateCounter(object, json, "generation");
    const auto nextCursor = stateCounter(object, json, "nextCursor");
    if (!generation || !nextCursor) return {};
    return State{QUuid(id).toString(QUuid::WithoutBraces), generation, nextCursor};
}

std::optional<ActivityLog::State> ActivityLog::loadState() const
{
    const auto file = classify(stateFile, [](const QByteArray &bytes) { return parseState(bytes).has_value(); });
    switch (file.state) {
    case FileState::Valid: return parseState(file.bytes);
    case FileState::Unavailable:
    case FileState::Unsafe: return {};
    // Everything in it can be rebuilt, under a new history ID so that no old
    // cursor can collide. A crash before the rebuild leaves the absent case.
    case FileState::Damaged: if (!setAside(stateFile, file.identity)) return {}; break;
    case FileState::Absent: break;
    }
    return rebuildState();
}

std::optional<ActivityLog::State> ActivityLog::rebuildState() const
{
    State state{QUuid::createUuid().toString(QUuid::WithoutBraces)};
    QSet<quint64> seen;
    for (const auto &name : segments()) {
        auto status = FileState::Absent;
        const auto rows = readSegment(name, nullptr, status);
        // Its rows can still come back, and their cursors are unknown. Reusing
        // one would hide a row, so wait until every month has been read.
        if (status != FileState::Valid) return {};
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
    return activity->replace(stateFile, json.toUtf8());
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
    for (const auto &name : QDir(activity->path()).entryList({"*.json"}, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot, QDir::Name))
        if (segment.match(name).hasMatch()) names.prepend(name);
    return names;
}

QJsonArray ActivityLog::readSegment(const QString &name, State *state, FileState &status) const
{
    QJsonArray rows;
    const auto file = classify(name, [&rows](const QByteArray &bytes) {
        const auto records = documentRecords(bytes);
        if (records) rows = validRows(*records);
        return records && rows.size() == records->size();
    });
    status = file.state;
    if (status == FileState::Absent || (status == FileState::Damaged && repairSegment(name, file, rows, state)))
        status = FileState::Valid;
    return status == FileState::Valid ? rows : QJsonArray{};
}

bool ActivityLog::writeSegment(const QString &name, const QJsonArray &rows) const
{
    return activity->replace(name, QJsonDocument(QJsonObject{{"schema", 1}, {"records", rows}}).toJson(QJsonDocument::Compact));
}

QString ActivityLog::unreadableName(const QString &name) const
{
    const auto base = name + ".unreadable-" + QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss-zzz");
    auto candidate = base;
    struct stat existing{};
    for (int i = 1; activity->inspect(candidate, existing) == OwnedDirectory::Entry::File; ++i)
        candidate = base + '-' + QString::number(i);
    return candidate;
}

bool ActivityLog::setAside(const QString &name, const struct stat &identity) const
{
    const auto kept = unreadableName(name);
    if (!activity->rename(name, kept, &identity)) return false;
    qWarning("Unreadable Activity file preserved as %s", qPrintable(kept));
    return true;
}

bool ActivityLog::repairSegment(const QString &name, const File &damaged, const QJsonArray &rows, State *state) const
{
    const auto fence = [&] { return !state || advanceGeneration(*state); };
    if (rows.isEmpty()) {
        // Without any segment left, the next start must import the job
        // receipts again. Record that first, so a crash cannot lose it.
        struct stat seeded{};
        if (segments() == QStringList{name} && activity->identity(marker, seeded) && !activity->remove(marker, seeded)) return false;
        return fence() && setAside(name, damaged.identity);
    }
    const auto kept = unreadableName(name);
    if (activity->createFile(kept, damaged.bytes) && fence() && writeSegment(name, rows)) {
        qWarning("Unreadable Activity file preserved as %s", qPrintable(kept));
        return true;
    }
    // Drop the copy only while the damaged original is still in place, so
    // repeated failures cannot pile up copies.
    struct stat current{};
    if (activity->inspect(name, current) == OwnedDirectory::Entry::File && OwnedDirectory::same(current, damaged.identity))
        removeOwned(kept);
    return false;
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
    Session session(*this);
    if (session.fd < 0) return {{}, {}, 0, false, "StorageError"};
    auto &state = session.state;
    Page result;
    result.ok = state.has_value();
    quint64 highest = 0;
    QMap<quint64, QJsonObject> selected;
    for (const auto &name : segments()) {
        auto status = FileState::Absent;
        const auto month = readSegment(name, state ? &*state : nullptr, status);
        if (status != FileState::Valid) { result.ok = false; continue; }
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
    Session session(*this);
    // Older jobs first: a late failure must not reopen what this row resolves.
    return session.state && replayCommitted(*session.state, changed) && appendRecord(record, *session.state, changed);
}

bool ActivityLog::appendRecord(const QJsonObject &record, State &state, bool *changed, const QSet<QString> &later)
{
    if (record.value("outcome").isUndefined()) return false;
    const auto at = record.value("lastAt").toInteger();
    const auto name = month(at);
    QSet<quint64> visited;
    QList<QPair<QString, QJsonObject>> matching;
    const auto events = record.value("events").toArray();
    const bool recovery = record.value("recovery").toBool();
    bool replay = false;
    quint64 highest = 0;
    for (const auto &segment : segments()) {
        auto status = FileState::Absent;
        const auto rows = readSegment(segment, &state, status);
        if (status != FileState::Valid) continue;
        for (auto it = rows.constEnd(); it != rows.constBegin();) {
            const auto row = (*--it).toObject();
            const auto id = cursor(row);
            highest = std::max(highest, id);
            if (visited.contains(id)) continue;
            visited.insert(id);
            const auto prior = row.value("events").toArray();
            for (const auto &event : events)
                if (prior.contains(event) && !recovery) replay = true;
            const bool matches = row.value("open").toBool() && (row.value("scope") == record.value("scope")
                || (recovery && unresolvedScope(row, record) != strings(row.value("scope"))));
            // A repeated recovery must not resolve what a later job reported.
            if (matches && !(recovery && eventsOf({row}).intersects(later))) matching.append({segment, row});
        }
    }

    if (!reconcileCursor(state, highest)) return false;
    if (replay) return true;
    if (recovery) {
        for (auto [segment, row] : matching) {
            if (record.value("sourceOnly").toBool() && cacheOutcome(outcomeFromId(row.value("outcome").toString()))) continue;
            const auto resolved = strings(record.value("targets"));
            auto remaining = strings(row.value("targets"));
            if (row.value("lastAt").toInteger() > at) continue;
            if (record.contains("recoveredOutcome") && row.value("outcome") != record.value("recoveredOutcome")) continue;
            if (remaining.isEmpty() && row.value("scope") == QJsonArray{"cache"}
                && !record.value("sourceOnly").toBool() && !record.contains("recoveredOutcome") && !resolved.isEmpty()) continue;
            if (!remaining.isEmpty()) {
                const auto priorSize = remaining.size();
                for (const auto &target : resolved) remaining.removeAll(target);
                if (remaining.size() == priorSize) continue;
                row["targets"] = QJsonArray::fromStringList(remaining);
            }
            const auto unresolved = row.value("scope") == record.value("scope") ? QStringList{} : unresolvedScope(row, record);
            if (!unresolved.isEmpty()) row["scope"] = QJsonArray::fromStringList(unresolved);
            row["open"] = !remaining.isEmpty() || !unresolved.isEmpty();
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
    auto status = FileState::Absent;
    auto records = readSegment(name, &state, status);
    if (status != FileState::Valid || (rewrite && !advanceGeneration(state))) return false;
    for (qsizetype i = records.size(); i > 0; --i)
        if (cursor(records[i - 1].toObject()) == cursor(record)) records.removeAt(i - 1);
    records.append(record);
    return writeSegment(name, records);
}

bool ActivityLog::clear()
{
    Session session(*this);
    // What cannot be read need not survive a clear, so it must not block one.
    if (session.fd >= 0 && !session.state && removeOwned(stateFile) && activity->replace(marker, "1\n")) {
        for (const auto &name : segments()) removeOwned(name);
        session.state = loadState();
    }
    if (!session.state) return false;
    auto &state = *session.state;
    state.historyId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!advanceGeneration(state) || !activity->replace(marker, "1\n")) return false;
    bool cleared = clearBatches();
    for (const auto &name : segments()) if (!removeOwned(name)) cleared = false;
    return cleared;
}

QStringList ActivityLog::batchNames(const QString &prefix) const
{
    static const QRegularExpression digest(R"(\A[0-9a-f]{64}\z)");
    QStringList names;
    for (const auto &name : QDir(activity->path()).entryList({prefix + '*'},
             QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name))
        if (digest.match(name.mid(prefix.size())).hasMatch()) names.append(name);
    return names;
}

QStringList ActivityLog::pendingNames() const
{
    auto names = batchNames(pendingPrefix);
    names.append(legacyPending);
    return names;
}

ActivityLog::FileState ActivityLog::readBatch(const QString &name, Batch &batch) const
{
    const auto file = classify(name, [&](const QByteArray &bytes) {
        const auto document = QJsonDocument::fromJson(bytes).object();
        const auto records = documentRecords(bytes);
        batch.job = document.value("job").toString();
        if (!records || batch.job.isEmpty() || (name != legacyPending && !name.endsWith(batchName("-", batch.job)))) return false;
        batch.records = *records;
        batch.order = document.value("order").toInteger();
        for (const auto &record : *records) batch.at = std::max(batch.at, record.toObject().value("lastAt").toInteger());
        return true;
    });
    batch.name = name;
    batch.identity = file.identity;
    return file.state;
}

bool ActivityLog::stage(const QString &jobId, const QJsonArray &records)
{
    const Session session(*this);
    if (session.fd < 0) return false;
    const auto name = batchName(pendingPrefix, jobId);
    // An uncommitted job can still end differently, so its latest records win.
    if (records.isEmpty()) return removeOwned(name);
    // Receipts have whole seconds. Keep the order of jobs that share one.
    qint64 order = 1;
    for (const auto &prior : batchNames(committedPrefix) + batchNames(pendingPrefix)) {
        Batch batch;
        if (prior != name && readBatch(prior, batch) == FileState::Valid) order = std::max(order, batch.order + 1);
    }
    return activity->replace(name, QJsonDocument(QJsonObject{{"schema", 1}, {"job", jobId}, {"order", order},
        {"records", records}}).toJson(QJsonDocument::Compact));
}

bool ActivityLog::commitStaged(const QString &jobId)
{
    const Session session(*this);
    return session.fd >= 0 && activity->rename(batchName(pendingPrefix, jobId), batchName(committedPrefix, jobId));
}

bool ActivityLog::replay(bool *changed)
{
    Session session(*this);
    return session.state && replayCommitted(*session.state, changed);
}

ActivityLog::Progress ActivityLog::beginReplay(const QList<Batch> &owed, State &state) const
{
    Progress progress;
    for (const auto &name : segments()) {
        auto status = FileState::Absent;
        progress.stored.unite(eventsOf(readSegment(name, &state, status)));
    }
    for (const auto &batch : owed) progress.later.unite(eventsOf(batch.records));
    return progress;
}

qsizetype ActivityLog::replayStart(const QJsonArray &records, const QSet<QString> &stored)
{
    // Rows are stored in order. Everything up to the last stored one has been
    // applied; repeating its recoveries would resolve this job's own problems.
    for (qsizetype i = records.size(); i > 0; --i)
        for (const auto &event : strings(records.at(i - 1).toObject().value("events")))
            if (stored.contains(event)) return i;
    return 0;
}

// The receipts decide which jobs ended. A batch whose commit is blocked is owed
// all the same: were it left for later, newer recoveries would miss its rows.
bool ActivityLog::settlePending(const QJsonObject &jobs, const QString &ending, QList<Batch> &owed) const
{
    const auto unsaved = unsavedBatches(jobs);
    bool settled = true;
    for (const auto &name : pendingNames()) {
        if (!ending.isEmpty() && name == batchName(pendingPrefix, ending)) continue;
        Batch batch;
        const auto status = readBatch(name, batch);
        if (status == FileState::Absent) continue;
        if (status == FileState::Unsafe) { qWarning("Ignoring unsafe Activity batch %s", qPrintable(name)); continue; }
        if (status == FileState::Damaged) { settled &= setAside(name, batch.identity); continue; }
        const bool readable = status == FileState::Valid;
        // Only its contents tell whose batch the old single file is.
        if (name == legacyPending && !readable) { settled = false; continue; }
        const auto own = name == legacyPending ? batchName(pendingPrefix, batch.job) : name;
        if (unsaved.contains(own)) {
            if (readable) settled &= activity->remove(name, batch.identity);
            continue;
        }
        // Only finished receipts expire, so a missing one means the job ended.
        activity->rename(name, committedPrefix + own.mid(QString(pendingPrefix).size()), &batch.identity);
        if (activity->lastMutation() != OwnedDirectory::Mutation::NotApplied) continue; // Read with the committed ones.
        if (readable) owed.append(batch);
        else settled = false;
    }
    return settled;
}

bool ActivityLog::readCommitted(QList<Batch> &owed) const
{
    for (const auto &name : batchNames(committedPrefix)) {
        Batch batch;
        switch (readBatch(name, batch)) {
        case FileState::Valid: owed.append(batch); break;
        case FileState::Absent: break;
        case FileState::Damaged: if (!setAside(name, batch.identity)) return false; break;
        // It may hold older rows than any other batch, so the others wait.
        case FileState::Unavailable: return false;
        // Never ours, so it owes the log nothing.
        case FileState::Unsafe: qWarning("Ignoring unsafe Activity batch %s", qPrintable(name)); break;
        }
    }
    return true;
}

void ActivityLog::sortByCompletion(QList<Batch> &owed)
{
    std::sort(owed.begin(), owed.end(), [](const Batch &a, const Batch &b) {
        return a.at != b.at ? a.at < b.at : a.order != b.order ? a.order < b.order : a.job < b.job;
    });
}

bool ActivityLog::storeBatch(const Batch &batch, State &state, Progress &progress, bool *changed)
{
    progress.later.subtract(eventsOf(batch.records));
    for (auto i = replayStart(batch.records, progress.stored); i < batch.records.size(); ++i) {
        const auto row = batch.records.at(i).toObject();
        // A batch file can hold a bad row. One from a receipt stops the import instead.
        if (!batch.name.isEmpty() && !validBatchRow(row)) continue;
        if (!appendRecord(row, state, changed, progress.later)) return false;
        progress.stored.unite(eventsOf({row}));
    }
    return true;
}

bool ActivityLog::retireBatch(const Batch &batch, bool *changed) const
{
    if (batch.name.isEmpty()) return true;
    const bool intact = std::all_of(batch.records.begin(), batch.records.end(),
        [](const QJsonValue &row) { return validBatchRow(row.toObject()); });
    if (!(intact ? activity->remove(batch.name, batch.identity) : setAside(batch.name, batch.identity))) return false;
    if (changed) *changed = true;
    return true;
}

bool ActivityLog::storeOwed(QList<Batch> owed, State &state, bool *changed)
{
    if (owed.isEmpty()) return true;
    sortByCompletion(owed);
    auto progress = beginReplay(owed, state);
    for (const auto &batch : std::as_const(owed))
        if (!storeBatch(batch, state, progress, changed) || !retireBatch(batch, changed)) return false;
    return true;
}

bool ActivityLog::replayCommitted(State &state, bool *changed)
{
    QList<Batch> owed;
    return readCommitted(owed) && storeOwed(std::move(owed), state, changed);
}

bool ActivityLog::removeOwned(const QString &name) const
{
    // Inspecting needs no read permission, unlike opening the file.
    struct stat identity{};
    switch (activity->inspect(name, identity)) {
    case OwnedDirectory::Entry::Absent: return true;
    case OwnedDirectory::Entry::File: return activity->remove(name, identity);
    case OwnedDirectory::Entry::Unsafe: return false;
    }
    return false;
}

bool ActivityLog::recoverStaged(const QJsonObject &jobs, bool *changed, const QString &ending)
{
    Session session(*this);
    if (session.fd < 0) return false;
    QList<Batch> owed;
    const bool settled = settlePending(jobs, ending, owed);
    return session.state && readCommitted(owed) && storeOwed(std::move(owed), *session.state, changed) && settled;
}

bool ActivityLog::clearBatches() const
{
    // A batch whose job has not committed belongs to the history after this
    // clear. Only the receipts can tell; without them, keep every such batch.
    QSet<QString> uncommitted;
    const OwnedDirectory planner(root);
    struct stat identity{};
    bool known = planner.inspect(receiptsFile, identity) == OwnedDirectory::Entry::Absent;
    if (!known) {
        const auto document = QJsonDocument::fromJson(planner.read(receiptsFile, identity.st_size, &known)).object();
        known = known && !document.isEmpty();
        uncommitted = unfinishedBatches(document.value("jobs").toObject());
    }
    bool cleared = true;
    for (const auto &name : batchNames(committedPrefix)) cleared &= removeOwned(name);
    for (const auto &name : pendingNames()) {
        Batch batch;
        const bool keep = name == legacyPending
            ? readBatch(name, batch) == FileState::Valid && (!known || uncommitted.contains(batchName(pendingPrefix, batch.job)))
            : !known || uncommitted.contains(name);
        if (!keep) cleared &= removeOwned(name);
    }
    return cleared;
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
    const auto keys = job.value("downloadedKeys").toArray();
    for (qsizetype i = 0; i < downloads.size(); ++i) {
        const auto clip = downloads.at(i).toObject();
        downloadedSources.append(clip.value("sourceId").toString());
        clips.append(QJsonObject{{"key", downloadedKey(downloads, keys, i)}, {"name", clip.value("name").toString(clip.value("title").toString())},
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
    auto recover = [&](const QStringList &scope, const QStringList &targets, const QString &outcome = {}, bool sourceOnly = false) {
        QJsonObject row{{"outcome", "ready"}, {"recovery", true}, {"lastAt", at}, {"scope", QJsonArray::fromStringList(scope)},
            {"targets", QJsonArray::fromStringList(targets)}};
        if (!outcome.isEmpty()) row["recoveredOutcome"] = outcome;
        if (sourceOnly) row["sourceOnly"] = true;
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
        if (value.value("sourceAnswered").toBool() && value.value("code") != "Success")
            recover({id}, {it.key()}, {}, true);
        if (value.value("code") == "Success") {
            recover({id}, {it.key()});
            recover({"cache"}, {it.key()});
            if (value.contains("manifestChanged")) {
                checked.append(id);
                if (value.value("manifestChanged").toBool()) catalogueChanges.append(id);
            }
        } else if (!legacySeed && describeOutcome(outcomeFromId(value.value("outcome").toString())).severity == OutcomeSeverity::Action) {
            const auto outcome = value.value("outcome").toString();
            const auto scope = cacheOutcome(outcomeFromId(outcome)) ? QString("cache") : id;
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
            const auto outcome = outcomeFromId(it.key());
            add(outcome, "problem", blockers.value(it.key()), cacheOutcome(outcome) ? QStringList{} : scope, scope, {}, false, it.value());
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

bool ActivityLog::seedFrom(const QJsonObject &jobs, const QJsonObject &names, bool *changed)
{
    Session session(*this);
    auto &state = session.state;
    if (!state) return false;
    for (const auto &name : segments()) {
        auto status = FileState::Absent;
        readSegment(name, &*state, status);
        if (status != FileState::Valid) return false;
    }
    // Repair removes the marker when it had to set every segment aside.
    struct stat seeded{};
    if (activity->identity(marker, seeded)) return true;
    // Importing the job of a batch that cannot be read yet would hide its rows.
    QList<Batch> owed;
    if (!settlePending(jobs, {}, owed) || !readCommitted(owed)) return false;
    if (!jobs.isEmpty() && !advanceGeneration(*state)) return false;
    // A batch is complete, an import is not, so an owed batch stands for its job.
    QSet<QString> batched;
    for (const auto &batch : std::as_const(owed)) batched.insert(batch.job);
    for (auto it = jobs.begin(); it != jobs.end(); ++it) {
        if (batched.contains(it.key())) continue;
        const auto job = it.value().toObject();
        Batch receipt;
        receipt.job = it.key();
        receipt.records = fromJob(it.key(), job, names, true);
        receipt.at = job.value("finishedAt").toInteger();
        owed.append(receipt);
    }
    sortByCompletion(owed);
    auto progress = beginReplay(owed, *state);
    for (const auto &batch : std::as_const(owed)) if (!storeBatch(batch, *state, progress, changed)) return false;
    // Keep the batches until the import counts as done. Repeating it without
    // them would import their jobs from receipts, which know less.
    if (!activity->replace(marker, "1\n")) return false;
    for (const auto &batch : std::as_const(owed)) if (!retireBatch(batch, changed)) return false;
    return true;
}
}
