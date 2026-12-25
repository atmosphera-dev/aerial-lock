#pragma once

#include "../common/still-record.h"

#include "source-resolver.h"
#include "../common/owned-directory.h"
#include <QJsonArray>
#include <QHash>
#include <QSet>
#include <QSocketNotifier>
#include <QTimer>
#include <functional>
#include <optional>

namespace Aerial {
struct CacheUsage { quint64 bytes = 0, partial = 0, reserved = 0; bool safe = false; quint64 manifestBytes = 0; };
enum class WriteFit { Fits, ManagedCap, DiskPressure, StorageError };
struct EvictionBlock { QString error; quint64 diskNeeded = 0; };

quint64 allocatedBytes(quint64 bytes, quint64 unit);

class CacheStore : public QObject {
    Q_OBJECT
public:
    enum class Bootstrap { Queued, Immediate };
    explicit CacheStore(const QString &root, std::optional<quint64> initialMaximum = std::nullopt,
                        std::function<void(const QString &)> transactionObserver = {}, Bootstrap bootstrap = Bootstrap::Immediate);
    ~CacheStore();
    bool valid() const { return owned; }
    bool recover();
    QString path() const { return directory.path(); }
    void configure(quint64 maximum, quint64 reserve) { cap = maximum; freeReserve = reserve; }
    // Playback eligibility protects the last usable fallback. It does not
    // alter owned inventory or the all-configured reconciliation catalogue.
    void setPlaybackSources(const QSet<QString> &sources) { playbackSources = sources; }
    void setDetailsConfig(const QString &language, const QJsonArray &sources);
    bool publishDetails();
    CacheUsage usage() const;
    bool reserve(quint64 remaining);
    void releaseReservation() { remaining = 0; }
    WriteFit writeFit(quint64 bytes, bool useReservation = false);
    bool canWrite(quint64 bytes, bool useReservation = false) { return writeFit(bytes, useReservation) == WriteFit::Fits; }
    WriteFit acquisitionFit(const Representation &representation, const QString &evict = {}, quint64 *diskNeeded = nullptr);
    bool canAcquire(const Representation &representation, const QString &evict = {}) { return acquisitionFit(representation, evict) == WriteFit::Fits; }
    std::optional<bool> playbackBlocked() const;
    quint64 diskAvailable() const { return directory.available(); }
    bool writeMetadata(const QString &relative, const QJsonObject &object, WriteFit *failure = nullptr, quint64 *diskNeeded = nullptr);
    QJsonObject metadata(const QString &relative) const;
    bool contains(const QString &key) const;
    bool publishedBy(const QString &key, const QString &job) const;
    QJsonArray entries() const { return verified; }
    int openPartial(const QString &key, bool truncate = false);
    bool truncatePartial(int fd, qint64 size);
    void closePartial(int fd);
    int openForProbe(const QString &key) const;
    bool append(int fd, const QByteArray &chunk);
    bool complete(const Representation &rep, const QJsonObject &probe, qint64 now, const QString &publisherJob = {},
                   const QByteArray &poster = {}, const QByteArray &still = {},
                   WriteFit *failure = nullptr, quint64 *diskNeeded = nullptr);
    bool storePoster(const QString &key, const QByteArray &bytes);
    QString posterFile(const QString &key) const;
    double posterTime(const QJsonObject &entry) const;
    StillRecord stillRecord(const QString &key) const;
    QString daylightClass(const QString &key) const;
    QString nextProbeBackfill() const;
    void recordProbeBackfillAttempt(const QString &key);
    void storeBackfill(const QString &key, const QJsonObject &probe, const QByteArray &poster, const QByteArray &still);
    int openCommittedForProbe(const QString &key) const;
    bool discardPartial(const QString &key);
    bool reconcile(const QSet<QString> &manifestPaths, const QSet<QString> &representationKeys);
    QJsonObject prune(bool dryRun, const QSet<QString> &protectedKeys = {}, quint64 needed = 0, EvictionBlock *block = nullptr,
        const QHash<QString, qint64> &playedAt = {});
    bool evict(const QString &key, EvictionBlock *block = nullptr);
    // Called only at the queue's idle boundary, before starting new work.
    bool maintainWhenIdle();
signals:
    void usageValidityChanged();
    void maintenanceRequested();
    void verifiedEntriesChanged();
private:
    struct Ledger {
        QHash<QString, struct stat> files;
        QSet<QString> generations;
        quint64 bytes = 0, partial = 0, manifests = 0;
        bool set(const QString &relative, const struct stat *identity);
    };
    WriteFit writeFit(quint64 bytes, bool useReservation, const CacheUsage &usage, quint64 available) const;
    WriteFit managedWriteFit(quint64 bytes, bool useReservation, const CacheUsage &usage) const;
    bool allowAppend(quint64 bytes);
    void finishAppendChecks();
    bool accountAppend(int fd, const QString &path, const struct stat &before, quint64 written);
    bool checkChanges();
    bool containsReceipt(const QString &key) const;
    bool objectAbsent(const QString &relative) const;
    bool retireMissingReceipt(const QString &key);
    void refreshVerifiedEntries();
    void requestMaintenance();
    void invalidateUsage();
    bool beginScan();
    void runScanBatch();
    void onDirectoryEvents();
    bool watchDirectory(const QString &prefix, int fd);
    bool validateEvent(const QString &relative) const;
    bool checkFile(const QString &relative);
    bool updateFile(const QString &relative);
    QString checkPartial(int fd);
    bool replaceFile(const QString &relative, const QByteArray &bytes, bool bypassCap = false,
        WriteFit *failure = nullptr, quint64 *diskNeeded = nullptr, quint64 followingBytes = 0);
    bool replaceAdmittedFile(const QString &relative, const QByteArray &bytes);
    enum class Sidecar { Thumbnails, Stills, Daylight };
    struct BlockedSidecar { Sidecar destination; quint64 demand; };
    struct SidecarAttempt { QList<BlockedSidecar> blocked; bool failed = false; };
    const OwnedDirectory *sidecarDirectory(Sidecar destination) const;
    WriteFit replaceSidecar(Sidecar destination, const QString &relative, const QByteArray &bytes,
                            SidecarAttempt &attempt) const;
    bool renameFile(const QString &from, const QString &to);
    bool removeFile(const QString &relative, bool *unlinked = nullptr);
    void removeSidecars(const QString &key);
    void reconcileSidecars();
    bool allowsBackfill(const QJsonObject &entry) const;
    bool canRetryReserveBackfill(const QString &key) const;
    void reportPosterFailure(const QString &key);
    bool storePoster(const QString &key, const QByteArray &bytes, SidecarAttempt &attempt);
    bool storeDaylight(const QString &key, const QString &value, SidecarAttempt &attempt);
    bool storeBackfilledPosterTime(const QJsonObject &entry, double time, const QByteArray &poster, SidecarAttempt &attempt);
    bool storeStill(const QString &key, const QByteArray &bytes, double time, SidecarAttempt &attempt);
    void storeProbeSidecars(const QJsonObject &entry, const QJsonObject &probe, const QByteArray &poster,
                            const QByteArray &still, bool backfill);
    bool recoverTransaction(QJsonObject *pruneResult = nullptr);
    bool persistIndex(bool reclamation = false, WriteFit *failure = nullptr);
    bool prepareTransaction(const QString &operation, const QJsonObject &entry, bool reclamation = false,
        WriteFit *failure = nullptr);
    quint64 transactionSpace(const QString &operation, const QJsonObject &entry, const QJsonArray &entries) const;
    struct DetailsCatalogue {
        QJsonObject strings, categoryNames;
        QHash<QString, QJsonObject> representations;
    };
    const DetailsCatalogue &detailsCatalogue(const QString &sourceId);
    QJsonObject clipDetails(const QJsonObject &entry);
    void observe(const QString &step) const;
    OwnedDirectory directory;
    std::unique_ptr<OwnedDirectory> thumbnails;
    std::unique_ptr<OwnedDirectory> stills;
    std::unique_ptr<OwnedDirectory> daylight;
    QSet<QString> reportedPosterFailures;
    QSet<QString> attemptedBackfill; // Retired with the corresponding sidecars.
    QHash<QString, QList<BlockedSidecar>> reserveBlockedBackfill;
    Bootstrap bootstrap;
    Ledger ledger, rebuilding;
    int changes = -1;
    QHash<int, QString> watches, partialPaths;
    std::unique_ptr<QSocketNotifier> notifier;
    std::unique_ptr<OwnedDirectory::Scan> scan;
    QTimer maintenance, scanStep, appendCheckTimer;
    std::optional<quint64> appendAvailable;
    int scanRetryMs = 100;
    bool usageKnown = false, recovering = false, maintenanceDue = false;
    std::function<void(const QString &)> transactionObserver;
    int writer = -1;
    bool owned = false, writerOwned = false, indexCommitted = false;
    QJsonObject pending;
    quint64 cap = 0, freeReserve = 0, remaining = 0;
    // Publication/recovery receipts are not evidence that the file still matches.
    QJsonArray completed, verified;
    std::optional<QSet<QString>> playbackSources;
    QString detailsLanguage = QStringLiteral("en");
    QHash<QString, QJsonObject> detailsSources;
    QHash<QString, DetailsCatalogue> detailsCatalogues;
    bool detailsDirty = true;
    bool detailsSourcesConfigured = false;
};
}
