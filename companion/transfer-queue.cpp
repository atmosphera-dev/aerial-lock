#include "transfer-queue.h"
#include "transfer-queue.moc"
#include "../common/content-snapshot.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>
#include <QScopeGuard>
#include <algorithm>
#include <limits>
#include <utility>

namespace Aerial {
namespace {
QString manifestKey(const QJsonObject &source)
{
    return contentDigest(QJsonDocument(QJsonArray{"manifest", source.value("id"), source.value("type"), source.value("source")})
        .toJson(QJsonDocument::Compact));
}
bool terminal(const QJsonObject &job) { return job.contains("finishedAt"); }
QStringList ids(const QJsonObject &job)
{
    QStringList result;
    for (const auto &id : job.value("sources").toArray()) result.append(id.toString());
    return result;
}

bool remoteSource(const QJsonObject &source)
{
    return sourceEnabled(source) && (source.value("type") == "apple" || source.value("type") == "community");
}

QJsonObject capacitySettings(const QJsonObject &settings)
{
    QJsonArray sources;
    for (const auto &value : settings.value("sources").toArray()) {
        auto source = value.toObject();
        if (!remoteSource(source)) continue;
        source.remove("name"); sources.append(source);
    }
    return {{"cache", settings.value("cache")}, {"sources", sources},
        {"preferredResolution", settings.value("preferredResolution")}, {"allowedResolutions",
            settings.value("acquisition").toObject().value("automatic").toObject().value("allowedResolutions")}};
}

qint64 deadline(qint64 start, qint64 interval)
{
    return start + std::min(interval, std::numeric_limits<qint64>::max() - std::max<qint64>(0, start));
}

QList<Representation> automaticSelection(const QList<Representation> &items, const QJsonObject &source, const QJsonObject &settings)
{
    QList<int> allowed;
    for (const auto &value : settings.value("allowedResolutions").toArray()) allowed.append(value.toInt());
    auto selected = SourceResolver::select(items, source, settings.value("preferredResolution").toInt(), allowed, false);
    std::sort(selected.begin(), selected.end(), [](const Representation &a, const Representation &b) { return a.key < b.key; });
    return selected;
}

bool sameRepresentation(const Representation &a, const Representation &b)
{
    return a.key == b.key && a.bytes == b.bytes && a.metadata == b.metadata && a.checksum == b.checksum;
}

bool sameCatalogue(const QList<Representation> &before, const QList<Representation> &after)
{
    return std::equal(before.begin(), before.end(), after.begin(), after.end(), sameRepresentation);
}

bool capacityReason(const QString &reason)
{
    return reason == "CacheFull" || reason == "CacheTooSmall" || reason == "PlaybackProtected" || reason == "DiskPressure";
}

constexpr auto speedKey = "downloadSpeedLimit";
double downloadSpeedLimit(const QJsonObject &settings)
{
    return settings.value("acquisition").toObject().value(speedKey).toDouble();
}

QJsonObject withoutSpeedLimit(QJsonObject settings)
{
    auto acquisition = settings.value("acquisition").toObject();
    acquisition.remove(speedKey);
    settings["acquisition"] = acquisition;
    return settings;
}
}

TransferQueue::TransferQueue(ConfigRepository &config, CacheStore &cache, PlannerState &state,
    HttpTransport &transport, QString probe, QByteArray appleRoot, std::function<qint64()> clock, QObject *parent)
    : QObject(parent), config(config), cache(cache), state(state), transport(transport),
      probe(std::move(probe)), appleRoot(std::move(appleRoot)), clock(std::move(clock)), lastSettings(config.document().effective),
      lastAcquisitionAllowed(config.document().acquisitionAllowed())
{
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, this, &TransferQueue::evaluate);
    persistenceTimer.setSingleShot(true);
    connect(&persistenceTimer, &QTimer::timeout, this, &TransferQueue::pump);
    connect(&config, &ConfigRepository::changed, this, &TransferQueue::settingsChanged);
    connect(&cache, &CacheStore::usageValidityChanged, this, &TransferQueue::evaluate);
    connect(&cache, &CacheStore::maintenanceRequested, this, &TransferQueue::schedule);
}

TransferQueue::~TransferQueue()
{
    // Accepted jobs remain nonterminal on disk and are re-evaluated on restart.
    retireObservation();
    cancelPosterBackfill();
    for (QObject *operation : {static_cast<QObject *>(manifest), static_cast<QObject *>(sizer), static_cast<QObject *>(transfer)}) {
        if (operation) { disconnect(operation, nullptr, this, nullptr); delete operation; }
    }
}

void TransferQueue::start()
{
    if (running) return;
    running = true;
    const auto saved = state.jobs();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        if (!terminal(it.value().toObject())) pending.append(it.key());
    std::sort(pending.begin(), pending.end(), [&saved](const QString &a, const QString &b) {
        const auto left = saved.value(a).toObject().value("createdAt").toInteger();
        const auto right = saved.value(b).toObject().value("createdAt").toInteger();
        return left == right ? a < b : left < right;
    });
    evaluate();
}

QString TransferQueue::submit(const QString &kind, const QStringList &sourceIds, int limit, bool dryRun)
{
    if (!running || !cache.valid() || !state.valid() || limit < 0) return {};
    const auto id = contentDigest(QUuid::createUuid().toByteArray());
    const QJsonObject record{{"kind", kind}, {"sources", QJsonArray::fromStringList(sourceIds)}, {"limit", limit},
        {"dryRun", dryRun}, {"createdAt", clock()}, {"state", "queued"}, {"received", 0}, {"totalKnown", false},
        {"total", 0}, {"ready", 0}, {"downloaded", 0}, {"errors", QJsonObject{}}, {"sourceResults", QJsonObject{}}};
    if (!state.saveJob(id, record)) { publishState("error", "StorageError"); return {}; }
    pending.append(id); emit jobAdded(id); schedule(); return id;
}
QString TransferQueue::acquire(const QStringList &sourceIds, int limit) { return submit("manual", sourceIds, limit); }
QString TransferQueue::refresh(const QStringList &sourceIds) { return submit("refresh", sourceIds); }
QString TransferQueue::prune(bool dryRun) { return submit("prune", {}, 0, dryRun); }

