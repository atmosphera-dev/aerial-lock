#include "service.h"
#include "job-object.h"
#include "cache-store.h"
#include "planner-state.h"
#include "transfer-queue.h"
#include "policy-monitor.h"
#include "../common/content-snapshot.h"
#include "../common/clip-details.h"
#include "companion_adaptor.h"
#include "service.moc"
#include <QDBusMessage>
#include <QJsonDocument>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>

namespace Aerial {
namespace {
SourceList maps(const QJsonArray &values)
{
    SourceList result;
    for (const auto &value : values) result.append(value.toObject().toVariantMap());
    return result;
}
}
CompanionService::CompanionService(ConfigRepository &repository, QDBusConnection connection, QObject *parent)
    : QObject(parent), config(repository), bus(std::move(connection))
{
    registerBusTypes();
    // Qt resolves named adaptor output references by their spelling in moc.
    qRegisterMetaType<SourceList>("Aerial::SourceList");
    new Aerial1Adaptor(this);
    progressClock.start();
    progressTimer.setSingleShot(true);
    progressTimer.setTimerType(Qt::PreciseTimer);
    connect(&progressTimer, &QTimer::timeout, this, &CompanionService::publishProgress);
    connect(&config, &ConfigRepository::diagnosticsChanged, this, &CompanionService::notify);
    connect(&config, &ConfigRepository::changed, this, [this](const QString &revision, const QStringList &paths) {
        refreshInventory();
        emit SettingsChanged(revision, paths);
        notify();
    });
}

bool CompanionService::start()
{
    // Methods are available before the non-replacing bus name is claimed.
    if (!bus.registerObject("/org/aeriallock/Aerial1", this, QDBusConnection::ExportAdaptors)) return false;
    if (!bus.registerService("org.aeriallock.Aerial1")) {
        bus.unregisterObject("/org/aeriallock/Aerial1");
        return false;
    }
    return true;
}

QString CompanionService::version() const
{
    QFile file(config.document().paths.bundle + "/VERSION");
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.read(256)).trimmed() : QStringLiteral("development");
}

void CompanionService::bind(PlannerState *planner, CacheStore *store, TransferQueue *transfers, PolicyMonitor *monitor)
{
    if (queue != transfers) {
        if (queue) disconnect(queue, nullptr, this, nullptr);
        progressTimer.stop();
        progress = {};
    }
    if (queue != transfers && transfers) {
        connect(transfers, &TransferQueue::changed, this, &CompanionService::queueChanged);
        connect(transfers, &TransferQueue::jobAdded, this, [this](const QString &id) {
            syncJobs(); emit JobAdded(jobPath(id));
        });
        connect(transfers, &TransferQueue::jobChanged, this, [this](const QString &id) {
            if (progress.supersede(id)) progressTimer.stop();
            syncJob(id, queue->job(id));
            queueNotification();
        });
        connect(transfers, &TransferQueue::jobProgress, this, &CompanionService::stageProgress);
        connect(transfers, &TransferQueue::contentChanged, this, &CompanionService::publishContentChange);
        connect(transfers, &TransferQueue::activityChanged, this, &CompanionService::ActivityChanged);
    }
    if (cache != store) {
        if (cache) disconnect(cache, &CacheStore::verifiedEntriesChanged, this, &CompanionService::publishContentChange);
        if (store) connect(store, &CacheStore::verifiedEntriesChanged, this, &CompanionService::publishContentChange);
    }
    if (policy != monitor) {
        if (policy) disconnect(policy, nullptr, this, nullptr);
        if (monitor) connect(monitor, &PolicyMonitor::changed, this, [this] { notify(); });
    }
    state = planner; cache = store; queue = transfers; policy = monitor;
    refreshInventory();
    syncJobs(true); notify();
}

void CompanionService::publishContentChange()
{
    refreshInventory();
    generation = std::max(generation + 1, qulonglong(QDateTime::currentMSecsSinceEpoch()));
    emit ContentChanged(generation); notify();
}

QString CompanionService::status() const
{
    if (queue) return queue->status();
    return deferReason() == "StorageError" ? "error" : "deferred";
}
QString CompanionService::deferReason() const
{
    if (queue) return queue->deferReason();
    if ((state && !state->valid()) || (cache && !cache->valid())) return "StorageError";
    if (!maxBytes()) return "CacheFull";
    return "Initializing";
}

QString CompanionService::currentOutcome() const
{
    if (queue && !queue->outcome().isEmpty()) return queue->outcome();
    return outcomeId(classifyOutcome({{}, deferReason(), maxBytes() > 0, int(readyClips())}));
}

