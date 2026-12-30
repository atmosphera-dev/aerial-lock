#pragma once
#include "common/client/service-connection.h"
#include "common/still-image-resolver.h"
#include "common/system-monitor-sleep.h"
#include "cache-controller.h"
#include "portal-client.h"
#include "sources-controller.h"
#include "systemd-controller.h"
#include "theme-catalog.h"
#include "notices-model.h"
#include "decode-warning.h"
#include "recent-colors.h"
#include "color-session.h"
#include "activity-model.h"
#include "poster-provider.h"
#include "transfer-rate.h"
#include <QObject>
#include <QFutureWatcher>
#include <QTimer>
#include <QVariantMap>
#include <optional>

namespace Aerial::Settings {
class SettingsController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap controls READ controls NOTIFY changed)
    Q_PROPERTY(QVariantMap monitorSleep READ monitorSleep NOTIFY changed)
    Q_PROPERTY(QVariantMap videoInventory READ videoInventory NOTIFY changed)
    Q_PROPERTY(QString backgroundPower READ backgroundPower NOTIFY changed)
    Q_PROPERTY(QString panel READ panel NOTIFY changed)
    Q_PROPERTY(bool reconnecting READ reconnecting NOTIFY changed)
    Q_PROPERTY(bool hasUnsavedEdits READ hasUnsavedEdits NOTIFY unsavedEditsChanged)
    Q_PROPERTY(bool canStartService READ canStartService NOTIFY changed)
    Q_PROPERTY(QString diagnostic READ diagnostic NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(Aerial::Settings::StatusModel *statusModel READ statusModel CONSTANT)
    Q_PROPERTY(Aerial::Settings::NoticesModel *notices READ notices CONSTANT)
    Q_PROPERTY(QString connectionObservation READ connectionObservation NOTIFY changed)
    Q_PROPERTY(QString powerObservation READ powerObservation NOTIFY changed)
    Q_PROPERTY(QString downloadObservation READ downloadObservation NOTIFY changed)
    Q_PROPERTY(Aerial::Settings::SourcesController *sources READ sources CONSTANT)
    Q_PROPERTY(Aerial::Settings::CacheController *cache READ cache CONSTANT)
    Q_PROPERTY(Aerial::Settings::ThemeCatalog *themes READ themes CONSTANT)
    Q_PROPERTY(Aerial::Settings::PortalClient *portal READ portal CONSTANT)
    Q_PROPERTY(Aerial::Settings::SystemdController *systemd READ systemd CONSTANT)
    Q_PROPERTY(QVariantMap about READ about NOTIFY changed)
    Q_PROPERTY(QVariantMap tray READ tray NOTIFY trayChanged)
    Q_PROPERTY(QVariantMap formats READ formats NOTIFY changed)
    Q_PROPERTY(QVariantMap clockFontChoices READ clockFontChoices NOTIFY changed)
    Q_PROPERTY(QVariantMap viewfinder READ viewfinder NOTIFY changed)
    Q_PROPERTY(bool activityAvailable READ activityAvailable NOTIFY changed)
    Q_PROPERTY(bool activityMore READ activityMore NOTIFY changed)
    Q_PROPERTY(bool activityRetry READ activityRetry NOTIFY changed)
    Q_PROPERTY(bool decoderWarning READ decoderWarning NOTIFY changed)
    Q_PROPERTY(QString decoderWarningError READ decoderWarningError NOTIFY changed)
    Q_PROPERTY(Aerial::Settings::RecentColors *recentColors READ recentColors CONSTANT)
    Q_PROPERTY(Aerial::Settings::ColorSession *colorSession READ colorSession CONSTANT)
public:
    using MonitorSleepRead = std::function<std::optional<SystemMonitorSleep>(bool)>;
    enum Page { OverviewPage = 0, SourcesPage, DownloadsPage, LockPage, ActivityPage, AboutPage };
    Q_ENUM(Page)
    explicit SettingsController(Client::ServiceConnection &service, QObject *parent = nullptr, MonitorSleepRead monitorRead = {});
    QVariantMap controls() const;
    QString panel() const;
    bool reconnecting() const { return service.hasSnapshot() && !service.ready(); }
    bool hasUnsavedEdits() const;
    bool canStartService() const;
    void setTrayKeepsAlive(bool keep) { trayKeepsAlive = keep; }
    Q_INVOKABLE bool requestWindowClose();
    Q_INVOKABLE void confirmDiscardAndQuit();
    QString diagnostic() const;
    QString status() const;
    StatusModel *statusModel() { return cacheController.statusModel(); }
    NoticesModel *notices() { return &noticesModel; }
    QString connectionObservation() const;
    QString powerObservation() const;
    QString downloadObservation() const;
    SourcesController *sources() { return &sourceController; }
    CacheController *cache() { return &cacheController; }
    ThemeCatalog *themes() { return &themeCatalog; }
    PortalClient *portal() { return &portalClient; }
    SystemdController *systemd() { return &systemdController; }
    QVariantMap about() const;
    const QString &bundlePath() const { return service.profilePaths().bundle; }
    QVariantMap tray() const { return trayState; }
    QVariantMap serviceProperties() const { return service.snapshot().properties; }
    QVariantMap formats() const;
    QVariantMap clockFontChoices() const;
    const FormatSettings &formatSettings() const { return service.snapshot().formats; }
    QVariantMap viewfinder() const;
    std::shared_ptr<PosterIndex> posterIndex() const { return posters; }
    bool activityAvailable() const { return service.snapshot().activityAvailable; }
    bool activityMore() const { return nextActivityCursor && !loadingActivity && !revalidateActivity && activityReadError.isEmpty(); }
    bool activityRetry() const;
    bool decoderWarning() const { return decodeWarning.visible(); }
    QString decoderWarningError() const { return decodeWarning.error(); }
    RecentColors *recentColors() { return &recentColorModel; }
    ColorSession *colorSession() { return &colorEditorSession; }
    Q_INVOKABLE void dismissDecodeWarning() { decodeWarning.dismiss(); }
    Q_INVOKABLE QVariantMap activity(const QString &filter = {}) const;
    Q_INVOKABLE void loadMoreActivity();
    Q_INVOKABLE void retryActivity();
    Q_INVOKABLE void clearActivity();
    Q_INVOKABLE void retryActivitySource(const QString &source);
    Q_INVOKABLE void performOutcomeAction(const QString &action, const QStringList &scope);
    Q_INVOKABLE QVariantMap themePreview(const QString &theme, const QDateTime &at) const;
    Q_INVOKABLE bool themeDrawsClock(const QString &path) const;
    Q_INVOKABLE bool copyBuiltinTheme(const QString &name) { return themeCatalog.copyBuiltinTheme(name); }
    Q_INVOKABLE bool removeUserTheme(const QString &name, const QString &version) { return themeCatalog.removeUserTheme(name, version); }
    Q_INVOKABLE void setClockFont(const QString &theme, const QString &family);
    Q_INVOKABLE QUrl clockFontFile(const QString &relative) const;
    Q_INVOKABLE QString clockFontSample(const QDateTime &at) const;
    Q_INVOKABLE void stepIdleTimeout(int direction);
    Q_INVOKABLE void stepMonitorSleep(int direction);
    Q_INVOKABLE void refreshMonitorSleep();
    QVariantMap monitorSleep() const;
    Q_INVOKABLE bool setStorageLimitGb(const QString &gb);
    Q_INVOKABLE QString formatNumber(double value) const { return formatSettings().numberText(value); }
    Q_INVOKABLE QVariantList regions(const QString &filter) const;
    Q_INVOKABLE QString thirdPartyNotices() const;
    void setTrayState(const QVariantMap &state) { if (trayState != state) { trayState = state; emit trayChanged(); } }
    Q_INVOKABLE void showTray(bool on) { emit trayChangeRequested(on); }
    Q_INVOKABLE void setColor(const QString &color);
    Q_INVOKABLE QString canonicalColor(const QString &color) const;
    Q_INVOKABLE bool chooseSolidColor(const QString &hex);
    Q_INVOKABLE void chooseFallbackBackground(const QString &mode);
    Q_INVOKABLE void chooseImage();
    Q_INVOKABLE void refreshVideoInventory();
    QVariantMap videoInventory() const { return backgroundVideos; }
    QString backgroundPower() const;
    Q_INVOKABLE QVariantMap videoPreviewClip(const QString &key) const;
    Q_INVOKABLE void refreshWallpaper();
    Q_INVOKABLE void openSettingsFolder();
    Q_INVOKABLE void openCacheFolder();
    Q_INVOKABLE void openAboutTarget(const QString &target);
    Q_INVOKABLE void edit(const QString &key, const QVariant &value);
    Q_INVOKABLE void updateMessageDraft(const QString &text, bool composing);
    Q_INVOKABLE void flushMessageDraft();
    Q_INVOKABLE void choose(const QString &key, const QString &token);
    Q_INVOKABLE void retry();
    Q_INVOKABLE void dispatchAction(const QString &id, const QString &sourceId = {});
    Q_INVOKABLE void confirmIdleEnable();
signals:
    void pageRequested(const QString &page);
    void idleConfirmationRequested();
    void discardConfirmationRequested();
    void unsavedEditsChanged();
    void discardConfirmed();
    void changed();
    void trayChanged();
    void trayChangeRequested(bool on);
private:
    FormatSettings previewFormats() const;
    struct SolidColorEdit { QString hex; };
    struct Edit { QString key; QVariant value; EditBase base; std::optional<SolidColorEdit> solidColor; };
    struct InFlight { Edit edit; quint64 id; bool replied = false; QString revision; };
    EditBase editBase(const QString &key) const;
    EditBase newEditBase(const QString &key) const;
    void retainEditForReview(const Edit &edit);
    bool overlaps(const Edit &edit) const;
    bool canDropMessageDraft(const Edit &draft) const;
    QString enqueueEdit(const QString &key, const QVariant &value, EditBase base,
                        std::optional<SolidColorEdit> solidColor = {});
    QString clockFont(const QString &theme) const;
    QJsonObject projectedDetails() const;
    QJsonObject projectedMessage() const;
    QVariantMap projectEdit(const QString &key) const;
    QVariantMap fallbackBackgroundControl(const QVariantMap &descriptor) const;
    void startImageRequest(bool setStart);
    void imageChosen(quint64 id, const QString &path, bool cancelled, const QString &error);
    void editReplied(quint64 id, const QVariant &result, const QString &error);
    void settleEdit();
    void advanceEditBaselines(const Edit &edit, const EditBase &fresh);
    void sampled();
    void observeWallpaperMode();
    void dispatchEdit();
    void observeIdleWrites();
    void sampleViewfinder();
    void sampleActivity(const Client::ServiceConnection::Snapshot &snapshot);
    void resetActivityPages();
    void reloadActivityPages();
    QString activityProblem() const;
    bool acceptsActivityPage(const Client::ServiceConnection::ActivityPage &page);
    void sampleTransferRate(const QVariantMap &transfer);
    bool videoInventoryInputsMatch() const;
    void finishVideoInventory();
    void stepTimeout(const QString &key, int direction);
    void finishMonitorSleep();
    QString monitorSleepDuration(int seconds) const;
    Client::ServiceConnection &service;
    PortalClient portalClient;
    SourcesController sourceController;
    CacheController cacheController;
    ThemeCatalog themeCatalog;
    SystemdController systemdController;
    NoticesModel noticesModel;
    DecodeWarning decodeWarning;
    RecentColors recentColorModel;
    ColorSession colorEditorSession;
    StillImageResolver wallpaper;
    ClipsModel clips;
    TransferRate rate;
    QTimer rateExpiry;
    std::shared_ptr<PosterIndex> posters = std::make_shared<PosterIndex>();
    QString historyOwner, historyId;
    QVariantList newestHistory, history;
    quint64 activityEpoch = 0, clearingActivity = 0;
    quint64 nextActivityCursor = 0, historyGeneration = 0;
    qsizetype activityPages = 1;
    struct ActivityReload { QVariantList rows; qsizetype pages = 1; };
    std::optional<ActivityReload> activityReload;
    bool loadingActivity = false, activityExtended = false, revalidateActivity = false;
    quint64 sampledActivityRead = 0, failedActivityRead = 0;
    QString activityError, activityPageError, activityReadError;
    QString stillMode, stillPath;
    QFutureWatcher<QVariantMap> videoReader;
    QVariantMap backgroundVideos;
    QJsonArray inventoriedSources;
    QVariantList inventoriedClips;
    bool videoRefreshQueued = false, videoRefreshActive = false;
    QFutureWatcher<std::optional<SystemMonitorSleep>> monitorSleepReader;
    MonitorSleepRead monitorSleepRead;
    std::optional<SystemMonitorSleep> systemSleep;
    std::optional<QString> monitorSleepPower;
    bool monitorSleepActive = false, monitorSleepQueued = false;
    quint64 imageRequest = 0;
    bool imageSetsStart = false;
    EditBase imageRequestBase;
    QMap<QString, QString> errors;
    QMap<QString, Edit> queued;
    struct UnresolvedEdit { QVariant value; std::optional<EditBase> base; };
    QMap<QString, UnresolvedEdit> unresolved;
    std::optional<InFlight> activeEdit;
    std::optional<Edit> messageDraft;
    bool messageComposing = false;
    QTimer messageSave;
    QStringList editOrder;
    QVariantMap trayState{{"available", false}, {"on", false}, {"persistent", false}, {"message", "No desktop tray was found."}};
    QMap<QString, quint64> aboutRequests;
    QVariantMap aboutErrors;
    bool trayKeepsAlive = false;
};
class StatusFormatter {
public:
    static QString summary(const Client::ServiceConnection::Snapshot &snapshot);
    static QString ready(qulonglong count);
};
void registerTypes();
}
