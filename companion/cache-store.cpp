#include "cache-store.h"
#include "../common/clip-details.h"
#include "poster-format.h"
#include "../common/daylight-record.h"
#include <QBuffer>
#include <QFileInfo>
#include <QImageReader>
#include "cache-store.moc"
#include "../common/content-snapshot.h"

#include <QFile>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <fcntl.h>
#include <limits>
#include <poll.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <unistd.h>
#include <utility>

namespace Aerial {

quint64 allocatedBytes(quint64 bytes, quint64 unit)
{
    if (!bytes) return 0;
    const auto maximum = std::numeric_limits<quint64>::max();
    if (!unit) return maximum;
    const auto remainder = bytes % unit;
    const auto padding = remainder ? unit - remainder : 0;
    return padding > maximum - bytes ? maximum : bytes + padding;
}

namespace {
bool matches(const struct stat &st, const QJsonObject &entry)
{
    const auto identity = entry.value("identity").toObject();
    return st.st_size == entry.value("bytes").toInteger(-1)
        && qint64(st.st_ino) == identity.value("inode").toInteger(-1)
        && st.st_mtim.tv_sec == identity.value("seconds").toInteger(-1)
        && st.st_mtim.tv_nsec == identity.value("nanoseconds").toInteger(-1);
}

qsizetype entryOffset(const QJsonArray &entries, const QString &key)
{
    for (qsizetype i = 0; i < entries.size(); ++i)
        if (entries.at(i).toObject().value("key") == key) return i;
    return -1;
}
QJsonObject mediaEntry(const Representation &rep, const QJsonObject &probe, qint64 bytes,
                      const QJsonObject &identity, qint64 now)
{
    return {{"key", rep.key}, {"sourceId", rep.sourceId}, {"assetId", rep.assetId},
        {"path", "objects/" + rep.key + ".media"}, {"bytes", bytes}, {"height", rep.height}, {"variant", rep.variant},
        {"metadata", rep.metadata}, {"probe", probe}, {"completedAt", now}, {"identity", identity}};
}
QByteArray encoded(const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }

QByteArray transactionReceipt(const QString &operation, const QJsonObject &entry)
{
    return encoded({{"version", 1}, {"operation", operation}, {"entry", entry}});
}

// The three files that publish one list of entries.
struct IndexFiles { QString path; QByteArray index, commit, pointer; };
IndexFiles indexFiles(const QJsonArray &entries)
{
    const QJsonObject index{{"version", 1}, {"entries", entries}};
    const auto bytes = encoded(index);
    const auto hash = contentDigest(bytes);
    return {"generations/" + hash + ".json", bytes, encoded({{"version", 1}, {"generation", hash}, {"index", index}}),
        encoded({{"version", 1}, {"generation", hash}})};
}

quint64 saturatedSum(quint64 a, quint64 b) { return a + std::min(b, std::numeric_limits<quint64>::max() - a); }

WriteFit reserveAdmission(quint64 bytes, quint64 available, quint64 reserve, quint64 *diskNeeded = nullptr)
{
    const bool fits = available >= reserve && bytes <= available - reserve;
    if (diskNeeded) *diskNeeded = fits ? 0 : reserve + std::min(bytes, std::numeric_limits<quint64>::max() - reserve);
    return fits ? WriteFit::Fits : WriteFit::DiskPressure;
}

WriteFit reserveAdmission(quint64 demand, const SpaceInfo &space, quint64 reserve, quint64 *diskNeeded = nullptr)
{
    if (!space.valid) return WriteFit::StorageError;
    if (demand == std::numeric_limits<quint64>::max()) {
        if (diskNeeded) *diskNeeded = demand;
        return WriteFit::DiskPressure;
    }
    return reserveAdmission(demand, space.available, reserve, diskNeeded);
}

void recordPruneFailure(QJsonObject &result, WriteFit failure, quint64 diskNeeded)
{
    const bool pressure = failure == WriteFit::DiskPressure && diskNeeded;
    result["error"] = pressure ? "DiskPressure" : "StorageError";
    if (pressure) result["diskNeeded"] = double(diskNeeded);
    else result.remove("diskNeeded");
}

QJsonObject pruneRemoval(const QJsonObject &entry, qint64 bytes, const QString &posterPath)
{
    return {{"key", entry.value("key")}, {"name", entry.value("details").toObject().value("name").toString()},
        {"bytes", bytes}, {"posterPath", posterPath}};
}

void recordPruneRemoval(QJsonObject &result, const QJsonObject &report)
{
    result["removedBytes"] = result.value("removedBytes").toInteger() + report.value("bytes").toInteger();
    result["removedFiles"] = result.value("removedFiles").toInt() + 1;
    auto entries = result.value("removed").toArray();
    entries.append(report);
    result["removed"] = entries;
}

QJsonObject finalizePruneResult(const QJsonObject &result, EvictionBlock *block)
{
    if (block) {
        block->error = result.value("error").toString();
        if (block->error.isEmpty() && result.value("protected").toBool()) block->error = "PlaybackProtected";
        const auto needed = result.value("diskNeeded").toDouble();
        // JSON represents the saturated unsigned requirement as a number. Do
        // not convert its rounded 2^64 boundary back with an overflowing cast.
        block->diskNeeded = needed >= double(std::numeric_limits<quint64>::max())
            ? std::numeric_limits<quint64>::max() : quint64(std::max(0., needed));
    }
    return result;
}

bool generationPath(const QString &path)
{
    const auto hash = path.mid(12, 64);
    return contentKey(hash) && path == "generations/" + hash + ".json";
}

QString posterName(const QString &key) { return key + ".jpg"; }
QString posterTimeName(const QString &key) { return key + ".json"; }

void removeSidecar(const OwnedDirectory &directory, const QString &name)
{
    struct stat identity{};
    if (directory.identity(name, identity)) directory.remove(name, identity);
}

bool validJpeg(const QByteArray &bytes, qsizetype maximumBytes, int maximumExtent, bool exactExtent)
{
    if (bytes.size() < 4 || bytes.size() > maximumBytes || !bytes.startsWith("\xff\xd8") || !bytes.endsWith("\xff\xd9")) return false;
    QBuffer device;
    device.setData(bytes);
    device.open(QIODevice::ReadOnly);
    QImageReader reader(&device, "jpeg");
    reader.setAutoDetectImageFormat(false);
    const auto size = reader.size();
    const auto extent = std::max(size.width(), size.height());
    if (size.isEmpty() || extent > maximumExtent || (exactExtent && extent != maximumExtent)) return false;
    return !reader.read().isNull();
}

bool ledgerIdentity(const struct stat &a, const struct stat &b)
{
    return OwnedDirectory::same(a, b) && a.st_nlink == b.st_nlink && a.st_mode == b.st_mode
        && a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

bool hasNoFiles(const OwnedDirectory &directory)
{
    auto scan = directory.scan();
    OwnedDirectory::Scan::Result result;
    do { result = scan->advance(128, [](const QString &, const struct stat &) { return false; }); }
    while (result == OwnedDirectory::Scan::Result::More);
    return result == OwnedDirectory::Scan::Result::Done;
}
}

CacheStore::CacheStore(const QString &root, std::optional<quint64> initialMaximum,
                      std::function<void(const QString &)> observer, Bootstrap bootstrap)
    : directory(root, true), bootstrap(bootstrap), maintenance(this), transactionObserver(std::move(observer))
{
    if (initialMaximum) cap = *initialMaximum;
    maintenance.setObjectName("cacheMaintenance");
    maintenance.setInterval(std::chrono::minutes(30));
    scanStep.setSingleShot(true);
    connect(&scanStep, &QTimer::timeout, this, &CacheStore::runScanBatch);
    appendCheckTimer.setSingleShot(true);
    appendCheckTimer.setTimerType(Qt::PreciseTimer);
    connect(&appendCheckTimer, &QTimer::timeout, this, &CacheStore::finishAppendChecks);
    connect(&maintenance, &QTimer::timeout, this, &CacheStore::requestMaintenance);
    if (!directory.valid()) return;
    const auto ownership = metadata("ownership.json");
    if (ownership.value("format").toString() != "aerial-lock-managed-v1") {
        // Do not silently adopt an existing directory containing user files.
        const QByteArray marker("{\"format\":\"aerial-lock-managed-v1\"}");
        if ((initialMaximum && quint64(marker.size()) > cap)
            || !hasNoFiles(directory)
            || !directory.replace("ownership.json", marker)) return;
    }
    writer = directory.open("owner.lock", O_RDWR | O_CREAT);
    if (writer < 0 || flock(writer, LOCK_EX | LOCK_NB)) return;
    writerOwned = true;
    const int playback = directory.open("playback.lock", O_RDWR | O_CREAT);
    if (playback < 0) return;
    close(playback);
    recover();
}

bool CacheStore::recover()
{
    if (!writerOwned || !directory.attached() || !partialPaths.isEmpty()) return false;
    scan.reset();
    scanStep.stop();
    notifier.reset();
    recovering = true;
    usageKnown = false;
    const auto finish = qScopeGuard([this] { recovering = false; refreshVerifiedEntries(); });
    owned = false;
    completed = {};
    detailsCatalogues.clear();
    detailsDirty = true;
    // The durable commit pointer precedes the public pointer. It is the recovery
    // authority, never a directory scan or a filename claiming to be complete.
    struct stat commitStat{};
    const bool hasCommit = directory.identity("committed.json", commitStat);
    const auto commit = metadata("committed.json");
    if (hasCommit && (commit.value("version").toInt() != 1 || !contentKey(commit.value("generation").toString()))) return false;
    if (hasCommit) {
        const auto index = commit.value("index").toObject();
        const auto bytes = QJsonDocument(index).toJson(QJsonDocument::Compact);
        if (index.value("version").toInt() != 1 || !index.value("entries").isArray()
            || contentDigest(bytes) != commit.value("generation")) return false;
        const auto relative = "generations/" + commit.value("generation").toString() + ".json";
        if (directory.read(relative, 8 * 1024 * 1024) != bytes && !replaceFile(relative, bytes, true)) return false;
    }
    {
        const ContentSnapshot snapshot(directory.path(), hasCommit ? std::optional<QString>(commit.value("generation").toString()) : std::nullopt);
        if (snapshot.valid()) {
            for (const auto &value : snapshot.entries()) {
                auto item = value.toObject();
                item["path"] = "objects/" + item.value("key").toString() + ".media";
                completed.append(item);
            }
        } else {
            // Without a validated receipt an existing corrupt index is not an
            // empty cache and must never be inferred from media filenames.
            struct stat st{};
            if (hasCommit || directory.identity("current.json", st)) return false;
        }
    }
    owned = true;
    const auto cacheRoot = QFileInfo(directory.path()).absolutePath();
    thumbnails = std::make_unique<OwnedDirectory>(cacheRoot + "/posters", true);
    stills = std::make_unique<OwnedDirectory>(cacheRoot + "/stills", true);
    daylight = std::make_unique<OwnedDirectory>(cacheRoot + "/daylight", true);
    pending = metadata("pending.json");
    struct stat pendingStat{};
    if ((pending.isEmpty() && directory.identity("pending.json", pendingStat)) || !recoverTransaction()) { owned = false; return false; }
    const QJsonObject pointer{{"version", 1}, {"generation", commit.value("generation")}};
    if (hasCommit && metadata("current.json") != pointer) {
        // Existing verified data may be above a newly lowered cap. Repair only
        // its small pointer; real usage remains visible and acquisition stops.
        if (!replaceFile("current.json", encoded(pointer), true)) owned = false;
    }
    if (!owned) return false;
    for (const auto *relative : {"partials", "objects", "generations", "manifests"}) {
        if (!directory.ensureDirectory(relative)) { owned = false; return false; }
    }
    reconcileSidecars();
    maintenance.start();
    beginScan();
    if (bootstrap == Bootstrap::Immediate) while (scan) runScanBatch();
    return owned;
}

CacheStore::~CacheStore()
{
    notifier.reset();
    if (changes >= 0) close(changes);
    if (writer >= 0) close(writer);
}

bool CacheStore::Ledger::set(const QString &relative, const struct stat *st)
{
    const auto previous = files.constFind(relative);
    const quint64 old = previous == files.cend() ? 0 : previous->st_size;
    if (st && (st->st_size < 0 || quint64(st->st_size) > std::numeric_limits<quint64>::max() - (bytes - old))) return false;
    const quint64 size = st ? st->st_size : 0;
    bytes = bytes - old + size;
    if (relative.startsWith("partials/")) partial = partial - old + size;
    if (relative.startsWith("manifests/")) manifests = manifests - old + size;
    if (st) {
        files.insert(relative, *st);
        if (generationPath(relative)) generations.insert(relative);
    } else {
        files.remove(relative);
        generations.remove(relative);
    }
    return true;
}

void CacheStore::requestMaintenance()
{
    maintenanceDue = true;
    emit maintenanceRequested();
}

bool CacheStore::maintainWhenIdle()
{
    if (std::exchange(maintenanceDue, false)) invalidateUsage();
    return scan || scanStep.isActive();
}

void CacheStore::refreshVerifiedEntries()
{
    QJsonArray current;
    if (owned && directory.attached()) {
        for (const auto &value : completed) {
            const auto entry = value.toObject();
            struct stat st{};
            if (directory.identity(entry.value("path").toString(), st) && matches(st, entry)) current.append(entry);
        }
    }
    if (current == verified) return;
    verified = std::move(current);
    // May be called inside a mutator. Publish after it has unwound.
    QMetaObject::invokeMethod(this, &CacheStore::verifiedEntriesChanged, Qt::QueuedConnection);
}

void CacheStore::invalidateUsage()
{
    appendCheckTimer.stop();
    appendAvailable.reset();
    if (usageKnown) {
        usageKnown = false;
        if (notifier) notifier->setEnabled(false);
        refreshVerifiedEntries();
        QMetaObject::invokeMethod(this, &CacheStore::usageValidityChanged, Qt::QueuedConnection);
    }
    if (owned && !scan && !scanStep.isActive()) scanStep.start(0);
}

bool CacheStore::beginScan()
{
    if (scan || !owned || !directory.attached()) return false;
    notifier.reset();
    if (changes >= 0) close(changes);
    changes = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    watches.clear();
    rebuilding = {};
    if (changes < 0) {
        scanStep.start(scanRetryMs);
        scanRetryMs = std::min(scanRetryMs * 2, 30000);
        return false;
    }
    scanRetryMs = 100;
    scan = directory.scan([this](const QString &prefix, int fd) { return watchDirectory(prefix, fd); });
    scanStep.start(0);
    return true;
}

bool CacheStore::watchDirectory(const QString &prefix, int fd)
{
    const auto proc = "/proc/self/fd/" + QByteArray::number(fd);
    const auto mask = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_MODIFY
        | IN_DELETE_SELF | IN_MOVE_SELF | IN_ATTRIB | IN_ONLYDIR;
    const int watch = inotify_add_watch(changes, proc.constData(), mask);
    if (watch < 0 || watches.contains(watch)) return false;
    watches.insert(watch, prefix);
    return true;
}

void CacheStore::runScanBatch()
{
    if (!scan) {
        if (!beginScan()) QMetaObject::invokeMethod(this, &CacheStore::usageValidityChanged, Qt::QueuedConnection);
        return;
    }
    const auto result = scan->advance(128, [this](const QString &relative, const struct stat &st) { return rebuilding.set(relative, &st); });
    if (result == OwnedDirectory::Scan::Result::More) { scanStep.start(0); return; }
    scan.reset();
    scanStep.stop();
    struct pollfd pending{changes, POLLIN, 0};
    if (poll(&pending, 1, 0) != 0) { scanStep.start(0); return; }
    notifier = std::make_unique<QSocketNotifier>(changes, QSocketNotifier::Read);
    connect(notifier.get(), &QSocketNotifier::activated, this, &CacheStore::onDirectoryEvents);
    if (result == OwnedDirectory::Scan::Result::Done && directory.attached()
        && metadata("ownership.json").value("format") == "aerial-lock-managed-v1") {
        ledger = std::move(rebuilding);
        usageKnown = true;
    }
    refreshVerifiedEntries();
    QMetaObject::invokeMethod(this, &CacheStore::usageValidityChanged, Qt::QueuedConnection);
}

void CacheStore::onDirectoryEvents()
{
    if (usageKnown) checkChanges();
    else {
        notifier->setEnabled(false);
        invalidateUsage();
    }
}

bool CacheStore::validateEvent(const QString &relative) const
{
    struct stat st{};
    const auto entry = directory.inspect(relative, st);
    const auto expected = ledger.files.constFind(relative);
    return expected == ledger.files.cend() ? entry == OwnedDirectory::Entry::Absent
        : entry == OwnedDirectory::Entry::File && ledgerIdentity(*expected, st);
}

bool CacheStore::checkChanges()
{
    if (!owned || !usageKnown) return false;
    // Moving an ancestor does not deliver IN_MOVE_SELF for the watched root.
    if (!directory.attached()) { invalidateUsage(); return false; }
    alignas(struct inotify_event) char events[4096];
    const auto count = read(changes, events, sizeof(events));
    if (count < 0 && errno == EAGAIN) return true;
    bool verified = count > 0;
    QSet<QString> changed;
    for (ssize_t offset = 0; verified && offset < count;) {
        const auto *event = reinterpret_cast<const struct inotify_event *>(events + offset);
        offset += sizeof(*event) + event->len;
        const auto watch = watches.constFind(event->wd);
        if (event->mask & (IN_Q_OVERFLOW | IN_IGNORED | IN_ISDIR) || !event->len || watch == watches.cend()) verified = false;
        else {
            const QByteArray name(event->name);
            const auto decoded = QFile::decodeName(name);
            if (QFile::encodeName(decoded) != name) verified = false;
            else changed.insert(*watch + decoded);
        }
    }
    if (verified) for (const auto &relative : changed) if (!validateEvent(relative)) { verified = false; break; }
    struct pollfd pending{changes, POLLIN, 0};
    if (verified && poll(&pending, 1, 0) == 0) return true;
    invalidateUsage();
    return false;
}

bool CacheStore::checkFile(const QString &relative)
{
    if (recovering) return true;
    if (!checkChanges()) return false;
    if (validateEvent(relative)) return true;
    invalidateUsage();
    return false;
}

bool CacheStore::updateFile(const QString &relative)
{
    if (recovering) return true;
    appendAvailable.reset();
    struct stat st{};
    const auto entry = directory.inspect(relative, st);
    if (entry != OwnedDirectory::Entry::Unsafe && ledger.set(relative, entry == OwnedDirectory::Entry::File ? &st : nullptr)) return true;
    invalidateUsage();
    return false;
}

bool CacheStore::replaceFile(const QString &relative, const QByteArray &bytes, bool bypassCap,
    WriteFit *failure, quint64 *diskNeeded, quint64 followingBytes)
{
    if (failure) *failure = WriteFit::StorageError;
    if (diskNeeded) *diskNeeded = 0;
    if (!checkFile(relative)) return false;
    if (!recovering) {
        const auto space = directory.spaceInfo();
        const auto managed = bypassCap ? WriteFit::Fits : managedWriteFit(quint64(bytes.size()) + followingBytes, false, usage());
        // The old file still occupies space while the complete temp file is written.
        const auto demand = allocatedBytes(bytes.size(), space.unit);
        const auto followingDemand = allocatedBytes(followingBytes, space.unit);
        const auto transactionDemand = demand + std::min(followingDemand, std::numeric_limits<quint64>::max() - demand);
        const auto fit = managed == WriteFit::Fits
            ? reserveAdmission(transactionDemand, space, freeReserve, diskNeeded) : managed;
        if (fit != WriteFit::Fits) {
            if (failure) *failure = fit;
            return false;
        }
    }
    if (!replaceAdmittedFile(relative, bytes)) return false;
    if (failure) *failure = WriteFit::Fits;
    return true;
}

bool CacheStore::replaceAdmittedFile(const QString &relative, const QByteArray &bytes)
{
    if (directory.replace(relative, bytes)) return updateFile(relative);
    if (directory.lastMutation() == OwnedDirectory::Mutation::Unsynchronized) { invalidateUsage(); owned = false; }
    return false;
}

const OwnedDirectory *CacheStore::sidecarDirectory(Sidecar destination) const
{
    switch (destination) {
    case Sidecar::Thumbnails: return thumbnails.get();
    case Sidecar::Stills: return stills.get();
    case Sidecar::Daylight: return daylight.get();
    }
    return nullptr;
}

WriteFit CacheStore::replaceSidecar(Sidecar destination, const QString &relative, const QByteArray &bytes,
                                    SidecarAttempt &attempt) const
{
    const auto *directory = sidecarDirectory(destination);
    const auto space = directory ? directory->spaceInfo() : SpaceInfo{};
    const auto demand = allocatedBytes(bytes.size(), space.unit);
    const auto fit = reserveAdmission(demand, space, freeReserve);
    if (fit == WriteFit::DiskPressure) {
        attempt.blocked.append({destination, demand});
        return fit;
    }
    if (fit == WriteFit::Fits && directory->replace(relative, bytes)) return WriteFit::Fits;
    attempt.failed = true;
    return WriteFit::StorageError;
}

bool CacheStore::renameFile(const QString &from, const QString &to)
{
    if (!checkFile(from) || !checkFile(to)) return false;
    const auto expected = ledger.files.constFind(from);
    if (!recovering && expected == ledger.files.cend()) return false;
    if (directory.rename(from, to, recovering ? nullptr : &*expected)) return updateFile(from) && updateFile(to);
    if (directory.lastMutation() == OwnedDirectory::Mutation::Unsynchronized) { invalidateUsage(); owned = false; }
    return false;
}

void CacheStore::observe(const QString &step) const
{
    if (transactionObserver) transactionObserver(step);
}

bool CacheStore::prepareTransaction(const QString &operation, const QJsonObject &entry, bool reclamation, WriteFit *failure)
{
    if (!pending.isEmpty()) return false;
    if (!replaceFile("pending.json", transactionReceipt(operation, entry), reclamation, failure)) return false;
    observe("prepared");
    return true;
}

// The free space a transaction needs from its start. A refused one is rolled
// back, so the space that only its failed write needed is already there. An old
// index that could be used again counts too: a cleanup can remove it first.
// Zero if the disk cannot be asked: a guess could block the retry for good.
quint64 CacheStore::transactionSpace(const QString &operation, const QJsonObject &entry, const QJsonArray &entries) const
{
    const auto space = directory.spaceInfo();
    if (!space.valid) return 0;
    const auto unit = space.unit;
    const auto files = indexFiles(entries);
    auto needed = saturatedSum(freeReserve, allocatedBytes(transactionReceipt(operation, entry).size(), unit));
    for (const auto &bytes : {files.index, files.commit, files.pointer}) needed = saturatedSum(needed, allocatedBytes(bytes.size(), unit));
    return needed;
}

bool CacheStore::recoverTransaction(QJsonObject *pruneResult)
{
    if (pending.isEmpty()) return true;
    const auto entry = pending.value("entry").toObject();
    const auto key = entry.value("key").toString(), operation = pending.value("operation").toString();
    const auto object = "objects/" + key + ".media", partial = "partials/" + key + ".part";
    if (pending.value("version").toInt() != 1 || !contentKey(key) || entry.value("path") != object
        || !entry.value("probe").toObject().value("initialFrameDecoded").toBool()
        || (operation != "publish" && operation != "remove")) return false;
    struct stat st{};
    const bool committed = containsReceipt(key);
    if (operation == "publish" && !committed && directory.identity(object, st)) {
        // The rename happened but the commit did not. Retain verified bytes as
        // a resumable partial instead of promoting an uncommitted filename.
        if (!matches(st, entry) || !renameFile(object, partial)) return false;
    }
    if (operation == "publish" && committed) removeFile("partials/" + key + ".json");
    if (operation == "remove" && !committed) {
        const int lock = directory.open("playback.lock", O_RDWR);
        if (lock < 0) return false;
        const auto closeLock = qScopeGuard([lock] { close(lock); });
        // A surviving reader may still reopen this old generation. Leave its
        // receipt/bytes counted and inhibit growth until maintenance can retry.
        if (flock(lock, LOCK_EX | LOCK_NB) != 0) return errno == EWOULDBLOCK;
        const auto identity = directory.inspect(object, st);
        if (identity == OwnedDirectory::Entry::Unsafe) return false;
        if (identity == OwnedDirectory::Entry::File) {
            if (!matches(st, entry)) return false;
            const auto report = pruneRemoval(entry, st.st_size, posterFile(key));
            bool unlinked = false;
            const bool durable = removeFile(object, &unlinked);
            if (pruneResult && unlinked) recordPruneRemoval(*pruneResult, report);
            if (!durable) return false;
        }
        removeSidecars(key); // Disposable metadata never holds the video transaction open.
    }
    // A previous unlink may have happened without its directory sync. Before
    // retiring that receipt, make even an already-absent name durable.
    if (operation == "remove" && !committed && !directory.synchronizeParent(object)) return false;
    if (!removeFile("pending.json")) return false;
    pending = {};
    return true;
}

CacheUsage CacheStore::usage() const
{
    return {ledger.bytes, ledger.partial, remaining, owned && usageKnown, ledger.manifests};
}

WriteFit CacheStore::writeFit(quint64 bytes, bool useReservation)
{
    if (!checkChanges()) return WriteFit::StorageError;
    return writeFit(bytes, useReservation, usage(), directory.available());
}

WriteFit CacheStore::writeFit(quint64 bytes, bool useReservation, const CacheUsage &used, quint64 available) const
{
    const auto managed = managedWriteFit(bytes, useReservation, used);
    if (managed != WriteFit::Fits) return managed;
    return reserveAdmission(bytes, available, freeReserve);
}

WriteFit CacheStore::managedWriteFit(quint64 bytes, bool useReservation, const CacheUsage &used) const
{
    if (!owned || !used.safe || !pending.isEmpty()) return WriteFit::StorageError;
    const auto promised = useReservation ? std::max(remaining, bytes) : remaining;
    if (!cap || used.bytes > cap || promised > cap - used.bytes || (!useReservation && bytes > cap - used.bytes - promised))
        return WriteFit::ManagedCap;
    return WriteFit::Fits;
}

bool CacheStore::reserve(quint64 bytes)
{
    const auto previous = remaining;
    remaining = 0;
    if (!canWrite(bytes)) { remaining = previous; return false; }
    remaining = bytes;
    return true;
}

std::optional<bool> CacheStore::playbackBlocked() const
{
    const int lock = directory.open("playback.lock", O_RDWR);
    if (lock < 0) return std::nullopt;
    const bool exclusive = flock(lock, LOCK_EX | LOCK_NB) == 0;
    const int error = errno;
    close(lock);
    if (exclusive) return false;
    if (error == EWOULDBLOCK) return true;
    return std::nullopt;
}

WriteFit CacheStore::acquisitionFit(const Representation &rep, const QString &evict, quint64 *diskNeeded)
{
    // Unknown-length downloads can use ordinary streamed enforcement, but are
    // not evidence that deleting a verified clip will make a replacement fit.
    if (!checkChanges()) return WriteFit::StorageError;
    if (containsReceipt(rep.key) && !contains(rep.key)
        && !objectAbsent("objects/" + rep.key + ".media")) return WriteFit::StorageError;
    auto used = usage();
    auto available = directory.available();
    const auto initialAvailable = available;
    const auto fit = [&](quint64 bytes) {
        const auto result = writeFit(bytes, false, used, available);
        if (result == WriteFit::DiskPressure && diskNeeded) {
            const auto missing = freeReserve - std::min(available, freeReserve);
            const auto headroom = available - std::min(available, freeReserve);
            const auto maximum = std::numeric_limits<quint64>::max();
            const auto deficit = bytes - std::min(bytes, headroom);
            const auto base = initialAvailable + std::min(maximum - initialAvailable, missing);
            *diskNeeded = base + std::min(maximum - base, deficit);
        }
        return result;
    };
    if (rep.bytes < 0) return evict.isEmpty() ? fit(1) : WriteFit::ManagedCap;
    auto inventory = completed;
    if (!evict.isEmpty()) {
        if (!owned || !used.safe || !pending.isEmpty()) return WriteFit::StorageError;
        if (rep.key == evict) return WriteFit::ManagedCap;
        const auto victim = entryOffset(inventory, evict);
        if (victim < 0) return WriteFit::ManagedCap;
        const auto entry = inventory[victim].toObject();
        const auto usable = [this](const QJsonValue &value) {
            return !playbackSources || playbackSources->contains(value.toObject().value("sourceId").toString());
        };
        if (!contains(evict)) return WriteFit::StorageError;
        if (usable(entry) && std::count_if(verified.begin(), verified.end(), usable) <= 1) return WriteFit::ManagedCap;
        struct stat file{};
        if (!directory.identity(entry.value("path").toString(), file) || !matches(file, entry)) return WriteFit::StorageError;
        quint64 removed = file.st_size;
        inventory.removeAt(victim);
        // prune replaces the commit/pointer, creates one generation and removes
        // all old generations under its exclusive playback lock. Project those
        // exact bytes, retaining every partial/manifest/unknown managed file.
        for (const auto &path : ledger.generations) removed += ledger.files.value(path).st_size;
        for (const auto *path : {"committed.json", "current.json"}) removed += ledger.files.value(path).st_size;
        const QJsonObject index{{"version", 1}, {"entries", inventory}};
        const auto bytes = encoded(index);
        const auto hash = contentDigest(bytes);
        const quint64 added = bytes.size() + encoded({{"version", 1}, {"generation", hash}, {"index", index}}).size()
            + encoded({{"version", 1}, {"generation", hash}}).size();
        if (removed > used.bytes || added > std::numeric_limits<quint64>::max() - (used.bytes - removed)) return WriteFit::StorageError;
        used.bytes = used.bytes - removed + added;
        // Disk-free projection never wraps, even on a saturated filesystem API.
        available = available > std::numeric_limits<quint64>::max() - removed ? std::numeric_limits<quint64>::max() : available + removed;
        if (available < added) {
            if (diskNeeded) *diskNeeded = initialAvailable + (added - available);
            return WriteFit::DiskPressure;
        }
        available -= added;
    }
    struct stat partial{};
    const auto saved = metadata("partials/" + rep.key + ".json");
    quint64 received = 0;
    const auto checkpoint = saved.value("received").toInteger(-1);
    if (directory.identity("partials/" + rep.key + ".part", partial) && checkpoint >= 0 && checkpoint <= partial.st_size
        && saved.value("key") == rep.key && saved.value("url") == rep.url.toString(QUrl::FullyEncoded)
        && saved.value("total").toInteger(-1) == rep.bytes && !saved.value("validator").toString().isEmpty()
        && SourceResolver::remoteUrl(QUrl(saved.value("effectiveUrl").toString()))) received = quint64(checkpoint);
    // Use the same entry encoding as publication, with bounded probe/identity
    // headroom. Metadata exists in the transaction, generation and new commit,
    // not just once. Existing resume files remain counted in actual usage.
    const auto maximum = std::numeric_limits<qint64>::max();
    auto entry = mediaEntry(rep, {{"initialFrameDecoded", true}, {"budget", QString(4096, 'x')}}, rep.bytes,
        {{"inode", maximum}, {"seconds", maximum}, {"nanoseconds", maximum}}, maximum);
    entry["fileName"] = rep.url.fileName();
    entry["details"] = clipDetails(entry);
    entry["poster"] = "posters/" + posterName(rep.key);
    inventory.append(entry);
    const QJsonObject index{{"version", 1}, {"entries", inventory}};
    const auto bytes = encoded(index);
    if (bytes.size() > 8 * 1024 * 1024) return WriteFit::StorageError;
    const auto hash = contentDigest(bytes);
    const quint64 overhead = encoded({{"version", 1}, {"operation", "publish"}, {"entry", entry}}).size()
        + bytes.size() + encoded({{"version", 1}, {"generation", hash}, {"index", index}}).size()
        + encoded({{"version", 1}, {"generation", hash}}).size()
        + 2 * (2 * rep.url.toEncoded().size() + 2048);
    const auto remainingBytes = quint64(rep.bytes) - std::min(quint64(rep.bytes), received);
    if (remainingBytes > std::numeric_limits<quint64>::max() - overhead) return WriteFit::ManagedCap;
    return fit(remainingBytes + overhead);
}

bool CacheStore::writeMetadata(const QString &relative, const QJsonObject &object, WriteFit *failure, quint64 *diskNeeded)
{
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    // Count the old and replacement bytes while atomic replacement is staged.
    if (bytes.size() > SourceResolver::maximumManifest) { if (failure) *failure = WriteFit::StorageError; return false; }
    if (!replaceFile(relative, bytes, false, failure, diskNeeded)) return false;
    if (relative.startsWith("manifests/")) {
        detailsCatalogues.clear();
        detailsDirty = true;
    }
    return true;
}

QJsonObject CacheStore::metadata(const QString &relative) const
{
    return QJsonDocument::fromJson(directory.read(relative, SourceResolver::maximumManifest)).object();
}

void CacheStore::setDetailsConfig(const QString &language, const QJsonArray &sources)
{
    QHash<QString, QJsonObject> remote;
    for (const auto &value : sources) {
        const auto source = value.toObject();
        if (source.value("type") == "apple" || source.value("type") == "community")
            remote.insert(source.value("id").toString(), source);
    }
    const auto sourcesChanged = !detailsSourcesConfigured || detailsSources != remote;
    if (detailsLanguage == language && !sourcesChanged) return;
    if (sourcesChanged) detailsCatalogues.clear();
    detailsSourcesConfigured = true;
    detailsLanguage = language;
    detailsSources = std::move(remote);
    detailsDirty = true;
    if (sourcesChanged) reconcileSidecars();
}

const CacheStore::DetailsCatalogue &CacheStore::detailsCatalogue(const QString &sourceId)
{
    const auto cached = detailsCatalogues.constFind(sourceId);
    if (cached != detailsCatalogues.cend()) return cached.value();
    const auto source = detailsSources.value(sourceId);
    DetailsCatalogue catalogue;
    if (!source.isEmpty()) {
        const auto record = metadata(SourceResolver::recordPath(sourceId));
        if (record.value("signature") == SourceResolver::recordSignature(source)) {
            catalogue.strings = record.value("strings").toObject();
            catalogue.categoryNames = record.value("categoryNames").toObject();
            const auto representations = record.value("representations").toArray();
            for (const auto &value : representations) {
                const auto rep = value.toObject();
                if (rep.value("sourceId") == sourceId)
                    catalogue.representations.insert(rep.value("key").toString(), rep);
            }
        }
    }
    return detailsCatalogues.insert(sourceId, std::move(catalogue)).value();
}

QJsonObject CacheStore::clipDetails(const QJsonObject &entry)
{
    const auto sourceId = entry.value("sourceId").toString();
    const auto source = detailsSources.value(sourceId);
    const auto prior = entry.value("details").toObject();
    if (source.isEmpty() && !prior.isEmpty()) return prior;
    const auto &catalogue = detailsCatalogue(sourceId);
    const auto rep = catalogue.representations.value(entry.value("key").toString());
    const auto metadata = rep.isEmpty() ? entry.value("metadata").toObject() : rep.value("metadata").toObject();
    const auto locale = matchLocale(catalogue.strings.keys(), detailsLanguage);
    auto basename = entry.value("fileName").toString();
    if (basename.isEmpty()) basename = QUrl(rep.value("url").toString()).fileName();
    if (basename.isEmpty()) basename = entry.value("path").toString().section('/', -1);
    const bool prose = source.value("type") == "community" && catalogue.strings.isEmpty();
    auto category = resolveCategory(metadata, catalogue.strings, locale, catalogue.categoryNames);
    if (rep.isEmpty() && category.isEmpty()) category = prior.value("category").toString();
    return {{"name", resolveName(metadata, catalogue.strings, locale, basename)},
            {"captions", resolveCaptions(metadata, catalogue.strings, locale, prose)},
            {"sourceName", source.value("name").toString()},
            {"category", category}};
}

bool CacheStore::publishDetails()
{
    if (!detailsDirty) return true;
    if (!owned || !pending.isEmpty() || !usage().safe) return false;
    auto next = completed;
    for (qsizetype i = 0; i < next.size(); ++i) {
        auto entry = next.at(i).toObject();
        entry["details"] = clipDetails(entry);
        next[i] = entry;
    }
    if (next != completed) {
        std::swap(completed, next);
        if (!persistIndex()) {
            if (indexCommitted || !owned) owned = false;
            else std::swap(completed, next);
            return false;
        }
        refreshVerifiedEntries();
    }
    detailsDirty = false;
    return true;
}

bool CacheStore::contains(const QString &key) const
{
    return entryOffset(verified, key) >= 0;
}

bool CacheStore::containsReceipt(const QString &key) const
{
    return entryOffset(completed, key) >= 0;
}

bool CacheStore::objectAbsent(const QString &relative) const
{
    struct stat st{};
    return !ledger.files.contains(relative) && directory.inspect(relative, st) == OwnedDirectory::Entry::Absent;
}

bool CacheStore::retireMissingReceipt(const QString &key)
{
    const auto index = entryOffset(completed, key);
    if (index < 0) return true;
    const auto entry = completed.at(index).toObject();
    const auto relative = entry.value("path").toString();
    if (!checkChanges() || !objectAbsent(relative) || !directory.synchronizeParent(relative) || !objectAbsent(relative)) return false;
    // The media is already gone; only retire the receipt. Old generations
    // remain untouched, and the normal no-replace publication still applies.
    if (!prepareTransaction("remove", entry, true)) return false;
    completed.removeAt(index);
    if (persistIndex(true)) {
        removeSidecars(key);
        if (removeFile("pending.json")) return true;
        if (owned) pending = metadata("pending.json");
        return false;
    }
    if (indexCommitted || !owned) owned = false;
    else {
        completed.insert(index, entry);
        if (!removeFile("pending.json")) owned = false;
    }
    return false;
}

int CacheStore::openPartial(const QString &key, bool truncate)
{
    if (!owned || !pending.isEmpty() || !contentKey(key)) return -1;
    if (!retireMissingReceipt(key)) return -1;
    const auto path = "partials/" + key + ".part";
    if (!checkFile(path)) return -1;
    const int fd = directory.open(path, O_RDWR | O_CREAT | O_APPEND);
    if (fd < 0) return -1;
    partialPaths.insert(fd, path);
    if (!updateFile(path) || (truncate && !truncatePartial(fd, 0))) { closePartial(fd); return -1; }
    return fd;
}

void CacheStore::closePartial(int fd)
{
    partialPaths.remove(fd);
    close(fd);
    if (partialPaths.isEmpty() && appendCheckTimer.isActive()) finishAppendChecks();
}

QString CacheStore::checkPartial(int fd)
{
    const auto path = partialPaths.value(fd);
    if (path.isEmpty() || !checkFile(path)) return {};
    struct stat st{};
    const auto expected = ledger.files.constFind(path);
    if (expected != ledger.files.cend() && !fstat(fd, &st) && ledgerIdentity(*expected, st)) return path;
    invalidateUsage();
    return {};
}

bool CacheStore::truncatePartial(int fd, qint64 size)
{
    const auto path = checkPartial(fd);
    if (path.isEmpty() || size < 0 || size > ledger.files.value(path).st_size || ftruncate(fd, size)) return false;
    return updateFile(path);
}

int CacheStore::openForProbe(const QString &key) const
{
    return contentKey(key) ? directory.open("partials/" + key + ".part", O_RDONLY) : -1;
}

bool CacheStore::append(int fd, const QByteArray &chunk)
{
    const auto path = partialPaths.value(fd);
    if (path.isEmpty() || !allowAppend(chunk.size())) return false;
    const auto expected = ledger.files.constFind(path);
    struct stat before{};
    // The descriptor still has to be our unmodified inode on every write.
    // In particular, a new hard link must not get a 200 ms grace period.
    if (expected == ledger.files.cend() || fstat(fd, &before) || !ledgerIdentity(*expected, before)) {
        invalidateUsage(); return false;
    }
    const auto count = ::write(fd, chunk.constData(), chunk.size());
    // Partial disk writes are real usage even when ENOSPC interrupts a chunk.
    if (count > 0 && !accountAppend(fd, path, before, count)) return false;
    if (count != chunk.size()) appendAvailable.reset();
    return count == chunk.size();
}

bool CacheStore::allowAppend(quint64 bytes)
{
    if (managedWriteFit(bytes, true, usage()) != WriteFit::Fits) return false;
    const auto fits = [this, bytes](quint64 available) {
        return available >= freeReserve && bytes <= available - freeReserve;
    };
    if (appendAvailable && fits(*appendAvailable)) return true;
    if (!checkChanges()) return false;
    appendAvailable = directory.available();
    if (!fits(*appendAvailable)) { appendAvailable.reset(); return false; }
    if (!appendCheckTimer.isActive()) {
        notifier->setEnabled(false);
        appendCheckTimer.start(200);
    }
    return true;
}

void CacheStore::finishAppendChecks()
{
    appendCheckTimer.stop();
    appendAvailable.reset();
    // Validate at the end of the window even if the body has stalled, then
    // return to observing external events until another write starts a batch.
    if (checkChanges()) notifier->setEnabled(true);
}

bool CacheStore::accountAppend(int fd, const QString &path, const struct stat &before, quint64 written)
{
    remaining -= std::min(remaining, written);
    *appendAvailable -= written;
    struct stat after{};
    if (!fstat(fd, &after) && after.st_dev == before.st_dev && after.st_ino == before.st_ino
        && after.st_uid == before.st_uid && after.st_mode == before.st_mode && after.st_nlink == before.st_nlink
        && after.st_size >= before.st_size && quint64(after.st_size - before.st_size) == written
        && ledger.set(path, &after)) return true;
    invalidateUsage();
    return false;
}

bool CacheStore::removeFile(const QString &relative, bool *unlinked)
{
    if (unlinked) *unlinked = false;
    if (!checkFile(relative)) return false;
    struct stat st{};
    if (recovering) {
        if (!directory.identity(relative, st)) return false;
    } else {
        const auto expected = ledger.files.constFind(relative);
        if (expected == ledger.files.cend()) return false;
        st = *expected;
    }
    const bool removed = directory.remove(relative, st);
    if (unlinked) *unlinked = directory.lastMutation() != OwnedDirectory::Mutation::NotApplied;
    if (!removed && directory.lastMutation() == OwnedDirectory::Mutation::Unsynchronized) { invalidateUsage(); owned = false; }
    return removed && updateFile(relative);
}

void CacheStore::removeSidecars(const QString &key)
{
    if (!contentKey(key)) return;
    attemptedBackfill.remove(key);
    reserveBlockedBackfill.remove(key);
    if (thumbnails) {
        removeSidecar(*thumbnails, posterName(key));
        removeSidecar(*thumbnails, posterTimeName(key));
    }
    if (stills) {
        removeSidecar(*stills, key + ".jpg");
        removeSidecar(*stills, key + ".json");
    }
    if (daylight) removeSidecar(*daylight, daylightFileName(key));
}

QString CacheStore::posterFile(const QString &key) const
{
    if (!thumbnails || !contentKey(key) || !contains(key)) return {};
    const auto relative = posterName(key);
    struct stat st{};
    if (!thumbnails->identity(relative, st) || st.st_size <= 0 || st.st_size > maximumPosterBytes) return {};
    return thumbnails->path() + '/' + relative;
}

StillRecord CacheStore::stillRecord(const QString &key) const
{
    return stills && contains(key) ? readStill(*stills, key) : StillRecord{};
}

void CacheStore::reconcileSidecars()
{
    if (!owned) return;
    QSet<QString> kept;
    for (const auto &value : completed) {
        const auto entry = value.toObject();
        if (!detailsSourcesConfigured || detailsSources.contains(entry.value("sourceId").toString()))
            kept.insert(entry.value("key").toString());
    }
    attemptedBackfill.intersect(kept);
    for (auto it = reserveBlockedBackfill.begin(); it != reserveBlockedBackfill.end();) {
        if (kept.contains(it.key())) ++it;
        else it = reserveBlockedBackfill.erase(it);
    }
    const auto reconcile = [&kept](const std::unique_ptr<OwnedDirectory> &sidecars, bool posters) {
        if (!sidecars || !sidecars->valid()) return;
        const auto scan = sidecars->scan();
        while (scan->advance(128, [&](const QString &relative, const struct stat &identity) {
            const auto key = relative.left(64);
            const bool recognized = posters ? relative == posterName(key) || relative == posterTimeName(key)
                                            : relative == daylightFileName(key);
            if (contentKey(key) && recognized && !kept.contains(key)) sidecars->remove(relative, identity);
            return true;
        }) == OwnedDirectory::Scan::Result::More) {}
    };
    reconcile(thumbnails, true);
    reconcile(stills, true);
    reconcile(daylight, false);
}

void CacheStore::reportPosterFailure(const QString &key)
{
    if (reportedPosterFailures.contains(key)) return;
    reportedPosterFailures.insert(key);
    qWarning("Could not save a poster for clip %s", qPrintable(key));
}

QString CacheStore::daylightClass(const QString &key) const
{
    const auto value = daylight && contains(key) ? readDaylight(*daylight, key) : QString();
    return value.isEmpty() ? QStringLiteral("unknown") : value;
}

bool CacheStore::allowsBackfill(const QJsonObject &entry) const
{
    return !detailsSourcesConfigured || detailsSources.contains(entry.value("sourceId").toString());
}

QString CacheStore::nextProbeBackfill() const
{
    for (const auto &value : verified) {
        const auto entry = value.toObject();
        if (!allowsBackfill(entry)) continue;
        const auto key = entry.value("key").toString();
        if (attemptedBackfill.contains(key) || !canRetryReserveBackfill(key)) continue;
        if (posterTime(entry) < 0. || (stills && stills->valid() && stillRecord(key).path.isEmpty())
            || (daylight && daylight->valid() && readDaylight(*daylight, key).isEmpty())) return key;
    }
    return {};
}

bool CacheStore::canRetryReserveBackfill(const QString &key) const
{
    const auto blocked = reserveBlockedBackfill.constFind(key);
    if (blocked == reserveBlockedBackfill.cend()) return true;
    return std::all_of(blocked->cbegin(), blocked->cend(), [this](const BlockedSidecar &sidecar) {
        const auto *destination = sidecarDirectory(sidecar.destination);
        return destination && reserveAdmission(sidecar.demand, destination->spaceInfo(), freeReserve) == WriteFit::Fits;
    });
}

void CacheStore::recordProbeBackfillAttempt(const QString &key)
{
    const auto index = entryOffset(verified, key);
    if (index >= 0 && allowsBackfill(verified.at(index).toObject())) {
        reserveBlockedBackfill.remove(key);
        attemptedBackfill.insert(key);
    }
}

int CacheStore::openCommittedForProbe(const QString &key) const
{
    const auto index = entryOffset(verified, key);
    if (index < 0) return -1;
    const auto entry = verified.at(index).toObject();
    const auto fd = directory.open(entry.value("path").toString(), O_RDONLY);
    struct stat st{};
    if (fd >= 0 && fstat(fd, &st) == 0 && matches(st, entry)) return fd;
    if (fd >= 0) close(fd);
    return -1;
}

bool CacheStore::storePoster(const QString &key, const QByteArray &bytes)
{
    SidecarAttempt attempt;
    return storePoster(key, bytes, attempt);
}

bool CacheStore::storePoster(const QString &key, const QByteArray &bytes, SidecarAttempt &attempt)
{
    if (!contentKey(key) || !contains(key)) return false;
    if (!posterFile(key).isEmpty()) return true;
    if (!validJpeg(bytes, maximumPosterBytes, posterExtent, true)) attempt.failed = true;
    else if (replaceSidecar(Sidecar::Thumbnails, posterName(key), bytes, attempt) == WriteFit::Fits) {
        QMetaObject::invokeMethod(this, &CacheStore::verifiedEntriesChanged, Qt::QueuedConnection);
        return true;
    }
    reportPosterFailure(key);
    return false;
}

double CacheStore::posterTime(const QJsonObject &entry) const
{
    const auto key = entry.value("key").toString();
    if (posterFile(key).isEmpty()) return -1.;
    const auto record = QJsonDocument::fromJson(thumbnails->read(posterTimeName(key), 256)).object();
    const auto time = record.value("posterTime").toDouble(-1.);
    const auto digest = record.value("digest").toString();
    if (record.value("version").toInt() == 1 && time >= 0. && contentKey(digest)
        && contentDigest(thumbnails->read(posterName(key), maximumPosterBytes)) == digest) return time;
    return entry.value("probe").toObject().value("posterTime").toDouble(-1.);
}

bool CacheStore::storeBackfilledPosterTime(const QJsonObject &entry, double time, const QByteArray &poster,
                                          SidecarAttempt &attempt)
{
    if (!std::isfinite(time) || time < 0. || poster.isEmpty() || !thumbnails || posterTime(entry) == time) return false;
    const auto key = entry.value("key").toString();
    // Do not attach a timestamp to an older JPEG unless this pass reproduced
    // it. In particular, never borrow a time from a different frame.
    if (thumbnails->read(posterName(key), maximumPosterBytes) != poster) return false;
    const auto bytes = encoded({{"version", 1}, {"posterTime", time}, {"digest", contentDigest(poster)}});
    return replaceSidecar(Sidecar::Thumbnails, posterTimeName(key), bytes, attempt) == WriteFit::Fits;
}

bool CacheStore::storeDaylight(const QString &key, const QString &value, SidecarAttempt &attempt)
{
    // Unknown is a valid decoder result, with no daylight file to write.
    if (!classifiedDaylight(value)) return false;
    if (daylight && !readDaylight(*daylight, key).isEmpty()) return false;
    const auto bytes = encoded({{"version", daylightVersion}, {"class", value}});
    return replaceSidecar(Sidecar::Daylight, daylightFileName(key), bytes, attempt) == WriteFit::Fits;
}

bool CacheStore::storeStill(const QString &key, const QByteArray &bytes, double time, SidecarAttempt &attempt)
{
    if (!stillRecord(key).path.isEmpty()) return false;
    if (!stills || !std::isfinite(time) || time < 0. || !validJpeg(bytes, maximumStillBytes, stillExtent, false)) {
        attempt.failed = true;
        return false;
    }
    const auto jpg = key + ".jpg";
    struct stat before{}, after{};
    // A previous pass may already have published these exact JPEG bytes.
    const bool sameJpeg = stills->identity(jpg, before) && stills->read(jpg, maximumStillBytes) == bytes
        && stills->identity(jpg, after) && OwnedDirectory::same(before, after);
    if (!sameJpeg) {
        if (replaceSidecar(Sidecar::Stills, jpg, bytes, attempt) != WriteFit::Fits) return false;
        if (!stills->identity(jpg, after)) { attempt.failed = true; return false; }
    }
    const auto receipt = encoded({{"version", 1}, {"time", time}, {"identity", stillIdentity(after)}});
    return replaceSidecar(Sidecar::Stills, key + ".json", receipt, attempt) == WriteFit::Fits;
}

void CacheStore::storeBackfill(const QString &key, const QJsonObject &probe, const QByteArray &poster, const QByteArray &still)
{
    const auto index = entryOffset(verified, key);
    if (index < 0) return;
    const auto entry = verified.at(index).toObject();
    if (allowsBackfill(entry)) storeProbeSidecars(entry, probe, poster, still, true);
}

void CacheStore::storeProbeSidecars(const QJsonObject &entry, const QJsonObject &probe, const QByteArray &poster,
                                    const QByteArray &still, bool backfill)
{
    SidecarAttempt attempt;
    const auto key = entry.value("key").toString();
    if (backfill || probe.contains("poster")) storePoster(key, poster, attempt);
    const bool timeAdded = storeBackfilledPosterTime(entry, probe.value("posterTime").toDouble(-1.), poster, attempt);
    const bool classAdded = probe.contains("daylight") && storeDaylight(key, probe.value("daylight").toString(), attempt);
    const bool stillAdded = (probe.contains("stillTime") || !still.isEmpty())
        && storeStill(key, still, probe.value("stillTime").toDouble(-1.), attempt);
    if (!attempt.blocked.isEmpty()) {
        attemptedBackfill.remove(key);
        reserveBlockedBackfill.insert(key, std::move(attempt.blocked));
    } else if (backfill || attempt.failed) recordProbeBackfillAttempt(key);
    if (timeAdded || classAdded || stillAdded) QMetaObject::invokeMethod(this, &CacheStore::verifiedEntriesChanged, Qt::QueuedConnection);
}

bool CacheStore::discardPartial(const QString &key)
{
    if (!contentKey(key)) return false;
    bool ok = true;
    for (const auto &suffix : {".part", ".json"}) {
        const auto relative = "partials/" + key + suffix;
        struct stat st{};
        if (directory.identity(relative, st) && !removeFile(relative)) { ok = false; if (!owned) break; }
    }
    return ok;
}

bool CacheStore::reconcile(const QSet<QString> &manifestPaths, const QSet<QString> &representationKeys)
{
    if (!checkChanges() || !recoverTransaction()) return false;
    if (!pending.isEmpty()) return true;
    auto files = ledger.files.keys();
    files.sort();
    const int lock = directory.open("playback.lock", O_RDWR);
    const bool exclusive = lock >= 0 && flock(lock, LOCK_EX | LOCK_NB) == 0;
    const auto current = metadata("current.json").value("generation").toString();
    bool ok = true;
    for (const auto &relative : files) {
        const auto leaf = relative.mid(relative.lastIndexOf('/') + 1);
        bool temporary = leaf.startsWith(".write-") && leaf.size() == 39;
        for (const auto c : leaf.mid(7)) if (!((c >= 'a' && c <= 'f') || (c >= '0' && c <= '9'))) temporary = false;
        const auto manifest = relative.startsWith("manifests/") && contentKey(relative.mid(10, 64))
            && relative == "manifests/" + relative.mid(10, 64) + ".json";
        const auto key = relative.mid(9, 64);
        const auto partial = relative.startsWith("partials/") && contentKey(key)
            && (relative == "partials/" + key + ".part" || relative == "partials/" + key + ".json");
        const auto generation = generationPath(relative);
        if (temporary || (manifest && !manifestPaths.contains(relative)) || (partial && !representationKeys.contains(key))
            || (generation && exclusive && relative != "generations/" + current + ".json")) {
            // A managed namespace is not permission to follow a replaced link.
            // removeFile reopens/rechecks ownership, single-link identity and
            // containment immediately before unlink; unknown files survive.
            if (!removeFile(relative)) { ok = false; break; }
        }
    }
    if (lock >= 0) close(lock);
    reconcileSidecars();
    return ok;
}

bool CacheStore::publishedBy(const QString &key, const QString &job) const
{
    const auto index = entryOffset(verified, key);
    return !job.isEmpty() && index >= 0 && verified.at(index).toObject().value("publisherJob") == job;
}

bool CacheStore::complete(const Representation &rep, const QJsonObject &probe, qint64 now, const QString &publisherJob,
                           const QByteArray &poster, const QByteArray &still, WriteFit *failure, quint64 *diskNeeded)
{
    auto fit = WriteFit::StorageError;
    if (failure) *failure = fit;
    if (diskNeeded) *diskNeeded = 0;
    if (!contentKey(rep.key) || !probe.value("initialFrameDecoded").toBool() || containsReceipt(rep.key)) return false;
    releaseReservation();
    const auto part = "partials/" + rep.key + ".part", object = "objects/" + rep.key + ".media";
    struct stat st{};
    if (!directory.identity(part, st) || st.st_size <= 0) return false;
    QJsonObject identity{{"inode", qint64(st.st_ino)},
        {"seconds", qint64(st.st_mtim.tv_sec)}, {"nanoseconds", qint64(st.st_mtim.tv_nsec)}};
    auto receipt = probe;
    receipt.remove("daylight"); // Class lives only in the disposable sidecar.
    receipt.remove("stillTime"); // Publish the time with the JPEG identity, not the media receipt.
    auto entry = mediaEntry(rep, receipt, st.st_size, identity, now);
    entry["fileName"] = rep.url.fileName();
    entry["details"] = clipDetails(entry);
    // Reference is relative to the application cache directory, not the video
    // ledger root. Availability is checked independently by posterFile().
    if (probe.contains("poster")) entry["poster"] = "posters/" + posterName(rep.key);
    if (!publisherJob.isEmpty()) entry["publisherJob"] = publisherJob;
    auto published = completed;
    published.append(entry);
    const auto refused = [&] {
        const auto needed = fit == WriteFit::DiskPressure ? transactionSpace("publish", entry, published) : 0;
        if (fit == WriteFit::DiskPressure && !needed) fit = WriteFit::StorageError;
        if (failure) *failure = fit;
        if (diskNeeded) *diskNeeded = needed;
        return false;
    };
    if (!prepareTransaction("publish", entry, false, &fit)) return refused();
    if (!renameFile(part, object)) {
        if (owned) removeFile("pending.json");
        return false;
    }
    observe("renamed");
    completed = published;
    if (!persistIndex(false, &fit)) {
        // Once committed, never roll back bytes that a public snapshot might
        // already contain. Startup will finish the pointer transaction.
        if (indexCommitted || !owned) { owned = false; return false; }
        completed.removeLast();
        // No index entry exists. Keep the verified bytes as a resumable part.
        if (!renameFile(object, part) || !removeFile("pending.json")) { owned = false; return false; }
        return refused();
    }
    if (failure) *failure = WriteFit::Fits;
    verified.append(entry);
    removeFile("partials/" + rep.key + ".json");
    if (!removeFile("pending.json")) owned = false;
    if (owned) storeProbeSidecars(entry, probe, poster, still, false);
    return true;
}

bool CacheStore::persistIndex(bool reclamation, WriteFit *failure)
{
    indexCommitted = false;
    if (failure) *failure = WriteFit::StorageError;
    const auto [relative, bytes, commitBytes, pointer] = indexFiles(completed);
    if (bytes.size() > 8 * 1024 * 1024) return false;
    struct stat st{};
    const bool existing = directory.identity(relative, st);
    // A lowered cap can already be below pinned usage. Reclamation still needs
    // an atomic, smaller index before unlinking data. Permit only that shrinking
    // bookkeeping transaction under the caller's exclusive playback lock; no
    // acquisition/growth path uses this allowance. Usage always reports all bytes.
    const auto current = metadata("current.json").value("generation").toString();
    const auto prior = contentKey(current) ? directory.read("generations/" + current + ".json", 8 * 1024 * 1024) : QByteArray{};
    const bool shrinking = reclamation && bytes.size() < prior.size() && usage().safe;
    if (!shrinking && commitBytes.size() > SourceResolver::maximumManifest) return false;
    if (!existing) {
        if (shrinking && !canWrite(bytes.size())) {
            const auto space = directory.spaceInfo();
            const auto staged = saturatedSum(allocatedBytes(bytes.size(), space.unit), allocatedBytes(pointer.size(), space.unit));
            const auto fit = reserveAdmission(staged, space, freeReserve);
            if (fit != WriteFit::Fits) {
                if (failure) *failure = fit;
                return false;
            }
        }
        if (!replaceFile(relative, bytes, shrinking, failure)) return false;
    }
    if (existing && directory.read(relative, 8 * 1024 * 1024) != bytes) return false;
    observe("generation");
    if (!checkFile("current.json")) {
        if (failure) *failure = WriteFit::StorageError;
        return false;
    }
    if (!replaceFile("committed.json", commitBytes, shrinking, failure, nullptr, pointer.size())) {
        if (owned && !existing && !removeFile(relative) && failure) *failure = WriteFit::StorageError;
        return false;
    }
    indexCommitted = true;
    observe("committed");
    // Both writes were admitted before publishing the commit record. The
    // pointer is now transaction finalization, not a new reserve decision.
    if (!checkFile("current.json") || !replaceAdmittedFile("current.json", pointer)) {
        if (failure) *failure = WriteFit::StorageError;
        return false;
    }
    observe("published");
    return true;
}

QJsonObject CacheStore::prune(bool dryRun, const QSet<QString> &protectedKeys, quint64 needed, EvictionBlock *block,
    const QHash<QString, qint64> &playedAt)
{
    QJsonObject result{{"removedBytes", qint64(0)}, {"removedFiles", 0}, {"protected", false}, {"dryRun", dryRun}, {"removed", QJsonArray{}}};
    if (!checkChanges()) { result["error"] = "StorageError"; return finalizePruneResult(result, block); }
    if (!pending.isEmpty()) {
        if (!dryRun && !recoverTransaction(&result)) { owned = false; result["error"] = "StorageError"; return finalizePruneResult(result, block); }
        if (!pending.isEmpty()) { result["protected"] = true; return finalizePruneResult(result, block); }
    }
    const int lock = directory.open("playback.lock", O_RDWR);
    const auto closeLock = qScopeGuard([lock] { if (lock >= 0) close(lock); });
    if (!owned || lock < 0) {
        result["error"] = "StorageError"; return finalizePruneResult(result, block);
    }
    if (flock(lock, LOCK_EX | LOCK_NB)) {
        if (errno == EWOULDBLOCK) result["protected"] = true;
        else result["error"] = "StorageError";
        return finalizePruneResult(result, block);
    }
    auto candidates = verified;
    // Protect the last fallback the consumer can actually use, not a clip from
    // a removed source. The playback lock still protects every old generation.
    const auto usable = [this](const QJsonObject &entry) {
        return !playbackSources || playbackSources->contains(entry.value("sourceId").toString());
    };
    while (!candidates.isEmpty() && (!needed || quint64(result.value("removedBytes").toInteger()) < needed)) {
        const auto usableCount = std::count_if(candidates.begin(), candidates.end(), [&](const QJsonValue &entry) { return usable(entry.toObject()); });
        qsizetype selected = -1;
        qint64 oldest = std::numeric_limits<qint64>::max();
        QString selectedKey;
        for (qsizetype i = 0; i < candidates.size(); ++i) {
            const auto entry = candidates.at(i).toObject();
            const auto key = entry.value("key").toString();
            if (protectedKeys.contains(key)) continue;
            if (usable(entry) && usableCount <= 1) continue;
            const auto timestamp = std::max(playedAt.value(key), entry.value("completedAt").toInteger());
            if (selected < 0 || timestamp < oldest || (timestamp == oldest && key < selectedKey)) {
                oldest = timestamp; selected = i; selectedKey = key;
            }
        }
        if (selected < 0) break;
        const auto entry = candidates.takeAt(selected).toObject();
        struct stat st{};
        const auto relative = entry.value("path").toString();
        if (!directory.identity(relative, st) || !matches(st, entry)) { result["error"] = "StorageError"; break; }
        const auto key = entry.value("key").toString();
        const auto report = pruneRemoval(entry, st.st_size, posterFile(key));
        if (!dryRun) {
            WriteFit failure = WriteFit::StorageError;
            const auto old = completed;
            auto kept = completed;
            kept.removeAt(entryOffset(kept, key));
            if (!prepareTransaction("remove", entry, true, &failure)) {
                recordPruneFailure(result, failure, transactionSpace("remove", entry, kept));
                break;
            }
            completed = kept;
            if (!persistIndex(true, &failure)) {
                if (!indexCommitted && owned) {
                    completed = old;
                    if (!removeFile("pending.json")) { owned = false; failure = WriteFit::StorageError; }
                }
                else owned = false;
                recordPruneFailure(result, owned ? failure : WriteFit::StorageError, transactionSpace("remove", entry, kept));
                break;
            }
            verified = candidates;
            bool unlinked = false;
            const bool durable = removeFile(relative, &unlinked);
            if (unlinked) recordPruneRemoval(result, report);
            if (!durable) {
                pending = metadata("pending.json"); result["error"] = "StorageError"; break;
            }
            removeSidecars(key);
            observe("removed");
            if (!removeFile("pending.json")) { owned = false; break; }
        } else recordPruneRemoval(result, report);
    }
    // Old generations can be removed only under the same reader lock. Their
    // filenames are hashes and identities are rechecked at deletion time.
    if (!dryRun && owned && pending.isEmpty()) {
        const auto current = metadata("current.json").value("generation").toString();
        const auto generations = ledger.generations;
        for (const auto &relative : generations) {
            if (relative != "generations/" + current + ".json" && !removeFile(relative)) {
                recordPruneFailure(result, WriteFit::StorageError, 0); break;
            }
        }
    }
    if (!owned) recordPruneFailure(result, WriteFit::StorageError, 0);
    return finalizePruneResult(result, block);
}

bool CacheStore::evict(const QString &key, EvictionBlock *block)
{
    if (block) *block = {"StorageError"};
    if (!contains(key)) {
        const bool absent = !containsReceipt(key);
        if (absent && block) *block = {};
        return absent;
    }
    QSet<QString> protectedKeys;
    for (const auto &value : completed) {
        const auto candidate = value.toObject().value("key").toString();
        if (candidate != key) protectedKeys.insert(candidate);
    }
    const auto result = prune(false, protectedKeys, 1, block);
    const bool removed = !result.contains("error") && !result.value("protected").toBool()
        && result.value("removedBytes").toInteger() > 0 && !contains(key);
    if (!removed && block && block->error.isEmpty()) block->error = "StorageError";
    return removed;
}
}
