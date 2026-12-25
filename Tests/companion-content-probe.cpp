#include "../common/content-snapshot.h"
#include "../common/playable-videos.h"
#include "../companion/cache-store.h"
#include "../companion/poster-format.h"
#include "../common/daylight-record.h"
#include "../companion/source-resolver.h"
#include "../companion/acquisition-planner.h"
#include "../native/local-content.h"
#include "fsync-fixture.h"
#include <QCoreApplication>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>
#include <archive.h>
#include <archive_entry.h>
#include <QBuffer>
#include <QImage>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace Aerial;

static unsigned directoryReads;
static std::function<void()> observeDirectoryRead;
static std::function<void(const QByteArray &)> observeDirectoryEntry;
static bool failNextInotify;
static bool failNextPlaybackLock;
static std::function<void(int, struct statvfs &)> availableOverride;

extern "C" int flock(int fd, int operation) noexcept
{
    static const auto next = reinterpret_cast<decltype(&flock)>(dlsym(RTLD_NEXT, "flock"));
    if (failNextPlaybackLock && QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)).endsWith("/playback.lock")) {
        failNextPlaybackLock = false; errno = EIO; return -1;
    }
    return next(fd, operation);
}

extern "C" int fstatvfs(int fd, struct statvfs *stats) noexcept
{
    static const auto next = reinterpret_cast<decltype(&fstatvfs)>(dlsym(RTLD_NEXT, "fstatvfs"));
    const int result = next(fd, stats);
    if (!result && availableOverride) availableOverride(fd, *stats);
    return result;
}

extern "C" int inotify_init1(int flags) noexcept
{
    static const auto next = reinterpret_cast<decltype(&inotify_init1)>(dlsym(RTLD_NEXT, "inotify_init1"));
    if (std::exchange(failNextInotify, false)) { errno = EMFILE; return -1; }
    return next(flags);
}

extern "C" struct dirent *readdir(DIR *directory)
{
    static const auto next = reinterpret_cast<decltype(&readdir)>(dlsym(RTLD_NEXT, "readdir"));
    ++directoryReads;
    if (observeDirectoryRead) observeDirectoryRead();
    auto *entry = next(directory);
    if (entry && observeDirectoryEntry) observeDirectoryEntry(entry->d_name);
    return entry;
}

static Representation representation(const QString &name)
{
    Representation rep;
    rep.key = contentDigest(name.toUtf8()); rep.sourceId = "fixture"; rep.assetId = name;
    rep.url = QUrl("http://localhost/" + name); rep.height = 1080;
    rep.metadata = {{"title", "Mountains"}};
    return rep;
}

static bool publish(CacheStore &cache, const Representation &rep, qint64 now)
{
    const int fd = cache.openPartial(rep.key, true);
    if (fd < 0) return false;
    const bool ok = cache.reserve(4096) && cache.append(fd, QByteArray(4096, 'x')) && fsync(fd) == 0;
    cache.closePartial(fd);
    return ok && cache.complete(rep, {{"initialFrameDecoded", true}}, now);
}

static quint64 directBytes(const QString &path)
{
    quint64 total = 0;
    QDirIterator files(path, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext()) { files.next(); total += files.fileInfo().size(); }
    return total;
}