QString TransferQueue::automaticReason() const
{
    const auto &doc = config.document();
    if (!doc.acquisitionAllowed()) return "InvalidConfig";
    const auto automatic = doc.effective.value("acquisition").toObject().value("automatic").toObject();
    if (!automatic.value("enabled").toBool()) return "Paused";
    if (automatic.value("allowedResolutions").toArray().isEmpty()) return "NoAllowedResolution";
    return policyReason;
}

void TransferQueue::ensure(const QStringList &requestedTopics)
{
    topics = requestedTopics;
    evaluate();
}

void TransferQueue::admitAutomatic()
{
    for (const auto &id : pending) if (job(id).value("kind") == "automatic") return;
    if (!active.isEmpty() || observation) return;
    const auto blocked = automaticReason();
    if (!blocked.isEmpty()) { publishState(blocked == "Paused" ? "paused" : "deferred", blocked); return; }
    const auto settings = capacitySettings(config.document().effective);
    if (settings.value("cache").toObject().value("maxBytes").toInteger() == 0) {
        publishState("deferred", "CacheOff"); return;
    }
    if (capacityUnchanged()) {
        const auto &reason = observationError.isEmpty() ? capacity->reason : observationError;
        publishState(observationError.isEmpty() && reason != "DiskPressure" ? "deferred" : "error", reason);
        if (pending.isEmpty() && clock() >= manifestDeadline()) observeManifests();
        return;
    }
    capacity.reset(); observationError.clear();
    submit("automatic", {});
}

QJsonObject TransferQueue::reclaim(EvictionBlock &block, const QSet<QString> &protectedKeys, quint64 needed)
{
    return cache.prune(false, protectedKeys, needed, &block);
}

qint64 TransferQueue::rotationDeadline() const
{
    const auto days = config.document().effective.value("cache").toObject().value("rotationDays").toInteger();
    if (days <= 0 || cache.entries().isEmpty()) return 0;
    return deadline(state.lastRotation(), std::min(days, std::numeric_limits<qint64>::max() / 86400) * 86400);
}

qint64 TransferQueue::manifestDeadline() const
{
    const auto interval = config.document().effective.value("acquisition").toObject().value("checkIntervalSeconds").toInteger();
    return deadline(state.lastCheck(), std::max<qint64>(1, interval));
}

bool TransferQueue::FitAssessment::fits(CacheStore &cache, const Representation &rep, const QString &victim)
{
    quint64 threshold = 0;
    const auto fit = cache.acquisitionFit(rep, victim, &threshold);
    storageError |= fit == WriteFit::StorageError;
    if (threshold && (!diskNeeded || threshold < diskNeeded)) diskNeeded = threshold;
    if (fit == WriteFit::ManagedCap && rep.bytes >= 0) managedCap.append({rep, victim});
    return fit == WriteFit::Fits;
}

void TransferQueue::rememberCapacity(const QString &reason, bool reader, quint64 diskNeeded,
    const QList<ManagedCapBlocker> &managedCap)
{
    const auto usage = cache.usage();
    if (!usage.safe) { capacity.reset(); return; }
    CapacityDeferral snapshot;
    snapshot.reason = reason; snapshot.settings = capacitySettings(config.document().effective);
    snapshot.entries = cache.entries(); snapshot.nonManifestBytes = usage.bytes - usage.manifestBytes;
    snapshot.manifestBytes = usage.manifestBytes; snapshot.managedCap = managedCap;
    snapshot.partial = usage.partial; snapshot.reader = reader; snapshot.diskNeeded = diskNeeded;
    snapshot.rotation = state.rotation(); snapshot.lastRotation = state.lastRotation();
    const auto rotation = rotationDeadline();
    if (rotation > clock()) snapshot.wake = rotation;
    if (current.value("kind") == "automatic") {
        for (const auto &rep : selected()) {
            if (cache.contains(rep.key)) continue;
            snapshot.eligibility[rep.key] = state.eligible(rep.key);
            const auto retry = state.nextAttempt(rep.key);
            if (retry > clock() && (!snapshot.wake || retry < snapshot.wake)) snapshot.wake = retry;
        }
    }
    capacity = std::move(snapshot);
}

bool TransferQueue::capacityUnchanged() const
{
    if (!capacity) return false;
    const auto &snapshot = *capacity;
    const auto usage = cache.usage();
    if (!usage.safe || usage.bytes - usage.manifestBytes != snapshot.nonManifestBytes || usage.partial != snapshot.partial
        || cache.entries() != snapshot.entries || snapshot.settings != capacitySettings(config.document().effective)
        || state.rotation() != snapshot.rotation || state.lastRotation() != snapshot.lastRotation
        || (snapshot.wake && clock() >= snapshot.wake)
        || (snapshot.reader && cache.playbackBlocked() != true)
        || (snapshot.diskNeeded && cache.diskAvailable() >= snapshot.diskNeeded)) return false;
    for (auto it = snapshot.eligibility.cbegin(); it != snapshot.eligibility.cend(); ++it)
        if (state.eligible(it.key()) != it.value()) return false;
    return true;
}

