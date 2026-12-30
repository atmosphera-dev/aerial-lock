#include "settings-controller.h"
#include "merge-patch.h"
#include "theme-preview.h"
#include "common/content-snapshot.h"
#include "common/playable-videos.h"
#include "common/sleep-target.h"
#include <unistd.h>
#include <QJsonArray>
#include <QJsonDocument>
#include <QColor>
#include <QFile>
#include <QSet>
#include <algorithm>
#include <QFileInfo>
#include <QDir>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QQmlEngine>
#include <QUrlQuery>
#include "user-theme-component.h"
#include <QScreen>
#include <QThreadPool>

namespace Aerial::Settings {
namespace {
constexpr uint activityPageSize = 200;
constexpr qlonglong idleStepSeconds = 60;
constexpr qlonglong largestIdlePreset = 60 * idleStepSeconds;

quint64 activityId(const QVariant &row)
{
    return row.toMap().value("id").toString().toULongLong();
}

QVariantList mergeActivityPages(const QVariantList &loaded, const QVariantList &refreshed)
{
    QMap<quint64, QVariant> byId;
    for (const auto &row : loaded) byId.insert(activityId(row), row);
    for (const auto &row : refreshed) byId.insert(activityId(row), row);
    QVariantList result;
    result.reserve(byId.size());
    for (auto it = byId.cend(); it != byId.cbegin();) result.append(*--it);
    return result;
}

std::optional<qlonglong> adjustedIdleTimeout(qlonglong seconds, int direction, qlonglong minimum)
{
    if (direction < 0 && seconds > std::max(minimum, idleStepSeconds)) return std::max(minimum, seconds - idleStepSeconds);
    if (direction > 0 && seconds > 0 && seconds < largestIdlePreset)
        return std::min(largestIdlePreset, seconds + idleStepSeconds);
    return std::nullopt;
}

QJsonValue leaf(QJsonObject object, const QString &key)
{
    const auto parts = key.startsWith("lockScreen.clockFonts.")
        ? QStringList{"lockScreen", "clockFonts", key.mid(22)} : key.split('.');
    QJsonValue value(object);
    for (const auto &part : parts) value = value.toObject().value(part);
    return value;
}

void advanceOwnedFields(EditBase &target, const EditBase &fresh, const QVariantMap &confirmedPatch)
{
    const auto copy = [&confirmedPatch](const QJsonValue &before, const QJsonValue &after) {
        auto result = before.toObject();
        const auto confirmed = after.toObject();
        for (auto it = confirmedPatch.cbegin(); it != confirmedPatch.cend(); ++it) {
            // An undefined value removes a deleted member from the baseline.
            result.insert(it.key(), confirmed.value(it.key()));
        }
        return result;
    };
    target.user = copy(target.user, fresh.user);
    target.effective = copy(target.effective, fresh.effective);
}

QString themeId(const QString &theme) { return theme.endsWith(".qml") ? theme.chopped(4) : theme; }
QString encoded(const QVariant &value)
{
    return QString::fromUtf8(QJsonDocument(QJsonArray{QJsonValue::fromVariant(value)}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
}
QVariantMap choice(const QString &label, const QVariant &value) { return {{"label", label}, {"value", value}, {"token", encoded(value)}}; }
QString shortError(const QString &error)
{
    if (error.endsWith(".Conflict")) return "Changed elsewhere. Your attempted value was not saved. Review it before trying again.";
    if (error.endsWith(".InvalidSetting")) return "The service rejected this value. Correct it and try again.";
    return "Couldn't save: " + error.section('.', -1) + ".";
}
QString settingPath(const QString &key) { return key == "automatic" ? QString("acquisition.automatic.enabled") : key; }
bool isUncertainReply(const QString &error)
{
    return error.endsWith(".AcceptedResultUnavailable") || error.endsWith(".OwnerChanged") || error.endsWith(".NoReply")
        || error.endsWith(".Disconnected") || error.endsWith(".Timeout") || error.endsWith(".ServiceUnknown");
}

QString serviceTitle(bool connected, const QVariantMap &unit)
{
    if (connected) return QStringLiteral("Service running");
    const auto file = unit.value("fileState").toString();
    const auto active = unit.value("active").toString();
    if (!file.isEmpty() && file != "unknown" && file != "not-found" && (active == "inactive" || active == "failed"))
        return QStringLiteral("Service stopped");
    return QStringLiteral("Service unavailable");
}

QString regionId(const QLocale &locale)
{
    const auto legacy = locale.name();
    if (QLocale(legacy).script() == locale.script()) return legacy;
    return QLocale::languageToCode(locale.language()) + '_' + QLocale::scriptToCode(locale.script())
        + '_' + QLocale::territoryToCode(locale.territory());
}

QString regionTitle(const QLocale &locale)
{
    const auto variants = QLocale::matchingLocales(locale.language(), QLocale::AnyScript, locale.territory());
    const bool ambiguous = std::any_of(variants.cbegin(), variants.cend(), [&](const QLocale &other) {
        return other.script() != locale.script();
    });
    auto name = QLocale::languageToString(locale.language());
    if (ambiguous) name += " (" + QLocale::scriptToString(locale.script()) + ')';
    return name + " (" + QLocale::territoryToString(locale.territory()) + ')';
}

}
SettingsController::SettingsController(Client::ServiceConnection &service, QObject *parent, MonitorSleepRead monitorRead)
    : QObject(parent), service(service), portalClient(QDBusConnection::sessionBus()), sourceController(service, portalClient),
      cacheController(service), themeCatalog(service), systemdController(QDBusConnection::sessionBus()),
      noticesModel(service, sourceController, systemdController, *cacheController.statusModel()),
      decodeWarning(service.profilePaths()), recentColorModel(service.profilePaths().state),
      colorEditorSession(this, [this](const QString &hex) { return chooseSolidColor(hex); })
{
    monitorSleepRead = monitorRead ? std::move(monitorRead) : MonitorSleepRead(scanSystemMonitorSleep);
    connect(&decodeWarning, &DecodeWarning::changed, this, &SettingsController::changed);
    rateExpiry.setSingleShot(true);
    rateExpiry.setTimerType(Qt::PreciseTimer);
    connect(&rateExpiry, &QTimer::timeout, this, &SettingsController::changed);
    messageSave.setSingleShot(true);
    messageSave.setInterval(600);
    connect(&messageSave, &QTimer::timeout, this, &SettingsController::flushMessageDraft);
    connect(&colorEditorSession, &ColorSession::changed, this, &SettingsController::unsavedEditsChanged);
    sourceController.bindEdits([this](const QJsonArray &array, EditBase base) {
        if (panel() != "settings") return QString("Repair the settings file before saving sources.");
        return enqueueEdit("sources", array.toVariantList(), std::move(base));
    });
    connect(&systemdController, &SystemdController::changed, this, &SettingsController::changed);
    connect(&portalClient, &PortalClient::finished, this, &SettingsController::imageChosen);
    connect(&wallpaper, &StillImageResolver::changed, this, &SettingsController::changed);
    connect(&videoReader, &QFutureWatcherBase::finished, this, &SettingsController::finishVideoInventory);
    connect(&monitorSleepReader, &QFutureWatcherBase::finished, this, &SettingsController::finishMonitorSleep);
    connect(&themeCatalog, &ThemeCatalog::changed, this, &SettingsController::changed);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, &SettingsController::refreshWallpaper);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &SettingsController::refreshWallpaper);
    connect(&portalClient, &PortalClient::finished, this, [this](quint64 id, const QString &, bool, const QString &error) {
        const auto target = aboutRequests.key(id);
        if (target.isEmpty()) return;
        aboutRequests.remove(target);
        aboutErrors[target] = error;
        emit changed();
    });
    connect(this, &SettingsController::changed, this, [this] {
        sourceController.projectEdit(projectEdit("sources"));
        const auto automatic = controls().value("automatic").toMap();
        statusModel()->setAutomaticIntent(automatic.value("on").toBool(), automatic.value("pending").toBool());
        noticesModel.setDownloadErrors(cacheController.error(), errors.value("automatic"));
    });
    connect(&cacheController, &CacheController::changed, this, [this] {
        noticesModel.setDownloadErrors(cacheController.error(), errors.value("automatic"));
    });
    connect(&service, &Client::ServiceConnection::changed, this, &SettingsController::sampled);
    connect(&service, &Client::ServiceConnection::mutationFinished, this, &SettingsController::editReplied);
    connect(&service, &Client::ServiceConnection::mutationFinished, this, [this](quint64 id, const QVariant &, const QString &error) {
        if (id != clearingActivity) return;
        clearingActivity = 0;
        if (!error.isEmpty()) activityError = "Couldn't clear activity: " + error.section('.', -1);
        else resetActivityPages();
        emit changed();
    });
    connect(this, &SettingsController::changed, this, &SettingsController::unsavedEditsChanged);
    connect(&sourceController, &SourcesController::sheetOpenChanged, this, &SettingsController::unsavedEditsChanged);
    sampled();
}
void SettingsController::sampled()
{
    sampleViewfinder();
    if (monitorSleepPower && *monitorSleepPower != backgroundPower()) refreshMonitorSleep();
    if (!videoInventoryInputsMatch()) refreshVideoInventory();
    settleEdit();
    dispatchEdit();
    observeIdleWrites();
    observeWallpaperMode();
    emit changed();
}

bool SettingsController::videoInventoryInputsMatch() const
{
    const auto &snapshot = service.snapshot();
    return inventoriedSources == snapshot.effective.value("sources").toArray() && inventoriedClips == snapshot.clips;
}

void SettingsController::finishVideoInventory()
{
    videoRefreshActive = false;
    const bool current = videoInventoryInputsMatch();
    if (current) backgroundVideos = videoReader.result();
    if (!current || videoRefreshQueued) refreshVideoInventory();
    emit changed();
}

void SettingsController::refreshVideoInventory()
{
    if (videoRefreshActive) {
        videoRefreshQueued = true;
        return;
    }
    videoRefreshQueued = false;
    const auto sources = service.snapshot().effective.value("sources").toArray();
    const auto root = service.profilePaths().cache;
    if (root.isEmpty()) return;
    inventoriedSources = sources;
    inventoriedClips = service.snapshot().clips;
    videoRefreshActive = true;
    QPromise<QVariantMap> promise;
    promise.start();
    videoReader.setFuture(promise.future());
    QThreadPool::globalInstance()->start([promise = std::move(promise), sources, root, home = QDir::homePath()]() mutable {
        const ContentSnapshot snapshot(root);
        promise.addResult(readPlayableVideos(sources, snapshot.forSources(sources), root, home));
        promise.finish();
    });
}

QVariantMap SettingsController::formats() const
{
    const auto &applied = formatSettings();
    const auto now = QDateTime::currentDateTime();
    const auto &region = applied.regionChoice();
    const auto locale = applied.effectiveLocale();
    const auto name = regionTitle(locale);
    const auto clock = applied.use12Hour() ? QString("12-hour") : QString("24-hour");
    return {{"region", region}, {"clock", applied.clockChoice()}, {"sizes", applied.sizeChoice()},
        {"locale", regionId(locale)}, {"localeLabel", name}, {"summary", (region.isEmpty() ? QString("System: ") : QString()) + name + ", " + clock},
        {"time", applied.timeText(now.time())}, {"date", applied.longDateText(now.date())},
        {"number", applied.numberText(12345.67, 2)}, {"size", applied.bytesText(7200000000ULL)}};
}

QVariantList SettingsController::regions(const QString &filter) const
{
    static const auto rows = [] {
        QVariantList result;
        QSet<QString> seen;
        for (const auto &locale : QLocale::matchingLocales(QLocale::AnyLanguage, QLocale::AnyScript, QLocale::AnyTerritory)) {
            if (locale.language() == QLocale::C) continue;
            const auto id = regionId(locale);
            if (seen.contains(id)) continue;
            seen.insert(id);
            const auto title = regionTitle(locale);
            result.append(QVariantMap{{"id", id}, {"title", title}, {"native", locale.nativeLanguageName()}});
        }
        std::sort(result.begin(), result.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value("title").toString().localeAwareCompare(b.toMap().value("title").toString()) < 0;
        });
        return result;
    }();
    const auto needle = filter.trimmed();
    if (needle.isEmpty()) return rows;
    QVariantList result;
    for (const auto &row : rows) {
        const auto locale = row.toMap();
        if (locale.value("title").toString().contains(needle, Qt::CaseInsensitive)
            || locale.value("native").toString().contains(needle, Qt::CaseInsensitive)
            || locale.value("id").toString().contains(needle, Qt::CaseInsensitive)) result.append(row);
    }
    return result;
}