class ContentTests : public QObject {
    Q_OBJECT
private slots:
    void decoderReceiptIsClaimedOnce()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto episodePath = root.path() + "/episode";
        QVERIFY(QDir().mkpath(episodePath));
        const auto original = qgetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
        const auto restore = qScopeGuard([&] {
            if (original.isNull()) qunsetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
            else qputenv("AERIAL_LOCK_PLAYBACK_EPISODE", original);
        });
        qputenv("AERIAL_LOCK_PLAYBACK_EPISODE", episodePath.toUtf8());
        const auto statePath = root.path() + "/state";
        LocalContent first, retry;
        first.reportDecoder(statePath, "h264", "no", "auto", "opengl");
        const OwnedDirectory state(statePath);
        const auto saved = state.read("last-decode.json", 4096);
        const auto receipt = QJsonDocument::fromJson(saved).object();
        QCOMPARE(receipt.size(), 5);
        QCOMPARE(receipt.value("hwdecCurrent").toString(), "no");
        QCOMPARE(receipt.value("codec").toString(), "h264");
        QVERIFY(receipt.value("observedAt").toInteger() > 0);
        first.reportDecoder(statePath, "hevc", "vaapi", "auto", "opengl");
        retry.reportDecoder(statePath, "hevc", "vaapi", "auto", "opengl");
        QCOMPARE(state.read("last-decode.json", 4096), saved);
        qunsetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
        LocalContent next;
        next.reportDecoder(statePath, "/private/media.mp4", {}, "auto", "opengl");
        const auto unknown = QJsonDocument::fromJson(state.read("last-decode.json", 4096)).object();
        QCOMPARE(unknown.value("codec").toString(), "unknown");
        QCOMPARE(unknown.value("hwdecCurrent").toString(), "unknown");
    }

    void failedDecoderReceiptCanBeRetried_data()
    {
        QTest::addColumn<bool>("replacement");
        QTest::newRow("same-locker") << false;
        QTest::newRow("replacement-locker") << true;
    }

    void failedDecoderReceiptCanBeRetried()
    {
        QFETCH(bool, replacement);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto episode = root.filePath("episode");
        const auto state = root.filePath("state");
        const auto blockedReceipt = state + "/last-decode.json";
        QVERIFY(QDir().mkpath(episode));
        QVERIFY(QDir().mkpath(blockedReceipt));
        const auto prior = qgetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
        const auto restore = qScopeGuard([&] {
            if (prior.isNull()) qunsetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
            else qputenv("AERIAL_LOCK_PLAYBACK_EPISODE", prior);
        });
        qputenv("AERIAL_LOCK_PLAYBACK_EPISODE", episode.toUtf8());
        LocalContent first, retry;
        first.reportDecoder(state, "h264", "no", "auto", "opengl");
        QVERIFY(QFileInfo(blockedReceipt).isDir());
        QVERIFY(QDir().rmdir(blockedReceipt));
        auto &writer = replacement ? retry : first;
        writer.reportDecoder(state, "h264", "no", "auto", "opengl");
        const auto saved = OwnedDirectory(state).read("last-decode.json", 4096);
        QCOMPARE(QJsonDocument::fromJson(saved).object().value("hwdecCurrent").toString(), QString("no"));
    }

    void incrementalAccounting()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        const auto rep = representation("incremental");
        const int fd = cache.openPartial(rep.key, true); QVERIFY(fd >= 0);
        const auto before = cache.usage(); QVERIFY(before.safe);
        const auto reads = directoryReads;
        QVERIFY(cache.reserve(16384));
        for (int count = 1; count <= 4; ++count) {
            QVERIFY(cache.append(fd, QByteArray(1024, 'x')));
            const auto usage = cache.usage();
            QVERIFY(usage.safe);
            QCOMPARE(usage.bytes, before.bytes + count * 1024);
            QCOMPARE(usage.partial, before.partial + count * 1024);
            QCOMPARE(usage.reserved, quint64(16384 - count * 1024));
            QVERIFY(cache.canWrite(1024));
        }
        QVERIFY(cache.truncatePartial(fd, 1024));
        QCOMPARE(cache.usage().bytes, before.bytes + 1024);
        QCOMPARE(cache.usage().partial, before.partial + 1024);
        QCOMPARE(cache.usage().reserved, quint64(12288));
        cache.closePartial(fd);
        cache.releaseReservation();
        const auto checkpoint = "partials/" + rep.key + ".json";
        const QJsonObject metadata{{"received", 1024}};
        QVERIFY(cache.writeMetadata(checkpoint, metadata));
        const auto staged = cache.usage();
        cache.configure(staged.bytes, 0);
        QCOMPARE(cache.writeFit(1), WriteFit::ManagedCap);
        QVERIFY(!cache.writeMetadata(checkpoint, metadata));
        cache.configure(1000000, std::numeric_limits<quint64>::max());
        QCOMPARE(cache.writeFit(1), WriteFit::DiskPressure);
        cache.configure(1000000, 0);
        QVERIFY(cache.writeMetadata(checkpoint, metadata));
        QCOMPARE(cache.usage().bytes, staged.bytes);
        QVERIFY(cache.complete(rep, {{"initialFrameDecoded", true}}, 1));
        QCOMPARE(cache.usage().partial, before.partial);
        QCOMPARE(directoryReads, reads);
        QCOMPARE(cache.usage().bytes, directBytes(cache.path()));
    }

    void queuedLedgerReconciliation()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto path = root.path() + "/cache";
        const auto rep = representation("fenced");
        const auto partial = "partials/" + rep.key + ".part";
        {
            CacheStore seed(path); QVERIFY(seed.valid());
            OwnedDirectory files(path);
            for (int i = 0; i < 260; ++i)
                QVERIFY(files.replace("marker-" + QString::number(i), "x"));
            QVERIFY(files.replace(partial, "initial"));
        }
        CacheStore cache(path, std::nullopt, {}, CacheStore::Bootstrap::Queued);
        cache.configure(1000000, 0);
        QVERIFY(cache.valid());
        QVERIFY(!cache.usage().safe);
        QCOMPARE(cache.writeFit(1), WriteFit::StorageError);
        OwnedDirectory files(path);
        bool scheduled = false, invalidated = false;
        observeDirectoryRead = [&] {
            if (scheduled) return;
            scheduled = true;
            QMetaObject::invokeMethod(&cache, [&] {
                QVERIFY(!cache.usage().safe);
                invalidated = files.replace("marker-0", "external while scanning");
            }, Qt::QueuedConnection);
        };
        const auto reset = qScopeGuard([] { observeDirectoryRead = {}; });
        QTRY_VERIFY(cache.usage().safe);
        QVERIFY(invalidated);
        QCOMPARE(cache.usage().bytes, directBytes(path));
        const int fd = cache.openPartial(rep.key); QVERIFY(fd >= 0);
        QVERIFY(files.replace(partial, "replacement"));
        QCOMPARE(cache.writeFit(1), WriteFit::StorageError);
        QTRY_VERIFY(cache.usage().safe);
        QVERIFY(!cache.append(fd, "late"));
        cache.closePartial(fd);
        QCOMPARE(files.read(partial, 100), "replacement");
        QVERIFY(QFile::link(path + "/marker-0", path + "/suspect"));
        QCOMPARE(cache.writeFit(1), WriteFit::StorageError);
        bool reachedSuspect = false;
        observeDirectoryEntry = [&](const QByteArray &name) {
            if (name == "suspect") QMetaObject::invokeMethod(&cache, [&] { reachedSuspect = true; }, Qt::QueuedConnection);
        };
        const auto clearEntryHook = qScopeGuard([] { observeDirectoryEntry = {}; });
        QTRY_VERIFY(reachedSuspect);
        QVERIFY(!cache.usage().safe);
        QVERIFY(QFile::remove(path + "/suspect"));
        QTRY_VERIFY(cache.usage().safe);
        QCOMPARE(cache.usage().bytes, directBytes(path));
    }

    void transientInotifySetupFailureRecovers()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        failNextInotify = true;
        CacheStore cache(root.path() + "/cache");
        QVERIFY(!failNextInotify);
        QVERIFY(cache.valid());
        cache.configure(1000000, 0);
        QCOMPARE(cache.writeFit(1), WriteFit::StorageError);
        QTRY_VERIFY(cache.usage().safe);
        QVERIFY(cache.writeMetadata("manifests/recovered.json", {{"ready", true}}));
    }

    void absentPublishedObjectCanBeAcquiredAgain()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache");
        cache.configure(1000000, 0);
        auto clip = representation("missing"); clip.bytes = 2;
        const auto publish = [&] {
            const int fd = cache.openPartial(clip.key); QVERIFY(fd >= 0);
            QVERIFY(cache.append(fd, "ok")); cache.closePartial(fd);
            QVERIFY(cache.complete(clip, {{"initialFrameDecoded", true}}, 1));
        };
        publish(); QVERIFY(cache.contains(clip.key));
        const auto path = cache.path() + "/objects/" + clip.key + ".media";
        QVERIFY(QFile::remove(path));
        QCOMPARE(cache.acquisitionFit(clip), WriteFit::StorageError);
        QTRY_VERIFY(cache.usage().safe);
        QVERIFY(!cache.contains(clip.key));
        QCOMPARE(cache.acquisitionFit(clip), WriteFit::Fits);
        publish(); QVERIFY(cache.contains(clip.key));
    }

    void evictionReportsDiskPressureWithoutAReader()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        const auto a = representation("a"), b = representation("b");
        for (const auto &clip : {a, b}) {
            const int fd = cache.openPartial(clip.key); QVERIFY(fd >= 0);
            QVERIFY(cache.append(fd, "ok")); cache.closePartial(fd);
            QVERIFY(cache.complete(clip, {{"initialFrameDecoded", true}}, 1));
        }
        QVERIFY(cache.playbackBlocked() == false);
        const auto reserve = cache.diskAvailable() + 1024 * 1024;
        cache.configure(1000000, reserve);
        const auto direct = cache.prune(false);
        QCOMPARE(direct.value("error").toString(), QString("DiskPressure"));
        QCOMPARE(direct.value("removedFiles").toInt(), 0);
        QVERIFY(direct.value("removed").toArray().isEmpty());
        EvictionBlock block;
        const auto reported = cache.prune(false, {}, 0, &block);
        QCOMPARE(reported, direct);
        QCOMPARE(block.error, direct.value("error").toString());
        QCOMPARE(block.diskNeeded, quint64(direct.value("diskNeeded").toInteger()));
        QVERIFY(!cache.evict(a.key, &block));
        QCOMPARE(block.error, QString("DiskPressure"));
        QVERIFY(block.diskNeeded > reserve);
        QVERIFY(cache.contains(a.key) && cache.contains(b.key));
        cache.configure(1000000, 0);
        QVERIFY(cache.evict(a.key, &block)); QVERIFY(!cache.contains(a.key)); QVERIFY(cache.contains(b.key));
        QVERIFY(block.error.isEmpty()); QCOMPARE(block.diskNeeded, quint64(0));
    }

    void reserveAdmissionCountsTemporaryBytes()
    {
        QTemporaryDir root; CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        const QJsonObject before{{"value", "old"}}, after{{"value", "new"}};
        QVERIFY(cache.writeMetadata("manifests/replace.json", before));
        const auto bytes = quint64(QJsonDocument(after).toJson(QJsonDocument::Compact).size());
        quint64 available = 100 + bytes - 1;
        availableOverride = [&](int fd, struct statvfs &stats) {
            if (QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) == cache.path()) {
                stats.f_frsize = 1; stats.f_bavail = available;
            }
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        cache.configure(1000000, 100);
        WriteFit failure = WriteFit::Fits; quint64 needed = 0;
        QVERIFY(!cache.writeMetadata("manifests/replace.json", after, &failure, &needed));
        QCOMPARE(failure, WriteFit::DiskPressure); QCOMPARE(needed, 100 + bytes);
        QCOMPARE(cache.metadata("manifests/replace.json"), before);
        ++available;
        QVERIFY(cache.writeMetadata("manifests/replace.json", after, &failure, &needed));
        QCOMPARE(failure, WriteFit::Fits); QCOMPARE(needed, quint64(0));
        QCOMPARE(cache.metadata("manifests/replace.json"), after);
    }

    void reserveAdmissionKeepsPublicationAtomic()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        quint64 freeBlocks = 100;
        bool committed = false;
        quint64 admissionBlocks = 2;
        CacheStore cache(root.path() + "/cache", std::nullopt, [&](const QString &step) {
            if (step == "generation") freeBlocks = admissionBlocks;
            if (step == "committed") {
                committed = true;
                freeBlocks = 1;
            }
        });
        cache.configure(1000000, 4096);
        const auto clip = representation("low-space");
        const int fd = cache.openPartial(clip.key);
        QVERIFY(fd >= 0);
        QVERIFY(cache.append(fd, "video"));
        cache.closePartial(fd);

        availableOverride = [&](int fd, struct statvfs &stats) {
            if (QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) == cache.path()) {
                stats.f_frsize = 4096;
                stats.f_bavail = freeBlocks;
            }
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        const QJsonObject decoded{{"initialFrameDecoded", true}};
        WriteFit failure = WriteFit::Fits;
        quint64 diskNeeded = 0;
        QVERIFY(!cache.complete(clip, decoded, 1, {}, {}, {}, &failure, &diskNeeded));
        QCOMPARE(failure, WriteFit::DiskPressure);
        QCOMPARE(diskNeeded, quint64(5 * 4096)); // The reserve, then all four files.
        QVERIFY(!committed);
        QVERIFY(cache.usage().safe);
        QVERIFY(cache.entries().isEmpty());
        QVERIFY(!cache.metadata("pending.json").contains("operation"));

        admissionBlocks = 3;
        freeBlocks = 100;
        QVERIFY(cache.complete(clip, decoded, 1));
        QVERIFY(committed);
        QVERIFY(cache.contains(clip.key));
    }

    void refusedTransactionNamesTheSpaceItNeeds_data()
    {
        QTest::addColumn<bool>("publication");
        QTest::newRow("publish") << true;
        QTest::newRow("remove") << false;
    }

    // Give one block more on each attempt. Whichever write was refused, the
    // answer must be the space with which the whole transaction goes through.
    void refusedTransactionNamesTheSpaceItNeeds()
    {
        QFETCH(bool, publication);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const quint64 unit = 4096;
        CacheStore cache(root.path() + "/cache");
        cache.configure(1000000, unit);
        QVERIFY(publish(cache, representation("first"), 1));
        const auto next = representation("next");
        if (publication) {
            const int fd = cache.openPartial(next.key);
            QVERIFY(fd >= 0);
            QVERIFY(cache.append(fd, "video"));
            cache.closePartial(fd);
        } else QVERIFY(publish(cache, next, 2));

        const auto allocated = [&] {
            quint64 total = 0;
            QDirIterator files(cache.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
            while (files.hasNext()) { files.next(); total += allocatedBytes(files.fileInfo().size(), unit); }
            return total;
        };
        quint64 disk = 0;
        availableOverride = [&](int fd, struct statvfs &stats) {
            if (QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) != cache.path()) return;
            stats.f_frsize = unit;
            stats.f_bavail = (disk - std::min(disk, allocated())) / unit;
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        QSet<quint64> reported;
        quint64 space = 0;
        for (;; space += unit) {
            QVERIFY(space < 20 * unit);
            disk = allocated() + space;
            quint64 needed = 0;
            bool refused = false;
            if (publication) {
                WriteFit failure = WriteFit::Fits;
                if (cache.complete(next, {{"initialFrameDecoded", true}}, 2, {}, {}, {}, &failure, &needed)) break;
                refused = failure == WriteFit::DiskPressure;
            } else {
                EvictionBlock block;
                cache.prune(false, {}, 1, &block);
                if (block.error.isEmpty()) break;
                refused = block.error == "DiskPressure";
                needed = block.diskNeeded;
            }
            QVERIFY(refused);
            QVERIFY(cache.usage().safe);
            QVERIFY(needed > space); // Nothing changed, so there is no reason to try again.
            reported.insert(needed);
        }
        QCOMPARE(reported, QSet<quint64>{space});
        QCOMPARE(cache.entries().size(), publication ? 2 : 1);
    }

    void failedSpaceQueryNeverAsksForUnlimitedSpace_data() { refusedTransactionNamesTheSpaceItNeeds_data(); }

    // On a full disk, fail each space query in turn. The queue waits for the
    // reported space, so an answer that no disk can meet would block it for good.
    void failedSpaceQueryNeverAsksForUnlimitedSpace()
    {
        QFETCH(bool, publication);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache");
        cache.configure(1000000, 4096);
        QVERIFY(publish(cache, representation("first"), 1));
        const auto next = representation("next");
        if (publication) {
            const int fd = cache.openPartial(next.key);
            QVERIFY(fd >= 0);
            QVERIFY(cache.append(fd, "video"));
            cache.closePartial(fd);
        } else QVERIFY(publish(cache, next, 2));

        int queries = 0, failing = 1, storageErrors = 0;
        availableOverride = [&](int fd, struct statvfs &stats) {
            if (QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) != cache.path()) return;
            stats.f_frsize = stats.f_bsize = ++queries == failing ? 0 : 4096;
            stats.f_bavail = 0;
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        for (;; ++failing) {
            QVERIFY(failing < 50);
            queries = 0;
            quint64 needed = 0;
            QString error;
            if (publication) {
                WriteFit failure = WriteFit::Fits;
                QVERIFY(!cache.complete(next, {{"initialFrameDecoded", true}}, 2, {}, {}, {}, &failure, &needed));
                error = failure == WriteFit::DiskPressure ? "DiskPressure" : failure == WriteFit::StorageError ? "StorageError" : "";
            } else {
                EvictionBlock block;
                cache.prune(false, {}, 1, &block);
                error = block.error;
                needed = block.diskNeeded;
            }
            QVERIFY(cache.usage().safe);
            if (error == "StorageError") { QCOMPARE(needed, quint64(0)); ++storageErrors; }
            else { QCOMPARE(error, QString("DiskPressure")); QVERIFY(needed > 0 && needed < 1000000); }
            if (queries < failing) break;
        }
        QVERIFY(storageErrors >= 2); // The admission's own query, and the one after its refusal.
    }

    void reserveAdmissionRoundsMetadata_data()
    {
        QTest::addColumn<quint64>("fragment");
        QTest::addColumn<quint64>("block");
        QTest::newRow("fragment") << quint64(4096) << quint64(8192);
        QTest::newRow("block-fallback") << quint64(0) << quint64(4096);
        QTest::newRow("non-power-of-two") << quint64(3000) << quint64(4096);
    }

    void reserveAdmissionRoundsMetadata()
    {
        QFETCH(quint64, fragment);
        QFETCH(quint64, block);
        QTemporaryDir root;
        CacheStore cache(root.path() + "/cache");
        const QString path = "manifests/replace.json";
        const QJsonObject before{{"value", "old"}}, after{{"value", "new"}};
        cache.configure(1000000, 0);
        QVERIFY(cache.writeMetadata(path, before));
        int checks = 0;
        availableOverride = [&](int fd, struct statvfs &stats) {
            if (QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) != cache.path()) return;
            ++checks;
            stats.f_frsize = fragment;
            stats.f_bsize = block;
            stats.f_bavail = 1;
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        cache.configure(1000000, 1);
        WriteFit failure = WriteFit::Fits;
        quint64 needed = 0;
        QVERIFY(!cache.writeMetadata(path, after, &failure, &needed));
        QCOMPARE(failure, WriteFit::DiskPressure);
        QCOMPARE(needed, 1 + (fragment ? fragment : block));
        QCOMPARE(cache.metadata(path), before);
        cache.configure(1000000, 0);
        QVERIFY(cache.writeMetadata(path, after, &failure, &needed));
        QCOMPARE(failure, WriteFit::Fits);
        QCOMPARE(needed, quint64(0));
        QCOMPARE(cache.metadata(path), after);
        QCOMPARE(checks, 2);
    }

    void allocationByteBoundaries()
    {
        const auto maximum = std::numeric_limits<quint64>::max();
        QCOMPARE(allocatedBytes(0, 4096), quint64(0));
        QCOMPARE(allocatedBytes(0, 0), quint64(0));
        QCOMPARE(allocatedBytes(1, 0), maximum);
        QCOMPARE(allocatedBytes(6000, 3000), quint64(6000));
        QCOMPARE(allocatedBytes(6001, 3000), quint64(9000));
        QCOMPARE(allocatedBytes(maximum - 4095, 4096), maximum - 4095);
        QCOMPARE(allocatedBytes(maximum - 4094, 4096), maximum);

        QTemporaryDir root;
        const OwnedDirectory directory(root.path());
        int checks = 0;
        bool knownUnit = true;
        availableOverride = [&](int fd, struct statvfs &stats) {
            if (QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) != directory.path()) return;
            ++checks;
            stats.f_frsize = knownUnit ? 4096 : 0;
            stats.f_bsize = 0;
            stats.f_bavail = std::numeric_limits<decltype(stats.f_bavail)>::max();
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        const auto saturated = directory.spaceInfo();
        QVERIFY(saturated.valid);
        QCOMPARE(saturated.unit, quint64(4096));
        QCOMPARE(saturated.available, maximum);
        knownUnit = false;
        QVERIFY(!directory.spaceInfo().valid);
        QCOMPARE(directory.available(), quint64(0));
        QCOMPARE(checks, 3);
    }

    void pruneProtectionAndFailures_data()
    {
        QTest::addColumn<QString>("stage");
        for (const auto *stage : {"reader", "lock-error", "identity", "index", "unlink", "unlink-sync", "receipt", "generation-cleanup", "later-removal"})
            QTest::newRow(stage) << QString(stage);
    }

    void pruneProtectionAndFailures()
    {
        QFETCH(QString, stage);
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto path = root.path() + "/cache";
        const auto first = representation("first"), second = representation("second"), last = representation("last");
        bool armed = false, faulted = false;
        int removals = 0;
        CacheStore cache(path, std::nullopt, [&](const QString &step) {
            if (!armed) return;
            if (stage == "index" && step == "prepared") cache.configure(1000000, std::numeric_limits<quint64>::max());
            if (stage == "unlink" && step == "published") {
                QVERIFY(QFile::remove(path + "/objects/" + first.key + ".media"));
                QVERIFY(QDir().mkdir(path + "/objects/" + first.key + ".media"));
            }
            if (step != "removed") return;
            ++removals;
            if (stage == "receipt") {
                QVERIFY(QFile::remove(path + "/pending.json"));
                QVERIFY(QDir().mkdir(path + "/pending.json"));
            }
            if (stage == "later-removal" && removals == 1)
                cache.configure(1000000, std::numeric_limits<quint64>::max());
        });
        cache.configure(1000000, 0);
        QVERIFY(publish(cache, first, 1)); QVERIFY(publish(cache, second, 2)); QVERIFY(publish(cache, last, 3));
        const auto before = cache.entries();
        auto reader = stage == "reader" ? std::make_unique<ContentSnapshot>(path) : nullptr;
        if (reader) QVERIFY(reader->valid());
        if (stage == "identity") {
            const OwnedDirectory files(path);
            QVERIFY(files.replace("objects/" + first.key + ".media", "replaced"));
        }
        armed = true;
        failNextPlaybackLock = stage == "lock-error";
        const auto clearLockFault = qScopeGuard([] { failNextPlaybackLock = false; });
        SyncFault fault([&](int fd) {
            const auto target = QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd));
            const bool trigger = (stage == "unlink-sync" && target == path + "/objects")
                || (stage == "generation-cleanup" && removals == 1 && target == path + "/generations");
            if (!trigger || faulted) return false;
            faulted = true; return true;
        });
        EvictionBlock block{"stale", 123};
        const auto result = cache.prune(false, {}, stage == "later-removal" ? 0 : 1, &block);
        QVERIFY(!failNextPlaybackLock);
        const bool protectedResult = stage == "reader";
        const bool diskPressure = stage == "index" || stage == "later-removal";
        QCOMPARE(result.value("protected").toBool(), protectedResult);
        QCOMPARE(result.value("error").toString(), protectedResult ? QString() : diskPressure ? QString("DiskPressure") : QString("StorageError"));
        QCOMPARE(block.error, protectedResult ? QString("PlaybackProtected") : result.value("error").toString());
        const int removed = stage == "unlink-sync" || stage == "receipt" || stage == "generation-cleanup" || stage == "later-removal" ? 1 : 0;
        QCOMPARE(result.value("removedFiles").toInt(), removed);
        QCOMPARE(result.value("removedBytes").toInteger(), qint64(removed * 4096));
        QCOMPARE(result.value("removed").toArray().size(), removed);
        if (removed) QVERIFY(!QFileInfo::exists(path + "/objects/" + first.key + ".media"));
        if (protectedResult) QCOMPARE(cache.entries(), before);
        if (diskPressure) QCOMPARE(block.diskNeeded, std::numeric_limits<quint64>::max());
        else QCOMPARE(block.diskNeeded, quint64(0));
        if (stage == "unlink-sync" || stage == "generation-cleanup") QVERIFY(faulted);
    }

    void evictionRetainsCleanupFailure()
    {
        QTemporaryDir root; const auto path = root.path() + "/cache";
        CacheStore cache(path, std::nullopt, [&](const QString &step) {
            if (step != "removed") return;
            QVERIFY(QFile::remove(path + "/pending.json")); QVERIFY(QDir().mkdir(path + "/pending.json"));
        });
        cache.configure(1000000, 0);
        const auto first = representation("first"), second = representation("second");
        QVERIFY(publish(cache, first, 1)); QVERIFY(publish(cache, second, 2));
        EvictionBlock block;
        QVERIFY(!cache.evict(first.key, &block));
        QCOMPARE(block.error, QString("StorageError"));
        QVERIFY(!QFileInfo::exists(path + "/objects/" + first.key + ".media"));
        QVERIFY(QFileInfo::exists(path + "/objects/" + second.key + ".media"));
    }

    void pruneUsesProjectedRecencyAndKeyOrder()
    {
        QTemporaryDir root; CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        const auto old = representation("old"), newer = representation("newer"), last = representation("last");
        QVERIFY(publish(cache, old, 1)); QVERIFY(publish(cache, newer, 2)); QVERIFY(publish(cache, last, 3));
        const QHash<QString, qint64> played{{old.key, 100}, {newer.key, 1}};
        const auto preview = cache.prune(true, {}, 1, nullptr, played);
        QCOMPARE(preview.value("removed").toArray().first().toObject().value("key").toString(), newer.key);
        QVERIFY(cache.contains(newer.key));
        const auto removed = cache.prune(false, {}, 1, nullptr, played);
        QCOMPARE(removed.value("removed"), preview.value("removed"));
        QVERIFY(cache.contains(old.key)); QVERIFY(!cache.contains(newer.key));
        const QHash<QString, qint64> tied{{old.key, 100}, {last.key, 100}};
        const auto tie = cache.prune(false, {}, 1, nullptr, tied);
        QCOMPARE(tie.value("removed").toArray().first().toObject().value("key").toString(), std::min(old.key, last.key));
        EvictionBlock block{"stale", 123};
        const auto fallback = cache.prune(false, {}, 1, &block, tied);
        QCOMPARE(fallback.value("removedFiles").toInt(), 0);
        QVERIFY(!fallback.contains("error")); QVERIFY(block.error.isEmpty()); QCOMPARE(block.diskNeeded, quint64(0));
        const auto survivor = cache.entries().first().toObject().value("key").toString();
        QVERIFY(!cache.evict(survivor, &block)); QCOMPARE(block.error, QString("StorageError"));
        QVERIFY(cache.contains(survivor));
    }

    void detachedAncestorBlocksMetadata()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto ancestor = root.path() + "/ancestor";
        CacheStore cache(ancestor + "/cache");
        cache.configure(1000000, 0);
        QVERIFY(cache.usage().safe);
        QVERIFY(QDir().rename(ancestor, root.path() + "/moved"));
        QVERIFY(!cache.writeMetadata("manifests/late.json", {{"new", true}}));
        QVERIFY(!QFileInfo::exists(root.path() + "/moved/cache/manifests/late.json"));
        QVERIFY(!cache.usage().safe);
    }

    void invalidEventFilenameBlocksMetadata()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache");
        cache.configure(1000000, 0);
        QVERIFY(cache.usage().safe);
        const auto name = QFile::encodeName(cache.path()) + "/invalid-\xff";
        const int fd = ::open(name.constData(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        QVERIFY(fd >= 0);
        QCOMPARE(::close(fd), 0);
        const auto cleanup = qScopeGuard([&] { ::unlink(name.constData()); });
        QVERIFY(!cache.writeMetadata("manifests/late.json", {{"new", true}}));
        QVERIFY(!cache.usage().safe);
    }

    void directoryDurability()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto failDirectory = [](int fd) { struct stat st{}; return !fstat(fd, &st) && S_ISDIR(st.st_mode); };
        {
            SyncFault fault(failDirectory);
            OwnedDirectory fresh(root.path() + "/fresh", true);
            QVERIFY(!fresh.valid());
        }
        OwnedDirectory directory(root.path()); QVERIFY(directory.valid());
        {
            SyncFault fault(failDirectory);
            QVERIFY(!directory.replace("new-parent/value", "new"));
        }
        QVERIFY(directory.replace("value", "old"));
        {
            SyncFault fault(failDirectory);
            QVERIFY(!directory.replace("value", "new"));
            QCOMPARE(directory.lastMutation(), OwnedDirectory::Mutation::Unsynchronized);
            QCOMPARE(directory.read("value", 100), "new");
        }
        struct stat st{}; QVERIFY(directory.identity("value", st));
        {
            SyncFault fault(failDirectory);
            QVERIFY(!directory.rename("value", "renamed"));
            QCOMPARE(directory.lastMutation(), OwnedDirectory::Mutation::Unsynchronized);
        }
        QVERIFY(directory.identity("renamed", st));
        {
            SyncFault fault(failDirectory);
            QVERIFY(!directory.remove("renamed", st));
            QCOMPARE(directory.lastMutation(), OwnedDirectory::Mutation::Unsynchronized);
        }
        QVERIFY(!directory.identity("renamed", st));
    }

    void uncertainCacheCommit_data()
    {
        QTest::addColumn<QString>("stage");
        for (const auto *stage : {"media-rename", "generation", "commit", "remove"}) QTest::newRow(stage) << QString(stage);
    }
    void uncertainCacheCommit()
    {
        QFETCH(QString, stage);
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto path = root.path() + "/cache";
        bool armed = false;
        {
            CacheStore initial(path); initial.configure(1000000, 0);
            QVERIFY(publish(initial, representation("first"), 1));
            if (stage == "remove") QVERIFY(publish(initial, representation("second"), 2));
        }
        const auto trigger = stage == "media-rename" ? QString("prepared") : stage == "generation" ? QString("renamed")
            : stage == "remove" ? QString("published") : QString("generation");
        const auto target = path + (stage == "media-rename" ? "/partials" : stage == "generation" ? "/generations"
            : stage == "remove" ? "/objects" : "");
        auto cache = std::make_unique<CacheStore>(path, std::nullopt, [&](const QString &step) { if (step == trigger) armed = true; });
        cache->configure(1000000, 0);
        {
            SyncFault fault([&](int fd) {
                struct stat st{};
                if (armed && !fstat(fd, &st) && S_ISDIR(st.st_mode)
                    && QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) == target) { armed = false; return true; }
                return false;
            });
            if (stage == "remove") QVERIFY(cache->prune(false).contains("error"));
            else QVERIFY(!publish(*cache, representation("second"), 2));
        }
        QVERIFY(!cache->valid());
        QVERIFY(QFileInfo::exists(path + "/pending.json"));
        if (stage != "remove") QVERIFY(QFileInfo::exists(path + "/objects/" + representation("second").key + ".media"));
        cache.reset();
        CacheStore recovered(path); QVERIFY(recovered.valid());
        const int count = stage == "commit" ? 2 : 1;
        ContentSnapshot consumer(path); QVERIFY(consumer.valid()); QCOMPARE(consumer.entries().size(), count);
        QVERIFY(!QFileInfo::exists(path + "/pending.json"));
    }

    void plannerStorageRecovery()
    {
        QTemporaryDir root; QVERIFY(root.isValid()); qint64 now = 100000;
        const auto key = representation("first").key;
        {
            PlannerState state(root.path(), [&now] { return now; }, [] { return 0; });
            QVERIFY(state.valid());
            QVERIFY(state.failed(key, "StorageError"));
            QCOMPARE(state.nextAttempt(key), now + 30);
        }
        PlannerState state(root.path(), [&now] { return now; }, [] { return 0; });
        QCOMPARE(state.nextAttempt(key), now + 30); now += 30; QVERIFY(state.eligible(key));
        {
            SyncFault fault([](int fd) { struct stat st{}; return !fstat(fd, &st) && S_ISDIR(st.st_mode); });
            QVERIFY(!state.recordPlayback(key, now));
        }
        QVERIFY(state.recordPlayback(key, now));
    }

    void persistedIdentitySurvivesMountDeviceChange()
    {
        QTemporaryDir root;
        const auto path = root.path() + "/cache";
        {
            CacheStore cache(path); cache.configure(1000000, 0);
            QVERIFY(publish(cache, representation("first"), 1));
            QVERIFY(publish(cache, representation("second"), 2));
            auto entries = cache.entries();
            for (qsizetype i = 0; i < entries.size(); ++i) {
                auto entry = entries[i].toObject();
                auto identity = entry.value("identity").toObject();
                identity["device"] = identity.value("device").toInteger() + 100;
                entry["identity"] = identity; entries[i] = entry;
            }
            const QJsonObject index{{"version", 1}, {"entries", entries}};
            const auto bytes = QJsonDocument(index).toJson(QJsonDocument::Compact);
            const auto hash = contentDigest(bytes);
            OwnedDirectory files(cache.path());
            QVERIFY(files.replace("generations/" + hash + ".json", bytes));
            QVERIFY(files.replace("committed.json", QJsonDocument(QJsonObject{{"version", 1},
                {"generation", hash}, {"index", index}}).toJson(QJsonDocument::Compact)));
            QVERIFY(files.replace("current.json", QJsonDocument(QJsonObject{{"version", 1},
                {"generation", hash}}).toJson(QJsonDocument::Compact)));
        }
        CacheStore cache(path); cache.configure(1000000, 0); QVERIFY(cache.valid());
        {
            ContentSnapshot snapshot(path); QVERIFY(snapshot.valid()); QCOMPARE(snapshot.entries().size(), 2);
            QVERIFY(snapshot.available(snapshot.entries()[0].toObject()));
        }
        QCOMPARE(cache.prune(false).value("removedBytes").toInteger(), 4096);
        QCOMPARE(cache.entries().size(), 1);
    }

    void pruneReportsRemovedMediaWhenReceiptCleanupFails()
    {
        QTemporaryDir root; const auto path = root.path() + "/cache"; bool removed = false;
        CacheStore cache(path, std::nullopt, [&](const QString &stage) {
            if (stage != "removed") return;
            removed = true; QVERIFY(QFile::remove(path + "/pending.json")); QVERIFY(QDir().mkdir(path + "/pending.json"));
        });
        cache.configure(1000000, 0); QVERIFY(publish(cache, representation("first"), 1)); QVERIFY(publish(cache, representation("second"), 2));
        const auto media = path + '/' + cache.entries().first().toObject().value("path").toString(); QVERIFY(QFileInfo::exists(media));
        const auto preview = cache.prune(true); QCOMPARE(preview.value("removedFiles").toInt(), 1); QCOMPARE(preview.value("removedBytes").toInteger(), 4096);
        QVERIFY(QFileInfo::exists(media)); QVERIFY(!removed);
        const auto result = cache.prune(false); QVERIFY(removed); QVERIFY(!QFileInfo::exists(media));
        QCOMPARE(result.value("removedFiles").toInt(), 1); QCOMPARE(result.value("removedBytes").toInteger(), 4096); QCOMPARE(result.value("error").toString(), QString("StorageError"));
    }
    void metadataReadWriteLimit()
    {
        QTemporaryDir root; CacheStore cache(root.path() + "/cache"); cache.configure(100000000, 0);
        const QJsonObject prior{{"value", "readable"}};
        QVERIFY(cache.writeMetadata("manifests/test.json", prior));
        const QJsonObject oversized{{"value", QString(SourceResolver::maximumManifest, 'x')}};
        QVERIFY(!cache.writeMetadata("manifests/test.json", oversized));
        QCOMPARE(cache.metadata("manifests/test.json"), prior);
    }

    void plannerReadWriteLimit()
    {
        QTemporaryDir root; const auto key = representation("job").key;
        {
            PlannerState state(root.path(), [] { return 100000; }, [] { return 0; });
            QVERIFY(state.initializeRotation());
            const QJsonObject job{{"state", "queued"}, {"sources", QJsonArray{QString(9 * 1024 * 1024, 'x')}}};
            QVERIFY(!state.saveJob(key, job));
            QVERIFY(state.jobs().isEmpty());
            auto accepted = job;
            accepted["sources"] = QJsonArray{QString(8 * 1024 * 1024 - 2048, 'x')};
            QVERIFY(state.saveJob(key, accepted));
            auto transition = accepted; transition["assetId"] = QString(4096, 'x');
            QVERIFY(!state.saveJob(key, transition));
            QVERIFY(state.capacityExceeded());
            accepted["state"] = "failed"; accepted["errorCode"] = "StorageError"; accepted["finishedAt"] = 100000;
            QVERIFY(state.saveJob(key, accepted));
        }
        PlannerState reopened(root.path(), [] { return 100000; }, [] { return 0; });
        QVERIFY(reopened.valid()); QCOMPARE(reopened.jobs().value(key).toObject().value("state"), "failed");
    }

    void resolver()
    {
        const QJsonObject source{{"id", "fixture"}, {"type", "community"}, {"source", "http://localhost/pack"}};
        const QUrl base("http://localhost/pack/manifest.json");
        QCOMPARE(SourceResolver::manifestUrl(source), base);
        const auto wrapper = SourceResolver::parse(source, base, "{\"manifestUrl\":\"../entries.json\"}");
        QVERIFY(wrapper.valid()); QCOMPARE(wrapper.next, QUrl("http://localhost/entries.json"));
        const QJsonArray assets{
            QJsonObject{{"id", "../large"}, {"url-1080-H264", "large.mp4"}, {"url-4K-SDR", "large4k.mp4"},
                {"sizes", QJsonObject{{"url-1080-H264", 500}, {"url-4K-SDR", 900}}}},
            QJsonObject{{"id", "unknown"}, {"url-1080-H264", "unknown.mp4"}},
            QJsonObject{{"id", "small"}, {"url-1080-H264", "small.mp4"}, {"sizes", QJsonObject{{"url-1080-H264", 100}}},
                {"title", "Mountain"}, {"pointsOfInterest", QJsonObject{{"0", "Summit"}}}}};
        const auto bytes = QJsonDocument(QJsonObject{{"assets", assets}}).toJson();
        const auto manifest = SourceResolver::parse(source, base, bytes);
        QVERIFY(manifest.valid()); QCOMPARE(manifest.representations.size(), 4);
        const auto automatic = SourceResolver::select(manifest.representations, source, 2160, {1080}, false);
        QCOMPARE(automatic.size(), 3); QCOMPARE(automatic[0].assetId, "small");
        QCOMPARE(automatic[1].assetId, "../large"); QCOMPARE(automatic[2].bytes, -1);
        for (const auto &rep : automatic) { QCOMPARE(rep.height, 1080); QVERIFY(contentKey(rep.key)); }
        QVERIFY(SourceResolver::select(manifest.representations, source, 0, {}, false).isEmpty());
        const auto manual = SourceResolver::select(manifest.representations, source, 2160, {}, true);
        QCOMPARE(manual[1].height, 2160);
        auto disabled = source; disabled["enabled"] = false;
        QVERIFY(SourceResolver::select(manifest.representations, disabled, 2160, {1080}, false).isEmpty());
        QVERIFY(SourceResolver::select(manifest.representations, disabled, 2160, {}, true).isEmpty());
        auto band = source; band["maxResolution"] = 1080;
        for (const auto &rep : SourceResolver::select(manifest.representations, band, 2160, {}, true)) QCOMPARE(rep.height, 1080);
        const auto meta = automatic[0].metadata;
        QCOMPARE(meta.value("pointsOfInterest").toObject().value("0").toString(), "Summit");
        QVERIFY(!SourceResolver::parse(source, QUrl("https://localhost/m.json"), "{\"manifestUrl\":\"http://localhost/down\"}").valid());
        QVERIFY(!SourceResolver::remoteUrl(QUrl("file:///etc/passwd")));
        for (const auto &url : {"http://user:password@localhost/manifest.json", "https://user@localhost/clip",
                 "http://user%3Apassword@localhost/clip"}) {
            QVERIFY(!SourceResolver::remoteUrl(QUrl(url)));
            QVERIFY(SourceResolver::resolveRemote(base, QUrl(url)).isEmpty());
        }
        const auto apple = SourceResolver::parse(source, QUrl("https://sylvan.apple.com/catalogue.json"),
            "{\"assets\":[{\"id\":\"old\",\"url-1080-H264\":\"http://sylvan.apple.com/old.mp4\"}]}");
        QVERIFY(apple.valid()); QCOMPARE(apple.representations.first().url, QUrl("https://sylvan.apple.com/old.mp4"));
        for (const auto &reference : {"", "  "}) {
            const auto invalid = QJsonDocument(QJsonObject{{"assets", QJsonArray{QJsonObject{{"id", "empty"}, {"url-1080-H264", reference}}}}}).toJson();
            QVERIFY(!SourceResolver::parse(source, base, invalid).valid());
            const auto invalidWrapper = QJsonDocument(QJsonObject{{"manifestUrl", reference}}).toJson();
            QVERIFY(!SourceResolver::parse(source, base, invalidWrapper).valid());
            QVERIFY(SourceResolver::resolveRemote(base, QUrl(reference)).isEmpty());
        }
        QVERIFY(SourceResolver::resolveRemote(QUrl("https://localhost/manifest"), QUrl("http://localhost/clip")).isEmpty());
        QCOMPARE(SourceResolver::resolveRemote(base, QUrl("clip.mp4")), QUrl("http://localhost/pack/clip.mp4"));
    }

    void selectedTarMember()
    {
        const QJsonObject source{{"id", "fixture"}};
        const QByteArray json("{\"assets\":[{\"id\":\"one\",\"url-1080-H264\":\"one.mp4\"}]}");
        for (const auto &name : {"entries.json", "./entries.json", "../entries.json", "nested/entries.json"}) {
            QByteArray tar(16384, 0); size_t size = 0;
            archive *writer = archive_write_new();
            archive_write_set_format_ustar(writer);
            QCOMPARE(archive_write_open_memory(writer, tar.data(), tar.size(), &size), ARCHIVE_OK);
            auto *entry = archive_entry_new();
            archive_entry_set_pathname(entry, name); archive_entry_set_filetype(entry, AE_IFREG);
            archive_entry_set_perm(entry, 0600); archive_entry_set_size(entry, json.size());
            QCOMPARE(archive_write_header(writer, entry), ARCHIVE_OK);
            QCOMPARE(archive_write_data(writer, json.data(), json.size()), json.size());
            archive_entry_free(entry); archive_write_close(writer); archive_write_free(writer); tar.resize(size);
            const auto manifest = SourceResolver::parse(source, QUrl("http://localhost/a.tar"), tar);
            QCOMPARE(manifest.valid(), QByteArray(name) == "entries.json" || QByteArray(name) == "./entries.json");
        }
    }

    void cacheAccountingAndOwnership()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache"); QVERIFY(cache.valid()); cache.configure(16384, 0);
        CacheStore duplicate(root.path() + "/cache"); QVERIFY(!duplicate.valid());
        for (const auto cap : {quint64(0), quint64(1)}) {
            CacheStore tiny(root.path() + "/tiny-" + QString::number(cap), cap);
            QVERIFY(!tiny.valid()); QCOMPARE(tiny.usage().bytes, quint64(0));
        }
        QVERIFY(publish(cache, representation("first"), 1));
        const auto usage = cache.usage(); QVERIFY(usage.safe); QVERIFY(usage.bytes >= 4096); QCOMPARE(usage.reserved, quint64(0));
        const auto capacity = quint64(16384) - usage.bytes;
        QVERIFY(cache.reserve(capacity)); QVERIFY(!cache.canWrite(1));
        QVERIFY(cache.canWrite(1, true)); cache.releaseReservation();
        QVERIFY(!cache.reserve(capacity + 1));
        cache.configure(0, 0); QVERIFY(!cache.canWrite(1)); QVERIFY(!cache.reserve(1));
        cache.configure(1000000, 0); QVERIFY(cache.writeMetadata("manifests/one.json", {{"data", "metadata counts"}}));
        QVERIFY(cache.usage().bytes > usage.bytes);
        const auto personal = root.path() + "/personal";
        QDir().mkdir(personal); QFile file(personal + "/keep"); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("mine"); file.close();
        CacheStore unowned(personal); QVERIFY(!unowned.valid()); QVERIFY(QFileInfo::exists(personal + "/keep"));
        QVERIFY(QFile::link(personal, root.path() + "/cache/escape"));
        QVERIFY(!cache.canWrite(1)); QVERIFY(!cache.usage().safe);
        QVERIFY(!OwnedDirectory(cache.path()).replace("escape/keep", "changed"));
        QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), "mine");
    }

    void posterAccountingAndReclamation()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache");
        QVERIFY(cache.valid());
        cache.configure(1000000, 0);
        const auto first = representation("old-poster"), second = representation("kept-poster");
        QVERIFY(publish(cache, first, 1));
        QVERIFY(publish(cache, second, 2));
        QCOMPARE(cache.nextProbeBackfill(), first.key);
        cache.recordProbeBackfillAttempt(first.key);
        QCOMPARE(cache.nextProbeBackfill(), second.key);
        QVERIFY(cache.posterFile(first.key).isEmpty());
        QVERIFY(cache.posterFile(second.key).isEmpty());

        QImage image(posterExtent, 270, QImage::Format_RGB32);
        image.fill(Qt::cyan);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&buffer, "jpeg", 80));
        const auto before = cache.usage().bytes;
        QVERIFY(!cache.storePoster(first.key, "invalid JPEG"));
        QCOMPARE(cache.usage().bytes, before);
        cache.configure(before, 0);
        const auto prior = cache.entries();
        QVERIFY(cache.storePoster(first.key, jpeg));
        QVERIFY(cache.storePoster(second.key, jpeg));
        QCOMPARE(cache.entries(), prior);
        QCOMPARE(cache.usage().bytes, before);
        QCOMPARE(cache.usage().bytes, directBytes(cache.path()));
        QVERIFY(!cache.posterFile(first.key).isEmpty());
        QVERIFY(!cache.posterFile(second.key).isEmpty());

        const auto firstPoster = cache.posterFile(first.key);
        const auto secondPoster = cache.posterFile(second.key);
        QCOMPARE(QFileInfo(firstPoster).size(), jpeg.size());
        QCOMPARE(QFileInfo(secondPoster).size(), jpeg.size());
        QCOMPARE(QFileInfo(firstPoster).absolutePath(), root.path() + "/posters");
        QVERIFY(QFileInfo::exists(firstPoster));
        QVERIFY(QFileInfo::exists(secondPoster));
        QCOMPARE(cache.prune(true).value("removedBytes").toInteger(), 4096);
        QVERIFY(QFileInfo::exists(firstPoster));
        QCOMPARE(cache.prune(false).value("removedBytes").toInteger(), 4096);
        QVERIFY(!QFileInfo::exists(firstPoster));
        QVERIFY(QFileInfo::exists(secondPoster));
        QCOMPARE(cache.usage().bytes, directBytes(cache.path()));

        const auto orphan = root.path() + "/posters/" + contentDigest("orphan") + ".jpg";
        QVERIFY(QFile::copy(secondPoster, orphan));
        QVERIFY(cache.recover());
        QVERIFY(!QFileInfo::exists(orphan));
        QVERIFY(QFileInfo::exists(secondPoster));
        QVERIFY(QFile::remove(secondPoster));
        QVERIFY(QDir().mkdir(secondPoster)); // Real path write refusal, not a cache-cap failure.
        QTest::ignoreMessage(QtWarningMsg, qPrintable("Could not save a poster for clip " + second.key));
        QVERIFY(!cache.storePoster(second.key, jpeg));
        QVERIFY(cache.posterFile(second.key).isEmpty());
        QVERIFY(cache.contains(second.key));
    }

    void sidecarsRespectReserveWithoutManagedQuota()
    {
        QTemporaryDir root; CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        const auto existing = representation("existing"), missing = representation("missing"), timeOnly = representation("time-only");
        for (const auto &clip : {existing, missing, timeOnly}) QVERIFY(publish(cache, clip, 1));
        QImage image(posterExtent, 270, QImage::Format_RGB32); image.fill(Qt::cyan);
        QByteArray jpeg; QBuffer buffer(&jpeg); QVERIFY(image.save(&buffer, "jpeg", 80));
        const QJsonObject probe{{"posterTime", 2.}, {"stillTime", 3.}, {"daylight", "day"}};
        cache.storeBackfill(existing.key, probe, jpeg, jpeg);
        QVERIFY(cache.storePoster(timeOnly.key, jpeg));
        const auto keptStill = cache.stillRecord(existing.key).path;
        QVERIFY(!keptStill.isEmpty());
        const auto before = cache.usage().bytes;
        const OwnedDirectory posters(root.path() + "/posters"), stills(root.path() + "/stills"), daylight(root.path() + "/daylight");
        const auto reserve = std::max({posters.available(), stills.available(), daylight.available()}) + 1024 * 1024;
        cache.configure(before, reserve);
        QTest::ignoreMessage(QtWarningMsg, qPrintable("Could not save a poster for clip " + missing.key));
        QVERIFY(!cache.storePoster(missing.key, jpeg));
        cache.storeBackfill(missing.key, probe, jpeg, jpeg);
        cache.storeBackfill(timeOnly.key, probe, jpeg, jpeg);
        auto changed = probe; changed["posterTime"] = 8.;
        cache.storeBackfill(existing.key, changed, jpeg, jpeg);
        QCOMPARE(cache.posterTime(cache.entries().first().toObject()), 2.);
        QCOMPARE(cache.stillRecord(existing.key).path, keptStill);
        QCOMPARE(cache.daylightClass(existing.key), QString("day"));
        QVERIFY(cache.posterFile(missing.key).isEmpty());
        for (const auto &clip : {missing, timeOnly}) {
            QVERIFY(posters.read(clip.key + ".json", 4096).isEmpty());
            QVERIFY(stills.read(clip.key + ".jpg", maximumStillBytes).isEmpty());
            QVERIFY(stills.read(clip.key + ".json", 4096).isEmpty());
            QCOMPARE(cache.daylightClass(clip.key), QString("unknown"));
        }
        QCOMPARE(cache.usage().bytes, before);
        cache.configure(before, 0); // Sidecars remain publishable at the managed cap.
        for (const auto &clip : {missing, timeOnly}) {
            cache.storeBackfill(clip.key, probe, jpeg, jpeg);
            QVERIFY(!cache.posterFile(clip.key).isEmpty()); QVERIFY(!cache.stillRecord(clip.key).path.isEmpty());
            QCOMPARE(cache.daylightClass(clip.key), QString("day"));
            QVERIFY(!posters.read(clip.key + ".json", 4096).isEmpty());
        }
        QCOMPARE(cache.usage().bytes, before); QCOMPARE(cache.usage().bytes, directBytes(cache.path()));
    }

    void completedMediaSurvivesSidecarReserveRefusal()
    {
        QTemporaryDir root; bool refuse = false;
        CacheStore cache(root.path() + "/cache", std::nullopt, [&](const QString &step) { if (step == "published") refuse = true; });
        cache.configure(1000000, 0);
        QImage image(posterExtent, 270, QImage::Format_RGB32); image.fill(Qt::cyan);
        QByteArray jpeg; QBuffer buffer(&jpeg); QVERIFY(image.save(&buffer, "jpeg", 80));
        QSet<QString> checked;
        availableOverride = [&](int fd, struct statvfs &stats) {
            const auto destination = QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd));
            if (refuse && destination != cache.path()) {
                checked.insert(destination); stats.f_bavail = 0;
            }
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        const auto clip = representation("complete");
        const int fd = cache.openPartial(clip.key, true); QVERIFY(fd >= 0);
        QVERIFY(cache.append(fd, "media")); cache.closePartial(fd);
        QTest::ignoreMessage(QtWarningMsg, qPrintable("Could not save a poster for clip " + clip.key));
        const QJsonObject probe{{"initialFrameDecoded", true}, {"poster", true}, {"posterTime", 1.}, {"stillTime", 2.}, {"daylight", "night"}};
        QVERIFY(cache.complete(clip, probe, 1, {}, jpeg, jpeg));
        QVERIFY(cache.contains(clip.key)); QVERIFY(cache.posterFile(clip.key).isEmpty());
        QVERIFY(cache.stillRecord(clip.key).path.isEmpty()); QCOMPARE(cache.daylightClass(clip.key), QString("unknown"));
        const QSet<QString> expected{root.path() + "/posters", root.path() + "/stills", root.path() + "/daylight"};
        QCOMPARE(checked, expected);
        QVERIFY(cache.nextProbeBackfill().isEmpty());
        const auto before = cache.usage().bytes;
        refuse = false; cache.configure(before, 0);
        QCOMPARE(cache.nextProbeBackfill(), clip.key);
        cache.storeBackfill(clip.key, probe, jpeg, jpeg);
        QVERIFY(!cache.posterFile(clip.key).isEmpty()); QVERIFY(!cache.stillRecord(clip.key).path.isEmpty());
        QCOMPARE(cache.daylightClass(clip.key), QString("night")); QCOMPARE(cache.usage().bytes, before);
    }

    void stillReceiptHasIndependentReserveAdmission()
    {
        QTemporaryDir root; CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        const auto clip = representation("still"); QVERIFY(publish(cache, clip, 1));
        QImage image(posterExtent, 270, QImage::Format_RGB32); image.fill(Qt::cyan);
        QByteArray jpeg; QBuffer buffer(&jpeg); QVERIFY(image.save(&buffer, "jpeg", 80));
        const QJsonObject probe{{"posterTime", 1.}, {"stillTime", 2.}, {"daylight", "day"}};
        cache.storeBackfill(clip.key, probe, jpeg, jpeg);
        QVERIFY(!cache.stillRecord(clip.key).path.isEmpty());
        const OwnedDirectory stills(root.path() + "/stills");
        const auto oldReceipt = stills.read(clip.key + ".json", 4096);
        // Keep the original inode alive across both replacements. The new
        // JPEG has identical bytes; inode reuse on a coarse clock could
        // otherwise make the fixture's old receipt match it again.
        const int original = stills.open(clip.key + ".jpg", O_RDONLY);
        QVERIFY(original >= 0);
        const auto closeOriginal = qScopeGuard([original] { close(original); });
        QVERIFY(stills.replace(clip.key + ".jpg", "invalidated"));
        QVERIFY(cache.stillRecord(clip.key).path.isEmpty());
        int checks = 0;
        availableOverride = [&](int fd, struct statvfs &stats) {
            if (QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) != stills.path()) return;
            if (++checks >= 2) stats.f_bavail = 0;
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        const auto before = cache.usage().bytes; cache.configure(before, 0);
        cache.storeBackfill(clip.key, probe, jpeg, jpeg);
        QCOMPARE(checks, 2); QCOMPARE(stills.read(clip.key + ".jpg", maximumStillBytes), jpeg);
        QCOMPARE(stills.read(clip.key + ".json", 4096), oldReceipt);
        QVERIFY(cache.stillRecord(clip.key).path.isEmpty());
        QVERIFY(cache.nextProbeBackfill().isEmpty());
        struct stat beforeRetry{}, afterRetry{};
        QVERIFY(stills.identity(clip.key + ".jpg", beforeRetry));
        availableOverride = {};
        QCOMPARE(cache.nextProbeBackfill(), clip.key);
        cache.storeBackfill(clip.key, probe, jpeg, jpeg);
        QVERIFY(!cache.stillRecord(clip.key).path.isEmpty()); QCOMPARE(cache.usage().bytes, before);
        QVERIFY(stills.identity(clip.key + ".jpg", afterRetry));
        QVERIFY(OwnedDirectory::same(beforeRetry, afterRetry));
    }

    void reserveAdmissionRoundsPoster()
    {
        QTemporaryDir root;
        CacheStore cache(root.path() + "/cache");
        cache.configure(1000000, 0);
        const auto clip = representation("poster");
        QVERIFY(publish(cache, clip, 1));
        QImage image(posterExtent, 270, QImage::Format_RGB32);
        image.fill(Qt::cyan);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        QVERIFY(image.save(&buffer, "jpeg", 80));
        QVERIFY(jpeg.size() < 4095);
        const auto posters = root.path() + "/posters";
        availableOverride = [&](int fd, struct statvfs &stats) {
            if (QFile::symLinkTarget("/proc/self/fd/" + QString::number(fd)) == posters) {
                stats.f_frsize = 4096;
                stats.f_bavail = 1;
            }
        };
        const auto reset = qScopeGuard([] { availableOverride = {}; });
        cache.configure(1000000, 1);
        QTest::ignoreMessage(QtWarningMsg, qPrintable("Could not save a poster for clip " + clip.key));
        QVERIFY(!cache.storePoster(clip.key, jpeg));
        QVERIFY(cache.posterFile(clip.key).isEmpty());
        cache.configure(1000000, 0);
        QVERIFY(cache.storePoster(clip.key, jpeg));
        QVERIFY(!cache.posterFile(clip.key).isEmpty());
    }

    void localizedGenerationDetails()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        const QJsonObject source{{"id", "fixture"}, {"type", "apple"}, {"source", "http://localhost/a.tar"}, {"name", "Fixture"}};
        const QJsonArray sources{source};
        const auto rep = representation("one.mp4");
        cache.setDetailsConfig("en", sources);
        QVERIFY(publish(cache, rep, 1));
        ContentSnapshot before(cache.path());
        QVERIFY(before.valid());
        QCOMPARE(before.entries().first().toObject().value("details").toObject().value("name").toString(), "Mountains");

        const QJsonObject metadata{{"localizedNameKey", "title"}, {"pointsOfInterest", QJsonObject{{"5", "point"}}},
                                   {"categories", QJsonArray{"mountain"}}};
        const QJsonObject strings{{"de", QJsonObject{{"title", "Berge"}, {"point", "Gipfel"}, {"mountains", "Gebirge"}}},
                                  {"en", QJsonObject{{"title", "Ridge"}, {"point", "Summit"}, {"mountains", "Mountains"}}}};
        const QJsonObject record{{"signature", SourceResolver::recordSignature(source)}, {"strings", strings},
            {"categoryNames", QJsonObject{{"mountain", QJsonObject{{"localizedNameKey", "mountains"}}}}},
            {"representations", QJsonArray{QJsonObject{{"key", rep.key}, {"sourceId", rep.sourceId}, {"metadata", metadata}}}}};
        QVERIFY(cache.writeMetadata(SourceResolver::recordPath(rep.sourceId), record));
        QVERIFY(cache.publishDetails());
        ContentSnapshot english(cache.path());
        QVERIFY(english.valid());
        QVERIFY(english.generation() != before.generation());
        QCOMPARE(english.entries().first().toObject().value("details").toObject().value("name").toString(), "Ridge");

        cache.setDetailsConfig("de", sources);
        QVERIFY(cache.publishDetails());
        ContentSnapshot german(cache.path());
        QVERIFY(german.valid());
        QVERIFY(german.generation() != english.generation());
        const auto marker = german.entries().first().toObject().value("details").toObject();
        QCOMPARE(marker.value("name").toString(), "Berge");
        QCOMPARE(marker.value("category").toString(), "Gebirge");
        QCOMPARE(marker.value("sourceName").toString(), "Fixture");
        const QJsonArray germanCaption{QJsonObject{{"at", 5}, {"text", "Gipfel"}}};
        QCOMPARE(marker.value("captions").toArray(), germanCaption);
        QCOMPARE(english.entries().first().toObject().value("details").toObject().value("name").toString(), "Ridge");
        QVERIFY(cache.publishDetails());
        ContentSnapshot unchanged(cache.path());
        QCOMPARE(unchanged.generation(), german.generation());

        LocalContent local;
        local.freeze(cache.path(), root.path() + "/state", sources.toVariantList());
        const auto details = local.lookup(german.entries().first().toObject().value("path").toString()).value("details").toMap();
        QCOMPARE(details.value("name").toString(), "Berge");
        QCOMPARE(details.value("captions").toList().first().toMap().value("text").toString(), "Gipfel");
    }

    void snapshotPinningAndRestart()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto directory = root.path() + "/cache";
        auto cache = std::make_unique<CacheStore>(directory); QVERIFY(cache->valid()); cache->configure(1000000, 0);
        QVERIFY(publish(*cache, representation("first"), 1));
        auto snapshot = std::make_unique<ContentSnapshot>(directory); QVERIFY(snapshot->valid());
        QCOMPARE(snapshot->entries().size(), 1); const auto frozen = snapshot->generation();
        QVERIFY(publish(*cache, representation("second"), 2));
        QCOMPARE(snapshot->entries().size(), 1); QCOMPARE(snapshot->generation(), frozen);
        auto respawn = std::make_unique<ContentSnapshot>(directory, frozen);
        QVERIFY(respawn->valid()); QCOMPARE(respawn->entries().size(), 1);
        QCOMPARE(respawn->generation(), frozen);
        ContentSnapshot frozenEmpty(directory, QString());
        QVERIFY(!frozenEmpty.valid()); QVERIFY(frozenEmpty.entries().isEmpty());
        QVERIFY(cache->prune(false).value("protected").toBool());
        cache.reset(); cache = std::make_unique<CacheStore>(directory); QVERIFY(cache->valid()); cache->configure(1000000, 0);
        QVERIFY(cache->prune(false).value("protected").toBool());
        const QJsonArray sources{QJsonObject{{"id", "fixture"}, {"type", "community"}, {"name", "Renamed"}}};
        QCOMPARE(snapshot->forSources(sources).at(0).toObject().value("sourceName").toString(), "Renamed");
        auto disabled = sources[0].toObject(); disabled["enabled"] = false;
        QVERIFY(snapshot->forSources({disabled}).isEmpty());
        QCOMPARE(snapshot->entries().size(), 1); // Selection is not ownership.
        QVERIFY(snapshot->forSources({}).isEmpty());
        snapshot.reset();
        // The respawned client also pins the original generation until exit.
        QVERIFY(cache->prune(false).value("protected").toBool());
        respawn.reset();
        QCOMPARE(cache->prune(true).value("removedBytes").toInteger(), 4096);
        QCOMPARE(cache->entries().size(), 2);
        QCOMPARE(cache->prune(false).value("removedBytes").toInteger(), 4096);
        QCOMPARE(cache->entries().size(), 1);
        ContentSnapshot next(directory); QVERIFY(next.valid()); QCOMPARE(next.entries().size(), 1);
        QCOMPARE(next.entries().at(0).toObject().value("assetId").toString(), "second");
        QVERIFY(ContentSnapshot::reportPlayback(root.path() + "/state", representation("second").key, 123));
        QCOMPARE(ContentSnapshot::lastPlayback(root.path() + "/state").value("playedAt").toInteger(), 123);
    }

    void nonblockingAndCorruption()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0); QVERIFY(cache.valid());
        QVERIFY(publish(cache, representation("first"), 1));
        OwnedDirectory files(cache.path());
        int lock = files.open("playback.lock", O_RDWR); QVERIFY(lock >= 0); QCOMPARE(flock(lock, LOCK_EX | LOCK_NB), 0);
        ContentSnapshot contended(cache.path()); QVERIFY(!contended.valid()); QVERIFY(contended.entries().isEmpty()); close(lock);
        QVERIFY(files.replace("current.json", "bad"));
        ContentSnapshot corrupt(cache.path()); QVERIFY(!corrupt.valid()); QVERIFY(corrupt.entries().isEmpty());
        QVERIFY(!files.replace("../escape", "bad"));
        QVERIFY(!files.replace("/absolute", "bad"));
    }

    void sharedPlayableInventory()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir().mkpath(root.filePath("local")));
        const OwnedDirectory directory(root.filePath("local"));
        QVERIFY(directory.replace("good.MP4", "media"));
        QVERIFY(directory.replace("other.webm", "media"));
        QVERIFY(directory.replace("ignored.txt", "not a clip"));
        QVERIFY(directory.replace("empty.mp4", {}));
        QVERIFY(OwnedDirectory(root.path()).replace("home.mp4", "home media"));
        CacheStore cache(root.filePath("managed-v1"));
        cache.configure(1000000, 0);
        QVERIFY(cache.valid());
        const auto managed = representation("downloaded");
        QVERIFY(publish(cache, managed, 1));
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        QImage image(960, 640, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(&buffer, "JPEG", 85));
        cache.storeBackfill(managed.key, {{"stillTime", 0.3}}, {}, jpeg);
        QVERIFY(!cache.stillRecord(managed.key).path.isEmpty());
        const QJsonArray sources{
            QJsonObject{{"id", "fixture"}, {"type", "community"}, {"name", "Downloaded"}},
            QJsonObject{{"id", "only"}, {"type", "file"}, {"source", "~/local/good.MP4"}},
            QJsonObject{{"id", "folder"}, {"type", "folder"}, {"source", "$HOME/local"}},
            QJsonObject{{"id", "home"}, {"type", "folder"}, {"source", "$HOME"}},
            QJsonObject{{"id", "disabled"}, {"type", "folder"}, {"source", "$HOME/local"}, {"enabled", false}},
            QJsonObject{{"id", "gone"}, {"type", "file"}, {"source", "~/gone.mp4"}}};
        const ContentSnapshot snapshot(cache.path());
        const auto rows = readPlayableVideos(sources, snapshot.forSources(sources), cache.path(), root.path());
        const auto local = rows.value("only").toList();
        QCOMPARE(local.size(), 1);
        QVERIFY(local.first().toMap().value("local").toBool());
        QVERIFY(local.first().toMap().value("stillPath").toString().isEmpty());
        QCOMPARE(rows.value("folder").toList().size(), 2);
        QCOMPARE(rows.value("home").toList().size(), 1);
        QCOMPARE(rows.value("home").toList().first().toMap().value("path").toString(), root.filePath("home.mp4"));
        QVERIFY(!rows.contains("disabled") && !rows.contains("gone"));
        const auto downloads = rows.value("fixture").toList();
        QCOMPARE(downloads.size(), 1);
        QCOMPARE(downloads.first().toMap().value("stillTime").toDouble(), 0.3);
        QCOMPARE(downloads.first().toMap().value("stillPath").toString(), cache.stillRecord(managed.key).path);
        LocalContent content;
        content.freeze(cache.path(), {}, {sources.first().toObject().toVariantMap()});
        content.scanVideos(cache.path(), {sources.first().toObject().toVariantMap()});
        QTRY_VERIFY(content.inventoryReady());
        QCOMPARE(content.videosFor("fixture"), downloads);
        QVERIFY(QFile::remove(cache.stillRecord(managed.key).path));
        const auto missing = readPlayableVideos(sources, snapshot.forSources(sources), cache.path(), root.path());
        QVERIFY(missing.value("fixture").toList().first().toMap().value("stillPath").toString().isEmpty());
    }

    void localFallbackInventory()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0); QVERIFY(cache.valid());
        QVERIFY(publish(cache, representation("other"), 1));
        QVERIFY(publish(cache, representation("last"), 2));
        const auto state = root.path() + "/state";
        QVERIFY(ContentSnapshot::reportPlayback(state, representation("last").key, 123));
        const QVariantList sources{QVariantMap{{"id", "fixture"}, {"type", "community"}, {"name", "Fixture"}}};
        LocalContent content;
        content.freeze(cache.path(), state, sources);
        const auto last = cache.path() + "/objects/" + representation("last").key + ".media";
        const auto other = cache.path() + "/objects/" + representation("other").key + ".media";
        QCOMPARE(content.lastPlayedPath(), last);
        auto disabledSource = sources[0].toMap(); disabledSource["enabled"] = false;
        LocalContent disabled;
        disabled.freeze(cache.path(), state, {disabledSource});
        QVERIFY(disabled.forSource("fixture").isEmpty());
        QCOMPARE(disabled.lastPlayedPath(), QString());
        // A later source change cannot rewrite an already-frozen consumer.
        content.freeze(cache.path(), state, {disabledSource});
        QCOMPARE(content.forSource("fixture").size(), 2);
        QVERIFY(content.available(last)); QVERIFY(content.available(other));
        QSignalSpy recency(&content, &LocalContent::changed);
        content.reportPlayback(other);
        QCOMPARE(recency.size(), 1); QCOMPARE(content.lastPlayedPath(), other);
        QVERIFY(ContentSnapshot::reportPlayback(state, representation("last").key, 124));
        QVERIFY(QFile::remove(last));
        QVERIFY(!content.available(last)); QCOMPARE(content.lastPlayedPath(), QString());
        // One missing last-played object must not poison its valid sibling.
        LocalContent missingLast;
        missingLast.freeze(cache.path(), state, sources);
        QCOMPARE(missingLast.forSource("fixture").size(), 1);
        QCOMPARE(missingLast.forSource("fixture")[0].toMap().value("path").toString(), other);
        QVERIFY(missingLast.available(other)); QCOMPARE(missingLast.lastPlayedPath(), QString());
        LocalContent removedSources;
        removedSources.freeze(cache.path(), state, {});
        QVERIFY(removedSources.forSource("fixture").isEmpty()); QCOMPARE(removedSources.lastPlayedPath(), QString());
        // Keep the old inode alive so even a same-tick, same-size replacement
        // cannot happen to have identical filesystem metadata.
        QFile original(other); QVERIFY(original.open(QIODevice::ReadOnly));
        QVERIFY(QFile::remove(other));
        QFile replacement(other); QVERIFY(replacement.open(QIODevice::WriteOnly));
        QCOMPARE(replacement.write(QByteArray(4096, 'x')), qint64(4096)); replacement.close();
        QVERIFY(!missingLast.available(other));
        LocalContent empty;
        empty.freeze(cache.path(), state, sources);
        QVERIFY(empty.forSource("fixture").isEmpty()); QCOMPARE(empty.lastPlayedPath(), QString());
    }

    void loweredCapReclamation()
    {
        QTemporaryDir root; CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0);
        QVERIFY(publish(cache, representation("first"), 1));
        QVERIFY(publish(cache, representation("second"), 2));
        auto reader = std::make_unique<ContentSnapshot>(cache.path()); QVERIFY(reader->valid());
        const auto original = cache.usage().bytes;
        cache.configure(0, 0);
        QVERIFY(cache.prune(false).value("protected").toBool()); QCOMPARE(cache.usage().bytes, original);
        QVERIFY(!cache.canWrite(1));
        reader.reset();
        QCOMPARE(cache.prune(false).value("removedBytes").toInteger(), 4096);
        QCOMPARE(cache.entries().size(), 1); QVERIFY(cache.usage().bytes < original);
        QVERIFY(!cache.canWrite(1));
        ContentSnapshot fallback(cache.path()); QVERIFY(fallback.valid());
        QCOMPARE(fallback.entries()[0].toObject().value("assetId").toString(), "second");
    }

    void corruptPointerRecovery()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto path = root.path() + "/cache";
        auto cache = std::make_unique<CacheStore>(path); QVERIFY(cache->valid()); cache->configure(1000000, 0);
        QVERIFY(publish(*cache, representation("first"), 1));
        QVERIFY(publish(*cache, representation("second"), 2));
        const auto entries = cache->entries();
        QVERIFY(OwnedDirectory(cache->path()).replace("current.json", "corrupt pointer"));
        cache.reset();
        cache = std::make_unique<CacheStore>(path);
        QVERIFY(cache->valid()); QCOMPARE(cache->entries(), entries);
        {
            ContentSnapshot recovered(path); QVERIFY(recovered.valid()); QCOMPARE(recovered.entries().size(), 2);
            QVERIFY(OwnedDirectory(cache->path()).replace("generations/" + recovered.generation() + ".json", "corrupt generation"));
        }
        cache.reset(); cache = std::make_unique<CacheStore>(path);
        QVERIFY(cache->valid()); QCOMPARE(cache->entries(), entries);
        ContentSnapshot recovered(path); QVERIFY(recovered.valid()); QCOMPARE(recovered.entries().size(), 2);
    }

    void crashTransactions_data()
    {
        QTest::addColumn<QString>("operation");
        QTest::addColumn<QString>("step");
        for (const auto &operation : {"publish", "remove"}) {
            for (const auto &step : {"prepared", "generation", "committed", "published"})
                QTest::newRow(qPrintable(QString(operation) + '-' + step)) << QString(operation) << QString(step);
        }
        QTest::newRow("publish-renamed") << QString("publish") << QString("renamed");
        QTest::newRow("remove-unlinked") << QString("remove") << QString("removed");
    }

    void crashTransactions()
    {
        QFETCH(QString, operation); QFETCH(QString, step);
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto path = root.path() + "/cache";
        {
            CacheStore cache(path); QVERIFY(cache.valid()); cache.configure(1000000, 0);
            QVERIFY(publish(cache, representation("first"), 1));
            if (operation == "remove") QVERIFY(publish(cache, representation("second"), 2));
        }
        const auto pid = fork(); QVERIFY(pid >= 0);
        if (pid == 0) {
            CacheStore cache(path, std::nullopt, [&step](const QString &point) { if (point == step) _exit(77); });
            cache.configure(1000000, 0);
            if (!cache.valid()) _exit(78);
            if (operation == "publish") publish(cache, representation("second"), 2);
            else cache.prune(false);
            _exit(79);
        }
        int status = 0; QCOMPARE(waitpid(pid, &status, 0), pid);
        QVERIFY(WIFEXITED(status)); QCOMPARE(WEXITSTATUS(status), 77);
        const bool committed = step == "committed" || step == "published" || step == "removed";
        CacheStore cache(path); QVERIFY(cache.valid()); cache.configure(1000000, 0);
        const int count = operation == "publish" ? (committed ? 2 : 1) : (committed ? 1 : 2);
        QCOMPARE(cache.entries().size(), count);
        ContentSnapshot snapshot(path); QVERIFY(snapshot.valid()); QCOMPARE(snapshot.entries().size(), count);
        QVERIFY(cache.usage().safe); QCOMPARE(cache.usage().reserved, quint64(0));
        QVERIFY(!QFileInfo::exists(path + "/pending.json"));
        const auto key = representation(operation == "publish" ? "second" : "first").key;
        if (operation == "publish" && !committed) {
            QVERIFY(!QFileInfo::exists(path + "/objects/" + key + ".media"));
            QFile part(path + "/partials/" + key + ".part"); QVERIFY(part.open(QIODevice::ReadOnly));
            QCOMPARE(part.readAll(), QByteArray(4096, 'x'));
        }
        if (operation == "remove" && committed) QVERIFY(!QFileInfo::exists(path + "/objects/" + key + ".media"));
    }

    void nativeEpisodeTheme()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto previous = qgetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
        const auto restoreEnv = qScopeGuard([&] {
            if (previous.isNull()) qunsetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
            else qputenv("AERIAL_LOCK_PLAYBACK_EPISODE", previous);
        });
        const QString bundle = QStringLiteral(AERIAL_TEST_SOURCE);
        LocalContent content;
        const QStringList expected{"Clockwork.qml", "Enfield.qml", "Macintosh.qml", "MaterialYou.qml",
                                   "Minimal.qml", "Windows7.qml"};
        QCOMPARE(content.episodeThemeCandidates(bundle, {}), expected);
        QVERIFY(QDir(root.path()).mkdir("themes"));
        const OwnedDirectory user(root.filePath("themes"));
        QVERIFY(user.replace("Macintosh.qml", "edited"));
        QVERIFY(user.replace("Custom.qml", "user fixture"));
        QVERIFY(user.replace("Additional.qml", "user fixture"));
        QVERIFY(user.replace("Invalid..qml", "invalid name"));
        QVERIFY(user.replace("Upper.QML", "not a theme"));
        QVERIFY(QDir(root.filePath("themes")).mkdir("Directory.qml"));
        QCOMPARE(content.episodeThemeCandidates(bundle, root.path()),
                 (QStringList{"Additional.qml", "Clockwork.qml", "Custom.qml", "Enfield.qml", "Macintosh.qml",
                              "MaterialYou.qml", "Minimal.qml", "Windows7.qml"}));
        QVERIFY(QDir(root.path()).mkdir("Themes"));
        const OwnedDirectory themes(root.filePath("Themes"));
        QVERIFY(themes.replace("Macintosh.qml", "bundled fixture"));
        QVERIFY(themes.replace("Custom.qml", "not an installed bundled ID"));
        QCOMPARE(content.episodeThemeCandidates(root.path(), {}), QStringList{"Macintosh.qml"});

        QVERIFY(QDir(root.path()).mkdir("first"));
        QVERIFY(QDir(root.path()).mkdir("next"));
        qputenv("AERIAL_LOCK_PLAYBACK_EPISODE", root.filePath("first").toUtf8());
        QVERIFY(content.storedEpisodeTheme().isEmpty());
        content.saveEpisodeTheme("../Custom.qml");
        QVERIFY(!QFile::exists(root.filePath("first/theme")));
        const OwnedDirectory first(root.filePath("first"));
        QVERIFY(first.replace("theme", "../Enfield.qml"));
        QVERIFY(content.storedEpisodeTheme().isEmpty());
        content.savePlaybackReceipt({"/video"}, {}, {}, 1, true);
        const auto playlist = content.playbackReceipt();
        QVERIFY(!playlist.isEmpty());
        content.saveEpisodeTheme("Custom.qml");
        QCOMPARE(content.playbackReceipt(), playlist);
        content.savePlaybackReceipt({"/video"}, {"/video"}, {}, 1, true);
        QCOMPARE(content.storedEpisodeTheme(), QString("Custom.qml"));

        const auto child = ::fork();
        QVERIFY(child >= 0);
        if (child == 0) {
            LocalContent replacement;
            ::_exit(replacement.storedEpisodeTheme() == QStringLiteral("Custom.qml") ? 0 : 1);
        }
        int status = 0;
        QCOMPARE(::waitpid(child, &status, 0), child);
        QVERIFY(WIFEXITED(status));
        QCOMPARE(WEXITSTATUS(status), 0);

        qputenv("AERIAL_LOCK_PLAYBACK_EPISODE", root.filePath("next").toUtf8());
        QVERIFY(content.storedEpisodeTheme().isEmpty());
        content.saveEpisodeTheme("Clockwork.qml");
        QCOMPARE(content.storedEpisodeTheme(), QString("Clockwork.qml"));
        qunsetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
        content.saveEpisodeTheme("Windows7.qml");
        QVERIFY(content.storedEpisodeTheme().isEmpty());
        QCOMPARE(first.read("theme", 255), QByteArray("Custom.qml"));
    }

    void nativeEpisodeGeneration()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        CacheStore cache(root.path() + "/cache"); cache.configure(1000000, 0); QVERIFY(cache.valid());
        const auto first = representation("first");
        QVERIFY(publish(cache, first, 1));
        ContentSnapshot supervisor(cache.path()); QVERIFY(supervisor.valid());
        QVERIFY(publish(cache, representation("second"), 2));
        OwnedDirectory daylight(root.filePath("daylight"));
        const auto record = daylightFileName(first.key);
        QVERIFY(daylight.replace(record, R"({"version":1,"class":"night"})"));
        QCOMPARE(readDaylight(daylight, first.key), "night");
        QVERIFY(readDaylight(daylight, "../first").isEmpty());
        const QVariantList sources{QVariantMap{{"id", "fixture"}, {"type", "community"}, {"name", "Fixture"}}};
        qputenv("AERIAL_LOCK_CONTENT_ROOT", cache.path().toUtf8());
        qputenv("AERIAL_LOCK_CONTENT_GENERATION", supervisor.generation().toUtf8());
        LocalContent child;
        child.freeze(cache.path(), root.path() + "/state", sources);
        QCOMPARE(child.generation(), supervisor.generation());
        QCOMPARE(child.forSource("fixture").size(), 1);
        QCOMPARE(child.forSource("fixture").first().toMap().value("daylight").toString(), "night");
        QVERIFY(daylight.replace(record, R"({"version":1,"class":"dusk"})"));
        QVERIFY(readDaylight(daylight, first.key).isEmpty());
        LocalContent respawn;
        respawn.freeze(cache.path(), root.path() + "/state", sources);
        QCOMPARE(respawn.forSource("fixture").size(), 1);
        QCOMPARE(respawn.forSource("fixture").first().toMap().value("daylight").toString(), "unknown");
        QCOMPARE(child.forSource("fixture").first().toMap().value("daylight").toString(), "night");
        qputenv("AERIAL_LOCK_PLAYBACK_EPISODE", root.path().toUtf8());
        const QString pending = root.filePath("slow/clip.mp4");
        const QString owner = QStringLiteral(R"(["slow","folder","/fixture/slow"])");
        child.savePlaybackReceipt({}, {}, {}, 0, false);
        QCOMPARE(QJsonDocument::fromJson(respawn.playbackReceipt().toUtf8()).object(), (QJsonObject{{"appearanceScheme", 0}}));
        child.savePlaybackReceipt({pending}, {pending}, {{pending, owner}}, 1, true);
        const auto receipt = QJsonDocument::fromJson(respawn.playbackReceipt().toUtf8()).object();
        child.savePlaybackReceipt({pending}, {pending}, {{pending, owner}}, -1, true);
        QVERIFY(!QJsonDocument::fromJson(respawn.playbackReceipt().toUtf8()).object().contains("appearanceScheme"));
        qunsetenv("AERIAL_LOCK_PLAYBACK_EPISODE");
        QCOMPARE(receipt.value("appearanceScheme").toInt(), 1);
        QCOMPARE(receipt.value("ring").toArray(), QJsonArray{pending});
        QCOMPARE(receipt.value("failed").toArray(), QJsonArray{pending});
        QCOMPARE(receipt.value("owners").toObject().value(pending).toString(), owner);
        qputenv("AERIAL_LOCK_CONTENT_GENERATION", "");
        LocalContent emptyEpisode;
        emptyEpisode.freeze(cache.path(), root.path() + "/state", sources);
        QVERIFY(emptyEpisode.forSource("fixture").isEmpty());
        qputenv("AERIAL_LOCK_CONTENT_GENERATION", supervisor.generation().toUtf8());
        qputenv("AERIAL_LOCK_CONTENT_ROOT", "different-profile");
        LocalContent mismatch;
        mismatch.freeze(cache.path(), root.path() + "/state", sources);
        QVERIFY(mismatch.forSource("fixture").isEmpty());
        qunsetenv("AERIAL_LOCK_CONTENT_ROOT"); qunsetenv("AERIAL_LOCK_CONTENT_GENERATION");
        LocalContent nextEpisode;
        nextEpisode.freeze(cache.path(), root.path() + "/state", sources);
        QCOMPARE(nextEpisode.forSource("fixture").size(), 2);
    }

    void recoveryReaderProtection()
    {
        QTemporaryDir root; QVERIFY(root.isValid()); const auto path = root.path() + "/cache";
        {
            CacheStore cache(path); cache.configure(1000000, 0);
            QVERIFY(publish(cache, representation("first"), 1));
            QVERIFY(publish(cache, representation("second"), 2));
        }
        const auto pid = fork(); QVERIFY(pid >= 0);
        if (!pid) {
            CacheStore cache(path, std::nullopt, [](const QString &step) { if (step == "committed") _exit(77); });
            cache.configure(1000000, 0); cache.prune(false); _exit(78);
        }
        int status = 0; QCOMPARE(waitpid(pid, &status, 0), pid);
        QVERIFY(WIFEXITED(status)); QCOMPARE(WEXITSTATUS(status), 77);
        // Between commit and public-pointer replacement a new episode may have
        // frozen the old public generation after the crashed owner lost its lock.
        auto old = std::make_unique<ContentSnapshot>(path); QVERIFY(old->valid()); QCOMPARE(old->entries().size(), 2);
        const auto victim = path + "/objects/" + representation("first").key + ".media";
        CacheStore recovered(path); QVERIFY(recovered.valid()); recovered.configure(1000000, 0);
        QCOMPARE(recovered.entries().size(), 1);
        EvictionBlock block{"stale", 123};
        for (const bool dryRun : {true, false}) {
            const auto result = recovered.prune(dryRun, {}, 0, &block);
            QVERIFY(result.value("protected").toBool()); QVERIFY(!result.contains("error"));
            QCOMPARE(result.value("removedFiles").toInt(), 0);
            QCOMPARE(block.error, QString("PlaybackProtected")); QCOMPARE(block.diskNeeded, quint64(0));
            QVERIFY(QFileInfo::exists(path + "/pending.json"));
        }
        QVERIFY(!recovered.canWrite(1)); QVERIFY(QFileInfo::exists(victim));
        auto next = std::make_unique<ContentSnapshot>(path); QVERIFY(next->valid()); QCOMPARE(next->entries().size(), 1);
        old.reset();
        // The new episode pins only the new inventory, but the shared lock
        // deliberately conservatively protects every reader until all release.
        QVERIFY(recovered.prune(false).value("protected").toBool());
        next.reset();
        const auto recoveredRemoval = recovered.prune(false);
        QVERIFY(!recoveredRemoval.value("protected").toBool()); QVERIFY(!recoveredRemoval.contains("error"));
        QCOMPARE(recoveredRemoval.value("removedFiles").toInt(), 1);
        QCOMPARE(recoveredRemoval.value("removedBytes").toInteger(), 4096);
        QCOMPARE(recoveredRemoval.value("removed").toArray().first().toObject().value("key").toString(), representation("first").key);
        QVERIFY(!QFileInfo::exists(victim)); QVERIFY(!QFileInfo::exists(path + "/pending.json"));
        QVERIFY(recovered.canWrite(1));
    }

    void reconciliationOwnership()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto path = root.path() + "/cache";
        CacheStore cache(path); QVERIFY(cache.valid()); cache.configure(1000000, 0);
        QVERIFY(publish(cache, representation("first"), 1));
        auto reader = std::make_unique<ContentSnapshot>(path); QVERIFY(reader->valid()); const auto frozen = reader->generation();
        QVERIFY(publish(cache, representation("second"), 2));
        const auto live = representation("live").key, stale = representation("stale").key;
        const auto manifest = "manifests/" + live + ".json";
        OwnedDirectory files(cache.path());
        QVERIFY(files.replace(manifest, "live manifest"));
        QVERIFY(files.replace("manifests/" + stale + ".json", "stale manifest"));
        QVERIFY(files.replace("partials/" + live + ".part", "live partial"));
        QVERIFY(files.replace("partials/" + live + ".json", "live resume"));
        QVERIFY(files.replace("partials/" + stale + ".part", "stale partial"));
        QVERIFY(files.replace("partials/" + stale + ".json", "stale resume"));
        QVERIFY(files.replace("manifests/.write-0123456789abcdef0123456789abcdef", "interrupted atomic write"));
        QVERIFY(files.replace("manifests/personal.json", "not a managed name"));
        QCOMPARE(cache.writeFit(1), WriteFit::StorageError);
        QTRY_VERIFY(cache.usage().safe);
        const auto before = cache.usage().bytes;
        QVERIFY(cache.reconcile({manifest}, {live})); QVERIFY(cache.usage().bytes < before);
        QVERIFY(QFileInfo::exists(path + "/generations/" + frozen + ".json"));
        QVERIFY(!QFileInfo::exists(path + "/partials/" + stale + ".part"));
        QVERIFY(!QFileInfo::exists(path + "/partials/" + stale + ".json"));
        QVERIFY(!QFileInfo::exists(path + "/manifests/" + stale + ".json"));
        QCOMPARE(files.read(manifest, 100), "live manifest");
        QCOMPARE(files.read("partials/" + live + ".part", 100), "live partial");
        QCOMPARE(files.read("partials/" + live + ".json", 100), "live resume");
        QCOMPARE(files.read("manifests/personal.json", 100), "not a managed name");
        reader.reset(); QVERIFY(cache.reconcile({manifest}, {live}));
        QVERIFY(!QFileInfo::exists(path + "/generations/" + frozen + ".json"));
        // Replacing a managed path with a hard link never makes the external
        // file disposable, and O_TRUNC must not damage its bytes either.
        const auto outside = root.path() + "/personal";
        QFile file(outside); QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write("personal bytes"), 14); file.close();
        const auto linked = path + "/partials/" + stale + ".part";
        QCOMPARE(::link(QFile::encodeName(outside), QFile::encodeName(linked)), 0);
        QVERIFY(!cache.reconcile({manifest}, {live}));
        QCOMPARE(cache.openPartial(stale, true), -1);
        QVERIFY(QFileInfo::exists(linked)); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), "personal bytes");
    }

    void plannerReceiptRetention()
    {
        QTemporaryDir root; qint64 now = 100000;
        const auto old = representation("old-job").key, active = representation("active-job").key, fresh = representation("fresh-job").key;
        {
            PlannerState state(root.path(), [&] { return now; }, [] { return 0; });
            QVERIFY(state.saveJob(old, {{"state", "succeeded"}, {"finishedAt", now}, {"kind", "refresh"}, {"checkedAt", now}}));
            QVERIFY(state.saveJob(active, {{"state", "downloading"}, {"createdAt", now}, {"downloaded", 2}, {"assetTitle", "Saved title"}}));
            now += 7 * 86400;
        }
        PlannerState restarted(root.path(), [&] { return now; }, [] { return 0; });
        QCOMPARE(restarted.lastCheck(), qint64(100000)); QCOMPARE(restarted.jobs().value(active).toObject().value("downloaded").toInt(), 2);
        QVERIFY(restarted.saveJob(fresh, {{"state", "queued"}})); QVERIFY(restarted.jobs().contains(old));
        now += 1; QVERIFY(restarted.saveJob(fresh, {{"state", "queued"}}));
        QVERIFY(!restarted.jobs().contains(old)); QVERIFY(restarted.jobs().contains(active));
        QCOMPARE(restarted.lastCheck(), qint64(100000)); // history pruning does not invent a fresh check
    }

    void plannerDurability()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        qint64 now = 100000;
        const auto clock = [&now] { return now; };
        auto state = std::make_unique<PlannerState>(root.path(), clock, [] { return 0; });
        QVERIFY(state->valid()); QVERIFY(state->initializeRotation());
        PlannerState duplicate(root.path(), clock, [] { return 0; }); QVERIFY(!duplicate.valid());
        const auto key = representation("first").key;
        QVERIFY(state->failed(key, "HttpError", 429, "120"));
        QCOMPARE(state->nextAttempt(key), now + 120); QVERIFY(!state->eligible(key));
        QVERIFY(state->reconcile({key}, {})); // Repeated ensure does not erase retry.
        const auto rotation = state->lastRotation();
        state.reset(); state = std::make_unique<PlannerState>(root.path(), clock, [] { return 0; });
        QVERIFY(state->valid()); QCOMPARE(state->nextAttempt(key), now + 120);
        QVERIFY(state->initializeRotation()); QCOMPARE(state->lastRotation(), rotation);
        now += 120; QVERIFY(state->eligible(key));
        QVERIFY(state->failed(key, "TransportError")); QCOMPARE(state->nextAttempt(key), now + 60);
        const auto httpDate = QDateTime::fromSecsSinceEpoch(now + 600, QTimeZone::UTC).toString(Qt::RFC2822Date).toLatin1();
        QVERIFY(state->failed(key, "HttpError", 503, httpDate)); QCOMPARE(state->nextAttempt(key), now + 600);
        QVERIFY(state->failed(key, "HttpError", 404)); QVERIFY(!state->eligible(key));
        now += 86400 * 30; QVERIFY(!state->eligible(key));
        QVERIFY(state->clearFailure(key)); QVERIFY(state->eligible(key));
        QVERIFY(state->rotated(key)); QVERIFY(state->retired(key));
        QVERIFY(state->recordPlayback(key, now - 1)); QCOMPARE(state->playedAt(key), now - 1);
        QVERIFY(state->recordPlayback(key, now - 100)); QCOMPARE(state->playedAt(key), now - 1);
        QVERIFY(!state->recordPlayback(key, now + 1));
        QVERIFY(state->reconcile({}, {})); QVERIFY(!state->retired(key)); QCOMPARE(state->playedAt(key), 0);
        QVERIFY(!state->failed("unsafe-path", "TransportError"));
    }

    void plannerSelectionAndCadence()
    {
        QFile defaults(QStringLiteral(AERIAL_TEST_SOURCE) + "/Config/defaults.json");
        QVERIFY(defaults.open(QIODevice::ReadOnly));
        auto settings = QJsonDocument::fromJson(defaults.readAll()).object();
        const QJsonObject source{{"id", "fixture"}, {"type", "community"}};
        settings["sources"] = QJsonArray{source};
        QTemporaryDir root; QVERIFY(root.isValid()); qint64 now = 100000;
        auto state = std::make_unique<PlannerState>(root.path(), [&now] { return now; }, [] { return 0; });
        QVERIFY(state->initializeRotation());
        auto large = representation("large"), small = representation("small"), unknown = representation("unknown");
        large.bytes = 10000; small.bytes = 1000;
        const QList<Representation> catalogue{unknown, large, small};
        auto plan = AcquisitionPlanner::evaluate(settings, catalogue, {}, *state, now);
        QCOMPARE(plan.priority, "critical"); QCOMPARE(plan.candidates.size(), 3);
        QCOMPARE(plan.candidates[0].key, small.key); QCOMPARE(plan.candidates[1].key, large.key); QCOMPARE(plan.candidates[2].bytes, -1);
        const QJsonArray complete{QJsonObject{{"key", small.key}, {"sourceId", "fixture"}, {"completedAt", now}}};
        now += 3600;
        plan = AcquisitionPlanner::evaluate(settings, catalogue, complete, *state, now);
        QCOMPARE(plan.priority, "variety"); QVERIFY(plan.rotationVictim.isEmpty());
        QCOMPARE(plan.candidates.size(), 2); QCOMPARE(plan.candidates[0].key, large.key);
        now += 7 * 86400;
        plan = AcquisitionPlanner::evaluate(settings, catalogue, complete, *state, now);
        QCOMPARE(plan.rotationVictim, small.key);
        QVERIFY(state->rotated(small.key));
        const QJsonArray replacement{QJsonObject{{"key", large.key}, {"sourceId", "fixture"}, {"completedAt", now}}};
        plan = AcquisitionPlanner::evaluate(settings, {small, large}, replacement, *state, now + 3600);
        QVERIFY(plan.candidates.isEmpty()); // An evicted representation does not churn hourly.
        state.reset(); state = std::make_unique<PlannerState>(root.path(), [&now] { return now; }, [] { return 0; });
        plan = AcquisitionPlanner::evaluate(settings, {small, large}, replacement, *state, now + 3600);
        QVERIFY(plan.candidates.isEmpty());
        now += 7 * 86400;
        plan = AcquisitionPlanner::evaluate(settings, {small, large}, replacement, *state, now);
        QCOMPARE(plan.candidates.size(), 1); QCOMPARE(plan.candidates[0].key, small.key);
        auto newer = representation("newer"); newer.bytes = 500;
        QVERIFY(state->rotated(newer.key));
        now += 7 * 86400;
        plan = AcquisitionPlanner::evaluate(settings, {small, large, newer}, replacement, *state, now);
        QCOMPARE(plan.candidates.size(), 2);
        QCOMPARE(plan.candidates[0].key, small.key); // Retirement order, not size order.
        QCOMPARE(plan.candidates[1].key, newer.key);
        auto never = settings.value("cache").toObject(); never["rotationDays"] = 0; settings["cache"] = never;
        QVERIFY(AcquisitionPlanner::evaluate(settings, {small, large}, replacement, *state, now).candidates.isEmpty());
        auto automatic = settings.value("acquisition").toObject().value("automatic").toObject();
        automatic["enabled"] = false; automatic["allowedResolutions"] = QJsonArray{};
        auto acquisition = settings.value("acquisition").toObject(); acquisition["automatic"] = automatic; settings["acquisition"] = acquisition;
        QCOMPARE(AcquisitionPlanner::evaluate(settings, catalogue, {}, *state, now).deferReason, "Paused");
        QCOMPARE(AcquisitionPlanner::evaluate(settings, catalogue, {}, *state, now, true).candidates.size(), 3);
        auto band = source; band["minResolution"] = 2160; settings["sources"] = QJsonArray{band};
        QVERIFY(AcquisitionPlanner::evaluate(settings, catalogue, {}, *state, now, true).candidates.isEmpty());
        auto disabled = source; disabled["enabled"] = false; settings["sources"] = QJsonArray{disabled};
        for (bool manual : {false, true}) {
            auto enabledAutomatic = settings.value("acquisition").toObject();
            auto policy = enabledAutomatic.value("automatic").toObject(); policy["enabled"] = true;
            policy["allowedResolutions"] = QJsonArray{1080}; enabledAutomatic["automatic"] = policy; settings["acquisition"] = enabledAutomatic;
            const auto off = AcquisitionPlanner::evaluate(settings, catalogue, complete, *state, now, manual, {"fixture"});
            QVERIFY(off.candidates.isEmpty()); QVERIFY(off.rotationVictim.isEmpty()); QCOMPARE(off.deferReason, "NoRemoteSources");
        }
        settings["sources"] = QJsonArray{};
        QCOMPARE(AcquisitionPlanner::evaluate(settings, catalogue, {}, *state, now, true).deferReason, "NoRemoteSources");
    }
};

QTEST_GUILESS_MAIN(ContentTests)
#include "companion-content-probe.moc"