void TransferQueue::checkManifestSpace(const CacheUsage &usage, quint64 maximum)
{
    if (!capacity || usage.manifestBytes >= capacity->manifestBytes || !capacityUnchanged()) return;
    // Conditional checks can rewrite validators and excluded representations.
    // Recheck only known fits actually blocked by the cap, using their sized
    // representations and exact eviction projection. No new network sizing.
    capacity->manifestBytes = usage.manifestBytes;
    bool reopened = capacity->reason == "OverCap" && usage.bytes <= maximum;
    for (const auto &blocker : std::as_const(capacity->managedCap)) {
        if (reopened) break;
        quint64 threshold = 0;
        const auto fit = cache.acquisitionFit(blocker.rep, blocker.victim, &threshold);
        reopened = fit == WriteFit::Fits;
        // The cap may now permit work still blocked by physical disk space.
        if (threshold && (!capacity->diskNeeded || threshold < capacity->diskNeeded)) capacity->diskNeeded = threshold;
    }
    if (reopened) { cachedWakeSettings = capacity->settings; capacity.reset(); }
}

bool TransferQueue::observationAllowed() const
{
    return automaticReason().isEmpty() && observationSettings == capacitySettings(config.document().effective);
}

void TransferQueue::retireObservation()
{
    observationSources.clear();
    auto *store = observation.data();
    observation.clear();
    if (!store) return;
    // Cancellation can deliver finished inline. The stale store no longer owns
    // the queue or has a callback that can apply results or start another fetch.
    disconnect(store, nullptr, this, nullptr);
    delete store;
}

void TransferQueue::observeManifests()
{
    cancelPosterBackfill();
    observationSettings = capacitySettings(config.document().effective);
    observationAttempted = false;
    for (const auto &value : observationSettings.value("sources").toArray())
        observationSources.append(value.toObject());
    nextObservation();
}

void TransferQueue::nextObservation()
{
    if (!observationAllowed()) { retireObservation(); evaluate(); return; }
    while (!observationSources.isEmpty()) {
        const auto source = observationSources.takeFirst();
        const auto key = manifestKey(source);
        if (!state.eligible(key)) continue;
        if (!observationAttempted) { observationAttempted = true; observationError.clear(); }
        observation = new ManifestStore(cache, transport, appleRoot, this);
        const auto before = automaticSelection(observation->cached(source), source, observationSettings);
        connect(observation, &ManifestStore::finished, this, [this, source, key, before] {
            finishObservation(source, key, before);
        });
        observation->refresh(source); return;
    }
    observationCheckPending = true;
    evaluate();
}

void TransferQueue::finishObservation(const QJsonObject &source, const QString &key, const QList<Representation> &before)
{
    const auto failure = observation->error();
    const auto response = observation->response();
    const auto after = automaticSelection(observation->result(), source, observationSettings);
    const auto fit = observation->writeFailure();
    observation->deleteLater(); observation = nullptr;
    if (failure.isEmpty()) {
        // The catalogue is already durable. Its wake must survive a failure
        // to persist the independent timestamp at the end of the sweep.
        if (!sameCatalogue(before, after)) { cachedWakeSettings = observationSettings; capacity.reset(); }
        if (!state.clearFailure(key)) observationError = "StorageError";
    } else if (fit == WriteFit::DiskPressure) observationError = "DiskPressure";
    else if (fit == WriteFit::StorageError) observationError = "StorageError";
    else if (failure != "CacheFull") {
        observationError = state.failed(key, failure, response.status, response.headers.value("retry-after"))
            ? failure : QString("StorageError");
    }
    nextObservation();
}

bool TransferQueue::flushObservationCheck()
{
    if (!observationCheckPending) return true;
    if (!state.checkedManifests()) {
        publishState("error", "StorageError"); schedule(); return false;
    }
    observationCheckPending = false;
    return true;
}

void TransferQueue::setPolicyReason(const QString &value)
{
    if (policyReason == value) return;
    policyReason = value;
    if (!active.isEmpty() && current.value("kind") != "automatic") { evaluate(); return; }
    invalidate();
}

void TransferQueue::settingsChanged()
{
    const auto &document = config.document();
    const auto nextSettings = document.effective;
    const auto previous = std::exchange(lastSettings, nextSettings);
    const bool allowed = document.acquisitionAllowed();
    const bool permissionUnchanged = std::exchange(lastAcquisitionAllowed, allowed) == allowed;
    const auto speed = downloadSpeedLimit(nextSettings);
    if (permissionUnchanged && speed != downloadSpeedLimit(previous) && withoutSpeedLimit(nextSettings) == withoutSpeedLimit(previous)) {
        if (transfer) transfer->setDownloadSpeedLimit(speed);
        return;
    }
    invalidate();
}

void TransferQueue::invalidate()
{
    if (!running) return;
    // All config changes retire the current decision snapshot; manual jobs stay
    // accepted but must re-evaluate hard bands/source selection and new limits.
    invalidated = true; ++decision;
    if (observation && !observationAllowed()) retireObservation();
    if (transfer) transfer->cancel("Reevaluate");
    else if (manifest) manifest->cancel();
    else if (sizer) sizer->cancel();
    else schedule();
    evaluate();
}