QStringList CompanionService::outcomeScope() const
{
    return queue ? canonicalOutcomeScope(queue->outcomeScope()) : QStringList{"cache"};
}

QString CompanionService::outcomeOperation() const
{
    return queue ? queue->outcomeOperation() : QString();
}
CacheUsage CompanionService::usageSnapshot() const
{
    const auto usage = cache ? cache->usage() : CacheUsage{0, 0, 0, !QFileInfo::exists(config.document().paths.cache)};
    return usage.safe ? usage : CacheUsage{};
}
bool CompanionService::usageKnown() const { return usageSnapshot().safe; }
qulonglong CompanionService::managedBytes() const { return usageSnapshot().bytes; }
qulonglong CompanionService::partialBytes() const { return usageSnapshot().partial; }
qulonglong CompanionService::reservedBytes() const { return usageSnapshot().reserved; }
qulonglong CompanionService::maxBytes() const { return config.document().effective.value("cache").toObject().value("maxBytes").toInteger(); }
qulonglong CompanionService::nextCheck() const { return queue ? std::max<qint64>(0, queue->nextCheck()) : 0; }
QJsonArray CompanionService::visibleEntries() const
{
    if (!cache) return {};
    // Without the writer, the locker still plays what was last published.
    return cache->valid() ? cache->entries() : ContentSnapshot(cache->path()).entries();
}

void CompanionService::refreshInventory()
{
    writerValid = cache && cache->valid();
    readyBySource.clear();
    configuredKeys.clear();
    ready = 0;
    if (!cache) return;
    QHash<QString, bool> configured;
    for (const auto &value : config.document().effective.value("sources").toArray()) {
        const auto source = value.toObject();
        configured.insert(source.value("id").toString(), sourceEnabled(source));
    }
    for (const auto &value : visibleEntries()) {
        const auto entry = value.toObject();
        const auto id = entry.value("sourceId").toString();
        const auto enabled = configured.constFind(id);
        if (enabled == configured.cend()) continue;
        configuredKeys.insert(entry.value("key").toString());
        ++readyBySource[id];
        if (*enabled) ++ready;
    }
}
uint CompanionService::readyClips() const { return ready; }
QVariantMap CompanionService::paths() const
{
    const auto &paths = config.document().paths;
    return {{"bundle", paths.bundle}, {"config", paths.config}, {"cache", paths.cache}, {"state", paths.state}, {"runtime", paths.runtime}};
}
QVariantMap CompanionService::observations() const { return policy ? policy->observations().toVariantMap() : QVariantMap{}; }
SourceList CompanionService::settingsDiagnostics() const { return maps(config.document().settingsDiagnostics); }
SourceList CompanionService::defaultSources() const { return maps(config.document().defaultSources); }
qulonglong CompanionService::lastCheck() const { return state ? std::max<qint64>(0, state->lastCheck()) : 0; }

void CompanionService::notify()
{
    const auto usage = usageSnapshot();
    const QVariantMap properties{{"ConfigRevision", revision()}, {"State", status()}, {"DeferReason", deferReason()},
        {"Outcome", currentOutcome()}, {"OutcomeScope", outcomeScope()}, {"OutcomeOperation", outcomeOperation()},
        {"ManagedBytes", QVariant::fromValue(qulonglong(usage.bytes))}, {"UsageKnown", usage.safe}, {"PartialBytes", QVariant::fromValue(qulonglong(usage.partial))},
        {"ReservedBytes", QVariant::fromValue(qulonglong(usage.reserved))}, {"MaxBytes", QVariant::fromValue(maxBytes())},
        {"ReadyClips", readyClips()}, {"NextCheck", QVariant::fromValue(nextCheck())}, {"Observations", observations()},
        {"SettingsDiagnostics", QVariant::fromValue(settingsDiagnostics())}, {"DefaultSources", QVariant::fromValue(defaultSources())},
        {"LastCheck", QVariant::fromValue(lastCheck())}};
    QVariantMap changed;
    for (auto it = properties.begin(); it != properties.end(); ++it)
        if (lastProperties.value(it.key()) != it.value()) changed.insert(it.key(), it.value());
    lastProperties = properties;
    if (changed.isEmpty()) return;
    auto signal = QDBusMessage::createSignal("/org/aeriallock/Aerial1", "org.freedesktop.DBus.Properties", "PropertiesChanged");
    signal << QString("org.aeriallock.Aerial1") << changed << QStringList{};
    bus.send(signal);
}