QString SettingsController::thirdPartyNotices() const
{
    QFile file(":/settings/third-party-notices.md");
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

void SettingsController::sampleViewfinder()
{
    const auto &snapshot = service.snapshot();
    const auto paths = snapshot.properties.value("Paths").toMap();
    clips.sample(snapshot.clips);
    posters->update(paths.value("cache").toString(), snapshot.clips);
    sampleTransferRate(StatusModel::transfer(snapshot));
    sampleActivity(snapshot);
}

void SettingsController::sampleTransferRate(const QVariantMap &transfer)
{
    rate.sample(transfer.value("path").toString(), transfer.value("ReceivedBytes").toULongLong());
    const auto validFor = rate.validForMilliseconds();
    if (validFor > 0) rateExpiry.start(validFor);
    else rateExpiry.stop();
}

void SettingsController::sampleActivity(const Client::ServiceConnection::Snapshot &snapshot)
{
    const auto owner = service.uniqueOwner();
    const bool sameOwner = historyOwner == owner;
    if (!sameOwner) {
        historyOwner = owner;
        historyId.clear();
        historyGeneration = 0;
        activityReadError.clear();
        newestHistory.clear();
        resetActivityPages();
    }
    if (!service.ready()) return;
    // Only a new Activity read says anything about the history or its storage.
    // One requested before a failed page is no evidence of recovery either.
    if (snapshot.activityRead == sampledActivityRead || snapshot.activityRead < failedActivityRead) return;
    sampledActivityRead = snapshot.activityRead;
    if (!snapshot.activityAvailable) {
        newestHistory.clear();
        resetActivityPages();
        return;
    }
    if (!snapshot.activityError.isEmpty()) {
        if (activityReadError != snapshot.activityError) ++activityEpoch;
        activityReadError = snapshot.activityError;
        loadingActivity = false;
        activityReload.reset();
        revalidateActivity = true;
        return;
    }
    activityReadError.clear();
    const bool identityChanged = historyId != snapshot.activityHistoryId || historyGeneration != snapshot.activityGeneration;
    const bool headChanged = newestHistory != snapshot.activity;
    if (identityChanged || revalidateActivity) {
        if (activityReload && !identityChanged && !headChanged) return;
        historyId = snapshot.activityHistoryId;
        historyGeneration = snapshot.activityGeneration;
        newestHistory = snapshot.activity;
        if (activityPages > 1 && newestHistory.size() == activityPageSize) {
            ++activityEpoch;
            revalidateActivity = loadingActivity = true;
            activityReload = ActivityReload{newestHistory};
            reloadActivityPages();
        } else resetActivityPages();
        return;
    }
    if (sameOwner && !headChanged) return;
    const auto previousHead = newestHistory.isEmpty() ? 0 : activityId(newestHistory.first());
    historyOwner = owner;
    newestHistory = snapshot.activity;
    if (sameOwner && newestHistory.size() == activityPageSize && activityExtended) {
        history = mergeActivityPages(history, newestHistory);
        const auto newestTail = activityId(newestHistory.last());
        if (newestTail > previousHead) {
            // A burst of new rows moved the first page past everything we
            // had fetched. Continue from the new page so no IDs are skipped.
            ++activityEpoch;
            loadingActivity = false;
            nextActivityCursor = newestTail;
        }
        return;
    }
    resetActivityPages();
}

void SettingsController::resetActivityPages()
{
    ++activityEpoch;
    history = newestHistory;
    nextActivityCursor = history.size() == activityPageSize ? activityId(history.last()) : 0;
    loadingActivity = false;
    activityExtended = false;
    activityPages = 1;
    activityReload.reset();
    activityPageError.clear();
    revalidateActivity = false;
}

bool SettingsController::acceptsActivityPage(const Client::ServiceConnection::ActivityPage &page)
{
    if (!page.error.isEmpty()) {
        if (page.error == "org.aeriallock.Aerial1.Error.StorageError") {
            activityReadError = page.error;
            failedActivityRead = page.read;
        } else activityPageError = "Couldn't load activity: " + page.error.section('.', -1);
        return false;
    }
    if (page.historyId == historyId && page.generation == historyGeneration) {
        activityError.clear();
        activityPageError.clear();
        return true;
    }
    revalidateActivity = true;
    service.refreshActivity();
    return false;
}

QString SettingsController::activityProblem() const
{
    if (!activityError.isEmpty()) return activityError;
    if (!activityPageError.isEmpty()) return activityPageError;
    return activityReadError.isEmpty() ? QString() : "Couldn't read activity: " + activityReadError.section('.', -1);
}

bool SettingsController::activityRetry() const
{
    return !loadingActivity && (!activityReadError.isEmpty() || (revalidateActivity && !activityPageError.isEmpty()));
}

void SettingsController::reloadActivityPages()
{
    const auto epoch = activityEpoch;
    const auto before = activityId(activityReload->rows.last());
    service.listActivity(before, activityPageSize, this, [this, epoch](Client::ServiceConnection::ActivityPage page) {
        if (epoch != activityEpoch) return;
        if (!acceptsActivityPage(page)) {
            loadingActivity = false;
            activityReload.reset();
            emit changed();
            return;
        }
        auto &reload = *activityReload;
        if (!page.rows.isEmpty()) ++reload.pages;
        reload.rows = mergeActivityPages(reload.rows, page.rows);
        const auto next = page.rows.size() == activityPageSize ? activityId(page.rows.last()) : 0;
        if (next && reload.pages < activityPages) {
            reloadActivityPages();
            return;
        }
        history = std::move(reload.rows);
        activityPages = reload.pages;
        nextActivityCursor = next;
        activityReload.reset();
        loadingActivity = revalidateActivity = false;
        emit changed();
    });
}

QVariantMap SettingsController::viewfinder() const
{
    const auto &snapshot = service.snapshot();
    const auto &facts = snapshot.properties;
    const auto &format = snapshot.formats;
    const auto transfer = StatusModel::transfer(snapshot);
    const auto next = QDateTime::fromSecsSinceEpoch(facts.value("NextCheck").toLongLong());
    const auto time = next.isValid() && next > QDateTime::currentDateTime() ? format.timeText(next.time()) : QString("Soon");
    const auto managed = facts.value("ManagedBytes").toULongLong(), capacity = facts.value("MaxBytes").toULongLong();
    const auto used = format.bytesParts(managed);
    const auto seconds = transfer.value("TotalKnown").toBool() ? rate.timeLeft(transfer.value("TotalBytes").toULongLong()) : std::nullopt;
    const auto received = transfer.value("ReceivedBytes").toULongLong();
    const auto total = transfer.value("TotalBytes").toULongLong();
    const auto size = transfer.value("TotalKnown").toBool() ? format.bytesText(total) : QString("unknown size");
    const auto bytesPerSecond = rate.rate();
    const auto limit = leaf(snapshot.effective, "acquisition.downloadSpeedLimit").toInt();
    QStringList enabledSources;
    for (const auto &item : snapshot.effective.value("sources").toArray()) {
        const auto source = item.toObject();
        const auto type = source.value("type").toString();
        if ((type == "apple" || type == "community") && source.value("enabled").toBool(true)) enabledSources.append(source.value("name").toString());
    }
    const auto percent = total && received < total ? double(received) / double(total) * 100 : total ? 100.0 : 0.0;
    const auto chosenLimit = leaf(snapshot.effective, "cache.maxBytes").toVariant().toULongLong();
    return {{"newest", clips.newest()}, {"sourcePosters", clips.newestBySource()}, {"sourceCounts", clips.readyBySource()},
        {"ready", format.numberText(facts.value("ReadyClips").toUInt())}, {"nextCheck", time}, {"stored", used.first}, {"storedUnit", used.second},
        {"limit", format.bytesText(capacity)}, {"usedLabel", CacheController::usedLabel(managed, capacity, format)}, {"rate", bytesPerSecond > 0 ? format.numberText(bytesPerSecond / (1024 * 1024), 1) : QString()},
        {"timeLeft", seconds ? QVariant::fromValue(*seconds) : QVariant()}, {"transferSize", format.bytesText(received) + " of " + size},
        {"transferTitle", transfer.value("Details").toMap().value("assetTitle", "Downloading video")},
        {"percent", format.numberText(percent) + "%"},
        {"rateLabel", limit > 0 ? "MiB/s, limit " + format.numberText(limit) : QString("MiB/s, unlimited")},
        {"downloadFrom", enabledSources.size() == 1 ? "One video from " + enabledSources.first() : QString("One video from your sources")},
        {"storage", CacheController::storageFacts(facts, format)}, {"storageLimit", CacheController::limitFacts(chosenLimit, format)},
        {"compactStorageLimit", CacheController::limitFacts(chosenLimit, format, true)},
        {"storageDrive", cacheController.driveFacts(chosenLimit)},
        {"recent", activity().value("recent")}, {"activityError", activityProblem()},
        {"clearingActivity", clearingActivity != 0}};
}

QVariantMap SettingsController::activity(const QString &filter) const
{
    return ActivityModel::project(activityAvailable() ? history : QVariantList{}, clips, formatSettings(), filter, QDateTime::currentDateTime());
}

void SettingsController::loadMoreActivity()
{
    if (!activityMore() || !activityAvailable() || !service.ready()) return;
    const auto before = nextActivityCursor;
    const auto epoch = activityEpoch;
    loadingActivity = true;
    activityExtended = true;
    emit changed();
    service.listActivity(before, activityPageSize, this, [this, epoch](Client::ServiceConnection::ActivityPage page) {
        if (epoch != activityEpoch) return;
        loadingActivity = false;
        if (acceptsActivityPage(page)) {
            nextActivityCursor = page.rows.size() == activityPageSize ? activityId(page.rows.last()) : 0;
            history = mergeActivityPages(history, page.rows);
            if (!page.rows.isEmpty()) ++activityPages;
        }
        emit changed();
    });
}

void SettingsController::retryActivity()
{
    // The new read restarts whatever is still owed: the reload, or older pages.
    if (activityRetry()) service.refreshActivity();
}

void SettingsController::clearActivity()
{
    if (!activityAvailable() || clearingActivity || !service.ready()) return;
    activityError.clear();
    clearingActivity = service.clearActivity();
    emit changed();
}

void SettingsController::retryActivitySource(const QString &source)
{
    performOutcomeAction("retry-check", {source});
}

void SettingsController::performOutcomeAction(const QString &action, const QStringList &scope)
{
    if (action == "open-sources" || action == "open-about" || action == "open-downloads") {
        emit pageRequested(action.mid(5)); return;
    }
    if (action == "open-cache-folder") {
        const auto path = service.snapshot().properties.value("Paths").toMap().value("cache").toString();
        if (path.isEmpty() || !portalClient.openFolder(path)) emit pageRequested("about");
        return;
    }
    if (action == "open-configuration") {
        QString page = "app";
        // Diagnostics without a dedicated settings page go to Overview's App panel.
        if (service.ready() && panel() == "settings") {
            for (const auto &value : service.snapshot().properties.value("SettingsDiagnostics").toList()) {
                const auto diagnostic = value.toMap();
                const auto path = diagnostic.value("settingPath").toString();
                const auto group = path.section('.', 0, 0);
                if (group == "sources") { page = "sources"; break; }
                if (group == "acquisition" || group == "cache") { page = "downloads"; break; }
                if (group == "lockScreen" || group == "theme" || group == "randomTheme" || group == "idle" || group == "powerActions") { page = "lock"; break; }
            }
        }
        emit pageRequested(page); return;
    }
    if (action != "retry-check" && action != "fetch-videos-again") return;
    if (panel() == "settings" && sourceController.runOutcomeRetry(action, scope)) return;
    emit pageRequested("sources");
}

QString SettingsController::clockFont(const QString &theme) const
{ return projectEdit("lockScreen.clockFonts." + themeId(theme)).value("value").toString(); }

QVariantMap SettingsController::clockFontChoices() const
{
    QVariantMap choices;
    for (const auto &row : themeCatalog.rows()) {
        const auto theme = row.toMap().value("name").toString();
        choices.insert(theme, clockFont(theme));
    }
    return choices;
}

QString SettingsController::clockFontSample(const QDateTime &at) const
{
    return previewFormats().timeText(at.time());
}

void SettingsController::setClockFont(const QString &theme, const QString &family)
{
    if (panel() != "settings" || themeId(theme).isEmpty()) return;
    bool present = false;
    for (const auto &item : themeCatalog.rows()) present |= item.toMap().value("name") == theme;
    if (!present) return;
    const auto key = "lockScreen.clockFonts." + themeId(theme);
    enqueueEdit(key, family.isEmpty() ? QVariant(QStringLiteral("")) : QVariant(family), newEditBase(key));
}

QUrl SettingsController::clockFontFile(const QString &relative) const
{
    if (relative.isEmpty() || relative.contains("..") || relative.startsWith('/') || !relative.endsWith(".ttf")) return {};
    const auto bundle = service.snapshot().properties.value("Paths").toMap().value("bundle").toString();
    return bundle.isEmpty() ? QUrl() : QUrl::fromLocalFile(bundle + "/Themes/fonts/" + relative);
}

void SettingsController::stepIdleTimeout(int direction)
{
    stepTimeout("idle.timeoutSeconds", direction);
}

void SettingsController::stepMonitorSleep(int direction)
{
    stepTimeout("lockScreen.monitorSleep.seconds", direction);
}

void SettingsController::stepTimeout(const QString &key, int direction)
{
    const auto seconds = projectEdit(key).value("value").toLongLong();
    if (const auto next = adjustedIdleTimeout(seconds, direction, key == "idle.timeoutSeconds" ? 0 : 60)) edit(key, *next);
}

QVariantMap SettingsController::monitorSleep() const
{
    const bool supported = selectSleepTarget(QProcessEnvironment::systemEnvironment()).kind != SleepTarget::None;
    return {{"available", supported && !systemSleep}, {"supported", supported},
        {"tool", systemSleep ? systemSleep->tool : QString()}, {"seconds", systemSleep ? systemSleep->seconds : 0},
        {"reason", !supported ? tr("Aerial can't turn off monitors on this compositor")
            : !systemSleep ? QString() : systemSleep->seconds > 0
                ? tr("%1 already turns them off after %2").arg(systemSleep->tool, monitorSleepDuration(systemSleep->seconds))
                : tr("%1 already turns them off").arg(systemSleep->tool)},
        {"checking", monitorSleepActive}};
}

QString SettingsController::monitorSleepDuration(int seconds) const
{
    const auto minutes = seconds / 60, remainder = seconds % 60;
    if (!minutes) return tr("%1 s").arg(formatSettings().numberText(remainder, 0));
    const auto text = tr("%1 min").arg(formatSettings().numberText(minutes, 0));
    return remainder ? tr("%1 %2 s").arg(text, formatSettings().numberText(remainder, 0)) : text;
}

void SettingsController::refreshMonitorSleep()
{
    if (monitorSleepActive) {
        monitorSleepQueued = true;
        return;
    }
    monitorSleepQueued = false;
    monitorSleepActive = true;
    monitorSleepPower = backgroundPower();
    const auto onBattery = *monitorSleepPower == "battery";
    QPromise<std::optional<SystemMonitorSleep>> promise;
    promise.start();
    monitorSleepReader.setFuture(promise.future());
    QThreadPool::globalInstance()->start([promise = std::move(promise), read = monitorSleepRead, onBattery]() mutable {
        promise.addResult(read(onBattery));
        promise.finish();
    });
    emit changed();
}

void SettingsController::finishMonitorSleep()
{
    monitorSleepActive = false;
    // A refresh requested during this read needs a fresh process/power snapshot.
    // Keep the last published answer until that newer check has finished.
    if (monitorSleepQueued) refreshMonitorSleep();
    else systemSleep = monitorSleepReader.result();
    emit changed();
}

QJsonObject SettingsController::projectedDetails() const
{
    const auto fact = [this](const QString &key) {
        return QJsonValue::fromVariant(projectEdit("lockScreen.details." + key).value("value"));
    };
    QJsonObject details{{"enabled", fact("enabled")}, {"source", fact("source")}};
    for (const QString &element : {QStringLiteral("name"), QStringLiteral("caption")})
        details[element] = QJsonObject{{"show", fact(element + ".show")}, {"position", fact(element + ".position")}};
    return details;
}

QJsonObject SettingsController::projectedMessage() const
{
    return {{"text", QJsonValue::fromVariant(projectEdit("lockScreen.message.text").value("value"))},
        {"show", QJsonValue::fromVariant(projectEdit("lockScreen.message.show").value("value"))}};
}

QVariantMap SettingsController::themePreview(const QString &theme, const QDateTime &at) const
{
    const auto rows = themeCatalog.rows();
    QVariantMap entry;
    for (const auto &value : rows) {
        const auto row = value.toMap();
        if (row.value("name") != theme) continue;
        entry = row;
        break;
    }
    if (entry.isEmpty()) return {};
    const auto &snapshot = service.snapshot();
    const auto bundle = snapshot.properties.value("Paths").toMap().value("bundle").toString();
    const auto fallback = fallbackBackgroundControl(projectEdit("fallbackBackground")).value("preview").toUrl();
    auto lock = snapshot.effective.value("lockScreen").toObject();
    lock["details"] = projectedDetails();
    lock["message"] = projectedMessage();
    lock["clockFonts"] = QJsonObject{{themeId(theme), clockFont(theme)}};
    const auto power = projectEdit("powerActions.enabled").value("value").toBool();
    const QJsonObject projected{{"lockScreen", lock}, {"powerActions", QJsonObject{{"enabled", power}}}};
    const auto revision = entry.value("revision").toString();
    auto preview = ThemePreview::build(bundle, projected, previewFormats(), at, theme, clips.newest(), fallback,
                                      QUrl::fromLocalFile(entry.value("path").toString()));
    if (!revision.isEmpty()) {
        auto url = preview.value("themeUrl").toUrl();
        QUrlQuery query;
        query.addQueryItem("aerialPreview", revision);
        url.setQuery(query);
        preview["themeUrl"] = url;
        preview["userTheme"] = true;
    }
    preview["title"] = entry.value("title");
    return preview;
}

bool SettingsController::themeDrawsClock(const QString &path) const
{
    QByteArray source;
    if (!readRegularFile(path, source)) return true;
    const QFileInfo file(path);
    QStringList siblings;
    for (const auto &entry : file.dir().entryInfoList({"*.qml"}, QDir::Files))
        if (entry.fileName() != file.fileName()) siblings.append(entry.completeBaseName());
    return ThemePreview::drawsClock(QString::fromUtf8(source), siblings);
}

FormatSettings SettingsController::previewFormats() const
{
    return FormatSettings({{"region", projectEdit("formats.region").value("value").toString()},
        {"clock", projectEdit("formats.clock").value("value").toString()}});
}
EditBase SettingsController::editBase(const QString &key) const
{
    const auto path = settingPath(key);
    return {leaf(service.snapshot().user, path), leaf(service.snapshot().effective, path)};
}
EditBase SettingsController::newEditBase(const QString &key) const
{
    const auto retained = unresolved.constFind(key);
    if (retained != unresolved.cend() && retained->base) return *retained->base;
    if (activeEdit && activeEdit->edit.key == key) return activeEdit->edit.base;
    return editBase(key);
}
void SettingsController::retainEditForReview(const Edit &edit)
{
    if (edit.solidColor) return;
    auto next = queued.contains(edit.key) ? queued.take(edit.key) : edit;
    if (messageDraft && messageDraft->key == edit.key) {
        messageSave.stop();
        next = *messageDraft;
        messageDraft.reset();
    }
    if (!next.solidColor) unresolved[edit.key] = {next.value, edit.base};
    editOrder.removeOne(edit.key);
}
bool SettingsController::overlaps(const Edit &edit) const
{
    const auto latest = editBase(edit.key);
    return latest != edit.base;
}
QVariantMap SettingsController::projectEdit(const QString &key) const
{
    const auto saved = editBase(key).effective.toVariant();
    const auto retained = unresolved.constFind(key);
    QVariant value = retained == unresolved.cend() ? saved : retained->value;
    const bool inFlight = activeEdit && activeEdit->edit.key == key;
    // Keep showing the applied color until the save is read back.
    if (inFlight) value = activeEdit->edit.solidColor ? saved : activeEdit->edit.value;
    const auto next = queued.constFind(key);
    if (next != queued.cend()) value = next->solidColor ? saved : next->value;
    if (messageDraft && messageDraft->key == key) value = messageDraft->value;
    if (key == "fallbackBackground") {
        auto merged = saved.toMap();
        const auto patch = value.toMap();
        for (auto it = patch.cbegin(); it != patch.cend(); ++it) merged.insert(it.key(), it.value());
        value = merged;
    }
    return {{"value", value}, {"pending", inFlight || queued.contains(key)}, {"error", errors.value(key)}};
}
void SettingsController::editReplied(quint64 id, const QVariant &result, const QString &error)
{
    if (!activeEdit || id != activeEdit->id) return;
    if (error.endsWith(".Unavailable")) {
        const auto edit = activeEdit->edit;
        activeEdit.reset();
        if (queued.contains(edit.key)) editOrder.removeOne(edit.key);
        else queued[edit.key] = edit;
        editOrder.prepend(edit.key);
    } else if (error.isEmpty() || isUncertainReply(error)) {
        activeEdit->replied = true;
        activeEdit->revision = result.toString();
    } else {
        const auto edit = activeEdit->edit;
        activeEdit.reset();
        errors[edit.key] = shortError(error);
        if (error.endsWith(".Conflict")) {
            if (!edit.solidColor) unresolved[edit.key] = {edit.value, {}};
        } else if (!edit.solidColor) unresolved[edit.key] = {edit.value, edit.base};
    }
    sampled();
}
void SettingsController::settleEdit()
{
    if (!activeEdit || !activeEdit->replied || !service.ready()) return;
    const auto edit = activeEdit->edit;
    const auto fresh = editBase(edit.key);
    const auto confirmed = !activeEdit->revision.isEmpty() && service.snapshot().revision == activeEdit->revision;
    const bool acceptedReply = !activeEdit->revision.isEmpty();
    const bool saved = edit.solidColor
        ? fresh.user == QJsonValue(edit.solidColor->hex)
        : confirmed || mergePatchSatisfied(fresh.user, QJsonValue::fromVariant(edit.value));
    activeEdit.reset();
    if (saved) {
        advanceEditBaselines(edit, fresh);
        errors.remove(edit.key);
        unresolved.remove(edit.key);
        if (edit.solidColor && acceptedReply) recentColorModel.record(edit.solidColor->hex);
    } else {
        errors[edit.key] = "Couldn't confirm whether this change was saved. Review the attempted value before trying again.";
        retainEditForReview(edit);
    }
}
void SettingsController::advanceEditBaselines(const Edit &edit, const EditBase &fresh)
{
    // A newer intent for this key may have started while our write was pending.
    // Only confirmed local writes advance its baseline, never an external edit.
    const auto patch = QJsonValue::fromVariant(edit.value);
    const auto advance = [&patch, &fresh](EditBase &base) {
        if (patch.isObject()) advanceOwnedFields(base, fresh, patch.toObject().toVariantMap());
        else base = fresh;
    };
    if (queued.contains(edit.key)) advance(queued[edit.key].base);
    if (messageDraft && messageDraft->key == edit.key) advance(messageDraft->base);
    if (edit.key == "fallbackBackground" && imageRequest && !(imageRequestBase != edit.base))
        advance(imageRequestBase);
}
QVariantMap SettingsController::controls() const
{
    const auto &snapshot = service.snapshot();
    QVariantMap result;
    const QStringList keys{"automatic", "acquisition.checkIntervalSeconds", "acquisition.downloadSpeedLimit", "acquisition.automatic.allowedResolutions",
        "acquisition.automatic.allowMetered", "acquisition.automatic.connectionTypes.ethernet", "acquisition.automatic.connectionTypes.wifi",
        "acquisition.automatic.connectionTypes.cellular", "acquisition.automatic.connectionTypes.bluetooth", "acquisition.automatic.connectionTypes.vpn",
        "acquisition.automatic.connectionTypes.other", "acquisition.automatic.connectionTypes.unknown", "acquisition.automatic.power.ac",
        "acquisition.automatic.power.battery", "acquisition.automatic.power.unknown", "cache.maxBytes", "cache.rotationDays",
        "theme", "randomTheme", "backgroundColor", "fallbackBackground", "powerActions.enabled", "ignoreLeadingSpaces", "idle.timeoutSeconds", "idle.respectInhibitors", "idle.lockOnSuspend", "idle.logindLockUnlock",
        "lockScreen.details.enabled", "lockScreen.details.name.show", "lockScreen.details.name.position",
        "lockScreen.details.caption.show", "lockScreen.details.caption.position", "lockScreen.details.source",
        "lockScreen.message.text", "lockScreen.message.show",
        "lockScreen.monitorSleep.enabled", "lockScreen.monitorSleep.seconds",
        "lockScreen.matchDesktopAppearance", "lockScreen.video.enabled", "lockScreen.video.onBattery", "lockScreen.video.stillOnBattery",
        "formats.region", "formats.clock", "formats.sizes"};
    for (const auto &key : keys) {
        const auto path = settingPath(key);
        const auto edit = projectEdit(key);
        const auto value = edit.value("value");
        const auto inheritedPath = key == "fallbackBackground" ? key + ".mode" : key;
        const auto userValue = leaf(snapshot.user, inheritedPath);
        const bool inherited = key != "automatic" && (userValue.isUndefined() || userValue != leaf(snapshot.effective, inheritedPath));
        QVariantList choices;
        if (key == "acquisition.checkIntervalSeconds") choices = {choice("Every hour", 3600), choice("Every 6 hours", 21600), choice("Every day", 86400)};
        if (key == "acquisition.downloadSpeedLimit") choices = {choice("2 MiB/s", 2), choice("5 MiB/s (default)", 5),
            choice("10 MiB/s", 10), choice("25 MiB/s", 25), choice("Unlimited", 0)};
        if (key == "acquisition.automatic.allowedResolutions") choices = {choice("Up to 1080p", QVariantList{1080}), choice("Allow 4K", QVariantList{1080, 2160})};
        if (key == "cache.maxBytes") for (const auto &bytes : CacheController::storageChoices())
            choices << choice(CacheController::storageSize(bytes.toULongLong(), snapshot.formats), bytes);
        if (key == "cache.rotationDays") choices = {choice("Every day", 1), choice("Every week", 7), choice("Every month", 30), choice("Never", 0)};
        if (key == "idle.timeoutSeconds") {
            choices << choice("Never", 0);
            for (qlonglong seconds = idleStepSeconds; seconds <= largestIdlePreset; seconds += idleStepSeconds) {
                const auto minutes = seconds / idleStepSeconds;
                choices << choice(QString::number(minutes) + (minutes == 1 ? " minute" : " minutes"), seconds);
            }
        }
        int selected = -1;
        for (int i = 0; i < choices.size(); ++i) if (QJsonValue::fromVariant(choices[i].toMap().value("value")) == QJsonValue::fromVariant(value)) selected = i;
        const bool custom = !choices.isEmpty() && selected < 0;
        if (custom) { choices.prepend(choice("Custom: " + encoded(value), value)); selected = 0; }
        const bool on = key == "acquisition.automatic.allowedResolutions" ? value.toList().contains(2160) : value.toBool();
        QString problem = edit.value("error").toString();
        for (const auto &entry : snapshot.properties.value("SettingsDiagnostics").toList()) {
            const auto diagnostic = entry.toMap();
            const auto invalid = diagnostic.value("settingPath").toString();
            if (problem.isEmpty() && !invalid.isEmpty() && (path == invalid || path.startsWith(invalid + '.')
                    || (key == "fallbackBackground" && invalid.startsWith(path + '.'))))
                problem = "Using the service default: invalid setting at " + invalid + ".";
        }
        QVariantMap descriptor{{"value", value}, {"on", on}, {"inherited", inherited}, {"pending", edit.value("pending")},
            {"error", problem}, {"choices", choices}, {"selected", selected}, {"custom", custom}};
        if (key == "idle.timeoutSeconds" || key == "lockScreen.monitorSleep.seconds") {
            const auto seconds = value.toLongLong();
            const auto minimum = key == "idle.timeoutSeconds" ? 0 : 60;
            descriptor["canIncrease"] = adjustedIdleTimeout(seconds, 1, minimum).has_value();
            descriptor["canDecrease"] = adjustedIdleTimeout(seconds, -1, minimum).has_value();
        }
        if (key == "backgroundColor") {
            const QColor color(value.toString());
            descriptor["color"] = color.isValid() ? color : QColor(Qt::black);
            if (service.ready() && !color.isValid()) descriptor["error"] = "The configured color is invalid. Choose a valid color; the file is left unchanged until you save.";
        }
        if (key == "fallbackBackground") descriptor = fallbackBackgroundControl(descriptor);
        result[key] = descriptor;
    }
    return result;
}
QVariantMap SettingsController::fallbackBackgroundControl(const QVariantMap &descriptor) const
{
    auto result = descriptor;
    const auto value = descriptor.value("value").toMap();
    const auto mode = value.value("mode").toString();
    const auto path = value.value("imagePath").toString();
    const bool image = mode == "image";
    const bool desktop = mode == "desktop";
    result["choices"] = QVariantList{
        QVariantMap{{"label", "Solid color"}, {"token", "solid"}},
        QVariantMap{{"label", "Desktop wallpaper"}, {"token", "desktop"}},
        QVariantMap{{"label", "Image..."}, {"token", "image"}}
    };
    result["selected"] = mode == "still" ? 3 : image ? 2 : desktop ? 1 : 0;
    result["pending"] = result.value("pending").toBool() || imageRequest != 0;
    const auto candidates = wallpaper.candidates();
    const auto primaryUrl = [primary = QGuiApplication::primaryScreen()](const QVariant &value) {
        const auto outputs = value.toMap();
        if (outputs.isEmpty()) return QUrl{};
        return (primary ? outputs.value(primary->name()) : outputs.first()).toUrl();
    };
    result["imageUrl"] = primaryUrl(candidates.value("image"));
    result["wallpaperUrl"] = primaryUrl(candidates.value("desktop"));
    result["imageName"] = QFileInfo(path).fileName();
    const bool wallpaperSettled = desktop && !wallpaper.pending();
    const bool wallpaperAvailable = wallpaperSettled && wallpaper.available();
    result["wallpaperAvailable"] = wallpaperAvailable;
    if (mode == stillMode && (!image || path == stillPath) && (image || desktop)) {
        const auto images = wallpaper.sources();
        const auto *primary = QGuiApplication::primaryScreen();
        if (!images.isEmpty()) result["preview"] = primary ? images.value(primary->name()) : images.first();
    }
    result["description"] = wallpaperSettled && !wallpaperAvailable
        ? QString("No supported wallpaper found. Uses the background color.")
        : image && !path.isEmpty() ? QFileInfo(path).fileName() : QString();
    return result;
}

void SettingsController::observeWallpaperMode()
{
    const auto fallback = projectEdit("fallbackBackground").value("value").toMap();
    const auto mode = fallback.value("mode").toString();
    const auto path = fallback.value("imagePath").toString();
    if (stillMode == mode && stillPath == path) return;
    stillMode = mode;
    stillPath = path;
    refreshWallpaper();
}

void SettingsController::refreshWallpaper()
{
    QStringList names;
    for (const auto *screen : QGuiApplication::screens()) names.append(screen->name());
    wallpaper.refreshCandidates({"desktop", "image", "solid"}, {}, stillPath, names);
}

void SettingsController::chooseFallbackBackground(const QString &mode)
{
    if (panel() != "settings" || (mode != "solid" && mode != "desktop" && mode != "image" && mode != "still")) return;
    if (imageRequest) {
        if (mode == "image") return;
        portalClient.cancel(imageRequest);
    }
    const auto base = editBase("fallbackBackground");
    if (mode == "image" && projectEdit("fallbackBackground").value("value").toMap().value("imagePath").toString().isEmpty()) {
        startImageRequest(true);
        return;
    }
    if (base.effective.toObject().value("mode").toString() == mode && !projectEdit("fallbackBackground").value("pending").toBool()) {
        const auto intent = unresolved.constFind("fallbackBackground");
        if (intent != unresolved.cend() && mergePatchSatisfied(base.user, QJsonValue::fromVariant(intent->value))) {
            unresolved.remove("fallbackBackground");
            errors.remove("fallbackBackground");
            emit changed();
        }
        return;
    }
    enqueueEdit("fallbackBackground", QVariantMap{{"mode", mode}}, newEditBase("fallbackBackground"));
}

void SettingsController::chooseImage() { startImageRequest(false); }

void SettingsController::startImageRequest(bool setStart)
{
    if (panel() != "settings" || imageRequest) return;
    errors.remove("fallbackBackground");
    imageRequestBase = newEditBase("fallbackBackground");
    imageSetsStart = setStart;
    imageRequest = portalClient.chooseImage();
    emit changed();
}

bool SettingsController::chooseSolidColor(const QString &hex)
{
    if (panel() != "settings") return false;
    static const QRegularExpression rgb("\\A#[0-9a-fA-F]{6}\\z");
    if (!rgb.match(hex).hasMatch()) return false;
    const auto color = hex.toUpper();
    const auto colorBase = editBase("backgroundColor");
    if (QColor(colorBase.effective.toString()) == QColor(color)
        && !projectEdit("backgroundColor").value("pending").toBool()) {
        recentColorModel.retry();
        if (errors.remove("backgroundColor")) emit changed();
        return true;
    }
    return enqueueEdit("backgroundColor", color, newEditBase("backgroundColor"), SolidColorEdit{color}).isEmpty();
}

void SettingsController::imageChosen(quint64 id, const QString &path, bool cancelled, const QString &error)
{
    if (id != imageRequest) return;
    imageRequest = 0;
    if (cancelled) { emit changed(); return; }
    if (!error.isEmpty()) {
        errors["fallbackBackground"] = error;
        emit changed();
        return;
    }
    QVariantMap patch{{"imagePath", path}};
    if (imageSetsStart) patch.insert("mode", "image");
    enqueueEdit("fallbackBackground", patch, imageRequestBase);
}
QString SettingsController::panel() const
{
    if (!service.hasSnapshot()) return service.coldOutage() ? "unavailable" : "connecting";
    if (reconnecting()) return "settings";
    for (const auto &entry : service.snapshot().properties.value("SettingsDiagnostics").toList())
        if (entry.toMap().value("severity").toString() == "error") return "diagnostic";
    return "settings";
}
QString SettingsController::diagnostic() const
{
    if (!service.ready()) return NoticesModel::connectionDiagnostic(service);
    QStringList lines;
    for (const auto &entry : service.snapshot().properties.value("SettingsDiagnostics").toList()) {
        const auto item = entry.toMap();
        QString text = item.value("file").toString() + ": " + item.value("code").toString();
        if (item.contains("line")) text += " at line " + item.value("line").toString() + ", column " + item.value("column").toString();
        if (item.contains("settingPath")) text += " (" + item.value("settingPath").toString() + ")";
        lines << text;
    }
    return lines.join('\n');
}
QString StatusFormatter::summary(const Client::ServiceConnection::Snapshot &snapshot)
{
    return StatusModel::project(snapshot).value("summary").toString();
}
QString StatusFormatter::ready(qulonglong count) { Client::ServiceConnection::Snapshot snapshot; snapshot.properties["ReadyClips"] = QVariant::fromValue(count); return StatusModel::project(snapshot).value("ready").toString(); }
QString SettingsController::status() const { return cacheController.facts().value("summary").toString(); }
QString SettingsController::connectionObservation() const
{
    const auto facts = service.snapshot().properties.value("Observations").toMap();
    const auto type = facts.value("connectionType", "unknown").toString();
    const QMap<QString, QString> names{{"wifi", "Wi-Fi"}, {"ethernet", "Ethernet"}, {"cellular", "Mobile broadband"}, {"vpn", "VPN"}};
    const auto metering = facts.value("metering", "unknown").toString();
    return "Now: " + names.value(type, type) + ", " + (metering == "metered" ? "metered." : metering == "unmetered" ? "not metered." : "metering unknown.");
}
QString SettingsController::powerObservation() const
{
    const auto power = backgroundPower();
    return "Now: " + (power == "ac" ? QString("AC power.") : power == "battery" ? QString("Battery.") : QString("Unknown power source."));
}
QString SettingsController::backgroundPower() const
{
    return service.snapshot().properties.value("Observations").toMap().value("power", "unknown").toString();
}
QVariantMap SettingsController::videoPreviewClip(const QString &key) const { return clips.byKey(key); }
QString SettingsController::downloadObservation() const
{
    const auto facts = service.snapshot().properties.value("Observations").toMap();
    static const QMap<QString, QString> connections{{"ethernet", "Ethernet"}, {"wifi", "Wi-Fi"},
        {"cellular", "Mobile broadband"}, {"bluetooth", "Bluetooth"}, {"vpn", "VPN"}, {"other", "Other connection"}};
    static const QMap<QString, QString> powers{{"ac", "AC power"}, {"battery", "battery"}};
    const auto connection = connections.value(facts.value("connectionType").toString(), "Unknown connection");
    const auto metering = facts.value("metering").toString();
    const auto power = powers.value(facts.value("power").toString(), "unknown power source");
    return "Now: " + connection + (metering == "metered" ? " (metered)" : metering == "unmetered" ? "" : " (metering unknown)") + ", " + power + ".";
}
void SettingsController::edit(const QString &key, const QVariant &value)
{
    if (!controls().contains(key) || panel() != "settings") return;
    if (key.startsWith("lockScreen.monitorSleep.") && !monitorSleep().value("available").toBool()) return;
    const QVariant sent = key == "acquisition.automatic.allowedResolutions" && value.metaType().id() == QMetaType::Bool
        ? QVariant(value.toBool() ? QVariantList{1080, 2160} : QVariantList{1080}) : value;
    enqueueEdit(key, sent, newEditBase(key));
}
void SettingsController::updateMessageDraft(const QString &text, bool composing)
{
    messageComposing = composing;
    messageSave.stop();
    const QString key = "lockScreen.message.text";
    if (!messageDraft && !composing && projectEdit(key).value("value").toString() == text) return;
    if (messageDraft) messageDraft->value = text;
    else messageDraft = Edit{key, text, newEditBase(key), {}};
    if (!messageComposing) messageSave.start();
    emit changed();
}
bool SettingsController::canDropMessageDraft(const Edit &draft) const
{
    return draft.value.toString() == draft.base.effective.toString()
        && (!activeEdit || activeEdit->edit.key != draft.key)
        && !queued.contains(draft.key) && !unresolved.contains(draft.key);
}
void SettingsController::flushMessageDraft()
{
    if (!messageDraft || messageComposing) return;
    messageSave.stop();
    const auto draft = *messageDraft;
    messageDraft.reset();
    if (canDropMessageDraft(draft)) {
        emit changed();
        return;
    }
    enqueueEdit(draft.key, draft.value, draft.base);
}
QString SettingsController::enqueueEdit(const QString &key, const QVariant &value, EditBase base,
                                        std::optional<SolidColorEdit> solidColor)
{
    if (key == "sources" && queued.contains(key) && queued.value(key).base != base) return shortError(".Conflict");
    errors.remove(key);
    unresolved.remove(key);
    if (auto next = queued.find(key); next != queued.end()) {
        next->value = value;
        next->solidColor = std::move(solidColor);
    } else { queued[key] = {key, value, std::move(base), std::move(solidColor)}; editOrder.append(key); }
    dispatchEdit(); observeIdleWrites(); observeWallpaperMode(); emit changed();
    return {};
}
void SettingsController::observeIdleWrites()
{
    bool pending = false;
    for (auto it = queued.cbegin(); it != queued.cend(); ++it) pending |= it.key().startsWith("idle.");
    pending |= activeEdit && activeEdit->edit.key.startsWith("idle.");
    systemdController.setIdleWritesPending(pending);
}
void SettingsController::dispatchEdit()
{
    // Only unsent edits may be coalesced. Never replay a rejected mutation, and
    // wait for its post-reply snapshot before choosing the next revision.
    if (!service.ready()) return;
    if (panel() != "settings") {
        // A definite diagnostic is not a warm outage. Release the source
        // sheet's modal save hold without losing fields or replaying the edit.
        if (queued.contains("sources") && (!activeEdit || activeEdit->edit.key != "sources")) {
            const auto edit = queued.take("sources");
            unresolved["sources"] = {edit.value, edit.base};
            editOrder.removeOne("sources");
            errors["sources"] = "Repair the settings file before saving sources.";
        }
        return;
    }
    if (activeEdit) return;
    while (!editOrder.isEmpty()) {
        const auto edit = queued.take(editOrder.takeFirst());
        if (overlaps(edit)) {
            errors[edit.key] = shortError(".Conflict");
            if (!edit.solidColor) unresolved[edit.key] = {edit.value, editBase(edit.key)};
            continue;
        }
        const auto value = QJsonValue::fromVariant(edit.value);
        auto patch = edit.key.startsWith("lockScreen.clockFonts.")
            ? QJsonObject{{"lockScreen", QJsonObject{{"clockFonts", QJsonObject{{edit.key.mid(22), value}}}}}}
            : Client::settingPatch(settingPath(edit.key), value);
        const auto id = service.updateSettings(service.snapshot().revision, patch);
        activeEdit = InFlight{edit, id, false, {}};
        break;
    }
}
void SettingsController::retry() { service.refresh(); }
bool SettingsController::canStartService() const
{
    if (!service.coldOutage() || !service.defaultProfile() || !systemdController.available()) return false;
    const auto error = service.errorName().section('.', -1);
    const auto unit = systemdController.units().value("aerial.service").toMap();
    const auto file = unit.value("fileState").toString();
    const auto active = unit.value("active").toString();
    return (error == "NameHasNoOwner" || error == "ServiceUnknown") && !file.startsWith("masked")
        && !file.isEmpty() && file != "unknown" && file != "not-found" && (active == "inactive" || active == "failed")
        && !systemdController.pending("aerial.service");
}
bool SettingsController::hasUnsavedEdits() const
{
    return messageDraft || colorEditorSession.dirty() || sourceController.sheetOpen() || activeEdit || !queued.isEmpty() || !unresolved.isEmpty();
}
bool SettingsController::requestWindowClose()
{
    flushMessageDraft();
    if (trayKeepsAlive || !hasUnsavedEdits()) return true;
    emit discardConfirmationRequested();
    return false;
}
void SettingsController::confirmDiscardAndQuit() { emit discardConfirmed(); }
void SettingsController::dispatchAction(const QString &id, const QString &sourceId)
{
    const auto facts = statusModel()->facts();
    // The global outcome can offer the same action for another source.
    const bool global = sourceId.isEmpty();
    if (global && !id.isEmpty() && id == facts.value("outcomeAction")) {
        performOutcomeAction(id, facts.value("outcomeScope").toStringList()); return;
    }
    if (id == "open-sources" || id == "open-about" || id == "open-downloads" || id == "open-app") {
        emit pageRequested(id.mid(5)); return;
    }
    if (global && !id.isEmpty() && id == facts.value("primaryActionId")) { cacheController.fetchOrStop(); return; }
    if (!id.isEmpty() && id == facts.value("secondaryActionId")) { edit("automatic", id == "resume-downloads"); return; }
    if (id == "retry-service") { retry(); return; }
    if (id == "start-service" && canStartService()) { systemdController.operate("aerial.service", "start"); return; }
    if (id == "restart-service" && about().value("restartReason").toString().isEmpty() && about().value("canRestart").toBool()) { systemdController.operate("aerial.service", "restart"); return; }
    if (id == "open-settings-folder") { openSettingsFolder(); return; }
    if (id == "open-cache-folder") { openCacheFolder(); return; }
    if (id == "clean-up" && panel() == "settings") { cacheController.prepareCleanup(); return; }
    for (const auto &entry : noticesModel.entries()) {
        const auto notice = entry.toMap();
        if (id.isEmpty() || notice.value("actionId") != id || notice.value("sourceId").toString() != sourceId) continue;
        if (!notice.value("actionReason").toString().isEmpty()) return;
        if (id == "retry-check" || id == "fetch-videos-again" || id == "open-configuration") performOutcomeAction(id, {sourceId});
        else if (id == "turn-on-idle") emit idleConfirmationRequested();
        else if (id == "start-idle" || id == "restart-idle") systemdController.operate("aerial-idle.service", id == "start-idle" ? "start" : "restart");
        else if (id == "retry-source" && panel() == "settings") sourceController.retry(sourceId);
        return;
    }
}
void SettingsController::confirmIdleEnable()
{
    if (service.ready() && noticesModel.idle().value("actionId") == "turn-on-idle") systemdController.operate("aerial-idle.service", "enableStart");
}
QVariantMap SettingsController::about() const
{
    const auto p = service.snapshot().properties;
    const auto paths = p.value("Paths").toMap();
    auto state = p.value("State").toString(); if (!state.isEmpty()) state[0] = state[0].toUpper();
    const auto unit = systemdController.units().value("aerial.service").toMap();
    const auto file = unit.value("fileState").toString();
    const bool pending = systemdController.pending("aerial.service");
    const auto observed = serviceTitle(service.ready(), unit);
    const auto note = !systemdController.available() ? QString("No systemd user manager. Restart aerial manually.")
        : file.startsWith("masked") ? QString("The user unit is masked. Aerial will not unmask it.")
        : file == "not-found" ? QString("The aerial user unit is not installed. Restart aerial manually.")
        : file.isEmpty() || file == "unknown" ? QString("The user unit state is unavailable.") : QString();
    const auto version = p.value("Version").toString();
    return {{"version", "aerial " + p.value("Version").toString() + ", interface version " + p.value("ApiVersion").toString()},
        {"release", version.isEmpty() ? "Version unavailable" : "Version " + version}, {"releaseNumber", version}, {"state", state},
        {"serviceState", observed}, {"serviceNote", note}, {"canRestart", note.isEmpty()}, {"restarting", pending},
        {"restartReason", service.ready() ? QString() : QString("Service is reconnecting.")},
        {"restartError", note.isEmpty() ? systemdController.operationErrors().value("aerial.service").toString() : QString()},
        {"errors", aboutErrors}, {"config", paths.value("config").toString()}, {"cache", paths.value("cache").toString()}, {"paths", paths}};
}
void SettingsController::openAboutTarget(const QString &target)
{
    const auto paths = service.snapshot().properties.value("Paths").toMap();
    quint64 id = 0;
    if (target == "config" || target == "cache") {
        auto path = paths.value(target).toString();
        if (target == "config" && QFileInfo(path).isAbsolute()) path = QFileInfo(path).absolutePath();
        id = portalClient.openFolder(path);
    } else if (target == "legal") id = portalClient.openLink("https://aerialscreensaver.github.io/legal.html");
    else if (target == "docs") id = portalClient.openLink("https://github.com/atmosphera-dev/aerial-lock#readme");
    else if (target == "feedback") id = portalClient.openLink("https://github.com/atmosphera-dev/aerial-lock/issues");
    else return;
    if (id) aboutRequests[target] = id; else aboutRequests.remove(target);
    aboutErrors[target] = id ? QString() : portalClient.error();
    emit changed();
}
void SettingsController::setColor(const QString &text)
{
    const QColor color(text);
    if (!color.isValid()) { errors["backgroundColor"] = "Enter a valid color, such as #000000."; emit changed(); return; }
    edit("backgroundColor", color.name(color.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb));
}
QString SettingsController::canonicalColor(const QString &text) const
{
    const QColor color(text);
    return color.isValid() ? color.name(color.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb) : QString();
}
void SettingsController::openSettingsFolder() { openAboutTarget("config"); }
void SettingsController::openCacheFolder() { portalClient.openFolder(service.snapshot().properties.value("Paths").toMap().value("cache").toString()); }
void SettingsController::choose(const QString &key, const QString &token)
{
    QJsonParseError error;
    const auto array = QJsonDocument::fromJson(('[' + token + ']').toUtf8(), &error).array();
    if (error.error != QJsonParseError::NoError || array.size() != 1) return;
    edit(key, array.first().toVariant());
}

bool SettingsController::setStorageLimitGb(const QString &gb)
{
    const auto bytes = CacheController::storageLimitBytes(gb);
    if (!bytes || panel() != "settings") return false;
    edit("cache.maxBytes", QVariant::fromValue(*bytes));
    return true;
}
void registerTypes()
{
    qmlRegisterUncreatableType<ColorSession>("AerialLock.Settings", 1, 0, "ColorSession", "Owned by the application");
    qmlRegisterUncreatableType<RecentColors>("AerialLock.Settings", 1, 0, "RecentColors", "Owned by the application");
    qmlRegisterUncreatableType<SettingsController>("AerialLock.Settings", 1, 0, "SettingsController", "Owned by the application");
    qmlRegisterUncreatableType<SourcesController>("AerialLock.Settings", 1, 0, "SourcesController", "Owned by the application");
    qmlRegisterUncreatableType<CacheController>("AerialLock.Settings", 1, 0, "CacheController", "Owned by the application");
    qmlRegisterUncreatableType<StatusModel>("AerialLock.Settings", 1, 0, "StatusModel", "Owned by the application");
    qmlRegisterUncreatableType<NoticesModel>("AerialLock.Settings", 1, 0, "NoticesModel", "Owned by the application");
    qmlRegisterUncreatableType<ThemeCatalog>("AerialLock.Settings", 1, 0, "ThemeCatalog", "Owned by the application");
    qmlRegisterType<UserThemeComponent>("AerialLock.Settings", 1, 0, "UserThemeComponent");
    qmlRegisterUncreatableType<PortalClient>("AerialLock.Settings", 1, 0, "PortalClient", "Owned by the application");
    qmlRegisterUncreatableType<SystemdController>("AerialLock.Settings", 1, 0, "SystemdController", "Owned by the application");
}
}