void TransferQueue::evaluate()
{
    if (!running) return;
    // Every evaluation owns a future wakeup, including storage-error exits.
    const auto wakeup = qScopeGuard([this] { armCheck(); emit changed(); });
    const auto settings = config.document().effective;
    QSet<QString> playable;
    for (const auto &value : settings.value("sources").toArray()) {
        const auto source = value.toObject();
        if (remoteSource(source)) playable.insert(source.value("id").toString());
    }
    // Protection is a configuration fact, not a successful-maintenance fact.
    // Even an early storage failure must leave later manual plans this filter.
    cache.setPlaybackSources(playable);
    if (!transfer && !cache.valid() && !cache.recover()) { publishState("error", "StorageError"); return; }
    if (!state.valid() || !state.initializeRotation()) { publishState("error", "StorageError"); return; }
    if (!transfer && state.permanentlyFailed(state.rotation().value("replacement").toString()) && !abandonRotation()) {
        publishState("error", "StorageError"); return;
    }
    const auto limits = settings.value("cache").toObject();
    cache.configure(limits.value("maxBytes").toInteger(), limits.value("minFreeBytes").toInteger());
    cache.setDetailsConfig(settings.value("language").toString(), settings.value("sources").toArray());
    if (active.isEmpty() && !observation && cache.maintainWhenIdle()) return;
    const auto usage = cache.usage();
    if (!usage.safe) { publishState("error", "StorageError"); schedule(); return; }
    const auto maximum = quint64(limits.value("maxBytes").toInteger());
    if (!observation && active.isEmpty()) checkManifestSpace(usage, maximum);
    if (!flushObservationCheck()) return;
    if (!transfer && !observation && usage.bytes > maximum && !capacityUnchanged()) {
        EvictionBlock block;
        const auto maintenance = reclaim(block, {}, usage.bytes - maximum);
        if (maintenance.value("removedBytes").toInteger() > 0) emit contentChanged();
        if (maintenance.contains("error")) { publishState("error", maintenance.value("error").toString()); return; }
        if (cache.usage().bytes > maximum) rememberCapacity("OverCap", maintenance.value("protected").toBool(), block.diskNeeded);
    }
    admitAutomatic(); schedule();
}

void TransferQueue::armCheck()
{
    const auto settings = config.document().effective;
    const auto interval = settings.value("acquisition").toObject().value("checkIntervalSeconds").toInteger();
    next = deadline(clock(), std::max<qint64>(1, interval));
    if (capacity && capacity->wake > clock()) next = std::min(next, capacity->wake);
    const auto maintenance = manifestDeadline();
    if (capacity && maintenance > clock()) next = std::min(next, maintenance);
    if (observationCheckPending || !cache.valid() || (phase == "error" && reason == "StorageError"))
        next = std::min(next, clock() < std::numeric_limits<qint64>::max() ? clock() + 1 : clock());
    // A failed item can wake sooner than the ordinary maintenance interval.
    for (const auto &rep : catalogue) {
        const auto retry = state.nextAttempt(rep.key);
        if (retry > clock()) next = std::min(next, retry);
    }
    for (const auto &value : settings.value("sources").toArray()) {
        if (!sourceEnabled(value.toObject())) continue;
        const auto retry = state.nextAttempt(manifestKey(value.toObject()));
        if (retry > clock()) next = std::min(next, retry);
    }
    const auto milliseconds = std::min<qint64>(std::max<qint64>(1, next - clock()), std::numeric_limits<int>::max() / 1000) * 1000;
    timer.start(int(milliseconds));
}

void TransferQueue::schedule()
{
    if (scheduled || !running) return;
    scheduled = true;
    QTimer::singleShot(0, this, [this] { scheduled = false; pump(); });
}

QJsonObject TransferQueue::job(const QString &id) const
{
    if (id != active) return state.jobs().value(id).toObject();
    auto visible = current;
    if (afterPersistence) {
        // An in-memory terminal transition is not a durable job result.
        visible.remove("finishedAt"); visible["state"] = "recovering"; visible["errorCode"] = "StorageError";
    }
    return visible;
}

void TransferQueue::save(std::function<void()> continuation)
{
    const auto id = active;
    const auto epoch = decision;
    // Settings retire planning decisions, not an already-terminal receipt.
    // Once durable, that receipt must finish its owner rather than be requeued.
    const bool finishing = terminal(current);
    afterPersistence = [this, id, epoch, finishing, continuation = std::move(continuation)] {
        if (id != active || (!finishing && epoch != decision)) { schedule(); return; }
        continuation();
    };
    retryPersistence();
}

void TransferQueue::retryPersistence()
{
    if (!afterPersistence) return;
    if (!state.saveJob(active, current)) {
        if (state.capacityExceeded()) {
            // A permanently oversized transition cannot be retried like ENOSPC.
            // The last durable job reserved this exact terminal escape path.
            current = state.jobs().value(active).toObject();
            afterPersistence = {};
            if (current.isEmpty()) {
                // No accepted record means no reserved terminal headroom. Do
                // not recursively try to create a failure receipt in a full
                // state file; release this in-memory owner instead.
                persistenceTimer.stop();
                releaseActive();
                publishState("error", "StorageError"); armCheck();
                return;
            }
            finish("StorageError");
            return;
        }
        // The durable record still exists, but job() now projects recovery.
        emit jobChanged(active);
        publishState("error", "StorageError");
        persistenceTimer.start(1000);
        return;
    }
    persistenceTimer.stop();
    auto continuation = std::move(afterPersistence);
    afterPersistence = {};
    emit jobChanged(active);
    continuation();
}

void TransferQueue::publishState(const QString &value, const QString &defer)
{
    phase = value; reason = defer; emit changed();
}

void TransferQueue::releaseActive()
{
    const auto id = active;
    active.clear(); current = {}; ++decision;
    if (!id.isEmpty()) emit jobChanged(id);
}

