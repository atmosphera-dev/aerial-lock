#pragma once
#include "client-support.h"
#include "common/format-settings.h"
#include <QDBusConnection>
#include <QDBusPendingCall>
#include <QSet>
#include <QTimer>
#include <functional>
#include <memory>

class CompanionClient;
namespace Aerial::Client {
// Process-owned transport. Controllers consume coherent snapshots and send
// intents, never generated property getters (which block in Qt).
class ServiceConnection : public QObject {
    Q_OBJECT
public:
    struct ActivityPage {
        QVariantList rows;
        QString historyId, error;
        quint64 generation = 0;
        quint64 read = 0; // Activity reads are numbered in the order they were requested.
    };
    struct Snapshot {
        QJsonObject user, effective;
        FormatSettings formats{};
        QString revision;
        QVariantMap properties;
        QVariantList sources, jobs, clips, activity;
        bool sourcesCurrent = false;
        bool clipsAvailable = false, activityAvailable = false;
        QString activityHistoryId, activityError;
        quint64 activityGeneration = 0;
        // The read these rows came from. Publications for other sections repeat it.
        quint64 activityRead = 0;
    };
    ServiceConnection(QDBusConnection bus, ConfigPaths paths, QString installedBundle, QObject *parent = nullptr);
    ~ServiceConnection() override;
    void start();
    void refresh();
    // Unlike refresh(), never dropped because another section is still loading.
    void refreshActivity() { invalidate(Activity); }
    bool ready() const { return available; }
    bool hasSnapshot() const { return snapshotVerified; }
    bool coldOutage() const { return !snapshotVerified && graceChecked && consecutiveFailures >= 2; }
    bool sourcesFresh() const { return available && !(stale & Sources); }
    bool jobsFresh() const { return available && !(stale & Jobs); }
    bool defaultProfile() const { return mayActivate(paths, installedBundle); }
    QString errorName() const { return error; }
    QString uniqueOwner() const { return owner; }
    const Snapshot &snapshot() const { return published; }
    const ConfigPaths &profilePaths() const { return paths; }
    quint64 updateSettings(const QString &revision, const QJsonObject &patch);
    quint64 setPaused(bool paused);
    quint64 acquire(const QStringList &sources = {}, const QVariantMap &options = {});
    quint64 refreshSources(const QStringList &sources = {});
    quint64 prune(bool dryRun);
    quint64 cancel(const QDBusObjectPath &job);
    quint64 clearActivity();
    void listActivity(qulonglong before, uint limit, QObject *lifetime,
                      std::function<void(ActivityPage)> complete);
signals:
    void changed();
    void mutationFinished(quint64 intent, const QVariant &result, const QString &errorName);
private slots:
    void ownerChanged(const QString &name, const QString &oldOwner, const QString &newOwner);
    void propertiesChanged(const QString &interface, const QVariantMap &, const QStringList &, const QDBusMessage &message);
    void settingsChanged(const QString &, const QStringList &, const QDBusMessage &message);
    void contentChanged(qulonglong, const QDBusMessage &message);
    void activityChanged(const QDBusMessage &message);
    void jobAdded(const QDBusObjectPath &, const QDBusMessage &message);
    void jobFinished(const QString &, const QString &, const QDBusMessage &message);
    void disconnected();
private:
    enum Section { Settings = 1, Facts = 2, Sources = 4, Jobs = 8, Clips = 16, Activity = 32,
                   Core = Settings | Facts, All = Core | Sources | Jobs | Clips | Activity };
    using Completion = std::function<void(const QDBusMessage &)>;
    void watch(const QDBusPendingCall &call, Completion complete);
    void discover(bool activate);
    void adopt(const QString &unique, const QString &missing = "org.freedesktop.DBus.Error.NameHasNoOwner");
    void fail(const QString &name, int section = 0);
    void roundFailed();
    void roundSucceeded();
    void invalidate(int sections);
    void sample();
    void settled(int section);
    void sampleJobs();
    void sampleClips();
    void sampleActivity();
    void requestActivity(qulonglong before, uint limit, std::function<void(ActivityPage)> complete);
    void publish();
    quint64 mutate(const QString &method, const QVariantList &arguments);
    void finish(quint64 id, const QVariant &result, const QString &error);
    bool fromOwner(const QDBusMessage &message) const;
    QDBusConnection bus;
    ConfigPaths paths;
    QString installedBundle, profile, owner, error;
    Snapshot staged, published;
    std::unique_ptr<CompanionClient> client;
    QMap<QString, QVariantMap> observedJobs;
    QMap<QString, QVariantMap> signaledJobs;
    QMap<QString, quint64> jobSignalSerials;
    quint64 generation = 0, nextIntent = 0, activityReads = 0;
    QSet<quint64> intents;
    struct Settled { quint64 id; QVariant result; QString error; };
    QList<Settled> settling;
    void flushSettling(bool readbackVerified);
    bool canMutate(const QString &method) const;
    QSet<quint64> sent;
    int dirty = 0, pending = 0, failed = 0, remainingJobs = 0;
    int stale = Sources | Jobs, consecutiveFailures = 0;
    bool started = false, verified = false, available = false, discoveryPending = false;
    bool snapshotVerified = false, graceDue = false, graceChecked = false, checkingGrace = false;
    QTimer retryTimer, graceTimer;
    int deferredProgress = 0;
    void progress(int sections);
};
}
