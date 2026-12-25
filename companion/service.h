#pragma once
#include "config-repository.h"
#include "progress-publication.h"
#include "../common/companion-api-version.h"
#include "../common/dbus-types.h"
#include <QDBusConnection>
#include <QDBusContext>
#include <QElapsedTimer>
#include <QSet>
#include <QTimer>

namespace Aerial {
class CacheStore;
struct CacheUsage;
class PlannerState;
class TransferQueue;
class PolicyMonitor;
class JobObject;
// The generated adaptor owns wire dispatch. Business rules remain in the
// repository/managers, shared by automatic actions and API requests.
class CompanionService : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_PROPERTY(uint ApiVersion READ apiVersion CONSTANT)
    Q_PROPERTY(QString Version READ version CONSTANT)
    Q_PROPERTY(QString Profile READ profile CONSTANT)
    Q_PROPERTY(QString ConfigRevision READ revision)
    Q_PROPERTY(QString State READ status)
    Q_PROPERTY(QString DeferReason READ deferReason)
    Q_PROPERTY(QString Outcome READ currentOutcome)
    Q_PROPERTY(QStringList OutcomeScope READ outcomeScope)
    Q_PROPERTY(QString OutcomeOperation READ outcomeOperation)
    Q_PROPERTY(qulonglong ManagedBytes READ managedBytes)
    Q_PROPERTY(bool UsageKnown READ usageKnown)
    Q_PROPERTY(qulonglong PartialBytes READ partialBytes)
    Q_PROPERTY(qulonglong ReservedBytes READ reservedBytes)
    Q_PROPERTY(qulonglong MaxBytes READ maxBytes)
    Q_PROPERTY(uint ReadyClips READ readyClips)
    Q_PROPERTY(qulonglong NextCheck READ nextCheck)
    Q_PROPERTY(QVariantMap Paths READ paths)
    Q_PROPERTY(QVariantMap Observations READ observations)
    Q_PROPERTY(Aerial::SourceList SettingsDiagnostics READ settingsDiagnostics)
    Q_PROPERTY(Aerial::SourceList DefaultSources READ defaultSources)
    Q_PROPERTY(qulonglong LastCheck READ lastCheck)
public:
    CompanionService(ConfigRepository &config, QDBusConnection bus, QObject *parent = nullptr);
    bool start();
    uint apiVersion() const { return CompanionApiVersion; }
    QString version() const;
    QString profile() const { return config.document().profile; }
    QString revision() const { return config.document().revision; }
    void bind(PlannerState *state, CacheStore *cache, TransferQueue *queue, PolicyMonitor *policy);
    QString status() const;
    QString deferReason() const;
    QString currentOutcome() const;
    QStringList outcomeScope() const;
    QString outcomeOperation() const;
    qulonglong managedBytes() const;
    bool usageKnown() const;
    qulonglong partialBytes() const;
    qulonglong reservedBytes() const;
    qulonglong maxBytes() const;
    uint readyClips() const;
    qulonglong nextCheck() const;
    QVariantMap paths() const;
    QVariantMap observations() const;
    SourceList settingsDiagnostics() const;
    SourceList defaultSources() const;
    qulonglong lastCheck() const;
public slots:
    QString GetSettings(QString &effectiveJson, QString &revision);
    QString UpdateSettings(const QString &expectedRevision, const QString &mergePatchJson);
    void SetPaused(bool paused);
    void EnsureContent(const QVariantMap &hints);
    QDBusObjectPath Refresh(const QStringList &sourceIds);
    QDBusObjectPath Acquire(const QStringList &sourceIds, const QVariantMap &options);
    SourceList ListSources();
    SourceList ListClips();
    SourceList ListActivity(qulonglong before, uint limit);
    QString ListActivityPage(qulonglong before, uint limit, qulonglong &generation, SourceList &records);
    void ClearActivity();
    QList<QDBusObjectPath> ListJobs();
    void Cancel(const QDBusObjectPath &job);
    QDBusObjectPath Prune(bool dryRun);
    void ReportPlayback(const QString &profile, const QString &assetKey);
signals:
    void SettingsChanged(const QString &revision, const QStringList &paths);
    void ContentChanged(qulonglong generation);
    void ActivityChanged();
    void JobAdded(const QDBusObjectPath &job);
private:
    bool validActivityLimit(uint limit);
    void activityReadError(const QString &code) const;
    SourceList activityRows(const QJsonArray &rows) const;
    void error(const ConfigTransaction &result);
    void notify();
    void queueNotification();
    void queueChanged();
    void stageProgress(const QString &id);
    void publishProgress();
    void syncJobs(bool refreshExisting = false);
    void syncJob(const QString &id, const QJsonObject &record);
    CacheUsage usageSnapshot() const;
    QJsonArray visibleEntries() const;
    void refreshInventory();
    void publishContentChange();
    QDBusObjectPath jobPath(const QString &id);
    QDBusObjectPath acceptedJob(const QString &id);
    bool available();
    ConfigRepository &config;
    QDBusConnection bus;
    PlannerState *state = nullptr;
    CacheStore *cache = nullptr;
    TransferQueue *queue = nullptr;
    PolicyMonitor *policy = nullptr;
    QMap<QString, JobObject *> objects;
    ProgressPublication progress;
    QElapsedTimer progressClock;
    QTimer progressTimer;
    QVariantMap lastProperties;
    QHash<QString, uint> readyBySource;
    QSet<QString> configuredKeys;
    uint ready = 0;
    bool writerValid = false, notificationQueued = false;
    qulonglong generation = 0;
};
}