void TransferQueue::pump()
{
    if (posterBackfill) {
        if (!pending.isEmpty() || observation || observationCheckPending) cancelPosterBackfill();
        else return;
    }
    if (transfer || manifest || sizer || observation) return;
    if (afterPersistence) { retryPersistence(); return; }
    if (!active.isEmpty()) {
        if (!invalidated) return;
        current["state"] = "queued";
        save([this] { pending.prepend(active); releaseActive(); schedule(); });
        return;
    }
    if (cache.maintainWhenIdle()) return;
    cache.publishDetails();
    invalidated = false;
    if (pending.isEmpty()) {
        if (observationCheckPending) return;
        const auto blocked = automaticReason();
        if (!blocked.isEmpty()) publishState(blocked == "Paused" ? "paused" : "deferred", blocked);
        else if (phase == "planning" || phase == "downloading") publishState("idle");
        startPosterBackfill();
        return;
    }
    active = pending.takeFirst(); ++decision; current = state.jobs().value(active).toObject();
    if (current.isEmpty() || terminal(current)) { releaseActive(); schedule(); return; }
    current["state"] = "planning"; current["received"] = 0; current["totalKnown"] = false;
    save([this] { plan(); });
}

void TransferQueue::startPosterBackfill()
{
    if (!cache.usage().safe) return;
    for (const auto &key : cache.missingPosters()) {
        if (attemptedPosters.contains(key)) continue;
        const auto input = cache.openCommittedForProbe(key);
        if (input < 0) { attemptedPosters.insert(key); continue; }
        auto *worker = new LocalProbe(probe, this);
        posterBackfill = worker;
        connect(worker, &LocalProbe::finished, this, [this, worker, key] {
            attemptedPosters.insert(key);
            const auto bytes = worker->poster();
            posterBackfill = nullptr;
            worker->deleteLater();
            cache.storePoster(key, bytes);
            schedule();
        });
        worker->start(input);
        return;
    }
}

void TransferQueue::cancelPosterBackfill()
{
    if (!posterBackfill) return;
    auto *worker = posterBackfill.data();
    posterBackfill = nullptr;
    disconnect(worker, nullptr, this, nullptr);
    delete worker;
}

void TransferQueue::plan()
{
    publishState("planning");
    // A crash may occur after cache publication but before the job receipt.
    // Only that job's selected object can count as a recovered download.
    const auto selectedKey = current.value("assetKey").toString();
    if (!selectedKey.isEmpty() && cache.publishedBy(selectedKey, active)) recordDownload(selectedKey);
    const auto &doc = config.document();
    useCachedManifest = current.value("kind") == "automatic"
        && std::exchange(cachedWakeSettings, std::nullopt) == capacitySettings(doc.effective);
    sources.clear(); catalogue.clear(); attempted.clear(); available.clear(); sourceIndex = 0;
    if (current.value("kind") == "prune") {
        const auto result = cache.prune(current.value("dryRun").toBool());
        current["prune"] = result; emit contentChanged(); finish(result.value("error").toString()); return;
    }
    if (!doc.acquisitionAllowed()) { finish("InvalidConfig"); return; }
    if (!reconcile()) { finish("StorageError"); return; }
    if (current.value("kind") == "automatic" && !automaticReason().isEmpty()) { finish(automaticReason()); return; }
    if (doc.effective.value("cache").toObject().value("maxBytes").toInteger() == 0) { finish("CacheFull"); return; }
    const auto requested = ids(current);
    for (const auto &value : doc.effective.value("sources").toArray()) {
        const auto source = value.toObject();
        if (!remoteSource(source)) continue;
        if (requested.isEmpty() || requested.contains(source.value("id").toString())) sources.append(source);
    }
    if (sources.isEmpty()) { finish("NoRemoteSources"); return; }
    nextManifest();
}

void TransferQueue::nextManifest()
{
    if (invalidated) { schedule(); return; }
    if (sourceIndex == sources.size()) {
        if (current.value("kind") == "refresh") {
            finish(catalogue.isEmpty() ? "TransferFailed" : QString()); return;
        }
        sizeCandidates(); return;
    }
    const auto source = sources[sourceIndex++];
    const auto key = manifestKey(source);
    manifest = new ManifestStore(cache, transport, appleRoot, this);
    const auto cached = manifest->cached(source);
    if (current.value("kind") == "refresh") {
        state.clearFailure(key);
        for (const auto &rep : cached) state.clearFailure(rep.key);
    }
    if (useCachedManifest || !state.eligible(key)) {
        catalogue.append(cached); delete manifest; manifest = nullptr; nextManifest(); return;
    }
    connect(manifest, &ManifestStore::finished, this, [this, source, key, cached] {
        const auto failure = manifest->error();
        const auto response = manifest->response();
        const auto result = manifest->result();
        const auto fit = manifest->writeFailure();
        const auto diskNeeded = manifest->diskNeeded();
        manifest->deleteLater(); manifest = nullptr;
        if (invalidated) { schedule(); return; }
        recordSourceResult(source.value("id").toString(), failure, response.status);
        current["checkedAt"] = clock();
        if (failure.isEmpty()) {
            const auto settings = capacitySettings(config.document().effective);
            if (capacity && !sameCatalogue(automaticSelection(cached, source, settings), automaticSelection(result, source, settings)))
                capacity.reset();
            catalogue.append(result); state.clearFailure(key);
        }
        else {
            catalogue.append(cached);
            if (failure != "CacheFull" && failure != "StorageError")
                state.failed(key, failure, response.status, response.headers.value("retry-after"));
            auto errors = current.value("errors").toObject(); errors[source.value("id").toString()] = failure;
            current["errors"] = errors;
        }
        save([this, fit, diskNeeded, cached] {
            if (current.value("kind") == "automatic") {
                if (fit == WriteFit::StorageError) { finish("StorageError"); return; }
                if (fit == WriteFit::DiskPressure) { finish("DiskPressure", false, diskNeeded); return; }
                if (fit == WriteFit::ManagedCap && cached.isEmpty() && sources.size() == 1) {
                    finish(cache.entries().isEmpty() ? "CacheTooSmall" : "CacheFull"); return;
                }
            }
            nextManifest();
        });
    });
    manifest->refresh(source);
}