void CompanionService::queueNotification()
{
    if (notificationQueued) return;
    notificationQueued = true;
    QMetaObject::invokeMethod(this, [this] { notificationQueued = false; notify(); }, Qt::QueuedConnection);
}

void CompanionService::queueChanged()
{
    if (writerValid != (cache && cache->valid())) refreshInventory();
    queueNotification();
}

void CompanionService::stageProgress(const QString &id)
{
    if (!progressTimer.isActive()) progressTimer.start(progress.stage(id, progressClock.elapsed()));
}

void CompanionService::publishProgress()
{
    const auto id = progress.takeDue(progressClock.elapsed());
    if (id.isEmpty()) return;
    syncJob(id, queue->job(id));
    notify();
}

QDBusObjectPath CompanionService::jobPath(const QString &id)
{
    return QDBusObjectPath(id.isEmpty() ? "/" : "/org/aeriallock/Aerial1/jobs/j" + id);
}
QDBusObjectPath CompanionService::acceptedJob(const QString &id)
{
    if (id.isEmpty()) error({{}, "StorageError", {"job could not be persisted"}});
    return jobPath(id);
}
void CompanionService::syncJobs(bool refreshExisting)
{
    const auto jobs = queue ? queue->jobs() : state ? state->jobs() : QJsonObject{};
    for (auto it = objects.begin(); it != objects.end();) {
        if (jobs.contains(it.key())) { ++it; continue; }
        bus.unregisterObject(jobPath(it.key()).path()); delete it.value(); it = objects.erase(it);
    }
    for (auto it = jobs.begin(); it != jobs.end(); ++it)
        if (refreshExisting || !objects.contains(it.key())) syncJob(it.key(), it.value().toObject());
}

void CompanionService::syncJob(const QString &id, const QJsonObject &record)
{
    if (!contentKey(id)) return;
    if (auto *object = objects.value(id)) {
        if (!record.isEmpty()) object->update(record);
        else { bus.unregisterObject(jobPath(id).path()); objects.remove(id); delete object; }
    } else if (!record.isEmpty()) {
        auto *object = new JobObject(jobPath(id).path(), bus, [this, id] {
            return queue ? queue->job(id) : state ? state->jobs().value(id).toObject() : QJsonObject{};
        }, this);
        object->update(record);
        if (bus.registerObject(jobPath(id).path(), object, QDBusConnection::ExportAdaptors)) objects.insert(id, object);
        else delete object;
    }
}

bool CompanionService::available()
{
    if (queue) return true;
    error({{}, deferReason(), {"content queue is not available"}}); return false;
}

void CompanionService::EnsureContent(const QVariantMap &hints)
{
    // A different bundle/XDG profile must never trigger production acquisition.
    if (hints.value("profile").toString() != profile()) { error({{}, "ProfileMismatch", {"profile differs"}}); return; }
    for (auto it = hints.begin(); it != hints.end(); ++it)
        if (it.key() != "profile" && it.key() != "height" && it.key() != "topics") { error({{}, "InvalidSetting", {"unknown hint"}}); return; }
    if (hints.contains("topics") && hints.value("topics").metaType().id() != QMetaType::QStringList) { error({{}, "InvalidSetting", {"topics must be strings"}}); return; }
    if (hints.contains("height")) {
        const auto height = hints.value("height");
        if (height.metaType().id() != QMetaType::Int || height.toInt() <= 0) { error({{}, "InvalidSetting", {"height must be a positive integer"}}); return; }
        const auto result = config.observeHeight(height.toInt());
        if (!result.ok()) { error(result); return; }
    }
    if (!available()) return;
    queue->ensure(hints.value("topics").toStringList());
    if (!queue->automaticDeferReason().isEmpty()) error({{}, "PolicyDeferred", {queue->automaticDeferReason()}});
}

