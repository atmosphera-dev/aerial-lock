#pragma once

#include "acquisition-planner.h"
#include "activity-log.h"
#include "config-repository.h"
#include "local-probe.h"
#include "manifest-store.h"
#include "transfer.h"
#include <QTimer>
#include <memory>

namespace Aerial {
// One application owner for automatic and explicit work. Neither D-Bus nor the
// CLI implements scheduling. Transport, clock and policy observations are seams.
class TransferQueue : public QObject {
    Q_OBJECT
public:
    TransferQueue(ConfigRepository &config, CacheStore &cache, PlannerState &state,
        HttpTransport &transport, QString probe, QByteArray appleRoot,
        std::function<qint64()> clock, QObject *parent = nullptr);
    ~TransferQueue();
    void start();
    QString acquire(const QStringList &sources = {}, int perSourceLimit = 0);
    QString refresh(const QStringList &sources = {});
    QString prune(bool dryRun);
    void ensure(const QStringList &topics = {});
    bool cancel(const QString &id);
    void setPolicyReason(const QString &reason);
    void evaluate(); // Also the injected-clock test seam, same timer path.
    QJsonObject job(const QString &id) const;
    QJsonObject jobs() const { auto result = state.jobs(); if (!active.isEmpty()) result[active] = job(active); return result; }
    QString status() const { return phase; }
    QString deferReason() const { return reason; }
    QString automaticDeferReason() const { return automaticReason(); }
    QStringList outcomeScope() const { return currentOutcomeScope; }
    QString outcome() const { return currentOutcome; }
    QString outcomeOperation() const { return currentOutcomeOperation; }
    qint64 nextCheck() const { return next; }
signals:
    void changed();
    void jobAdded(const QString &id);
    void jobChanged(const QString &id);
    void jobProgress(const QString &id);
    void contentChanged();
    void activityChanged();
private:
    struct ManagedCapBlocker {
        Representation rep;
        QString victim;
    };
    struct FitAssessment {
        QList<ManagedCapBlocker> managedCap;
        quint64 diskNeeded = 0;
        bool storageError = false;
        bool fits(CacheStore &cache, const Representation &rep, const QString &victim);
    };
    struct CapacityDeferral {
        QString reason;
        QJsonObject settings, rotation;
        QJsonArray entries;
        QList<ManagedCapBlocker> managedCap;
        quint64 nonManifestBytes = 0, manifestBytes = 0, partial = 0, diskNeeded = 0;
        qint64 wake = 0, lastRotation = 0;
        QHash<QString, bool> eligibility;
        bool reader = false;
    };
    QString submit(const QString &kind, const QStringList &sources, int limit = 0, bool dryRun = false);
    QString automaticReason() const;
    void schedule();
    void armCheck();
    void pump();
    void startProbeBackfill();
    void cancelProbeBackfill();
    void nextManifest();
    void admitAutomatic();
    QHash<QString, qint64> playbackRecency() const;
    QJsonObject reclaim(EvictionBlock &block, const QSet<QString> &protectedKeys = {}, quint64 needed = 0);
    void rememberCapacity(const QString &reason, bool reader = false, quint64 diskNeeded = 0,
        const QList<ManagedCapBlocker> &managedCap = {});
    bool capacityUnchanged() const;
    void checkManifestSpace(const CacheUsage &usage, quint64 maximum);
    qint64 manifestDeadline() const;
    qint64 rotationDeadline() const;
    bool observationAllowed() const;
    void retireObservation();
    void observeManifests();
    void nextObservation();
    void finishObservation(const QJsonObject &source, const QString &key, const QList<Representation> &before);
    bool recordObservationActivity(const QString &observation, const QJsonObject &receipt);
    void observeOverCap(bool blocked);
    bool flushObservationCheck();
    bool reconcile();
    void sizeCandidates();
    void nextTransfer();
    void startTransfer(const Representation &rep);
    bool finishAutomaticCapacityFailure(const Representation &rep);
    void plan();
    void finish(const QString &error = {}, bool reader = false, quint64 diskNeeded = 0,
        const QList<ManagedCapBlocker> &managedCap = {});
    void save(std::function<void()> continuation);
    void retryPersistence();
    void invalidate();
    void settingsChanged();
    void publishState(const QString &phase, const QString &reason = {});
    void publishOutcome(const QString &phase, const QString &blocker, Outcome outcome, const QStringList &scope,
                        const QString &operation = {});
    QList<Representation> selected() const;
    int readyCount() const;
    EvictionBlock finalizeRotation();
    bool abandonRotation();
    void releaseActive();
    void recordDownload(const QString &key);
    void recordSourceResult(const QString &sourceId, const QString &code, int httpStatus,
                            std::optional<bool> manifestChanged, const QString &retryKey, bool retryScheduled = true,
                            std::optional<bool> answered = std::nullopt);
    QStringList sourceScope(const QJsonObject &job, Outcome outcome) const;
    QJsonObject activitySourceNames() const;
    ConfigRepository &config;
    CacheStore &cache;
    PlannerState &state;
    ActivityLog activity;
    QStringList currentOutcomeScope;
    QString currentOutcome, currentOutcomeOperation;
    QJsonObject observationResults;
    HttpTransport &transport;
    QString probe;
    QByteArray appleRoot;
    std::function<qint64()> clock;
    QTimer timer, persistenceTimer;
    std::function<void()> afterPersistence;
    QPointer<ManifestStore> manifest;
    QPointer<ManifestStore> observation;
    QPointer<RepresentationSizer> sizer;
    QPointer<Transfer> transfer;
    QPointer<LocalProbe> probeBackfill;
    QStringList pending, topics;
    QString active, phase = "idle", reason, policyReason;
    QJsonObject current;
    QJsonObject lastSettings;
    QList<QJsonObject> sources;
    QList<QJsonObject> observationSources;
    QList<Representation> catalogue;
    QSet<QString> attempted;
    QMap<QString, int> available;
    qsizetype sourceIndex = 0;
    qint64 next = 0;
    quint64 decision = 0;
    std::optional<CapacityDeferral> capacity;
    std::optional<QJsonObject> cachedWakeSettings;
    QJsonObject observationSettings;
    std::optional<bool> overCapObserved;
    QString overCapObservation; // The change that is not recorded yet.
    bool observationCheckPending = false, useCachedManifest = false;
    bool running = false, scheduled = false, invalidated = false;
    bool lastAcquisitionAllowed;
};
}