QList<Representation> TransferQueue::selected() const
{
    const auto settings = config.document().effective;
    QList<int> allowed;
    for (const auto &value : settings.value("acquisition").toObject().value("automatic").toObject().value("allowedResolutions").toArray())
        allowed.append(value.toInt());
    QList<Representation> result;
    for (const auto &source : sources)
        result.append(SourceResolver::select(catalogue, source, settings.value("preferredResolution").toInt(), allowed,
            current.value("kind") == "manual"));
    return result;
}

bool TransferQueue::reconcile()
{
    QSet<QString> known, completed, manifests, representations;
    // Reconcile against the complete configured catalogue, not just this job's
    // selected sources; a manual request must not erase another source's retry.
    ManifestStore inventory(cache, transport, appleRoot);
    for (const auto &value : config.document().effective.value("sources").toArray()) {
        const auto source = value.toObject(); known.insert(manifestKey(source));
        if (source.value("type") != "apple" && source.value("type") != "community") continue;
        manifests.insert(inventory.path(source));
        for (const auto &rep : inventory.cached(source)) { known.insert(rep.key); representations.insert(rep.key); }
    }
    for (const auto &rep : catalogue) { known.insert(rep.key); representations.insert(rep.key); }
    for (const auto &entry : cache.entries()) completed.insert(entry.toObject().value("key").toString());
    return state.reconcile(known, completed) && cache.reconcile(manifests, representations);
}

void TransferQueue::sizeCandidates()
{
    if (!reconcile()) { finish("StorageError"); return; }
    sizer = new RepresentationSizer(transport, appleRoot, this);
    auto candidates = selected();
    // Completed representations need neither HEAD traffic nor transfer work.
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [this](const Representation &rep) { return cache.contains(rep.key); }), candidates.end());
    connect(sizer, &RepresentationSizer::finished, this, [this] {
        const auto sizes = sizer->result(); sizer->deleteLater(); sizer = nullptr;
        if (invalidated) { schedule(); return; }
        for (const auto &sized : sizes)
            for (auto &rep : catalogue) if (rep.key == sized.key) rep.bytes = sized.bytes;
        for (const auto &rep : selected()) if (cache.contains(rep.key)) ++available[rep.sourceId];
        nextTransfer();
    });
    sizer->start(candidates);
}

EvictionBlock TransferQueue::finalizeRotation()
{
    const auto rotation = state.rotation();
    if (rotation.isEmpty()) return {};
    const auto victim = rotation.value("victim").toString(), replacement = rotation.value("replacement").toString();
    // Publication can wait behind a reader across settings edits or restart.
    // Revalidate the binding here, before completed bytes authorize eviction.
    const auto eligible = selected();
    const bool configured = std::any_of(eligible.begin(), eligible.end(), [&](const Representation &rep) {
        return rep.key == replacement;
    });
    if (!configured || state.permanentlyFailed(replacement)) return abandonRotation() ? EvictionBlock{} : EvictionBlock{"StorageError"};
    if (!cache.contains(replacement)) return {};
    EvictionBlock block;
    if (cache.contains(victim) && !cache.evict(victim, &block)) return block;
    if (!state.finishRotation()) return {"StorageError"};
    emit contentChanged(); return {};
}

bool TransferQueue::abandonRotation()
{
    const auto rotation = state.rotation();
    if (rotation.isEmpty()) return true;
    // Retire an already-removed victim and release its binding in one durable
    // state update. Failed pre-eviction attempts must not consume the cadence.
    return cache.contains(rotation.value("victim").toString()) ? state.clearRotation() : state.finishRotation();
}

int TransferQueue::readyCount() const
{
    int count = 0;
    QSet<QString> published;
    if (!cache.valid()) {
        // A durable commit awaiting pointer repair is not yet visible to the
        // locker. Count the public snapshot, not the failed writer's inventory.
        const ContentSnapshot snapshot(cache.path());
        for (const auto &entry : snapshot.entries()) published.insert(entry.toObject().value("key").toString());
    }
    for (const auto &rep : selected())
        if (cache.valid() ? cache.contains(rep.key) : published.contains(rep.key)) ++count;
    return count;
}