QDBusObjectPath CompanionService::Refresh(const QStringList &ids) { return available() ? acceptedJob(queue->refresh(ids)) : jobPath({}); }
QDBusObjectPath CompanionService::Acquire(const QStringList &ids, const QVariantMap &options)
{
    for (auto it = options.begin(); it != options.end(); ++it)
        if (it.key() != "limit") { error({{}, "InvalidSetting", {"unknown acquire option"}}); return jobPath({}); }
    if (options.contains("limit") && (options.value("limit").metaType().id() != QMetaType::Int || options.value("limit").toInt() < 0)) {
        error({{}, "InvalidSetting", {"limit must be a nonnegative integer"}}); return jobPath({});
    }
    return available() ? acceptedJob(queue->acquire(ids, options.value("limit").toInt())) : jobPath({});
}
QDBusObjectPath CompanionService::Prune(bool dryRun) { return available() ? acceptedJob(queue->prune(dryRun)) : jobPath({}); }
SourceList CompanionService::ListClips()
{
    SourceList result;
    if (!cache) return result;
    for (const auto &value : visibleEntries()) {
        const auto entry = value.toObject();
        const auto detail = entry.value("details").toObject();
        const auto key = entry.value("key").toString();
        const auto poster = cache->posterFile(key);
        const auto still = cache->stillRecord(key);
        const auto at = poster.isEmpty() ? -1. : cache->posterTime(entry);
        result.append(QVariantMap{{"key", key}, {"sourceId", entry.value("sourceId").toString()},
            {"sourceName", detail.value("sourceName").toString()}, {"name", detail.value("name").toString()},
            {"completedAt", entry.value("completedAt").toInteger()}, {"bytes", qulonglong(entry.value("bytes").toInteger())},
             {"height", uint(entry.value("height").toInt())}, {"posterPath", poster}, {"daylight", cache->daylightClass(key)},
            {"posterCaption", poster.isEmpty() ? QString() : captionAt(detail.value("captions").toArray(), at)},
            {"stillPath", still.path}, {"stillTime", still.time}});
    }
    return result;
}

SourceList CompanionService::ListActivity(qulonglong before, uint limit)
{
    if (!validActivityLimit(limit)) return {};
    ActivityLog log(config.document().paths.state);
    const auto page = log.page(before, limit);
    // Callers of this method still get the readable rows of a damaged history.
    if (!page.ok && page.rows.isEmpty()) {
        activityReadError(page.error);
        return {};
    }
    return activityRows(page.rows);
}

QString CompanionService::ListActivityPage(qulonglong before, uint limit, qulonglong &generation, SourceList &records)
{
    generation = 0;
    records.clear();
    if (!validActivityLimit(limit)) return {};
    ActivityLog log(config.document().paths.state);
    const auto page = log.page(before, limit);
    if (!page.ok) {
        activityReadError(page.error);
        return {};
    }
    generation = page.generation;
    records = activityRows(page.rows);
    return page.historyId;
}

void CompanionService::activityReadError(const QString &code) const
{
    if (calledFromDBus()) sendErrorReply("org.aeriallock.Aerial1.Error." + code, "Could not read activity");
}

bool CompanionService::validActivityLimit(uint limit)
{
    if (limit >= 1 && limit <= 500) return true;
    if (calledFromDBus()) sendErrorReply(QDBusError::InvalidArgs, "limit must be between 1 and 500");
    return false;
}

SourceList CompanionService::activityRows(const QJsonArray &rows) const
{
    QMap<QString, QString> names;
    for (const auto &sources : {config.document().defaultSources, config.document().effective.value("sources").toArray()})
        for (const auto &value : sources) {
            const auto source = value.toObject();
            names[source.value("id").toString()] = source.value("name").toString();
        }
    SourceList result;
    for (const auto &value : rows) {
        const auto row = value.toObject();
        auto map = row.toVariantMap();
        map.remove("events"); map.remove("open"); map.remove("targets"); // Local replay state is not part of the D-Bus row.
        for (const auto field : {"sourceIds", "scope"}) {
            QStringList strings;
            for (const auto &item : row.value(field).toArray()) strings.append(item.toString());
            map[field] = strings;
        }
        const auto snapshot = row.value("sourceNames").toArray();
        QStringList display;
        const auto ids = map.value("sourceIds").toStringList();
        for (qsizetype i = 0; i < ids.size(); ++i) {
            auto label = names.value(ids.at(i));
            if (label.isEmpty() && i < snapshot.size() && snapshot.at(i).toString() != ids.at(i)) label = snapshot.at(i).toString();
            display.append(label.isEmpty() ? QCoreApplication::translate("AcquisitionOutcome", "Removed source") : label);
        }
        map["sourceNames"] = display;
        SourceList clips;
        for (const auto &item : row.value("clips").toArray()) {
            auto clip = item.toObject().toVariantMap();
            clip["bytes"] = clip.value("bytes").toULongLong();
            clips.append(clip);
        }
        map["clips"] = QVariant::fromValue(clips);
        map["count"] = row.value("count").toVariant().toUInt();
        map["removedCount"] = row.value("removedCount").toVariant().toUInt();
        map["removedBytes"] = row.value("removedBytes").toVariant().toULongLong();
        result.append(map);
    }
    return result;
}