void TransferQueue::nextTransfer()
{
    if (active.isEmpty()) return;
    if (invalidated) { schedule(); return; }
    if (current.value("kind") == "automatic" && !automaticReason().isEmpty()) { finish(automaticReason()); return; }
    const auto settings = config.document().effective;
    const auto rotation = finalizeRotation();
    if (!rotation.error.isEmpty()) { finish(rotation.error, rotation.error == "PlaybackProtected", rotation.diskNeeded); return; }
    const auto limit = current.value("limit").toInt();
    const auto pendingRotation = state.rotation();
    // Releasing a binding may retire a removed victim. Plan only after those
    // durable facts are updated, so the victim is not immediately re-fetched.
    auto plan = AcquisitionPlanner::evaluate(settings, catalogue, cache.entries(), state, clock(),
        current.value("kind") == "manual", ids(current), topics);
    plan.candidates.erase(std::remove_if(plan.candidates.begin(), plan.candidates.end(), [&](const Representation &rep) {
        return attempted.contains(rep.key) || (limit > 0 && available.value(rep.sourceId) >= limit)
            || (!pendingRotation.isEmpty() && rep.key != pendingRotation.value("replacement").toString());
    }), plan.candidates.end());
    if (plan.candidates.isEmpty()) {
        const auto blocked = current.value("kind") == "automatic" && plan.deferReason == "Backoff";
        finish(!blocked && readyCount() ? QString() : plan.deferReason.isEmpty() ? "NoEligibleAssets" : plan.deferReason); return;
    }
    const bool automatic = current.value("kind") == "automatic";
    // Preserve planner priority while using the cache's complete acquisition
    // budget, including partials and publication metadata.
    FitAssessment assessment;
    bool reader = false;
    const auto fits = [this, automatic, &assessment](const Representation &rep, const QString &victim = {}) {
        if (!automatic && victim.isEmpty() && rep.bytes < 0) return true;
        return assessment.fits(cache, rep, victim);
    };
    auto candidate = std::find_if(plan.candidates.begin(), plan.candidates.end(), [&](const Representation &rep) { return fits(rep); });
    if (candidate == plan.candidates.end()) {
        QSet<QString> configured, useful;
        for (const auto &value : settings.value("sources").toArray()) {
            const auto source = value.toObject();
            if (sourceEnabled(source)) configured.insert(source.value("id").toString());
        }
        for (const auto &value : cache.entries()) {
            const auto entry = value.toObject();
            if (configured.contains(entry.value("sourceId").toString())) useful.insert(entry.value("key").toString());
        }
        if (useful.size() < cache.entries().size()) {
            EvictionBlock block;
            const auto reclaimed = reclaim(block, useful);
            if (reclaimed.contains("error")) { finish("StorageError"); return; }
            reader = reclaimed.value("protected").toBool();
            if (reclaimed.value("removedBytes").toInteger() > 0) {
                emit contentChanged(); assessment = {};
                candidate = std::find_if(plan.candidates.begin(), plan.candidates.end(), [&](const Representation &rep) { return fits(rep); });
            }
            if (block.diskNeeded && (!assessment.diskNeeded || block.diskNeeded < assessment.diskNeeded))
                assessment.diskNeeded = block.diskNeeded;
        }
    }
    QString victim = pendingRotation.value("victim").toString();
    if (victim.isEmpty() && automatic) victim = plan.rotationVictim;
    if (candidate == plan.candidates.end() && !victim.isEmpty() && cache.entries().size() > 1) {
        candidate = std::find_if(plan.candidates.begin(), plan.candidates.end(), [&](const Representation &rep) {
            return fits(rep, victim);
        });
        if (candidate != plan.candidates.end()) {
            if (!state.beginRotation(victim, candidate->key)) { finish("StorageError"); return; }
            EvictionBlock block;
            if (!cache.evict(victim, &block)) {
                if (!abandonRotation()) { finish("StorageError"); return; }
                finish(block.error, block.error == "PlaybackProtected", block.diskNeeded, assessment.managedCap);
                return;
            }
            emit contentChanged();
            assessment = {};
            if (!fits(*candidate)) candidate = plan.candidates.end();
        }
    }
    if (candidate == plan.candidates.end()) {
        if (!automatic) finish("CacheFull");
        else if (assessment.storageError) finish("StorageError");
        else if (assessment.diskNeeded) finish("DiskPressure", reader, assessment.diskNeeded, assessment.managedCap);
        else finish(reader ? "PlaybackProtected" : readyCount() ? "CacheFull" : "CacheTooSmall", reader, 0, assessment.managedCap);
        return;
    }
    const auto rep = *candidate;
    if (!victim.isEmpty() && state.rotation().isEmpty() && !state.beginRotation(victim, rep.key)) { finish("StorageError"); return; }
    attempted.insert(rep.key);
    current["sourceId"] = rep.sourceId; current["assetId"] = rep.assetId; current["assetKey"] = rep.key;
    const auto label = rep.metadata.value("accessibilityLabel").toString(), title = rep.metadata.value("title").toString();
    current["assetTitle"] = !label.isEmpty() ? label : !title.isEmpty() ? title : rep.assetId;
    for (const auto &source : sources) if (source.value("id") == rep.sourceId) current["sourceName"] = source.value("name");
    current["state"] = "downloading"; current["totalKnown"] = rep.bytes >= 0; current["total"] = std::max<qint64>(0, rep.bytes);
    save([this, rep] { startTransfer(rep); });
}

void TransferQueue::startTransfer(const Representation &rep)
{
    publishState("downloading");
    transfer = new Transfer(cache, transport, rep, probe, appleRoot, clock, this, {}, active);
    transfer->setDownloadSpeedLimit(downloadSpeedLimit(lastSettings));
    connect(transfer, &Transfer::progress, this, [this] {
        current["received"] = transfer->received(); current["totalKnown"] = transfer->total() >= 0;
        current["total"] = std::max<qint64>(0, transfer->total());
        // Progress is observable in memory; only terminal/decision transitions
        // need durable job writes. The transfer persists its resumable bytes.
        emit jobProgress(active);
    });
    connect(transfer, &Transfer::finished, this, [this, rep] {
        auto failure = transfer->error();
        const auto diskNeeded = transfer->requiredDiskBytes();
        const auto http = transfer->response();
        current["received"] = transfer->received();
        transfer->deleteLater(); transfer = nullptr;
        if (invalidated) { schedule(); return; }
        if (failure == "DiskPressure") {
            if (current.value("kind") == "automatic") { finish(failure, false, diskNeeded); return; }
            failure = "CacheFull"; // Preserve existing manual capacity outcome.
        }
        if (failure == "CacheFull" && current.value("kind") == "automatic") {
            if (finishAutomaticCapacityFailure(rep)) return;
            failure = "StorageError";
        }
        if (failure.isEmpty()) {
            recordDownload(rep.key);
            recordSourceResult(rep.sourceId, {}, http.status);
            state.clearFailure(rep.key); state.reintroduced(rep.key); ++available[rep.sourceId]; emit contentChanged();
        } else if (failure != "CacheFull" && failure != "Cancelled") {
            recordSourceResult(rep.sourceId, failure, http.status);
            if (!state.failed(rep.key, failure, http.status, http.headers.value("retry-after"))) { finish("StorageError"); return; }
            if (state.permanentlyFailed(rep.key) && state.rotation().value("replacement") == rep.key && !abandonRotation()) {
                finish("StorageError"); return;
            }
            auto errors = current.value("errors").toObject(); errors[rep.sourceId] = failure; current["errors"] = errors;
        }
        save([this, failure] {
            if (failure == "CacheFull" || failure == "Cancelled") { finish(failure); return; }
            const auto id = active;
            const auto epoch = decision;
            QTimer::singleShot(0, this, [this, id, epoch] {
                if (!active.isEmpty() && active == id && decision == epoch) nextTransfer();
            });
        });
    });
    transfer->start();
}

bool TransferQueue::finishAutomaticCapacityFailure(const Representation &rep)
{
    FitAssessment assessment;
    // Only a sized acquisition can disprove the reported streamed cap. A
    // failed write that still fits belongs to ordinary asset retry/backoff.
    if (assessment.fits(cache, rep, {}) && rep.bytes >= 0) return false;
    if (assessment.storageError) finish("StorageError");
    else if (assessment.diskNeeded) finish("DiskPressure", false, assessment.diskNeeded);
    else finish(readyCount() ? "CacheFull" : "CacheTooSmall", false, 0, assessment.managedCap);
    return true;
}

void TransferQueue::recordDownload(const QString &key)
{
    auto keys = current.value("downloadedKeys").toArray();
    if (keys.contains(key)) return;
    keys.append(key); current["downloadedKeys"] = keys;
    // The selected clip can change before the job ends. Keep the metadata
    // of each published clip alongside the publication receipt.
    auto clips = current.value("downloadedClips").toArray();
    clips.append(QJsonObject{{"title", current.value("assetTitle")}, {"sourceId", current.value("sourceId")},
        {"sourceName", current.value("sourceName")}});
    current["downloadedClips"] = clips;
    current["downloaded"] = keys.size();
}

void TransferQueue::recordSourceResult(const QString &sourceId, const QString &code, int httpStatus)
{
    qint64 sequence = 0;
    for (const auto &job : jobs())
        for (const auto &value : job.toObject().value("sourceResults").toObject())
            sequence = std::max(sequence, value.toObject().value("sequence").toInteger());
    QJsonObject outcome{{"code", code.isEmpty() ? QString("Success") : code}, {"checkedAt", clock()}, {"sequence", sequence + 1}};
    if (httpStatus > 0) outcome["httpStatus"] = httpStatus;
    auto results = current.value("sourceResults").toObject(); results[sourceId] = outcome; current["sourceResults"] = results;
    if (code.isEmpty()) {
        auto errors = current.value("errors").toObject(); errors.remove(sourceId); current["errors"] = errors;
    }
}

void TransferQueue::finish(const QString &error, bool reader, quint64 diskNeeded, const QList<ManagedCapBlocker> &managedCap)
{
    const bool automatic = current.value("kind") == "automatic";
    if ((error == "Cancelled" || error == "CacheFull" || error == "CacheTooSmall" || error == "DiskPressure"
            || error == "InvalidConfig" || error == "NoRemoteSources")
        && !abandonRotation()) {
        // Cleanup precedes a terminal receipt. Until the binding is durable,
        // observers see recovering rather than a completed job holding state.
        afterPersistence = [this, error, reader, diskNeeded, managedCap] { finish(error, reader, diskNeeded, managedCap); };
        publishState("error", "StorageError"); persistenceTimer.start(1000);
        return;
    }
    if (automatic && capacityReason(error)) rememberCapacity(error, reader, diskNeeded, managedCap);
    const bool deferred = error == "Paused" || error == "NoAllowedResolution" || error == policyReason || error == "PlaybackProtected" || error == "Backoff"
        || (automatic && capacityReason(error) && error != "DiskPressure");
    current["ready"] = readyCount(); current["errorCode"] = error;
    current["state"] = error.isEmpty() ? "succeeded" : error == "Cancelled" ? "cancelled" : deferred ? "deferred" : "failed";
    current["finishedAt"] = clock();
    save([this, error, deferred] {
        releaseActive();
        armCheck();
        publishState(error.isEmpty() ? "idle" : deferred ? "deferred" : "error", error);
        schedule();
        if (invalidated) evaluate(); // Apply edits received while the receipt was waiting for storage.
    });
}

bool TransferQueue::cancel(const QString &id)
{
    if (!active.isEmpty() && id == active) {
        invalidated = false; ++decision;
        current["cancelRequested"] = true;
        if (transfer) transfer->cancel();
        else if (manifest) { disconnect(manifest, nullptr, this, nullptr); delete manifest; manifest = nullptr; finish("Cancelled"); }
        else if (sizer) { disconnect(sizer, nullptr, this, nullptr); delete sizer; sizer = nullptr; finish("Cancelled"); }
        else finish("Cancelled");
        return true;
    }
    const auto record = job(id);
    if (record.isEmpty() || terminal(record)) return false;
    auto cancelled = record; cancelled["state"] = "cancelled"; cancelled["errorCode"] = "Cancelled"; cancelled["finishedAt"] = clock();
    if (!state.saveJob(id, cancelled)) return false;
    pending.removeAll(id); emit jobChanged(id); return true;
}
}