void CompanionService::ClearActivity()
{
    ActivityLog log(config.document().paths.state);
    if (!log.clear() && calledFromDBus()) sendErrorReply("org.aeriallock.Aerial1.Error.StorageError", "Could not clear activity");
    emit ActivityChanged();
}

SourceList CompanionService::ListSources()
{
    SourceList result;
    const auto records = queue ? queue->jobs() : state ? state->jobs() : QJsonObject{};
    for (const auto &value : config.document().effective.value("sources").toArray()) {
        const auto source = value.toObject();
        const auto count = readyBySource.value(source.value("id").toString());
        QString diagnostic, legacyDiagnostic, outcomeId; qint64 latest = -1, legacyLatest = -1, checkedAt = 0; int httpStatus = 0; uint downloads = 0;
        for (const auto &value : records) {
            const auto record = value.toObject();
            const auto oldError = record.value("errors").toObject().value(source.value("id").toString());
            if (oldError.isString() && record.value("createdAt").toInteger() >= legacyLatest) {
                legacyLatest = record.value("createdAt").toInteger(); legacyDiagnostic = oldError.toString();
            }
            if (record.value("state") == "downloading" && record.value("sourceId") == source.value("id")) ++downloads;
            const auto outcome = record.value("sourceResults").toObject().value(source.value("id").toString()).toObject();
            const auto sequence = outcome.value("sequence").toInteger();
            if (!outcome.isEmpty() && sequence > latest) {
                latest = sequence; checkedAt = outcome.value("checkedAt").toInteger();
                diagnostic = outcome.value("code").toString();
                outcomeId = outcome.value("outcome").toString();
                if (diagnostic == "Success") diagnostic.clear();
                httpStatus = outcome.value("httpStatus").toInt();
            }
        }
        if (latest < 0) diagnostic = legacyDiagnostic;
        const bool remote = source.value("type") == "apple" || source.value("type") == "community";
        // URL/path disclosure is restricted to explicit GetSettings inspection.
        result.append({{"id", source.value("id").toString()}, {"name", source.value("name").toString()},
            {"type", source.value("type").toString()}, {"enabled", sourceEnabled(source)}, {"readyClips", count}, {"errorCode", diagnostic}, {"outcome", outcomeId},
            {"httpStatus", httpStatus}, {"checkedAt", QVariant::fromValue(qulonglong(std::max<qint64>(0, checkedAt)))}, {"activeDownloads", downloads},
            {"state", !sourceEnabled(source) ? QString("disabled") : !remote ? QString("unmanaged") : count ? QString("ready") : diagnostic.isEmpty() ? status() : QString("error")}});
    }
    return result;
}
QList<QDBusObjectPath> CompanionService::ListJobs()
{
    syncJobs(); QList<QDBusObjectPath> result;
    for (auto it = objects.begin(); it != objects.end(); ++it) result.append(jobPath(it.key()));
    return result;
}
void CompanionService::Cancel(const QDBusObjectPath &path)
{
    for (auto it = objects.begin(); it != objects.end(); ++it)
        if (jobPath(it.key()) == path && queue && queue->cancel(it.key())) return;
    error({{}, "UnknownJob", {"job is unknown or already terminal"}});
}
void CompanionService::ReportPlayback(const QString &requestedProfile, const QString &key)
{
    if (requestedProfile != profile()) { error({{}, "ProfileMismatch", {"profile differs"}}); return; }
    if (state && configuredKeys.contains(key)) state->recordPlayback(key, QDateTime::currentSecsSinceEpoch());
}

QString CompanionService::GetSettings(QString &effective, QString &revision)
{
    config.reload();
    const auto &doc = config.document();
    effective = QString::fromUtf8(QJsonDocument(doc.effective).toJson(QJsonDocument::Compact));
    revision = doc.revision;
    return QString::fromUtf8(QJsonDocument(doc.user).toJson(QJsonDocument::Compact));
}

void CompanionService::error(const ConfigTransaction &result)
{
    if (!result.ok() && calledFromDBus())
        sendErrorReply("org.aeriallock.Aerial1.Error." + result.error, result.diagnostics.join("; "));
}

QString CompanionService::UpdateSettings(const QString &expected, const QString &patch)
{
    QJsonParseError parse;
    const auto document = QJsonDocument::fromJson(patch.toUtf8(), &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()) {
        error({{}, "InvalidSetting", {"merge patch must be a JSON object"}});
        return {};
    }
    const auto result = config.update(expected, document.object());
    error(result);
    return result.revision;
}

void CompanionService::SetPaused(bool paused)
{
    config.reload();
    error(config.update(config.document().revision, {{"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", !paused}}}}}}));
}
}
