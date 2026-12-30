#include "fixture.h"
#include "service-text.h"
#include "theme-preview.h"
#include "viewfinder-fonts.h"
#include "merge-patch.h"
#include <QBuffer>
#include <QSaveFile>
#include <QDBusReply>
#include <QDBusPendingCallWatcher>
#include <QThreadPool>
#include <QScopeGuard>
#include <QSemaphore>
#include <atomic>
#include <limits>
using namespace Aerial;
using namespace Aerial::Settings;
using namespace Aerial::Settings::Test;
namespace {
const QString interval = "acquisition.checkIntervalSeconds";

bool publishActivityFixture(Fixture &fixture, int count, int oldestCount = 1)
{
    const auto now = QDateTime::currentDateTime();
    const auto at = now.date().startOfDay().toSecsSinceEpoch();
    const auto path = fixture.paths.state + "/activity/" + now.date().toString("yyyy-MM") + ".json";
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QJsonArray rows;
    for (int i = 1; i <= count; ++i) {
        const auto id = QString::number(i);
        rows.append(QJsonObject{{"id", id}, {"kind", "check"}, {"outcome", "catalogue-checked"}, {"severity", "info"},
            {"open", false}, {"firstAt", at}, {"lastAt", at}, {"count", i == 1 ? oldestCount : 1}, {"scope", QJsonArray{"cache"}},
            {"events", QJsonArray{"check-" + id}}, {"clips", QJsonArray{}}});
    }
    QSaveFile file(path);
    const auto json = QJsonDocument(QJsonObject{{"schema", 1}, {"records", rows}}).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit()) return false;
    fixture.service->refresh();
    return true;
}

bool setActivityFixtureIdentity(const Fixture &fixture, int generation, int nextCursor = 202)
{
    const auto directory = fixture.paths.state + "/activity";
    if (!QDir().mkpath(directory)) return false;
    QSaveFile state(directory + "/state.json");
    const auto json = QJsonDocument(QJsonObject{{"schema", 1}, {"historyId", "f04ec167-cc44-4b7d-b200-5be411be38db"},
        {"generation", generation}, {"nextCursor", nextCursor}}).toJson(QJsonDocument::Compact);
    return state.open(QIODevice::WriteOnly) && state.write(json) == json.size() && state.commit();
}

uint activityIncidentCount(const SettingsController &controller, const QString &id)
{
    for (const auto &group : controller.activity().value("groups").toList())
        for (const auto &entry : group.toMap().value("rows").toList())
            if (entry.toMap().value("id") == id) return entry.toMap().value("count").toUInt();
    return 0;
}

qsizetype activityRowCount(const SettingsController &controller)
{
    qsizetype count = 0;
    for (const auto &group : controller.activity().value("groups").toList())
        count += group.toMap().value("rows").toList().size();
    return count;
}
}
class ModelTest : public QObject {
    Q_OBJECT
private slots:
    void mergePatchSatisfaction()
    {
        const QJsonObject saved{{"mode", "image"}, {"imagePath", "/keep.png"},
            {"nested", QJsonObject{{"wanted", true}, {"other", 7}}}, {"array", QJsonArray{1, 2}}};
        QVERIFY(mergePatchSatisfied(saved, QJsonObject{{"mode", "image"}}));
        QVERIFY(mergePatchSatisfied(saved, QJsonObject{{"nested", QJsonObject{{"wanted", true}}}}));
        QVERIFY(!mergePatchSatisfied(saved, QJsonObject{{"nested", QJsonObject{{"wanted", false}}}}));
        QVERIFY(mergePatchSatisfied(saved, QJsonObject{{"missing", QJsonValue::Null}}));
        QVERIFY(!mergePatchSatisfied(saved, QJsonObject{{"imagePath", QJsonValue::Null}}));
        QVERIFY(!mergePatchSatisfied(QJsonValue::Null, QJsonValue::Null));
        QVERIFY(mergePatchSatisfied(QJsonValue::Undefined, QJsonValue::Null));
        QVERIFY(mergePatchSatisfied(saved, QJsonObject{{"array", QJsonArray{1, 2}}}));
        QVERIFY(!mergePatchSatisfied(saved, QJsonObject{{"array", QJsonArray{2, 1}}}));
        QVERIFY(mergePatchSatisfied(saved, QJsonObject{}));
        QVERIFY(!mergePatchSatisfied(QJsonValue::Undefined, QJsonObject{}));
        QVERIFY(!mergePatchSatisfied(false, QJsonObject{}));
        QVERIFY(!mergePatchSatisfied(saved, QJsonObject{{"mode", "image"}, {"imagePath", "/different.png"}}));
        QVERIFY(mergePatchSatisfied(42, 42));
        QVERIFY(!mergePatchSatisfied(42, "42"));
    }

    void ownedFieldsRetainQueuedConflicts_data()
    {
        QTest::addColumn<QJsonObject>("confirmed");
        QTest::addColumn<QJsonObject>("queued");
        QTest::addColumn<QJsonObject>("observed");
        QTest::newRow("mode-before-image")
            << QJsonObject{{"mode", "desktop"}} << QJsonObject{{"imagePath", "/selected.png"}}
            << QJsonObject{{"mode", "desktop"}, {"imagePath", "/external.png"}};
        QTest::newRow("image-before-mode")
            << QJsonObject{{"imagePath", "/selected.png"}} << QJsonObject{{"mode", "desktop"}}
            << QJsonObject{{"mode", "image"}, {"imagePath", "/selected.png"}};
        QTest::newRow("deleted-mode-before-image")
            << QJsonObject{{"mode", QJsonValue::Null}} << QJsonObject{{"imagePath", "/selected.png"}}
            << QJsonObject{{"imagePath", "/external.png"}};
    }

    void ownedFieldsRetainQueuedConflicts()
    {
        QFETCH(QJsonObject, confirmed);
        QFETCH(QJsonObject, queued);
        QFETCH(QJsonObject, observed);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer;
        QVERIFY(peer.start(paths));
        const auto document = [](const QJsonObject &background) {
            return QString::fromUtf8(QJsonDocument(QJsonObject{{"fallbackBackground", background}}).toJson(QJsonDocument::Compact));
        };
        peer.call("Configure", {{"settings", document({{"mode", "solid"}, {"imagePath", "/before.png"}})}, {"holdWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(service.ready());

        settings.edit("fallbackBackground", confirmed.toVariantMap());
        QTRY_COMPARE(peer.count("UpdateSettings"), 1);
        settings.edit("fallbackBackground", queued.toVariantMap());
        QVERIFY(settings.controls().value("fallbackBackground").toMap().value("pending").toBool());
        // Release the first write's r2 reply only after producing the external r3 snapshot.
        peer.call("Configure", {{"settings", document(observed)}, {"revision", "r3"}, {"holdWrite", false}});
        peer.call("Release");
        QTRY_VERIFY(!settings.controls().value("fallbackBackground").toMap().value("pending").toBool());
        QVERIFY(settings.controls().value("fallbackBackground").toMap().value("error").toString().contains("Changed elsewhere"));
        QCOMPARE(service.snapshot().user.value("fallbackBackground").toObject(), observed);
        QCOMPARE(peer.count("UpdateSettings"), 1);
    }

    void storageDriveAndLimit()
    {
        const quint64 gb = 1000000000;
        QVariantList expected;
        for (const auto value : {2, 5, 10, 20, 50, 100, 200, 500, 1000}) expected << qint64(value * gb);
        QCOMPARE(CacheController::storageChoices(), expected);
        QCOMPARE(CacheController::storageLimitBytes("300"), std::optional<qint64>(300 * gb));
        for (const auto *bad : {"", "0", "-1", "2.5", "9223372037", "NaN"})
            QVERIFY(!CacheController::storageLimitBytes(bad).has_value());
        const FormatSettings format({{"region", "en_US"}});
        const auto preset = CacheController::limitFacts(1000 * gb, format);
        const auto custom = CacheController::limitFacts(300 * gb, format);
        const auto stops = preset.value("presets").toList();
        QCOMPARE(stops.size(), expected.size());
        QCOMPARE(custom.value("presets").toList(), stops);
        QCOMPARE(preset.value("selected").toInt(), 8);
        QCOMPARE(stops.at(8).toMap().value("label").toString(), "1 TB");
        QCOMPARE(stops.at(8).toMap().value("token").toString(), "1000000000000");
        QCOMPARE(custom.value("selected").toInt(), 9);
        QCOMPARE(custom.value("customText").toString(), "300.0 GB");
        QCOMPARE(custom.value("wholeGb").toString(), "300");
        QCOMPARE(CacheController::limitFacts(300 * gb + 1, format).value("selected").toInt(), 9);
        const auto compact = CacheController::limitFacts(1000 * gb, format, true);
        QCOMPARE(compact.value("presets").toList(), stops.mid(0, 6));
        QCOMPARE(compact.value("selected").toInt(), 6);
        QCOMPARE(compact.value("customText").toString(), "1 TB");
        QCOMPARE(compact.value("wholeGb").toString(), "1000");
        QCOMPARE(CacheController::limitFacts(100 * gb, format, true).value("selected").toInt(), 5);
        const auto fact = [&](quint64 limit, bool known = true) {
            return CacheController::driveFacts(1400 * gb, known, 50 * gb, limit, format);
        };
        QCOMPARE(fact(1450 * gb).value("driveFreeText").toString(), "1.4 TB free on this drive");
        QVERIFY(fact(1450 * gb).value("driveWarning").toString().isEmpty());
        QVERIFY(fact(1450 * gb + 1).value("driveWarning").toString().contains("1.4 TB more"));
        QVERIFY(fact(1450 * gb + 1, false).value("driveWarning").toString().isEmpty());
        QVERIFY(CacheController::driveFacts(std::nullopt, true, 50 * gb, 100 * gb, format).isEmpty());
        QTemporaryDir path;
        QVERIFY(path.isValid() && CacheController::cacheDriveFree(path.path()).has_value());
        QVERIFY(!CacheController::cacheDriveFree(path.filePath("missing")).has_value());
    }

    void inventoryPublishesDespiteUnchangedPoll()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QFile media(root.filePath("local.mp4"));
        QVERIFY(media.open(QIODevice::WriteOnly));
        QCOMPARE(media.write("fixture"), 7);
        media.close();
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        auto &snapshot = const_cast<Client::ServiceConnection::Snapshot &>(service.snapshot());
        snapshot.effective["sources"] = QJsonArray{QJsonObject{{"id", "local"}, {"type", "folder"}, {"source", root.path()}}};
        SettingsController settings(service);
        // Finish reading the fixture without delivering the future's completion yet.
        QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
        settings.refreshVideoInventory();
        const auto path = media.fileName();
        QVERIFY(media.remove());
        QStringList observedPaths;
        connect(&settings, &SettingsController::changed, this, [&] {
            for (const auto &video : settings.videoInventory().value("local").toList())
                observedPaths.append(video.toMap().value("path").toString());
        });
        // Only the completed scan saw the file. An unrelated change notification is harmless.
        QTRY_VERIFY(observedPaths.contains(path));
    }

    void viewfinderProjection()
    {
        const auto now = QDateTime(QDate(2026, 12, 7), QTime(20, 5));
        const auto at = now.toSecsSinceEpoch();
        ClipsModel inventory;
        inventory.sample({QVariantMap{{"key", "old"}, {"sourceId", "a"}, {"completedAt", at - 10}, {"posterPath", "/somewhere"}},
                          QVariantMap{{"key", "new"}, {"sourceId", "a"}, {"completedAt", at}, {"name", "New film"}}});
        QCOMPARE(inventory.newest().value("key").toString(), "new");
        QCOMPARE(inventory.newestBySource().value("a").toMap().value("key").toString(), "old");
        QCOMPARE(inventory.readyBySource().value("a").toUInt(), 2u);
        const QVariantList records{
            QVariantMap{{"kind", "check"}, {"firstAt", at - 60}, {"lastAt", at}, {"count", 3}, {"manifestChanged", true}},
            QVariantMap{{"kind", "download"}, {"firstAt", at - 86400}, {"lastAt", at - 86400}, {"count", 1},
                {"clips", QVariantList{QVariantMap{{"key", "old"}, {"name", "Older film"}, {"bytes", 1024}}}}}};
        const FormatSettings formats({{"region", "en_US"}, {"clock", "12"}, {"sizes", "binary"}});
        const auto projection = ActivityModel::project(records, inventory, formats, {}, now);
        const auto groups = projection.value("groups").toList();
        QCOMPARE(groups.size(), 2);
        QCOMPARE(groups.first().toMap().value("label").toString(), "Today");
        QCOMPARE(groups.last().toMap().value("label").toString(), "Yesterday");
        const auto check = groups.first().toMap().value("rows").toList().first().toMap();
        QCOMPARE(check.value("detail").toString(), "Catalogue updated");
        QCOMPARE(check.value("repeat").toString(),
                 QStringLiteral("3 times since 8:04\u00a0PM"));
        const auto downloads = ActivityModel::project(records, inventory, formats, "download", now).value("groups").toList();
        QCOMPARE(downloads.size(), 1);
        const auto row = downloads.first().toMap().value("rows").toList().first().toMap().value("clips").toList().first().toMap();
        QCOMPARE(row.value("poster").toString(), "image://posters/old");
        QCOMPARE(row.value("sizeText").toString(), "1.0 KiB");
        const auto theme = ThemePreview::build(AERIAL_SETTINGS_TEST_SOURCE, {}, formats,
            now, "Macintosh.qml", inventory.newest(), QUrl("file:///wallpaper.png"));
        QVERIFY(!theme.value("inputEnabled").toBool());
        QCOMPARE(theme.value("clock").toMap().value("timeText").toString(),
                 QStringLiteral("8:05\u00a0PM"));
        QCOMPARE(theme.value("clock").toMap().value("monthDay").toString(), formats.monthDayText(now.date()));
        QCOMPARE(theme.value("clipName").toString(), "New film");
        QCOMPARE(theme.value("backdrop").toUrl(), QUrl("file:///wallpaper.png"));
        QVERIFY(ThemePreview::build(AERIAL_SETTINGS_TEST_SOURCE, {}, formats, now, "../evil.qml", {}, {}).isEmpty());
        QCOMPARE(readClockFontCatalogue(AERIAL_SETTINGS_TEST_SOURCE).size(), 16);
        QVERIFY(readClockFontCatalogue(QString()).isEmpty());
    }

    void activityDisplayUsesLatestTime()
    {
        const auto now = QDateTime(QDate(2026, 12, 7), QTime(20, 5));
        const auto at = now.toSecsSinceEpoch();
        const auto row = [](const QString &id, qint64 first, qint64 last) {
            return QVariantMap{{"id", id}, {"kind", "check"}, {"outcome", "catalogue-checked"},
                {"firstAt", first}, {"lastAt", last}, {"count", 1}};
        };
        const auto today = row("3", at - 120, at - 120);
        const auto yesterday = row("2", at - 86400, at - 86400);
        const auto repeated = row("1", at - 90000, at);
        const auto result = ActivityModel::project({today, yesterday, repeated}, ClipsModel{}, FormatSettings{}, {}, now);
        QCOMPARE(result.value("groups").toList().size(), 2);
        const auto recent = result.value("recent").toList();
        QCOMPARE(recent.first().toMap().value("id").toString(), QString("1"));
        QCOMPARE(recent.last().toMap().value("id").toString(), QString("2"));
    }

    void activityLoadingNotifiesBeforeReply()
    {
        Fixture fixture;
        QVERIFY(fixture.start());
        QVERIFY(publishActivityFixture(fixture, 201));
        QTRY_VERIFY(fixture.controller->activityMore());
        QSignalSpy changes(fixture.controller.get(), &SettingsController::changed);
        fixture.controller->loadMoreActivity();
        QVERIFY(!fixture.controller->activityMore());
        QCOMPARE(changes.size(), 1);
        QCOMPARE(activityRowCount(*fixture.controller), 200);
        QTRY_COMPARE(activityRowCount(*fixture.controller), 201);
    }

    void activityRefreshRetainsLoadedPages()
    {
        Fixture fixture;
        QVERIFY(fixture.start());
        QVERIFY(setActivityFixtureIdentity(fixture, 1, 202));
        QVERIFY(publishActivityFixture(fixture, 201));
        QTRY_VERIFY(fixture.controller->activityMore());
        fixture.controller->loadMoreActivity();
        QTRY_COMPARE(activityRowCount(*fixture.controller), 201);
        QVERIFY(!fixture.controller->activityMore());
        QVERIFY(setActivityFixtureIdentity(fixture, 1, 203));
        QVERIFY(publishActivityFixture(fixture, 202));
        QTRY_COMPARE(fixture.service->snapshot().activity.first().toMap().value("id").toString(), QString("202"));
        QCOMPARE(activityRowCount(*fixture.controller), 202);
        QVERIFY(!fixture.controller->activityMore());
        QVERIFY(setActivityFixtureIdentity(fixture, 1, 404));
        QVERIFY(publishActivityFixture(fixture, 403));
        QTRY_COMPARE(fixture.service->snapshot().activity.first().toMap().value("id").toString(), QString("403"));
        QCOMPARE(activityRowCount(*fixture.controller), 402);
        QVERIFY(fixture.controller->activityMore());
        fixture.controller->loadMoreActivity();
        QTRY_COMPARE(activityRowCount(*fixture.controller), 403);
        fixture.controller->clearActivity();
        QTRY_COMPARE(activityRowCount(*fixture.controller), 0);
        QVERIFY(!fixture.controller->activityMore());
    }

    void activityRevalidatesUnchangedHeadAfterRewrite()
    {
        Fixture fixture;
        QVERIFY(fixture.start());
        QVERIFY(setActivityFixtureIdentity(fixture, 1));
        QVERIFY(publishActivityFixture(fixture, 201));
        QTRY_VERIFY(fixture.controller->activityMore());
        fixture.controller->loadMoreActivity();
        QTRY_COMPARE(activityIncidentCount(*fixture.controller, "1"), 1u);
        const auto head = fixture.service->snapshot().activity;
        QList<qsizetype> counts;
        connect(fixture.controller.get(), &SettingsController::changed, this,
            [&] { counts.append(activityRowCount(*fixture.controller)); });
        QVERIFY(setActivityFixtureIdentity(fixture, 2));
        QVERIFY(publishActivityFixture(fixture, 201, 9));
        QTRY_COMPARE(activityIncidentCount(*fixture.controller, "1"), 9u);
        QCOMPARE(fixture.service->snapshot().activity, head);
        QVERIFY(std::all_of(counts.cbegin(), counts.cend(), [](qsizetype count) { return count == 201; }));
        QVERIFY(!fixture.controller->activityMore());
    }

    void activityReportsUnreadableStorage()
    {
        Fixture fixture;
        QVERIFY(fixture.start());
        QVERIFY(publishActivityFixture(fixture, 1));
        QTRY_COMPARE(activityRowCount(*fixture.controller), 1);
        const auto segment = fixture.paths.state + "/activity/" + QDate::currentDate().toString("yyyy-MM") + ".json";
        QVERIFY(QFile::remove(segment));
        QVERIFY(QDir().mkdir(segment)); // Not a file of ours, so never repaired.
        fixture.service->refresh();
        QTRY_VERIFY(fixture.controller->viewfinder().value("activityError").toString().contains("StorageError"));
        QVERIFY(fixture.controller->activityAvailable());
        QCOMPARE(activityRowCount(*fixture.controller), 1);
    }

    void activityFencesLateReloadReplies_data()
    {
        QTest::addColumn<bool>("replaceOwner");
        QTest::newRow("clear") << false;
        QTest::newRow("new-owner") << true;
    }

    void activityFencesLateReloadReplies()
    {
        QFETCH(bool, replaceOwner);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer original;
        QVERIFY(original.start(paths));
        original.call("Configure", {{"activityCount", 201}, {"activityHistoryId", "original"}, {"activityGeneration", 1}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(settings.activityMore());
        settings.loadMoreActivity();
        QTRY_COMPARE(activityRowCount(settings), 201);
        original.call("Configure", {{"holdOlderActivity", true}, {"activityGeneration", 2}});
        service.refresh();
        QTRY_COMPARE(original.count("olderActivityHeld"), 1);
        QCOMPARE(activityRowCount(settings), 201);

        SettingsPeer replacement;
        const auto owner = service.uniqueOwner();
        if (replaceOwner) {
            original.call("Relinquish");
            QVERIFY(replacement.start(paths));
            replacement.call("Configure", {{"activityCount", 1}, {"activityHistoryId", "new-owner"}, {"activityGeneration", 1}});
            service.refresh();
            QTRY_VERIFY(service.ready() && service.uniqueOwner() != owner);
            QTRY_COMPARE(activityRowCount(settings), 1);
        } else {
            original.call("Configure", {{"activityCount", 0}, {"activityHistoryId", "cleared"}, {"activityGeneration", 3}});
            service.refresh();
            QTRY_COMPARE(service.snapshot().activityHistoryId, QString("cleared"));
            QTRY_COMPARE(activityRowCount(settings), 0);
        }
        original.call("Release");
        QSignalSpy refreshed(&service, &Client::ServiceConnection::changed);
        service.refresh();
        QTRY_VERIFY(!refreshed.isEmpty());
        QCOMPARE(activityRowCount(settings), replaceOwner ? 1 : 0);
        QVERIFY(!settings.activityMore());
    }

    void activityStorageErrorWaitsForANewerRead_data()
    {
        QTest::addColumn<bool>("earlierRead");
        QTest::newRow("job-update") << false;
        QTest::newRow("read-requested-before-the-failure") << true;
    }

    void activityStorageErrorWaitsForANewerRead()
    {
        QFETCH(bool, earlierRead);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer;
        QVERIFY(peer.start(paths));
        peer.call("Configure", {{"activityCount", 201}, {"activityHistoryId", "history"}, {"activityGeneration", 1}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(settings.activityMore());
        const auto error = [&] { return settings.viewfinder().value("activityError").toString(); };
        const QString storageError = "Couldn't read activity: StorageError";

        peer.call("Configure", {{"olderActivityError", "org.aeriallock.Aerial1.Error.StorageError"}, {"holdSources", earlierRead}});
        if (earlierRead) {
            // This first page is read now, but published only with the sources.
            const auto reads = peer.count("ListActivityPage");
            service.refresh();
            QTRY_COMPARE(peer.count("ListActivityPage"), reads + 1);
        }
        settings.loadMoreActivity();
        QTRY_COMPARE(error(), storageError);
        QVERIFY(!settings.activityMore());
        const auto reads = peer.count("ListActivityPage");
        if (earlierRead) {
            QSignalSpy published(&service, &Client::ServiceConnection::changed);
            peer.call("Configure", {{"holdSources", false}});
            peer.call("Release");
            QTRY_VERIFY(!published.isEmpty());
        } else {
            peer.call("Configure", {{"jobChanged", QVariantMap{{"ReceivedBytes", 100}}}});
            peer.call("NotifyJob");
            QTRY_COMPARE(service.snapshot().jobs.first().toMap().value("ReceivedBytes").toInt(), 100);
        }
        QCOMPARE(peer.count("ListActivityPage"), reads);
        QCOMPARE(error(), storageError);
        QVERIFY(!settings.activityMore());

        peer.call("Configure", {{"olderActivityError", ""}});
        QVERIFY(settings.property("activityRetry").toBool());
        QVERIFY(QMetaObject::invokeMethod(&settings, "retryActivity"));
        QTRY_VERIFY(error().isEmpty());
        QVERIFY(!settings.property("activityRetry").toBool());
        QVERIFY(settings.activityMore());
        settings.loadMoreActivity();
        QTRY_COMPARE(activityRowCount(settings), 201);
    }

    void activityFailedReloadBlocksPagingUntilRetried_data()
    {
        QTest::addColumn<int>("remaining");
        QTest::addColumn<int>("rows");
        QTest::newRow("same-history") << 401 << 400;
        QTest::newRow("one-page-left") << 5 << 5; // Nothing older to reload.
    }

    void activityFailedReloadBlocksPagingUntilRetried()
    {
        QFETCH(int, remaining);
        QFETCH(int, rows);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer;
        QVERIFY(peer.start(paths));
        peer.call("Configure", {{"activityCount", 401}, {"activityHistoryId", "history"}, {"activityGeneration", 1}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(settings.activityMore());
        settings.loadMoreActivity();
        QTRY_COMPARE(activityRowCount(settings), 400);
        QVERIFY(settings.activityMore());
        const auto error = [&] { return settings.viewfinder().value("activityError").toString(); };
        const QString reloadError = "Couldn't load activity: NoReply";

        // Older rows change while the first page stays the same, and their reload fails.
        peer.call("Configure", {{"activityGeneration", 2}, {"olderActivityRepeats", 9},
            {"olderActivityError", "org.freedesktop.DBus.Error.NoReply"}});
        service.refresh();
        QTRY_COMPARE(error(), reloadError);
        QCOMPARE(activityIncidentCount(settings, "2"), 1u);
        QVERIFY(!settings.activityMore());

        // Neither ordinary paging nor a job update may pass over the stale rows.
        peer.call("Configure", {{"olderActivityError", ""}, {"jobChanged", QVariantMap{{"ReceivedBytes", 100}}}});
        const auto reads = peer.count("ListActivityPage");
        settings.loadMoreActivity();
        peer.call("NotifyJob");
        QTRY_COMPARE(service.snapshot().jobs.first().toMap().value("ReceivedBytes").toInt(), 100);
        QCOMPARE(peer.count("ListActivityPage"), reads);
        QCOMPARE(error(), reloadError);
        QVERIFY(!settings.activityMore());

        peer.call("Configure", {{"activityCount", remaining}});
        QVERIFY(settings.property("activityRetry").toBool());
        QVERIFY(QMetaObject::invokeMethod(&settings, "retryActivity"));
        QTRY_VERIFY(error().isEmpty());
        QVERIFY(!settings.property("activityRetry").toBool());
        QCOMPARE(activityRowCount(settings), rows);
        QCOMPARE(activityIncidentCount(settings, "2"), remaining > 200 ? 9u : 1u);
        QCOMPARE(settings.activityMore(), remaining > 400);
    }

    void activityFallsBackOnlyWhenUnsupported()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer legacy;
        QVERIFY(legacy.start(paths));
        legacy.call("Configure", {{"legacyActivity", true}, {"activityCount", 201}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(settings.activityAvailable() && settings.activityMore());
        settings.loadMoreActivity();
        QTRY_COMPARE(activityRowCount(settings), 201);
        QVERIFY(legacy.count("ListActivityPage") >= 2);
        QVERIFY(legacy.count("ListActivity") >= 2);
        QVERIFY(service.snapshot().activityHistoryId.isEmpty());
        QVERIFY(settings.viewfinder().value("activityError").toString().isEmpty());
    }

    void storageLimitConflictKeepsAppliedValue()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer;
        QVERIFY(peer.start(paths));
        peer.call("Configure", {{"settings", R"({"cache":{"maxBytes":10000000000}})"}, {"conflict", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(service.ready());
        QVERIFY(settings.setStorageLimitGb("30"));
        const auto control = [&] { return settings.controls().value("cache.maxBytes").toMap(); };
        QTRY_VERIFY(control().value("error").toString().startsWith("Changed elsewhere."));
        QCOMPARE(control().value("value").toLongLong(), qint64(30000000000)); // Retained attempted edit.
        QCOMPARE(service.snapshot().effective.value("cache").toObject().value("maxBytes").toInteger(), qint64(10000000000));
    }
    void previewProjectsCaptionAndPlacementWithoutReResolvingMetadata()
    {
        const QJsonObject details{{"name", QJsonObject{{"show", false}, {"position", "bottom-left"}}},
            {"caption", QJsonObject{{"show", true}, {"position", "top-right"}}}};
        const QJsonObject settings{{"lockScreen", QJsonObject{{"details", details}}}};
        const QVariantMap clip{{"name", "Fixture film"}, {"posterCaption", "A bend in the river"}};
        const auto preview = ThemePreview::build(AERIAL_SETTINGS_TEST_SOURCE, settings, FormatSettings{},
            QDateTime(QDate(2026, 12, 7), QTime(12, 58)), "Macintosh.qml", clip, {});
        QCOMPARE(preview.value("poi").toMap().value("text").toString(), "A bend in the river");
        QCOMPARE(preview.value("details").toMap(), details.toVariantMap());
    }

    void messageRoundTripAndPreview()
    {
        Fixture fixture; QVERIFY(fixture.start());
        auto &settings = *fixture.controller;
        const auto at = QDateTime(QDate(2026, 12, 7), QTime(12, 58));
        const QString key = "lockScreen.message.text";
        const QString text = "Authorized users only\nContact the owner";
        settings.updateMessageDraft(text, false);
        QVERIFY(settings.hasUnsavedEdits());
        QCOMPARE(fixture.control(key).value("value").toString(), text);
        QCOMPARE(settings.themePreview("Macintosh.qml", at).value("message").toMap().value("text").toString(), text);
        settings.edit("lockScreen.message.show", "after-failure");
        QCOMPARE(settings.themePreview("Macintosh.qml", at).value("message").toMap().value("show").toString(), "after-failure");
        settings.flushMessageDraft();
        QTRY_VERIFY(!settings.hasUnsavedEdits());
        const auto readback = QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object()
            .value("lockScreen").toObject().value("message").toObject();
        QCOMPARE(readback.value("text").toString(), text);
        QCOMPARE(readback.value("show").toString(), "after-failure");
    }

    void messageDraftCompositionConflictAndClose()
    {
        Fixture fixture; QVERIFY(fixture.start());
        auto &settings = *fixture.controller;
        const QString key = "lockScreen.message.text";
        settings.updateMessageDraft("Draft\nOwner", true);
        settings.flushMessageDraft();
        QVERIFY(settings.hasUnsavedEdits());
        QCOMPARE(readConfig(fixture.paths).effective.value("lockScreen").toObject()
            .value("message").toObject().value("text").toString(), "");
        fixture.cli({"config", "set", key, "\"External\""});
        QTRY_COMPARE(fixture.service->snapshot().effective.value("lockScreen").toObject()
            .value("message").toObject().value("text").toString(), "External");
        QCOMPARE(fixture.control(key).value("value").toString(), "Draft\nOwner");
        settings.updateMessageDraft("Draft\nOwner", false);
        QVERIFY(!settings.requestWindowClose());
        QTRY_VERIFY(!fixture.control(key).value("error").toString().isEmpty());
        QCOMPARE(fixture.control(key).value("value").toString(), "Draft\nOwner");
        QCOMPARE(readConfig(fixture.paths).effective.value("lockScreen").toObject()
            .value("message").toObject().value("text").toString(), "External");
        // Explicit retry uses the newly observed baseline, never overwrites silently.
        settings.edit(key, "Draft\nOwner");
        QTRY_VERIFY(!settings.hasUnsavedEdits());
        settings.updateMessageDraft("Last keystroke", false);
        QVERIFY(!settings.requestWindowClose());
        QTRY_VERIFY(!settings.hasUnsavedEdits());
        QCOMPARE(readConfig(fixture.paths).effective.value("lockScreen").toObject()
            .value("message").toObject().value("text").toString(), "Last keystroke");
    }

    void messageCompositionStartsWithSavedText_data()
    {
        QTest::addColumn<bool>("commit");
        QTest::newRow("first committed change conflicts") << true;
        QTest::newRow("cancelled composition follows external value") << false;
    }
    void messageCompositionStartsWithSavedText()
    {
        QFETCH(bool, commit);
        Fixture fixture; QVERIFY(fixture.start());
        auto &settings = *fixture.controller;
        const QString key = "lockScreen.message.text";
        settings.updateMessageDraft("", true);
        QVERIFY(settings.hasUnsavedEdits());
        fixture.cli({"config", "set", key, "\"External\""});
        QTRY_COMPARE(fixture.service->snapshot().effective.value("lockScreen").toObject()
            .value("message").toObject().value("text").toString(), "External");
        QCOMPARE(fixture.control(key).value("value").toString(), "");
        const auto externalRevision = fixture.service->snapshot().revision;
        QSignalSpy writes(fixture.service.get(), &Client::ServiceConnection::mutationFinished);
        settings.updateMessageDraft(commit ? "Local" : "", false);
        settings.flushMessageDraft();
        if (commit) {
            QTRY_VERIFY(fixture.control(key).value("error").toString().startsWith("Changed elsewhere."));
            QCOMPARE(fixture.control(key).value("value").toString(), "Local");
        } else {
            QVERIFY(!settings.hasUnsavedEdits());
            QVERIFY(fixture.control(key).value("error").toString().isEmpty());
            QCOMPARE(fixture.control(key).value("value").toString(), "External");
        }
        QCOMPARE(writes.size(), 0);
        QCOMPARE(fixture.service->snapshot().revision, externalRevision);
        QCOMPARE(readConfig(fixture.paths).effective.value("lockScreen").toObject()
            .value("message").toObject().value("text").toString(), "External");
    }

    void messageDraftReturningToBaselineOnlyDropsWithoutOtherEdits()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer; QVERIFY(peer.start(paths));
        peer.call("Configure", {{"settings", R"({"lockScreen":{"message":{"text":"A"}}})"}, {"holdWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service); service.start(); QTRY_VERIFY(service.ready());
        const QString key = "lockScreen.message.text";
        const auto shown = [&] { return settings.controls().value(key).toMap(); };
        settings.updateMessageDraft("B", true);
        settings.updateMessageDraft("A", false);
        settings.flushMessageDraft();
        QVERIFY(!settings.hasUnsavedEdits());
        QCOMPARE(peer.count("UpdateSettings"), 0);
        QCOMPARE(shown().value("value").toString(), "A");

        settings.updateMessageDraft("B", false);
        settings.flushMessageDraft();
        QTRY_COMPARE(peer.count("UpdateSettings"), 1);
        settings.updateMessageDraft("A", false);
        settings.flushMessageDraft();
        QVERIFY(settings.hasUnsavedEdits());
        peer.call("Configure", {{"holdWrite", false}});
        peer.call("Release");
        QTRY_VERIFY(!settings.hasUnsavedEdits());
        QCOMPARE(peer.count("UpdateSettings"), 2);
        QCOMPARE(service.snapshot().user.value("lockScreen").toObject().value("message").toObject()
            .value("text").toString(), "A");
        QCOMPARE(shown().value("value").toString(), "A");
        QVERIFY(shown().value("error").toString().isEmpty());
    }

    void unknownMessageWriteKeepsNewestDraftForReview_data()
    {
        QTest::addColumn<bool>("queued");
        QTest::newRow("draft only") << false;
        QTest::newRow("draft newer than queued edit") << true;
    }
    void unknownMessageWriteKeepsNewestDraftForReview()
    {
        QFETCH(bool, queued);
        const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        SettingsPeer old; QVERIFY(old.start(paths));
        const QString original = R"({"lockScreen":{"message":{"text":"Original"}}})";
        old.call("Configure", {{"settings", original}, {"holdWrite", true}, {"ignoreWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service); service.start(); QTRY_VERIFY(service.ready());
        const QString key = "lockScreen.message.text";
        const auto shown = [&] { return settings.controls().value(key).toMap(); };
        settings.edit(key, "First");
        QTRY_COMPARE(old.count("UpdateSettings"), 1);
        old.call("Relinquish"); QTRY_VERIFY(settings.reconnecting());
        if (queued) settings.edit(key, "Queued");
        settings.updateMessageDraft("Newest", false);
        SettingsPeer fresh; QVERIFY(fresh.start(paths));
        fresh.call("Configure", {{"settings", original}});
        QTRY_VERIFY(shown().value("error").toString().contains("Couldn't confirm"));
        settings.flushMessageDraft(); // Neither focus loss nor the pending timer may retry it.
        old.call("Release");
        auto barrier = QDBusMessage::createMethodCall("org.aeriallock.TestPeer.p" + QString::number(old.process.processId()),
            "/control", "org.aeriallock.TestPeer", "Stats");
        QDBusPendingCallWatcher drained(QDBusConnection::sessionBus().asyncCall(barrier));
        QSignalSpy done(&drained, &QDBusPendingCallWatcher::finished);
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(!drained.isError());
        QCOMPARE(fresh.count("UpdateSettings"), 0);
        QVERIFY(shown().value("error").toString().contains("Couldn't confirm"));
        QVERIFY(!shown().value("pending").toBool());
        QCOMPARE(shown().value("value").toString(), "Newest");
        QCOMPARE(service.snapshot().user.value("lockScreen").toObject().value("message").toObject()
            .value("text").toString(), "Original");
        settings.updateMessageDraft("Reviewed", false);
        settings.flushMessageDraft();
        QTRY_VERIFY(!settings.hasUnsavedEdits());
        QVERIFY(shown().value("error").toString().isEmpty());
        QCOMPARE(service.snapshot().user.value("lockScreen").toObject().value("message").toObject()
            .value("text").toString(), "Reviewed");
    }

    void reviewedEditsKeepTheirOriginalBaseline_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<bool>("uncertain");
        QTest::addColumn<bool>("external");
        QTest::addColumn<bool>("newer");
        for (const auto &key : {interval, QString("lockScreen.message.text"),
                 QString("lockScreen.clockFonts.Macintosh"), QString("fallbackBackground")})
            for (bool uncertain : {false, true})
                for (bool external : {false, true})
                    for (bool newer : {false, true}) {
                        const auto name = key + (uncertain ? "-unknown" : "-rejected")
                            + (external ? "-external" : "-unchanged") + (newer ? "-newer" : "-single");
                        QTest::newRow(qPrintable(name)) << key << uncertain << external << newer;
                    }
    }
    void reviewedEditsKeepTheirOriginalBaseline()
    {
        QFETCH(QString, key);
        QFETCH(bool, uncertain);
        QFETCH(bool, external);
        QFETCH(bool, newer);
        const bool message = key == "lockScreen.message.text";
        const bool font = key.startsWith("lockScreen.clockFonts.");
        const bool fallback = key == "fallbackBackground";
        const QVariant original = key == interval ? QVariant(3600) : fallback
            ? QVariant(QVariantMap{{"mode", "solid"}}) : QVariant(font ? "Inter" : "Original");
        const QVariant first = key == interval ? QVariant(21600) : fallback
            ? QVariant(QVariantMap{{"mode", "desktop"}}) : QVariant(font ? "Poppins" : "First");
        const QVariant other = key == interval ? QVariant(12345) : fallback
            ? QVariant(QVariantMap{{"mode", "image"}}) : QVariant(font ? "Rubik" : "External");
        const QVariant latest = key == interval ? QVariant(86400) : fallback
            ? QVariant(QVariantMap{{"mode", "still"}}) : QVariant(font ? "Urbanist" : "Reviewed");
        const auto document = [&](const QVariant &value) {
            return QString::fromUtf8(QJsonDocument(Client::settingPatch(key, QJsonValue::fromVariant(value)))
                .toJson(QJsonDocument::Compact));
        };
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer;
        QVERIFY(peer.start(paths));
        peer.call("Configure", {{"settings", document(original)}, {"holdWrite", true},
            {"ignoreWrite", true}, {"reject", !uncertain}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(service.ready());
        // The minimal protocol peer omits desktop paths. Supply the same
        // catalogue inputs that the real service publishes for the font picker.
        auto &snapshot = const_cast<Client::ServiceConnection::Snapshot &>(service.snapshot());
        snapshot.properties["Paths"] = QVariantMap{{"bundle", paths.bundle}, {"config", paths.config}};
        emit service.changed();
        const auto edit = [&](const QVariant &value) {
            if (message) { settings.updateMessageDraft(value.toString(), false); settings.flushMessageDraft(); }
            else if (font) settings.setClockFont("Macintosh.qml", value.toString());
            else if (fallback) settings.chooseFallbackBackground(value.toMap().value("mode").toString());
            else settings.edit(key, value);
        };
        const auto shown = [&]() -> QVariant {
            return font ? QVariant(settings.clockFontChoices().value("Macintosh.qml").toString())
                : settings.controls().value(key).toMap().value("value");
        };
        const auto saved = [&] {
            QJsonValue value(service.snapshot().user);
            for (const auto &part : key.split('.')) value = value.toObject().value(part);
            return value.toVariant();
        };
        QSignalSpy replies(&service, &Client::ServiceConnection::mutationFinished);
        edit(first);
        QTRY_COMPARE(peer.count("UpdateSettings"), 1);
        if (newer) {
            if (external) {
                peer.call("Configure", {{"settings", document(other)}, {"revision", "r2"}});
                service.refresh();
                QTRY_COMPARE(service.snapshot().revision, QString("r2"));
            }
            if (message) settings.updateMessageDraft(uncertain ? "Queued" : latest.toString(), uncertain);
            else edit(latest);
        }
        if (!uncertain && newer) {
            // The held rejection concerns only the first value. A newer intent
            // still dispatches, but must keep the baseline the page showed.
            peer.call("Configure", {{"holdWrite", false}, {"ignoreWrite", false}, {"reject", false}});
            peer.call("Release");
            QTRY_VERIFY(!replies.isEmpty());
            if (external) {
                QTRY_VERIFY(!settings.controls().value(key).toMap().value("pending").toBool());
                if (font) QTRY_VERIFY(settings.hasUnsavedEdits());
                else QTRY_VERIFY(settings.controls().value(key).toMap().value("error").toString().contains("Changed elsewhere"));
                QCOMPARE(saved(), other);
                QCOMPARE(shown(), latest);
                QCOMPARE(peer.count("UpdateSettings"), 1);
                if (message) settings.edit(key, latest);
                else edit(latest);
            }
            QTRY_VERIFY(!settings.hasUnsavedEdits());
            QCOMPARE(saved(), latest);
            QCOMPARE(shown(), latest);
            QCOMPARE(peer.count("UpdateSettings"), 2);
            return;
        }
        if (uncertain)
            service.mutationFinished(1, {}, "org.freedesktop.DBus.Error.NoReply");
        else peer.call("Release");
        QTRY_VERIFY(settings.hasUnsavedEdits());
        if (!font) QTRY_VERIFY(!settings.controls().value(key).toMap().value("error").toString().isEmpty());
        QCOMPARE(shown(), newer ? (message ? QVariant("Queued") : latest) : first);
        QCOMPARE(peer.count("UpdateSettings"), 1);
        peer.call("Configure", {{"holdWrite", false}, {"ignoreWrite", false}, {"reject", false},
            {"settings", document(external ? other : original)}, {"revision", "r3"}});
        service.refresh();
        QTRY_COMPARE(service.snapshot().revision, QString("r3"));
        // Completing an existing composition is a new edit, not permission to
        // overwrite a file changed since the original attempted write.
        edit(latest);
        if (external) {
            QVERIFY(settings.hasUnsavedEdits());
            QCOMPARE(peer.count("UpdateSettings"), 1);
            QCOMPARE(saved(), other);
            QCOMPARE(shown(), latest);
            if (!font) QVERIFY(settings.controls().value(key).toMap().value("error").toString().contains("Changed elsewhere"));
            // An explicit same-value retry uses edit; typing a different
            // message above exercises the draft path.
            if (message) settings.edit(key, latest);
            else edit(latest);
        }
        QTRY_VERIFY(!settings.hasUnsavedEdits());
        QCOMPARE(saved(), latest);
        QCOMPARE(shown(), latest);
        QCOMPARE(peer.count("UpdateSettings"), 2);
    }

    void newerInFlightEditKeepsTheDisplayedBaseline_data()
    {
        QTest::addColumn<QString>("intent");
        QTest::addColumn<QString>("reply");
        QTest::addColumn<bool>("external");
        for (const auto &intent : {"scalar", "font", "fallback", "message-queued", "message-draft"})
            for (const auto &reply : {"confirmed", "rejected", "Conflict"})
                for (bool external : {false, true})
                    QTest::newRow(qPrintable(QString(intent) + "-" + reply + (external ? "-external" : "-unchanged")))
                        << QString(intent) << QString(reply) << external;
    }
    void newerInFlightEditKeepsTheDisplayedBaseline()
    {
        QFETCH(QString, intent);
        QFETCH(QString, reply);
        QFETCH(bool, external);
        const bool font = intent == "font";
        const bool fallback = intent == "fallback";
        const bool message = intent.startsWith("message");
        const bool draft = intent == "message-draft";
        const QString key = font ? "lockScreen.clockFonts.Macintosh" : fallback ? "fallbackBackground"
            : message ? "lockScreen.message.text" : interval;
        const QVariant original = fallback ? QVariant(QVariantMap{{"mode", "solid"}, {"imagePath", "/before.png"}})
            : font ? QVariant("Inter") : message ? QVariant("Original") : QVariant(3600);
        const QVariant first = fallback ? QVariant(QVariantMap{{"mode", "desktop"}})
            : font ? QVariant("Poppins") : message ? QVariant("First") : QVariant(21600);
        const QVariant latest = fallback ? QVariant(QVariantMap{{"imagePath", "/selected.png"}})
            : font ? QVariant("Urbanist") : message ? QVariant("Newest") : QVariant(86400);
        // For partial patches the first write is still confirmed, but a field
        // it does not own was changed externally before the newer edit began.
        const QVariant other = fallback
            ? QVariant(QVariantMap{{"mode", reply == "confirmed" ? "desktop" : "solid"}, {"imagePath", "/external.png"}})
            : font ? QVariant("Rubik") : message ? QVariant("External") : QVariant(12345);
        const auto document = [&](const QVariant &value) {
            return QString::fromUtf8(QJsonDocument(Client::settingPatch(key, QJsonValue::fromVariant(value)))
                .toJson(QJsonDocument::Compact));
        };
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer;
        QVERIFY(peer.start(paths));
        peer.call("Configure", {{"settings", document(original)}, {"holdWrite", true},
            {"reject", reply == "rejected"}, {"conflict", reply == "Conflict"}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(service.ready());
        auto &snapshot = const_cast<Client::ServiceConnection::Snapshot &>(service.snapshot());
        snapshot.properties["Paths"] = QVariantMap{{"bundle", paths.bundle}, {"config", paths.config}};
        emit service.changed();
        const auto edit = [&](const QVariant &value) {
            if (font) settings.setClockFont("Macintosh.qml", value.toString());
            else settings.edit(key, value);
        };
        const auto saved = [&] {
            QJsonValue value(service.snapshot().user);
            for (const auto &part : key.split('.')) value = value.toObject().value(part);
            return value.toVariant();
        };
        const auto shown = [&] {
            return font ? QVariant(settings.clockFontChoices().value("Macintosh.qml").toString())
                : settings.controls().value(key).toMap().value("value");
        };
        QSignalSpy replies(&service, &Client::ServiceConnection::mutationFinished);
        edit(first);
        QTRY_COMPARE(peer.count("UpdateSettings"), 1);
        if (external) {
            peer.call("Configure", {{"settings", document(other)}, {"revision", "r3"}});
            service.refresh();
            QTRY_COMPARE(service.snapshot().revision, QString("r3"));
        }
        // The pending value, not the external snapshot, was shown to the user.
        if (!fallback) QCOMPARE(shown(), first);
        if (draft) settings.updateMessageDraft(latest.toString(), true);
        else {
            // Replacing an already queued value also keeps its original base.
            edit(first);
            edit(latest);
        }
        peer.call("Configure", {{"holdWrite", false}, {"reject", false}, {"conflict", false}});
        peer.call("Release");
        QTRY_VERIFY(!replies.isEmpty());
        if (draft) {
            // Wait for the first reply and post-reply observation, with the
            // composition still open, to exercise advanceEditBaselines on it.
            QTRY_VERIFY(!settings.controls().value(key).toMap().value("pending").toBool());
            settings.updateMessageDraft(latest.toString(), false);
            settings.flushMessageDraft();
        }
        if (external) {
            if (font) {
                // Fonts have no public pending descriptor. An unrelated write
                // queues behind any font mutation, giving a consumer-visible
                // drain barrier rather than a timing-based no-write assertion.
                settings.edit("formats.clock", "24");
                QTRY_COMPARE(service.snapshot().user.value("formats").toObject().value("clock").toString(), "24");
            }
            if (!font) QTRY_VERIFY(!settings.controls().value(key).toMap().value("pending").toBool());
            QVERIFY(settings.hasUnsavedEdits());
            QCOMPARE(saved(), other);
            QCOMPARE(peer.count("UpdateSettings"), font ? 2 : 1);
            if (fallback) QCOMPARE(shown().toMap().value("imagePath").toString(), "/selected.png");
            else QCOMPARE(shown(), latest);
        } else {
            QTRY_VERIFY(!settings.hasUnsavedEdits());
            QCOMPARE(peer.count("UpdateSettings"), 2);
            if (fallback) {
                const auto background = saved().toMap();
                QCOMPARE(background.value("mode").toString(), reply == "confirmed" ? "desktop" : "solid");
                QCOMPARE(background.value("imagePath").toString(), "/selected.png");
            } else QCOMPARE(saved(), latest);
        }
    }

    void rejectedWriteDispatchesNewerEditToRealFile_data()
    {
        QTest::addColumn<bool>("external");
        QTest::newRow("unchanged") << false;
        QTest::newRow("external") << true;
    }
    void rejectedWriteDispatchesNewerEditToRealFile()
    {
        QFETCH(bool, external);
        Fixture fixture;
        QVERIFY(fixture.start());
        fixture.controller.reset();
        bool queued = false;
        // Observe the real rejection before the controller consumes it. The
        // controller still shows its in-flight value while the newer edit
        // starts; no daemon-side delay or production test hook is needed.
        connect(fixture.service.get(), &Client::ServiceConnection::mutationFinished, this,
            [&](quint64, const QVariant &, const QString &error) {
                if (queued) return;
                queued = true;
                QVERIFY(error.endsWith(".InvalidSetting"));
                if (external) {
                    fixture.cli({"config", "set", interval, "12345"});
                    const auto revision = readConfig(fixture.paths).revision;
                    fixture.service->refresh();
                    QTRY_COMPARE(fixture.service->snapshot().revision, revision);
                    QCOMPARE(fixture.control(interval).value("value").toInt(), -1);
                }
                fixture.controller->edit(interval, 86400);
            });
        fixture.controller = std::make_unique<SettingsController>(*fixture.service);
        QSignalSpy replies(fixture.service.get(), &Client::ServiceConnection::mutationFinished);
        fixture.controller->edit(interval, -1);
        QTRY_VERIFY(queued);
        if (external) {
            QTRY_VERIFY(fixture.control(interval).value("error").toString().contains("Changed elsewhere"));
            QVERIFY(!fixture.control(interval).value("pending").toBool());
            QCOMPARE(readConfig(fixture.paths).effective.value("acquisition").toObject()
                .value("checkIntervalSeconds").toInt(), 12345);
            QCOMPARE(fixture.control(interval).value("value").toInt(), 86400);
            QCOMPARE(replies.size(), 1);
            fixture.controller->edit(interval, 86400);
        }
        QTRY_VERIFY(!fixture.controller->hasUnsavedEdits());
        QCOMPARE(replies.size(), 2);
        QCOMPARE(readConfig(fixture.paths).effective.value("acquisition").toObject()
            .value("checkIntervalSeconds").toInt(), 86400);
        QCOMPARE(fixture.control(interval).value("value").toInt(), 86400);
    }

    void reviewedEditProtectsRealFile_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<bool>("uncertain");
        for (const auto &key : {interval, QString("lockScreen.message.text"),
                 QString("lockScreen.clockFonts.Macintosh"), QString("fallbackBackground")})
            for (bool uncertain : {false, true})
                QTest::newRow(qPrintable(key + (uncertain ? "-unknown" : "-rejected"))) << key << uncertain;
    }
    void reviewedEditProtectsRealFile()
    {
        QFETCH(QString, key);
        QFETCH(bool, uncertain);
        Fixture fixture;
        QVERIFY(fixture.start());
        auto &settings = *fixture.controller;
        const bool font = key.startsWith("lockScreen.clockFonts.");
        const bool fallback = key == "fallbackBackground";
        const QVariant first = key == interval ? QVariant(21600) : fallback
            ? QVariant(QVariantMap{{"mode", "desktop"}}) : QVariant(font ? "Poppins" : "First");
        const QVariant other = key == interval ? QVariant(12345) : fallback
            ? QVariant(QVariantMap{{"mode", "image"}}) : QVariant(font ? "Rubik" : "External");
        const QVariant latest = key == interval ? QVariant(86400) : fallback
            ? QVariant(QVariantMap{{"mode", "still"}}) : QVariant(font ? "Urbanist" : "Reviewed");
        const auto edit = [&](const QVariant &value) {
            if (font) settings.setClockFont("Macintosh.qml", value.toString());
            else if (fallback) settings.chooseFallbackBackground(value.toMap().value("mode").toString());
            else if (key == "lockScreen.message.text") {
                settings.updateMessageDraft(value.toString(), false);
                settings.flushMessageDraft();
            } else settings.edit(key, value);
        };
        const auto saved = [&] {
            QJsonValue value(readConfig(fixture.paths).user);
            for (const auto &part : key.split('.')) value = value.toObject().value(part);
            return value.toVariant();
        };
        const auto original = QString::fromUtf8(QJsonDocument(fixture.service->snapshot().user).toJson(QJsonDocument::Compact));
        fixture.daemon.terminate();
        QVERIFY(fixture.daemon.waitForFinished(5000));
        QTRY_VERIFY(settings.reconnecting());
        SettingsPeer peer;
        QVERIFY(peer.start(fixture.paths));
        peer.call("Configure", {{"settings", original}, {"holdRead", true}, {"holdWrite", uncertain},
            {"ignoreWrite", true}, {"reject", !uncertain}});
        peer.call("Configure", {{"holdRead", false}});
        peer.call("Release");
        QTRY_VERIFY(fixture.service->ready());
        QSignalSpy replies(fixture.service.get(), &Client::ServiceConnection::mutationFinished);
        edit(first);
        QTRY_COMPARE(peer.count("UpdateSettings"), 1);
        if (!uncertain) QTRY_COMPARE(replies.size(), 1);
        peer.call("Relinquish");
        QTRY_VERIFY(settings.reconnecting());
        fixture.daemon.start(QString(AERIAL_SETTINGS_TEST_SOURCE) + "/companion/aerial", {});
        QVERIFY(fixture.daemon.waitForStarted());
        QTRY_VERIFY(fixture.service->ready());
        if (!font) QTRY_VERIFY(!fixture.control(key).value("pending").toBool());
        QVERIFY(settings.hasUnsavedEdits());
        // The recovered real service owns the file for the remainder of the
        // test; CLI and readConfig observe actual durable bytes, not peer state.
        const auto json = QJsonDocument(QJsonArray{QJsonValue::fromVariant(other)}).toJson(QJsonDocument::Compact);
        fixture.cli({"config", "set", key, QString::fromUtf8(json.mid(1, json.size() - 2))});
        const auto externalRevision = readConfig(fixture.paths).revision;
        QTRY_COMPARE(fixture.service->snapshot().revision, externalRevision);
        QCOMPARE(saved(), other);
        edit(latest);
        QVERIFY(settings.hasUnsavedEdits());
        QCOMPARE(saved(), other);
        QCOMPARE(fixture.service->snapshot().revision, externalRevision);
        if (!font) QVERIFY(fixture.control(key).value("error").toString().contains("Changed elsewhere"));
        if (key == "lockScreen.message.text") settings.edit(key, latest);
        else edit(latest);
        QTRY_VERIFY(!settings.hasUnsavedEdits());
        QCOMPARE(saved(), latest);
    }

    void clockPickerProjectsChoicesAndLocale()
    {
        Fixture fixture; QVERIFY(fixture.start());
        auto &settings = *fixture.controller;
        QCOMPARE(settings.themes()->clockFonts().size(), 16);
        QCOMPARE(settings.clockFontChoices().value("Windows7.qml").toString(), QString());
        fixture.cli({"config", "set", "formats.region", "\"en_US\""});
        fixture.cli({"config", "set", "formats.clock", "\"12\""});
        const auto reference = QDateTime(QDate(2026, 12, 7), QTime(12, 58));
        const FormatSettings twelve({{"region", "en_US"}, {"clock", "12"}});
        QTRY_COMPARE(settings.clockFontSample(reference), twelve.timeText(reference.time()));
        fixture.cli({"config", "set", "formats.clock", "\"24\""});
        const FormatSettings twentyFour({{"region", "en_US"}, {"clock", "24"}});
        QTRY_COMPARE(settings.clockFontSample(reference), twentyFour.timeText(reference.time()));
        settings.setClockFont("Windows7.qml", "Inter");
        QCOMPARE(settings.clockFontChoices().value("Windows7.qml").toString(), "Inter");
        QCOMPARE(settings.clockFontChoices().value("Macintosh.qml").toString(), QString());
        QTRY_VERIFY(!settings.hasUnsavedEdits());
    }

    void previewProjectsPendingAndQueuedEdits()
    {
        Fixture fixture; QVERIFY(fixture.start());
        auto &settings = *fixture.controller;
        fixture.cli({"config", "set", "formats.clock", "\"24\""});
        QTRY_COMPARE(settings.formats().value("clock").toString(), QString("24"));
        const QDateTime at(QDate(2026, 12, 7), QTime(20, 5));
        const auto preview = [&](const QString &theme = "Macintosh.qml") { return settings.themePreview(theme, at); };
        settings.setClockFont("Macintosh.qml", "Inter"); // in flight
        settings.edit("formats.region", "en_US");
        settings.edit("formats.clock", "12");
        settings.edit("powerActions.enabled", true);
        settings.edit("lockScreen.details.name.position", "top-right");
        settings.edit("lockScreen.details.name.show", false); // queued behind the font
        settings.edit("lockScreen.details.caption.position", "center");
        QVERIFY(settings.hasUnsavedEdits());
        QCOMPARE(settings.formats().value("clock").toString(), QString("24"));
        const auto projected = preview();
        const auto clock = projected.value("clock").toMap();
        QCOMPARE(clock.value("now").toDateTime(), at);
        QVERIFY(clock.value("use12Hour").toBool());
        QCOMPARE(clock.value("timeText").toString(), QStringLiteral("8:05\u00a0PM"));
        QCOMPARE(settings.clockFontSample(at), clock.value("timeText").toString());
        QVERIFY(projected.value("powerEnabled").toBool());
        QCOMPARE(projected.value("clockFonts").toMap().value("Macintosh").toString(), QString("Inter"));
        QVERIFY(preview("Windows7.qml").value("clockFonts").toMap().value("Windows7").toString().isEmpty());
        const auto details = projected.value("details").toMap();
        QCOMPARE(details.value("name").toMap().value("position").toString(), QString("top-right"));
        QCOMPARE(details.value("caption").toMap().value("position").toString(), QString("center"));
        QVERIFY(!details.value("name").toMap().value("show").toBool() && details.value("caption").toMap().value("show").toBool());
        QTRY_VERIFY(!settings.hasUnsavedEdits());
        settings.setClockFont("Macintosh.qml", "");
        QVERIFY(settings.hasUnsavedEdits());
        QVERIFY(preview().value("clockFonts").toMap().value("Macintosh").toString().isEmpty());
        QTRY_VERIFY(!settings.hasUnsavedEdits());
    }

    void retainedFormatsFollowOnlyVerifiedSettings()
    {
        Fixture fixture; QVERIFY(fixture.start());
        auto &service = *fixture.service;
        auto &settings = *fixture.controller;
        fixture.cli({"config", "set", "formats.region", "\"en_US\""});
        fixture.cli({"config", "set", "formats.sizes", "\"binary\""});
        fixture.cli({"config", "set", "formats.clock", "\"24\""});
        QTRY_COMPARE(settings.formats().value("clock").toString(), QString("24"));
        QVERIFY(service.ready());
        const auto readback = QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object();
        QCOMPARE(readback.value("formats").toObject().value("clock").toString(), QString("24"));

        const auto evening = QDateTime(QDate(2026, 12, 7), QTime(20, 5));
        const auto clock = [&] { return settings.themePreview("Macintosh.qml", evening).value("clock").toMap(); };
        const auto upcoming = [&] { return QDateTime::fromSecsSinceEpoch(service.snapshot().properties.value("NextCheck").toLongLong()); };
        QTRY_VERIFY(upcoming() > QDateTime::currentDateTime());
        const auto oldSchedule = upcoming().toString("HH:mm");
        const auto oldLimit = settings.viewfinder().value("limit").toString();
        QVERIFY(oldLimit.endsWith(" GiB"));
        QVERIFY(settings.cache()->facts().value("usage").toString().contains(oldLimit));
        QCOMPARE(settings.viewfinder().value("nextCheck").toString(), oldSchedule);
        QCOMPARE(clock().value("timeText").toString(), QString("20:05"));
        QVERIFY(clock().value("meridiem").toString().isEmpty());

        const auto oldOwner = service.uniqueOwner();
        const auto oldRevision = service.snapshot().revision;
        bool sawOutage = false, sawTransientFormat = false;
        connect(&settings, &SettingsController::changed, &settings, [&] {
            const bool retained = !service.ready();
            sawOutage |= retained;
            const auto shownClock = settings.formats().value("clock").toString();
            sawTransientFormat |= shownClock != (service.snapshot().revision == oldRevision ? "24" : "12");
            if (retained) sawTransientFormat |= shownClock != "24" || clock().value("timeText") != "20:05"
                || settings.viewfinder().value("nextCheck") != oldSchedule || settings.viewfinder().value("limit") != oldLimit;
        });
        fixture.daemon.terminate(); QVERIFY(fixture.daemon.waitForFinished(5000));
        QTRY_VERIFY(settings.reconnecting());
        QVERIFY(sawOutage);
        QCOMPARE(service.snapshot().revision, oldRevision);
        QCOMPARE(settings.formats().value("clock").toString(), QString("24"));

        // A different on-disk preference is not published until a new owner
        // verifies it. Keep the original 24-hour override throughout the outage.
        auto changed = readback;
        changed["formats"] = QJsonObject{{"region", "en_US"}, {"clock", "12"}, {"sizes", "decimal"}};
        QSaveFile config(fixture.paths.config); QVERIFY(config.open(QIODevice::WriteOnly));
        QVERIFY(config.write(QJsonDocument(changed).toJson()) > 0); QVERIFY(config.commit());
        QCOMPARE(settings.formats().value("clock").toString(), QString("24"));
        fixture.daemon.start(QString(AERIAL_SETTINGS_TEST_SOURCE) + "/companion/aerial", {});
        QVERIFY(fixture.daemon.waitForStarted());
        QTRY_VERIFY(service.ready() && service.uniqueOwner() != oldOwner);
        QVERIFY(service.snapshot().revision != oldRevision);
        QCOMPARE(settings.formats().value("clock").toString(), QString("12"));
        QCOMPARE(clock().value("timeText").toString(), QStringLiteral("8:05\u00a0PM"));
        QCOMPARE(clock().value("meridiem").toString(), QLocale("en_US").pmText());
        QTRY_VERIFY(upcoming() > QDateTime::currentDateTime());
        QCOMPARE(settings.viewfinder().value("nextCheck").toString(), FormatSettings({{"region", "en_US"}}).timeText(upcoming().time()));
        const auto newLimit = settings.viewfinder().value("limit").toString();
        QVERIFY(newLimit.endsWith(" GB"));
        QVERIFY(settings.cache()->facts().value("usage").toString().contains(newLimit));
        QVERIFY(!sawTransientFormat);
    }

    void rollingTransferRate()
    {
        qint64 time = 100;
        TransferRate rate([&time] { return time; });
        rate.sample("job", 100);
        QVERIFY(!rate.timeLeft(300));
        time += 1000;
        rate.sample("job", 200);
        QCOMPARE(rate.rate(), 100.0);
        QCOMPARE(*rate.timeLeft(310), 2u);
        time += 300;
        rate.sample("job", 200);
        QCOMPARE(rate.rate(), 100.0);
        time += 5001;
        QCOMPARE(rate.rate(), 0.0);
        QVERIFY(!rate.timeLeft(310));
        rate.sample("another", 200);
        QCOMPARE(*rate.timeLeft(200), 0u);
        QVERIFY(!rate.timeLeft(0));
    }

    void posterOwnership()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkdir("posters"));
        const QString key(64, QLatin1Char('f'));
        const auto cache = root.filePath("managed-v1");
        const auto path = root.filePath("posters/" + key + ".jpg");
        QImage poster(40, 20, QImage::Format_RGB32);
        poster.fill(Qt::red);
        QVERIFY(poster.save(path, "JPEG"));
        auto index = std::make_shared<PosterIndex>();
        PosterProvider provider(index);
        index->update(cache, {QVariantMap{{"key", key}, {"posterPath", root.filePath("different.jpg")}}});
        QVERIFY(provider.requestImage(key, nullptr, {}).isNull());
        index->update(cache, {QVariantMap{{"key", key}, {"posterPath", path}}});
        QSize size;
        QCOMPARE(provider.requestImage(key, &size, {20, 20}).size(), QSize(20, 10));
        QCOMPARE(size, poster.size());
        QVERIFY(provider.requestImage("../" + key, nullptr, {}).isNull());
        const auto moved = root.filePath("other.jpg");
        QVERIFY(QFile::rename(path, moved));
        QVERIFY(QFile::link(moved, path));
        QVERIFY(provider.requestImage(key, nullptr, {}).isNull());
    }

    void activityUsesHumanTextAndJobIdentity()
    {
        const QVariantMap first{{"path", "/jobs/one"}, {"Kind", "acquire"}, {"State", "failed"}, {"ErrorCode", "NoRemoteSources"},
            {"Details", QVariantMap{{"createdAt", 10}, {"finishedAt", 10}}}};
        auto second = first; second["path"] = "/jobs/two";
        const auto rows = CacheController::projectActivity({first, first, second});
        QCOMPARE(rows.size(), 2); // Repeated identity is one job; distinct operations stay distinct.
        QCOMPARE(rows.first().toMap().value("title").toString(), QString("Download videos"));
        QCOMPARE(rows.first().toMap().value("outcome").toString(), QString("No online sources are enabled."));
        QCOMPARE(rows.first().toMap().value("state").toString(), QString("Needs attention"));
        QCOMPARE(rows.first().toMap().value("actionId").toString(), QString("open-sources"));
        auto future = first; future["ErrorCode"] = "FutureInternalIdentifier";
        const auto fallback = CacheController::projectActivity({future}).first().toMap();
        QCOMPARE(fallback.value("outcome").toString(), QString("The operation couldn't finish. Try again or check your sources."));
        auto success = first; success["ErrorCode"] = ""; success["State"] = "succeeded";
        QCOMPARE(CacheController::projectActivity({success}).first().toMap().value("state").toString(), QString("Done"));
    }
    void serviceReasonProjectionNeverLeaksIdentifiers()
    {
        for (const auto *code : {"NoRemoteSources", "NoEligibleAssets", "NoAllowedResolution", "ConnectionTypeDisallowed",
             "PowerDisallowed", "PlaybackProtected", "InvalidConfig", "StorageError", "TransferFailed", "TransportError",
             "HttpError", "TlsError", "UnsafeUrl", "UnsafeRedirect", "InvalidResponse", "InvalidManifest",
             "UnsafeManifestLink", "InvalidRepresentation", "LengthMismatch", "ChecksumMismatch", "ProbeFailed", "FutureReasonCode"}) {
            const auto text = ServiceText::reason(code);
            QVERIFY2(!text.contains(code), code);
            QVERIFY(text.endsWith('.'));
        }
        Client::ServiceConnection::Snapshot snapshot;
        snapshot.effective = {{"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}};
        snapshot.properties = {{"DeferReason", "FutureReasonCode"}};
        QVERIFY(!StatusModel::project(snapshot).value("headline").toString().contains("FutureReasonCode"));
    }
    void activityKeepsTerminalOutcomesAndFoldsOnlyConsecutiveMatches()
    {
        const auto job = [](const char *path, int completed, const char *state, const char *code, const char *asset = "a",
                             int downloaded = 0, const char *kind = "automatic", const char *source = "s") {
            return QVariantMap{{"path", path}, {"Kind", kind}, {"State", state}, {"ErrorCode", code}, {"AssetId", asset},
                {"SourceId", source}, {"Cancellable", !completed}, {"Details", QVariantMap{{"finishedAt", completed},
                    {"createdAt", 1000 - completed}, {"assetTitle", "Same title"}, {"downloaded", downloaded}}}};
        };
        const auto older = job("/1", 10, "failed", "TlsError"), latest = job("/4", 4000, "failed", "TlsError");
        const auto tie = job("/3", 4000, "failed", "TlsError"), distinct = job("/2", 15, "failed", "TlsError", "b");
        const auto busy = job("/busy", 0, "downloading", "");
        const auto healthy = job("/healthy", 3500, "deferred", "CacheFull");
        const auto noop = job("/noop", 3400, "failed", "NoRemoteSources");
        const auto rows = CacheController::projectActivity({older, tie, distinct, busy, healthy, noop, latest, latest});
        QCOMPARE(rows.size(), 3);
        const auto group = rows.first().toMap();
        QCOMPARE(group.value("path").toString(), "/4");
        QCOMPARE(group.value("count").toInt(), 2);
        QCOMPARE(group.value("completedAt").toLongLong(), 4000);
        QCOMPARE(group.value("time").toString(), QDateTime::fromSecsSinceEpoch(4000).toLocalTime().toString("ddd h:mm AP"));
        QCOMPARE(rows.at(1).toMap().value("path").toString(), "/2");
        QCOMPARE(rows.at(2).toMap().value("path").toString(), "/1");
        QCOMPARE(CacheController::projectActivity({latest, tie, job("/5", 4000, "failed", "TlsError", "a", 0, "automatic", "other")}).size(), 2);

        const auto downloaded = job("/download", 20, "deferred", "CacheFull", "a", 1);
        const auto downloadedAgain = job("/download2", 21, "deferred", "CacheFull", "a", 1);
        const auto legacy = job("/legacy", 18, "failed", "CacheFull");
        const auto manual = job("/manual", 17, "failed", "CacheFull", "a", 0, "manual");
        const auto manualAgain = job("/manual2", 16, "failed", "CacheFull", "a", 0, "manual");
        const auto cancelled = job("/cancelled", 9, "cancelled", "Cancelled", "a", 0, "manual");
        const auto kept = CacheController::projectActivity({downloaded, downloadedAgain, legacy, manual, manualAgain, cancelled});
        QCOMPARE(kept.size(), 6);
        QCOMPARE(kept.first().toMap().value("state").toString(), "Done");
        QVERIFY(!kept.first().toMap().value("error").toBool());
        for (int i : {2, 3, 4}) QCOMPARE(kept.at(i).toMap().value("actionId").toString(), "open-downloads");
        QCOMPARE(kept.last().toMap().value("state").toString(), "Cancelled");
        QCOMPARE(CacheController::projectActivity({older, manual, latest}).size(), 3);
        QCOMPARE(CacheController::projectActivity({older, downloaded, latest}).size(), 3);
    }
    void activityKeepsCleanupReceiptsButNotSuccessfulPreviews()
    {
        const auto prune = [](const char *path, int completed, bool dryRun, const char *state, const char *error = "") {
            return QVariantMap{{"path", path}, {"Kind", "prune"}, {"State", state}, {"ErrorCode", error},
                {"Details", QVariantMap{{"finishedAt", completed}, {"dryRun", dryRun}}}};
        };
        const auto rows = CacheController::projectActivity({prune("/applied", 20, false, "succeeded"),
            prune("/preview", 10, true, "succeeded"), prune("/preview2", 30, true, "succeeded"),
            prune("/older", 5, false, "succeeded"), prune("/failed", 40, true, "failed", "StorageError")});
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows[0].toMap().value("path").toString(), "/failed");
        QCOMPARE(rows[1].toMap().value("path").toString(), "/applied");
        QCOMPARE(rows[2].toMap().value("path").toString(), "/older");
    }
    void activitySummarizesPublishedClips_data()
    {
        QTest::addColumn<QVariantList>("clips");
        QTest::addColumn<QString>("summary");
        QTest::addColumn<QString>("titles");
        const QVariantMap first{{"title", "<First clip>"}, {"sourceId", "apple"}, {"sourceName", "Apple"}};
        const QVariantMap second{{"title", "Second clip"}, {"sourceId", "apple"}, {"sourceName", "Apple"}};
        QTest::newRow("one source") << QVariantList{first, second} << QString("Downloaded 2 videos from Apple")
            << QString("<First clip>\nSecond clip");
        auto other = second;
        other["sourceId"] = "mirror";
        other["sourceName"] = "Mirror";
        QTest::newRow("two sources") << QVariantList{first, other} << QString("Downloaded 2 videos from multiple sources")
            << QString("<First clip>\nSecond clip");
        QTest::newRow("legacy receipt") << QVariantList{} << QString("Downloaded 2 videos")
            << QString("Last recorded title: Unpublished clip");
    }
    void activitySummarizesPublishedClips()
    {
        QFETCH(QVariantList, clips);
        QFETCH(QString, summary);
        QFETCH(QString, titles);
        const QVariantMap job{{"Kind", "automatic"}, {"State", "deferred"}, {"ErrorCode", "CacheFull"},
            {"Details", QVariantMap{{"downloaded", 2}, {"downloadedClips", clips}, {"assetTitle", "Unpublished clip"},
                {"sourceName", "Unpublished source"}}}};
        const auto rows = CacheController::projectActivity({job});
        QCOMPARE(rows.size(), 1);
        const auto row = rows.first().toMap();
        QCOMPARE(row.value("title").toString(), summary);
        QCOMPARE(row.value("clipTitles").toString(), titles);
        QCOMPARE(row.value("source").toString(), QString());
        QCOMPARE(row.value("state").toString(), "Done");
        QCOMPARE(row.value("count").toInt(), 1);
    }
    void activityKeepsTitleSeparateFromSourceOutcomeAndTime()
    {
        const QString title = "<Flight over the canyon> at sunrise", source = "Drone flights";
        const QVariantMap details{{"assetTitle", title}, {"sourceName", source}, {"finishedAt", 4000}};
        const QVariantMap job{{"Kind", "manual"}, {"State", "failed"}, {"ErrorCode", "TlsError"}, {"Details", details}};
        const auto row = CacheController::projectActivity({job}).first().toMap();
        QCOMPARE(row.value("title").toString(), title);
        QCOMPARE(row.value("source").toString(), source);
        QCOMPARE(row.value("outcome").toString(), ServiceText::reason("TlsError"));
        QVERIFY(!row.value("time").toString().isEmpty());
    }
    void activityNamesPublishedClipInsteadOfLastAttempt()
    {
        const QVariantMap published{{"title", "First clip"}, {"sourceName", "Apple TV"}};
        const QVariantMap job{{"Kind", "automatic"}, {"State", "failed"}, {"ErrorCode", "TlsError"},
            {"Details", QVariantMap{{"downloaded", 1}, {"downloadedClips", QVariantList{published}},
                {"assetTitle", "Second clip"}, {"sourceName", "Community"}}}};
        const auto row = CacheController::projectActivity({job}).first().toMap();
        QCOMPARE(row.value("title").toString(), "First clip");
        QCOMPARE(row.value("source").toString(), "Apple TV");
        QCOMPARE(row.value("outcome").toString(), ServiceText::reason("TlsError"));
    }
    void healthyFullAndActionableStorageHaveDifferentCurrentStates()
    {
        Client::ServiceConnection::Snapshot snapshot;
        snapshot.effective = {{"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}};
        snapshot.properties = {{"State", "deferred"}, {"DeferReason", "CacheFull"}, {"ReadyClips", 2},
            {"MaxBytes", 1000}, {"ManagedBytes", 900}, {"UsageKnown", true}, {"NextCheck", 4000}};
        auto facts = StatusModel::project(snapshot);
        QCOMPARE(facts.value("headline").toString(), "Up to date, 2 videos ready");
        QCOMPARE(facts.value("usage").toString(), "900 bytes of 1.0 kB used");
        QCOMPARE(facts.value("nextCheckText").toString(), QDateTime::fromSecsSinceEpoch(4000).toLocalTime().toString("ddd h:mm AP"));
        QVERIFY(!facts.value("attention").toBool());
        QCOMPARE(facts.value("badge").toString(), "ready");
        QCOMPARE(facts.value("primaryActionId").toString(), "fetch-videos"); // Independent manual command, not a corrective action.
        for (const auto *reason : {"CacheTooSmall", "OverCap", "DiskPressure", "StorageError"}) {
            snapshot.properties["DeferReason"] = reason;
            facts = StatusModel::project(snapshot);
            QVERIFY(facts.value("attention").toBool());
            QCOMPARE(facts.value("primaryActionId").toString(), "open-downloads");
        }
        snapshot.properties["State"] = "error"; snapshot.properties["DeferReason"] = "TlsError";
        facts = StatusModel::project(snapshot);
        QVERIFY(facts.value("attention").toBool());
        QCOMPARE(facts.value("primaryActionId").toString(), "open-sources");
    }
    void statusSeverityComesFromPublishedOutcome()
    {
        Client::ServiceConnection::Snapshot snapshot;
        snapshot.properties = {{"State", "error"}, {"DeferReason", "Timeout"}, {"Outcome", "waiting"}};
        QVERIFY(!StatusModel::project(snapshot).value("attention").toBool());
        snapshot.properties["Outcome"] = "connection-failed";
        QVERIFY(StatusModel::project(snapshot).value("attention").toBool());
        QCOMPARE(StatusModel::project(snapshot).value("primaryActionId").toString(), "fetch-videos-again");
        snapshot.properties["OutcomeOperation"] = "observation";
        QCOMPARE(StatusModel::project(snapshot).value("primaryActionId").toString(), "retry-check");
        snapshot.properties["Outcome"] = "cache-full";
        snapshot.properties["ReadyClips"] = 2;
        const auto status = StatusModel::project(snapshot);
        QVERIFY(!status.value("attention").toBool());
        QCOMPARE(status.value("statusHeading").toString(), QString("Storage full: 2 videos ready"));
    }
    void legacyActivityIsNotAnIncident()
    {
        const auto now = QDateTime(QDate(2026, 12, 7), QTime(18, 5));
        const auto at = now.toSecsSinceEpoch();
        const QVariantList records{
            QVariantMap{{"kind", "problem"}, {"reason", "Timeout"}, {"actionId", "retry"}, {"firstAt", at}, {"lastAt", at}, {"count", 3}},
            QVariantMap{{"kind", "problem"}, {"outcome", "connection-failed"}, {"operation", "refresh"},
                {"scope", QStringList{"a", "b"}}, {"sourceNames", QStringList{"Apple TV", "Renamed source"}},
                {"firstAt", now.addDays(-1).toSecsSinceEpoch()}, {"lastAt", at}, {"count", 38}}};
        const FormatSettings formats({{"region", "en_US"}, {"clock", "12"}});
        const auto projected = ActivityModel::project(records, ClipsModel{}, formats, {}, now);
        const auto rows = projected.value("recent").toList();
        QCOMPARE(projected.value("problems").toString(), "1");
        QCOMPARE(rows.at(0).toMap().value("severity").toString(), "normal");
        QVERIFY(rows.at(0).toMap().value("actionId").toString().isEmpty());
        const auto incident = rows.at(1).toMap();
        QCOMPARE(incident.value("source").toString(), "Apple TV, Renamed source");
        QCOMPARE(incident.value("actionId").toString(), "retry-check");
        QCOMPARE(incident.value("scope").toStringList(), (QStringList{"a", "b"}));
        QVERIFY(incident.value("repeat").toString().startsWith("38 times since "));
        QVERIFY(incident.value("repeat").toString().contains(formats.effectiveLocale().toString(now.addDays(-1).date(), QLocale::ShortFormat)));
    }
    void outcomeRetryRequiresTheWholeEligibleScope()
    {
        const QVariantList sources{
            QVariantMap{{"id", "apple"}, {"enabled", true}, {"type", "apple"}},
            QVariantMap{{"id", "community"}, {"enabled", true}, {"type", "community"}},
            QVariantMap{{"id", "local"}, {"enabled", true}, {"type", "folder"}},
            QVariantMap{{"id", "off"}, {"enabled", false}, {"type", "community"}}};
        QCOMPARE(SourcesController::validatedOutcomeRetryScope(sources, {"apple", "community", "apple"}),
                 (QStringList{"apple", "community"}));
        for (const auto &unavailable : {"removed", "local", "off", ""})
            QVERIFY(SourcesController::validatedOutcomeRetryScope(sources, {"apple", unavailable}).isEmpty());
    }
    void statusFacts()
    {
        Client::ServiceConnection::Snapshot snapshot;
        snapshot.effective = {{"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}};
        snapshot.properties = {{"DeferReason", "Metered"}};
        QCOMPARE(StatusFormatter::summary(snapshot), QString("Waiting: metered connection"));
        snapshot.properties["DeferReason"] = "StorageError";
        QCOMPARE(StatusFormatter::summary(snapshot), QString("Cache needs attention"));
        snapshot.jobs = {QVariantMap{{"State", "downloading"}, {"Cancellable", true}, {"TotalKnown", true},
            {"TotalBytes", QVariant::fromValue(9007199254740993ULL)}, {"ReceivedBytes", QVariant::fromValue(4503599627370497ULL)},
            {"Details", QVariantMap{{"assetTitle", "Grand Canyon"}}}}};
        snapshot.properties.remove("DeferReason");
        QCOMPARE(StatusFormatter::summary(snapshot), QString("Downloading Grand Canyon, 50%"));
        auto job = snapshot.jobs.first().toMap(); job["TotalKnown"] = false; snapshot.jobs = {job};
        QCOMPARE(StatusFormatter::summary(snapshot), QString("Downloading Grand Canyon"));
    }
    void completionCarriesItsSnapshot()
    {
        // A reply is reported only with state sampled after it: an intent sent
        // from the completion handler must not carry the replaced revision.
        Fixture fixture; QVERIFY(fixture.start());
        auto *service = fixture.service.get(); QStringList observed;
        connect(service, &Client::ServiceConnection::mutationFinished, this, [&](quint64, const QVariant &result, const QString &error) {
            observed << error << result.toString() << service->snapshot().revision;
            if (observed.size() == 3) service->updateSettings(service->snapshot().revision, {{"backgroundColor", "#000080"}});
        });
        service->updateSettings(service->snapshot().revision, {{"backgroundColor", "#102030"}});
        QTRY_COMPARE(observed.size(), 6);
        QVERIFY(observed[0].isEmpty()); QCOMPARE(observed[2], observed[1]);
        QVERIFY(observed[3].isEmpty()); QCOMPARE(observed[5], observed[4]);
    }
    void sharedProjectionAndSemanticActions()
    {
        Fixture fixture; QVERIFY(fixture.start()); auto &settings = *fixture.controller;
        QCOMPARE(settings.statusModel()->facts(), settings.cache()->facts());
        QCOMPARE(settings.status(), settings.statusModel()->facts().value("summary").toString());
        QCOMPARE(settings.statusModel()->facts().value("secondaryActionId").toString(), QString("resume-downloads"));
        settings.dispatchAction("pause-downloads"); // A stale opposite action cannot toggle state.
        QVERIFY(!fixture.control("automatic").value("pending").toBool());
        settings.dispatchAction("resume-downloads");
        QTRY_COMPARE(settings.statusModel()->facts().value("secondaryActionId").toString(), QString("pause-downloads"));
        QTRY_VERIFY(!fixture.control("automatic").value("pending").toBool());
        QVERIFY(QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object().value("acquisition").toObject().value("automatic").toObject().value("enabled").toBool());
        QSignalSpy navigation(&settings, &SettingsController::pageRequested);
        settings.dispatchAction("open-sources"); QCOMPARE(navigation.takeFirst().first().toString(), QString("sources"));
        settings.performOutcomeAction("retry-check", {"removed-source"});
        QCOMPARE(navigation.takeFirst().first().toString(), QString("sources"));
        settings.performOutcomeAction("fetch-videos-again", {"removed-source", "another-removed-source"});
        QCOMPARE(navigation.takeFirst().first().toString(), QString("sources"));
        settings.dispatchAction("open-downloads"); QCOMPARE(navigation.takeFirst().first().toString(), QString("downloads"));
        settings.sources()->begin(); settings.sources()->field("name", "Unsaved source");
        const auto about = settings.about();
        QCOMPARE(about.value("serviceState").toString(), QString("Service running"));
        // The private test bus has no systemd peer. Wait for discovery rather
        // than sampling its initial state against a later service outage.
        QTRY_VERIFY(!settings.systemd()->error().isEmpty());
        const auto idle = settings.notices()->idle(); QVERIFY(!idle.value("message").toString().isEmpty());
        fixture.daemon.terminate(); QVERIFY(fixture.daemon.waitForFinished(5000));
        QTRY_VERIFY(settings.reconnecting());
        QCOMPARE(settings.panel(), QString("settings"));
        QCOMPARE(settings.about().value("serviceState").toString(), QString("Service unavailable"));
        QCOMPARE(settings.about().value("version"), about.value("version"));
        QCOMPARE(settings.about().value("paths"), about.value("paths"));
        QTRY_VERIFY(!fixture.service->errorName().isEmpty());
        QVERIFY(!settings.diagnostic().contains(fixture.service->errorName().section('.', -1)));
        QCOMPARE(settings.statusModel()->facts().value("primaryActionId").toString(), QString("open-sources"));
        settings.dispatchAction("open-sources"); QCOMPARE(navigation.takeFirst().first().toString(), QString("sources"));
        QCOMPARE(settings.cache()->actionReason(), QString("Service is reconnecting."));
        QVERIFY(settings.sources()->sheetOpen()); QCOMPARE(settings.sources()->draft().value("name").toString(), QString("Unsaved source"));
        bool serviceNotice = false;
        for (const auto &entry : settings.notices()->entries()) serviceNotice |= entry.toMap().value("id") == "service";
        QVERIFY(!serviceNotice); QCOMPARE(settings.notices()->idle(), idle);
    }
    void sourceNoticeRetriesItsOwnSource()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer; QVERIFY(peer.start(paths));
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start(); QTRY_VERIFY(service.ready());
        // Both sources failed, and the global outcome is about the first one.
        auto &snapshot = const_cast<Client::ServiceConnection::Snapshot &>(service.snapshot());
        snapshot.properties.insert(QVariantMap{{"Outcome", "connection-failed"}, {"OutcomeOperation", "refresh"},
            {"OutcomeScope", QStringList{"a"}}});
        snapshot.sources.clear();
        for (const auto &id : {"a", "b"})
            snapshot.sources << QVariantMap{{"id", id}, {"name", id}, {"type", "community"}, {"enabled", true},
                {"outcome", "connection-failed"}, {"errorCode", "Timeout"}};
        snapshot.sourcesCurrent = true;
        emit service.changed();
        QCOMPARE(settings.statusModel()->facts().value("outcomeAction").toString(), QString("retry-check"));
        settings.dispatchAction("retry-check", "b");
        QTRY_COMPARE(peer.count("Refresh"), 1);
        QCOMPARE(peer.call("Stats").value("lastRefreshScope").toStringList(), QStringList{"b"});
        QCOMPARE(peer.count("Acquire"), 0);
    }
    void usedStorageNamesItsUnitWhenTheLimitUsesAnother()
    {
        const FormatSettings binary({{"region", "en_US"}, {"sizes", "binary"}}), german({{"region", "de_DE"}});
        constexpr quint64 MiB = 1ULL << 20, GiB = 1ULL << 30;
        QCOMPARE(CacheController::usedLabel(800 * MiB, 10 * GiB, binary), QString("MiB of 10.0 GiB used"));
        QCOMPARE(CacheController::usedLabel(3 * GiB, 10 * GiB, binary), QString("of 10.0 GiB used"));
        QCOMPARE(CacheController::usedLabel(0, 10000000000ULL, german), QString("bytes of 10,0 GB used"));
        QCOMPARE(CacheController::usedLabel(7200000000ULL, 10000000000ULL, german), QString("of 10,0 GB used"));
    }
    void unavailableNoticeActionsHaveNoLabel()
    {
        Fixture f; QVERIFY(f.start());
        QTRY_VERIFY(!f.controller->systemd()->error().isEmpty());
        QCOMPARE(f.controller->notices()->idle().value("severity").toString(), QString("warning"));
        for (const auto &entry : f.controller->notices()->entries()) {
            const auto notice = entry.toMap();
            if (notice.value("actionId").toString().isEmpty()) QVERIFY(notice.value("actionLabel").toString().isEmpty());
        }
    }
    void overviewMutationErrorsStayVisible_data()
    {
        QTest::addColumn<bool>("automatic");
        QTest::newRow("automatic") << true;
        QTest::newRow("fetch") << false;
    }
    void overviewMutationErrorsStayVisible()
    {
        QFETCH(bool, automatic);
        Fixture f; QVERIFY(f.start());
        if (automatic) f.controller->dispatchAction("resume-downloads");
        else f.controller->dispatchAction("fetch-videos");
        f.service->mutationFinished(1, {}, "org.aeriallock.Aerial1.Error.Conflict");
        const auto id = automatic ? QString("automatic-operation") : QString("download-operation");
        QVariantMap notice;
        for (const auto &entry : f.controller->notices()->entries()) if (entry.toMap().value("id") == id) notice = entry.toMap();
        QVERIFY(!notice.value("message").toString().isEmpty());
        QCOMPARE(notice.value("actionId").toString(), QString("retry-service"));
        QCOMPARE(notice.value("actionLabel").toString(), QString("Check service state"));
        QCOMPARE(notice.value("severity").toString(), QString("error"));
    }
    void projectionUnknownAndExactStorage()
    {
        Client::ServiceConnection::Snapshot snapshot;
        snapshot.effective = {{"acquisition", QJsonObject{{"automatic", QJsonObject{{"enabled", true}}}}}};
        snapshot.properties = {{"ReadyClips", QVariant::fromValue(9007199254740993ULL)}, {"NextCheck", 1},
            {"ManagedBytes", QVariant::fromValue(std::numeric_limits<qulonglong>::max())}, {"ReservedBytes", QVariant::fromValue(10ULL)}, {"UsageKnown", true}};
        snapshot.jobs = {QVariantMap{{"State", "downloading"}, {"Cancellable", true}, {"TotalKnown", false}, {"TotalBytes", 100}, {"ReceivedBytes", 50}}};
        const auto facts = StatusModel::project(snapshot);
        QCOMPARE(facts.value("readyCount").toULongLong(), 9007199254740993ULL);
        QVERIFY(!facts.value("progressKnown").toBool()); QCOMPARE(facts.value("progress").toDouble(), 0.);
        QVERIFY(!facts.value("detail").toString().contains("left"));
        QCOMPARE(facts.value("segments"), CacheController::storageFacts(snapshot.properties).value("segments"));
        QCOMPARE(facts.value("nextCheckText").toString(), QDateTime::fromSecsSinceEpoch(1).toLocalTime().toString("ddd h:mm AP"));
    }
    void downloadsRoundTrips()
    {
        Fixture fixture; QVERIFY(fixture.start());
        QCOMPARE(fixture.controller->panel(), QString("settings"));
        QCOMPARE(fixture.control("automatic").value("value").toBool(), false);
        const auto keys = fixture.controller->controls().keys();
        for (const auto &key : keys) {
            if (!key.startsWith("acquisition.automatic.") || key == "acquisition.automatic.allowedResolutions") continue;
            for (bool value : {false, true}) {
                fixture.controller->edit(key, value);
                QCOMPARE(fixture.control(key).value("value").toBool(), value);
                QTRY_VERIFY(!fixture.control(key).value("pending").toBool());
                QCOMPARE(fixture.control(key).value("error").toString(), QString());
                const auto saved = QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object();
                QJsonValue leaf(saved); for (const auto &part : key.split('.')) leaf = leaf.toObject().value(part);
                QVERIFY(leaf.isBool()); QCOMPARE(leaf.toBool(), value);
            }
        }
        for (const auto seconds : {3600, 21600, 86400}) {
            fixture.controller->edit("acquisition.checkIntervalSeconds", seconds);
            QTRY_VERIFY(!fixture.control("acquisition.checkIntervalSeconds").value("pending").toBool());
            QCOMPARE(fixture.service->snapshot().user["acquisition"].toObject()["checkIntervalSeconds"].toInt(), seconds);
        }
        for (bool enabled : {true, false}) {
            fixture.controller->edit("acquisition.automatic.allowedResolutions", enabled);
            QTRY_VERIFY(!fixture.control("acquisition.automatic.allowedResolutions").value("pending").toBool());
            QCOMPARE(fixture.control("acquisition.automatic.allowedResolutions").value("value").toList(), enabled ? QVariantList({1080,2160}) : QVariantList({1080}));
        }
        fixture.controller->edit("automatic", true);
        QTRY_VERIFY(!fixture.control("automatic").value("pending").toBool());
        QCOMPARE(fixture.service->snapshot().effective["acquisition"].toObject()["automatic"].toObject()["enabled"].toBool(), true);
    }
    void batteryStillsPreserveSavedVideoPreference()
    {
        Fixture fixture; QVERIFY(fixture.start());
        const auto battery = QStringLiteral("lockScreen.video.onBattery");
        const auto stills = QStringLiteral("lockScreen.video.stillOnBattery");
        QVERIFY(!fixture.control(stills).value("on").toBool());
        QVERIFY(fixture.control(stills).value("inherited").toBool());
        for (bool playVideoOnBattery : {false, true}) {
            fixture.controller->edit(battery, playVideoOnBattery);
            QTRY_VERIFY(!fixture.control(battery).value("pending").toBool());
            for (bool showStills : {true, false}) {
                fixture.controller->edit(stills, showStills);
                QTRY_VERIFY(!fixture.control(stills).value("pending").toBool());
                QCOMPARE(fixture.control(stills).value("on").toBool(), showStills);
                QCOMPARE(fixture.control(stills).value("error").toString(), QString());
                const auto saved = fixture.service->snapshot().user.value("lockScreen").toObject().value("video").toObject();
                QCOMPARE(saved.value("stillOnBattery"), QJsonValue(showStills));
                QCOMPARE(saved.value("onBattery"), QJsonValue(playVideoOnBattery));
            }
        }
    }

    void customAndExternal()
    {
        Fixture fixture; QVERIFY(fixture.start());
        for (const auto &encoded : {"[]", "[2160]", "[2160,1080]"}) {
            fixture.cli({"config", "set", "acquisition.automatic.allowedResolutions", encoded});
            const auto expected = QJsonDocument::fromJson(encoded).array().toVariantList();
            QTRY_COMPARE(fixture.control("acquisition.automatic.allowedResolutions").value("value").toList(), expected);
            QVERIFY(fixture.control("acquisition.automatic.allowedResolutions").value("custom").toBool());
            QFile file(fixture.paths.config); QVERIFY(file.open(QIODevice::ReadOnly)); const auto before = file.readAll(); file.close();
            QSignalSpy samples(fixture.service.get(), &Client::ServiceConnection::changed); fixture.controller->retry();
            QTRY_VERIFY(!samples.isEmpty() && fixture.service->ready());
            QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), before);
        }
        fixture.cli({"config", "set", "acquisition.checkIntervalSeconds", "12345"});
        QTRY_COMPARE(fixture.control("acquisition.checkIntervalSeconds").value("value").toInt(), 12345);
        QVERIFY(!fixture.control("acquisition.checkIntervalSeconds").value("inherited").toBool());
        QVERIFY(fixture.control("acquisition.checkIntervalSeconds").value("choices").toList().first().toMap().value("label").toString().contains("12345"));
        const QString huge = "9007199254740993";
        fixture.cli({"config", "set", "acquisition.checkIntervalSeconds", huge});
        QTRY_COMPARE(fixture.control("acquisition.checkIntervalSeconds").value("value").toLongLong(), 9007199254740993LL);
        const auto custom = fixture.control("acquisition.checkIntervalSeconds").value("choices").toList().first().toMap();
        QCOMPARE(custom.value("token").toString(), huge);
        fixture.controller->choose("acquisition.checkIntervalSeconds", custom.value("token").toString());
        QTRY_VERIFY(!fixture.control("acquisition.checkIntervalSeconds").value("pending").toBool());
        QCOMPARE(fixture.service->snapshot().user["acquisition"].toObject()["checkIntervalSeconds"].toInteger(), 9007199254740993LL);
    }
    void latestIntentOwnsPresentation()
    {
        Fixture fixture; QVERIFY(fixture.start());
        fixture.controller->edit("acquisition.checkIntervalSeconds", 21600);
        fixture.controller->edit("acquisition.checkIntervalSeconds", 86400);
        QCOMPARE(fixture.control("acquisition.checkIntervalSeconds").value("value").toInt(), 86400);
        QVERIFY(fixture.control("acquisition.checkIntervalSeconds").value("pending").toBool());
        fixture.controller->edit("acquisition.automatic.allowMetered", true);
        QTRY_VERIFY(!fixture.control("acquisition.checkIntervalSeconds").value("pending").toBool());
        QTRY_VERIFY(!fixture.control("acquisition.automatic.allowMetered").value("pending").toBool());
        QCOMPARE(fixture.control("acquisition.checkIntervalSeconds").value("value").toInt(), 86400);
        QCOMPARE(fixture.control("acquisition.checkIntervalSeconds").value("error").toString(), QString());
        QCOMPARE(fixture.control("acquisition.automatic.allowMetered").value("error").toString(), QString());
        const auto saved = QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object().value("acquisition").toObject();
        QCOMPARE(saved.value("checkIntervalSeconds").toInt(), 86400);
        QVERIFY(saved.value("automatic").toObject().value("allowMetered").toBool());
        // A retired reply cannot overwrite the completed, observed newer edit.
        fixture.service->mutationFinished(1, {}, "org.aeriallock.Aerial1.Error.Conflict");
        QCOMPARE(fixture.control("acquisition.checkIntervalSeconds").value("value").toInt(), 86400);
        QCOMPARE(fixture.control("acquisition.checkIntervalSeconds").value("error").toString(), QString());
        QVERIFY(!fixture.control("acquisition.checkIntervalSeconds").value("pending").toBool());
    }
    void sourceDraftRequiresConfirmationWithoutTray()
    {
        Fixture fixture; QVERIFY(fixture.start()); auto &settings = *fixture.controller;
        QSignalSpy confirm(&settings, &SettingsController::discardConfirmationRequested);
        QSignalSpy quit(&settings, &SettingsController::discardConfirmed);
        QVERIFY(settings.requestWindowClose());
        settings.sources()->begin(); settings.sources()->field("name", "Unsaved source");
        settings.setTrayKeepsAlive(true);
        QVERIFY(settings.requestWindowClose()); QCOMPARE(confirm.size(), 0);
        settings.setTrayKeepsAlive(false);
        QVERIFY(!settings.requestWindowClose()); QCOMPARE(confirm.size(), 1);
        QCOMPARE(quit.size(), 0);
        QCOMPARE(settings.sources()->draft().value("name").toString(), QString("Unsaved source"));
        settings.confirmDiscardAndQuit(); QCOMPARE(quit.size(), 1);
        settings.sources()->dismiss();
        QVERIFY(settings.requestWindowClose());
    }
    void solidColorIsAnAtomicSettingsEdit()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer;
        QVERIFY(peer.start(paths));
        peer.call("Configure", {{"settings", "{\"backgroundColor\":\"#101A33\",\"fallbackBackground\":{\"mode\":\"desktop\",\"imagePath\":\"/keep.png\"}}"},
                               {"holdWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        service.start();
        QTRY_VERIFY(service.ready());
        const auto fallback = [&] { return settings.controls().value("fallbackBackground").toMap(); };
        const auto colorControl = [&] { return settings.controls().value("backgroundColor").toMap(); };
        const auto color = [&] { return colorControl().value("value").toString(); };
        const QJsonObject patch{{"backgroundColor", "#223B4D"}};
        settings.chooseSolidColor("#223b4d");
        QCOMPARE(fallback().value("value").toMap().value("mode").toString(), QString("desktop"));
        QCOMPARE(color(), QString("#101A33"));
        QVERIFY(colorControl().value("pending").toBool());
        QTRY_COMPARE(peer.count("UpdateSettings"), 1);
        QCOMPARE(QJsonDocument::fromJson(peer.call("Stats").value("lastSettingsPatch").toByteArray()).object(), patch);
        peer.call("Configure", {{"holdWrite", false}});
        peer.call("Release");
        QTRY_VERIFY(!colorControl().value("pending").toBool());
        QCOMPARE(service.snapshot().revision, QString("r2"));
        QCOMPARE(color(), QString("#223B4D"));
        const QVariantMap saved{{"mode", "desktop"}, {"imagePath", "/keep.png"}};
        QCOMPARE(fallback().value("value").toMap(), saved);

        settings.chooseSolidColor("#223B4D");
        QVERIFY(!settings.hasUnsavedEdits());
        QCOMPARE(peer.count("UpdateSettings"), 1);

        // Change the start independently; a rejected color cannot change it.
        settings.chooseFallbackBackground("still");
        QTRY_VERIFY(!fallback().value("pending").toBool());
        QCOMPARE(service.snapshot().revision, QString("r3"));
        const auto beforeReject = service.snapshot().user;
        peer.call("Configure", {{"reject", true}});
        settings.chooseSolidColor("#F1E2D3");
        QTRY_VERIFY(!colorControl().value("pending").toBool());
        QVERIFY(colorControl().value("error").toString().contains("rejected"));
        QCOMPARE(service.snapshot().revision, QString("r3"));
        QCOMPARE(service.snapshot().user, beforeReject);
        QCOMPARE(fallback().value("value").toMap().value("mode").toString(), QString("still"));
        QCOMPARE(color(), QString("#223B4D"));
        QCOMPARE(peer.count("UpdateSettings"), 3);
    }
    void recentColorRequiresAnAcceptedSnapshot()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer peer;
        QVERIFY(peer.start(paths));
        peer.call("Configure", {{"settings", "{\"backgroundColor\":\"#101A33\",\"fallbackBackground\":{\"mode\":\"desktop\"}}"},
                               {"holdWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service);
        QSignalSpy recent(settings.recentColors(), &RecentColors::changed);
        const auto file = paths.state + "/settings-recent-colors.json";
        service.start();
        QTRY_VERIFY(service.ready());
        const auto reads = peer.count("GetSettings");
        settings.colorSession()->begin(QColor("#101A33"), {}, Qt::OtherFocusReason);
        settings.colorSession()->selectColor(QColor("#556677"));
        settings.colorSession()->cancel();
        QCOMPARE(recent.size(), 0);
        QVERIFY(!QFile::exists(file));
        settings.colorSession()->begin(QColor("#101A33"), {}, Qt::OtherFocusReason);
        settings.colorSession()->selectColor(QColor("#223B4D"));
        QCOMPARE(recent.size(), 0);
        QVERIFY(settings.colorSession()->apply());
        QTRY_COMPARE(peer.count("UpdateSettings"), 1);
        QVERIFY(!QFile::exists(file));
        peer.call("Configure", {{"holdRead", true}, {"holdWrite", false}});
        peer.call("Release");
        QTRY_VERIFY(peer.count("GetSettings") > reads);
        QCOMPARE(recent.size(), 0);
        QVERIFY(!QFile::exists(file));
        peer.call("Configure", {{"holdRead", false}});
        peer.call("Release");
        QTRY_COMPARE(recent.size(), 1);
        QCOMPARE(settings.recentColors()->colors(), QStringList{"#223B4D"});
        QVERIFY(QFile::exists(file));
        settings.chooseSolidColor("#223B4D");
        QCOMPARE(recent.size(), 1);
        peer.call("Configure", {{"reject", true}});
        settings.chooseSolidColor("#556677");
        QTRY_VERIFY(!settings.controls().value("backgroundColor").toMap().value("pending").toBool());
        QCOMPARE(peer.count("UpdateSettings"), 2);
        QCOMPARE(recent.size(), 1);
        const RecentColors reopened(paths.state);
        QCOMPARE(reopened.colors(), QStringList{"#223B4D"});
    }
    void colorDoneRequiresSettings()
    {
        Fixture fixture;
        QVERIFY(fixture.start());
        auto &settings = *fixture.controller;
        auto *session = settings.colorSession();
        QFile config(fixture.paths.config);
        QVERIFY(config.open(QIODevice::ReadOnly));
        const auto original = config.readAll();
        config.close();
        session->begin(QColor("#101A33"), {}, Qt::OtherFocusReason);
        session->model()->setDraft("hex", "#abc");
        QSignalSpy mutations(fixture.service.get(), &Client::ServiceConnection::mutationFinished);
        QSignalSpy chosen(session, &ColorSession::chosen);
        QSignalSpy recent(settings.recentColors(), &RecentColors::changed);
        QSaveFile broken(fixture.paths.config);
        QVERIFY(broken.open(QIODevice::WriteOnly));
        QCOMPARE(broken.write("{broken"), 7);
        QVERIFY(broken.commit());
        QTRY_COMPARE(settings.panel(), QString("diagnostic"));
        QVERIFY(!session->apply());
        QVERIFY(session->active() && session->dirty());
        QCOMPARE(session->draft(), QColor("#AABBCC"));
        QCOMPARE(chosen.size(), 0);
        QCOMPARE(mutations.size(), 0);
        QCOMPARE(recent.size(), 0);

        QSaveFile repaired(fixture.paths.config);
        QVERIFY(repaired.open(QIODevice::WriteOnly));
        QCOMPARE(repaired.write(original), original.size());
        QVERIFY(repaired.commit());
        QTRY_COMPARE(settings.panel(), QString("settings"));
        QVERIFY(session->apply());
        QVERIFY(!session->active() && !session->dirty());
        QCOMPARE(chosen.size(), 1);
        QTRY_COMPARE(mutations.size(), 1);
        QTRY_COMPARE(recent.size(), 1);
        QCOMPARE(fixture.service->snapshot().user.value("backgroundColor"), QJsonValue("#AABBCC"));
        QCOMPARE(settings.recentColors()->colors(), QStringList{"#AABBCC"});
        QVERIFY(settings.chooseSolidColor("#aabbcc"));
        QVERIFY(!settings.chooseSolidColor("#123456\n"));
        QVERIFY(!settings.chooseSolidColor("#12345"));
        QVERIFY(!settings.hasUnsavedEdits());
        QCOMPARE(mutations.size(), 1);
        QCOMPARE(recent.size(), 1);
    }
    void unknownColorReadbackDoesNotRecordRecent()
    {
        QTemporaryDir root; QVERIFY(root.isValid());
        const ConfigPaths paths{AERIAL_SETTINGS_TEST_SOURCE, root.filePath("config.json"), root.filePath("cache"),
            root.filePath("state"), root.filePath("runtime")};
        SettingsPeer old; QVERIFY(old.start(paths));
        old.call("Configure", {{"settings", "{\"backgroundColor\":\"#101A33\"}"}, {"holdWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service); service.start(); QTRY_VERIFY(service.ready());
        settings.colorSession()->begin(QColor("#101A33"), {}, Qt::OtherFocusReason);
        settings.colorSession()->selectColor(QColor("#223B4D"));
        QVERIFY(settings.colorSession()->apply());
        QTRY_COMPARE(old.count("UpdateSettings"), 1);
        old.call("Relinquish"); QTRY_VERIFY(settings.reconnecting());
        SettingsPeer fresh; QVERIFY(fresh.start(paths));
        fresh.call("Configure", {{"settings", "{\"backgroundColor\":\"#223B4D\",\"theme\":\"Iceland.qml\"}"}, {"revision", "r3"}});
        QTRY_VERIFY(service.ready() && !settings.hasUnsavedEdits());
        QCOMPARE(service.snapshot().user.value("backgroundColor").toString(), QString("#223B4D"));
        QVERIFY(settings.recentColors()->colors().isEmpty());
        QVERIFY(!QFile::exists(paths.state + "/settings-recent-colors.json"));
        QCOMPARE(fresh.count("UpdateSettings"), 0);
    }
    void monitorSleepControlsSaveAndStep()
    {
        const auto niri = qgetenv("NIRI_SOCKET");
        const auto restore = qScopeGuard([niri] { if (niri.isNull()) qunsetenv("NIRI_SOCKET"); else qputenv("NIRI_SOCKET", niri); });
        qputenv("NIRI_SOCKET", "/unused-test-socket");
        Fixture fixture; QVERIFY(fixture.start());
        const QString enabled = "lockScreen.monitorSleep.enabled", seconds = "lockScreen.monitorSleep.seconds";
        QCOMPARE(fixture.control(enabled).value("on").toBool(), false);
        QCOMPARE(fixture.control(seconds).value("value").toInt(), 600);
        fixture.controller->edit(enabled, true);
        QTRY_VERIFY(!fixture.control(enabled).value("pending").toBool());
        QCOMPARE(QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object()
            .value("lockScreen").toObject().value("monitorSleep").toObject().value("enabled").toBool(), true);
        QVERIFY(fixture.control(enabled).value("on").toBool());
        QVERIFY(QMetaObject::invokeMethod(fixture.controller.get(), "stepMonitorSleep", Q_ARG(int, -1)));
        QTRY_COMPARE(fixture.control(seconds).value("value").toInt(), 540);
        QTRY_VERIFY(!fixture.control(seconds).value("pending").toBool());
        QCOMPARE(QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object()
            .value("lockScreen").toObject().value("monitorSleep").toObject().value("seconds").toInt(), 540);
        fixture.controller->edit(seconds, 60);
        QTRY_COMPARE(fixture.control(seconds).value("value").toInt(), 60);
        QTRY_VERIFY(!fixture.control(seconds).value("pending").toBool());
        fixture.controller->edit(seconds, 90);
        QTRY_COMPARE(fixture.control(seconds).value("value").toInt(), 90);
        QTRY_VERIFY(!fixture.control(seconds).value("pending").toBool());
        fixture.controller->stepMonitorSleep(-1);
        QTRY_COMPARE(fixture.control(seconds).value("value").toInt(), 60);
        QTRY_VERIFY(!fixture.control(seconds).value("pending").toBool());
        QVERIFY(!fixture.control(seconds).value("canDecrease").toBool());
    }
    void monitorSleepRefreshPreservesBlockedValue()
    {
        const auto environment = QProcessEnvironment::systemEnvironment();
        const auto restore = qScopeGuard([environment] {
            for (const auto *key : {"NIRI_SOCKET", "HYPRLAND_INSTANCE_SIGNATURE", "SWAYSOCK"})
                if (environment.contains(key)) qputenv(key, environment.value(key).toUtf8()); else qunsetenv(key);
        });
        qputenv("NIRI_SOCKET", "/unused-test-socket");
        Fixture fixture; QVERIFY(fixture.start());
        const QString enabled = "lockScreen.monitorSleep.enabled", seconds = "lockScreen.monitorSleep.seconds";
        fixture.controller->edit(enabled, true);
        QTRY_VERIFY(!fixture.control(enabled).value("pending").toBool());
        auto gate = std::make_shared<QSemaphore>();
        auto count = std::make_shared<std::atomic<int>>(0);
        const auto release = qScopeGuard([gate] { gate->release(8); });
        fixture.controller = std::make_unique<SettingsController>(*fixture.service, nullptr,
            [gate, count](bool) -> std::optional<SystemMonitorSleep> {
                const int read = ++*count;
                if (!gate->tryAcquire(1, 5000)) return {};
                return read == 3 ? std::nullopt : std::optional(SystemMonitorSleep{"hypridle", 90});
            });
        auto &settings = *fixture.controller;
        settings.refreshMonitorSleep();
        QTRY_COMPARE(count->load(), 1);
        QVERIFY(settings.monitorSleep().value("available").toBool());
        gate->release();
        QTRY_VERIFY(!settings.monitorSleep().value("checking").toBool());
        QCOMPARE(settings.monitorSleep().value("reason").toString(), QString("hypridle already turns them off after 1 min 30 s"));
        QVERIFY(!settings.monitorSleep().value("available").toBool());
        settings.edit(enabled, false); settings.stepMonitorSleep(-1);
        QVERIFY(fixture.control(enabled).value("on").toBool());
        QCOMPARE(fixture.control(seconds).value("value").toInt(), 600);
        settings.refreshMonitorSleep(); settings.refreshMonitorSleep();
        QTRY_COMPARE(count->load(), 2);
        QVERIFY(!settings.monitorSleep().value("available").toBool());
        gate->release();
        QTRY_COMPARE(count->load(), 3);
        QVERIFY(!settings.monitorSleep().value("available").toBool());
        gate->release();
        QTRY_VERIFY(!settings.monitorSleep().value("checking").toBool());
        QVERIFY(settings.monitorSleep().value("available").toBool());
        QVERIFY(fixture.control(enabled).value("on").toBool());
        QCOMPARE(QJsonDocument::fromJson(fixture.cli({"config", "show", "--json"})).object()
            .value("lockScreen").toObject().value("monitorSleep").toObject().value("enabled").toBool(), true);
        qunsetenv("NIRI_SOCKET"); qunsetenv("HYPRLAND_INSTANCE_SIGNATURE"); qunsetenv("SWAYSOCK");
        QVERIFY(!settings.monitorSleep().value("available").toBool());
        QCOMPARE(settings.monitorSleep().value("reason").toString(), QString("Aerial can't turn off monitors on this compositor"));
        settings.edit(enabled, false);
        QVERIFY(fixture.control(enabled).value("on").toBool());
    }
    void monitorSleepReason_data()
    {
        QTest::addColumn<int>("seconds");
        QTest::addColumn<QString>("reason");
        QTest::newRow("minutes") << 600 << "swayidle already turns them off after 10 min";
        QTest::newRow("seconds") << 45 << "swayidle already turns them off after 45 s";
        QTest::newRow("mixed") << 90 << "swayidle already turns them off after 1 min 30 s";
    }
    void monitorSleepRefreshesOnPowerChange_data()
    {
        QTest::addColumn<bool>("whileReading");
        QTest::newRow("completed") << false;
        QTest::newRow("in-flight") << true;
    }
    void monitorSleepRefreshesOnPowerChange()
    {
        QFETCH(bool, whileReading);
        const auto niri = qgetenv("NIRI_SOCKET");
        const auto restore = qScopeGuard([niri] { if (niri.isNull()) qunsetenv("NIRI_SOCKET"); else qputenv("NIRI_SOCKET", niri); });
        qputenv("NIRI_SOCKET", "/unused-test-socket");
        Fixture fixture; QVERIFY(fixture.start());
        auto &snapshot = const_cast<Client::ServiceConnection::Snapshot &>(fixture.service->snapshot());
        const auto power = [&](const QString &source) {
            auto facts = snapshot.properties.value("Observations").toMap();
            facts["power"] = source;
            snapshot.properties["Observations"] = facts;
            emit fixture.service->changed();
        };
        power("battery");
        auto gate = std::make_shared<QSemaphore>();
        auto count = std::make_shared<std::atomic<int>>(0);
        const auto release = qScopeGuard([gate] { gate->release(8); });
        SettingsController settings(*fixture.service, nullptr,
            [gate, count](bool battery) -> std::optional<SystemMonitorSleep> {
                ++*count;
                if (!gate->tryAcquire(1, 5000)) return {};
                return battery ? std::optional(SystemMonitorSleep{"DankMaterialShell", 300}) : std::nullopt;
            });
        settings.refreshMonitorSleep();
        QTRY_COMPARE(count->load(), 1);
        if (!whileReading) {
            gate->release();
            QTRY_VERIFY(!settings.monitorSleep().value("checking").toBool());
            QVERIFY(!settings.monitorSleep().value("available").toBool());
        }
        power("ac");
        if (whileReading) gate->release();
        QTRY_COMPARE(count->load(), 2);
        gate->release();
        QTRY_VERIFY(!settings.monitorSleep().value("checking").toBool());
        QVERIFY(settings.monitorSleep().value("available").toBool());
        // A service sample without a changed power input must not start a read.
        power("ac");
        QVERIFY(!settings.monitorSleep().value("checking").toBool());
        QCOMPARE(count->load(), 2);
        power("battery");
        QTRY_COMPARE(count->load(), 3);
        gate->release();
        QTRY_VERIFY(!settings.monitorSleep().value("checking").toBool());
        QVERIFY(!settings.monitorSleep().value("available").toBool());
        QCOMPARE(settings.monitorSleep().value("seconds").toInt(), 300);
    }
    void monitorSleepReason()
    {
        QFETCH(int, seconds); QFETCH(QString, reason);
        const auto niri = qgetenv("NIRI_SOCKET");
        const auto restore = qScopeGuard([niri] { if (niri.isNull()) qunsetenv("NIRI_SOCKET"); else qputenv("NIRI_SOCKET", niri); });
        qputenv("NIRI_SOCKET", "/unused-test-socket");
        Fixture fixture; QVERIFY(fixture.start());
        SettingsController settings(*fixture.service, nullptr, [seconds](bool) { return SystemMonitorSleep{"swayidle", seconds}; });
        settings.refreshMonitorSleep();
        QTRY_VERIFY(!settings.monitorSleep().value("checking").toBool());
        QCOMPARE(settings.monitorSleep().value("reason").toString(), reason);
    }
    void ownerLossRecovers()
    {
        Fixture fixture; QVERIFY(fixture.start());
        QFile file(fixture.paths.config); QVERIFY(file.open(QIODevice::ReadOnly)); const auto before = file.readAll(); file.close();
        fixture.daemon.terminate(); QVERIFY(fixture.daemon.waitForFinished(5000));
        QTRY_VERIFY(fixture.controller->reconnecting());
        QCOMPARE(fixture.controller->panel(), QString("settings"));
        fixture.controller->edit("automatic", true);
        QVERIFY(fixture.control("automatic").value("on").toBool());
        QVERIFY(fixture.control("automatic").value("pending").toBool());
        QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), before); file.close();
        QSignalSpy confirm(fixture.controller.get(), &SettingsController::discardConfirmationRequested);
        fixture.controller->setTrayKeepsAlive(true);
        QVERIFY(fixture.controller->requestWindowClose()); QCOMPARE(confirm.size(), 0);
        fixture.controller->setTrayKeepsAlive(false);
        QVERIFY(!fixture.controller->requestWindowClose()); QCOMPARE(confirm.size(), 1);
        fixture.daemon.start(QString(AERIAL_SETTINGS_TEST_SOURCE) + "/companion/aerial", {}); QVERIFY(fixture.daemon.waitForStarted());
        QTRY_VERIFY(!fixture.controller->reconnecting());
        QTRY_VERIFY(!fixture.control("automatic").value("pending").toBool());
        QVERIFY(fixture.control("automatic").value("on").toBool());
        QVERIFY(fixture.control("automatic").value("error").toString().isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(QJsonDocument::fromJson(file.readAll()).object().value("acquisition").toObject().value("automatic").toObject().value("enabled").toBool());
    }
    void outageRecoveryOrdersReconciliationBeforeWriteAndReadbackBeforeSettlement()
    {
        const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        SettingsPeer old; QVERIFY(old.start(paths));
        old.call("Configure", {{"settings", "{\"acquisition\":{\"checkIntervalSeconds\":3600}}"}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service); service.start(); QTRY_VERIFY(service.ready());
        QSignalSpy finished(&service, &Client::ServiceConnection::mutationFinished);
        const auto shown = [&] { return settings.controls().value(interval).toMap(); };
        old.call("Relinquish"); QTRY_VERIFY(settings.reconnecting());
        settings.edit(interval, 21600);
        QCOMPARE(settings.panel(), QString("settings"));
        QCOMPARE(shown().value("value").toInt(), 21600); QVERIFY(shown().value("pending").toBool());
        QCOMPARE(old.count("UpdateSettings"), 0);
        SettingsPeer fresh; QVERIFY(fresh.start(paths));
        fresh.call("Configure", {{"settings", "{\"acquisition\":{\"checkIntervalSeconds\":3600},\"theme\":\"Iceland.qml\"}"},
            {"revision", "r2"}, {"holdRead", true}, {"holdWrite", true}});
        QTRY_VERIFY(fresh.count("GetSettings") > 0);
        QVERIFY(settings.reconnecting()); QVERIFY(shown().value("pending").toBool()); QCOMPARE(fresh.count("UpdateSettings"), 0);
        fresh.call("Configure", {{"holdRead", false}}); fresh.call("Release");
        QTRY_COMPARE(fresh.count("UpdateSettings"), 1);
        QVERIFY(!settings.reconnecting()); QVERIFY(shown().value("pending").toBool()); QCOMPARE(finished.size(), 0);
        const auto reads = fresh.count("GetSettings");
        fresh.call("Configure", {{"holdRead", true}}); fresh.call("Release");
        QTRY_VERIFY(fresh.count("GetSettings") > reads);
        QVERIFY(shown().value("pending").toBool()); QCOMPARE(finished.size(), 0);
        fresh.call("Configure", {{"holdRead", false}, {"holdWrite", false}}); fresh.call("Release");
        QTRY_VERIFY(!shown().value("pending").toBool()); QCOMPARE(finished.size(), 1);
        QCOMPARE(service.snapshot().user.value("acquisition").toObject().value("checkIntervalSeconds").toInt(), 21600);
        QCOMPARE(service.snapshot().user.value("theme").toString(), QString("Iceland.qml"));
        QCOMPARE(fresh.count("UpdateSettings"), 1);
    }
    void unknownWriteNeverDispatchesAnOverlappingQueuedEdit()
    {
        const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        SettingsPeer old; QVERIFY(old.start(paths));
        const QString original = "{\"acquisition\":{\"checkIntervalSeconds\":3600}}";
        old.call("Configure", {{"settings", original}, {"holdWrite", true}, {"ignoreWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service); service.start(); QTRY_VERIFY(service.ready());
        settings.edit(interval, 21600); QTRY_COMPARE(old.count("UpdateSettings"), 1);
        old.call("Relinquish"); QTRY_VERIFY(settings.reconnecting());
        settings.edit(interval, 86400);
        SettingsPeer fresh; QVERIFY(fresh.start(paths)); fresh.call("Configure", {{"settings", original}});
        const auto shown = [&] { return settings.controls().value(interval).toMap(); };
        QTRY_VERIFY(shown().value("error").toString().contains("Couldn't confirm"));
        QVERIFY(!shown().value("pending").toBool()); QCOMPARE(shown().value("value").toInt(), 86400);
        old.call("Release");
        auto barrier = QDBusMessage::createMethodCall("org.aeriallock.TestPeer.p" + QString::number(old.process.processId()),
            "/control", "org.aeriallock.TestPeer", "Stats");
        QDBusPendingCallWatcher drained(QDBusConnection::sessionBus().asyncCall(barrier));
        QSignalSpy done(&drained, &QDBusPendingCallWatcher::finished);
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(!drained.isError());
        QCOMPARE(fresh.count("UpdateSettings"), 0);
        QVERIFY(shown().value("error").toString().contains("Couldn't confirm"));
        QVERIFY(!shown().value("pending").toBool()); QCOMPARE(shown().value("value").toInt(), 86400);
        QCOMPARE(service.snapshot().user.value("acquisition").toObject().value("checkIntervalSeconds").toInt(), 3600);
    }
    void partialPatchSettlesAcrossAnUnrelatedRevision_data()
    {
        QTest::addColumn<bool>("queued");
        QTest::newRow("single intent") << false;
        QTest::newRow("queued baseline advances") << true;
    }
    void partialPatchSettlesAcrossAnUnrelatedRevision()
    {
        QFETCH(bool, queued);
        const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        SettingsPeer peer; QVERIFY(peer.start(paths));
        peer.call("Configure", {{"settings", "{\"fallbackBackground\":{\"mode\":\"solid\",\"imagePath\":\"/keep.png\"}}"}, {"holdWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service); service.start(); QTRY_VERIFY(service.ready());
        const auto shown = [&] { return settings.controls().value("fallbackBackground").toMap(); };
        QSignalSpy finished(&service, &Client::ServiceConnection::mutationFinished);
        settings.chooseFallbackBackground("desktop");
        QTRY_COMPARE(peer.count("UpdateSettings"), 1);
        if (queued) settings.chooseFallbackBackground("still");
        const auto reads = peer.count("GetSettings");
        peer.call("Configure", {{"holdWrite", false}, {"holdRead", true}}); peer.call("Release");
        QTRY_VERIFY(peer.count("GetSettings") > reads);
        QVERIFY(shown().value("pending").toBool());
        QCOMPARE(finished.size(), 0);
        peer.call("Configure", {{"revision", "r3"}, {"holdRead", false},
            {"settings", "{\"fallbackBackground\":{\"mode\":\"desktop\",\"imagePath\":\"/keep.png\"},\"theme\":\"Iceland.qml\"}"}});
        peer.call("Notify"); peer.call("Release");
        QTRY_VERIFY(!shown().value("pending").toBool());
        QVERIFY(shown().value("error").toString().isEmpty());
        QVERIFY(!settings.hasUnsavedEdits());
        const auto fallback = service.snapshot().user.value("fallbackBackground").toObject();
        QCOMPARE(fallback.value("mode").toString(), QString(queued ? "still" : "desktop"));
        QCOMPARE(fallback.value("imagePath").toString(), QString("/keep.png"));
        QCOMPARE(service.snapshot().user.value("theme").toString(), QString("Iceland.qml"));
        QCOMPARE(peer.count("UpdateSettings"), queued ? 2 : 1);
    }
    void unknownPartialPatchReconcilesWithoutReplay_data()
    {
        QTest::addColumn<bool>("satisfied");
        QTest::newRow("persisted") << true;
        QTest::newRow("intended leaf changed") << false;
    }
    void unknownPartialPatchReconcilesWithoutReplay()
    {
        QFETCH(bool, satisfied);
        const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        SettingsPeer old; QVERIFY(old.start(paths));
        old.call("Configure", {{"settings", "{\"fallbackBackground\":{\"mode\":\"solid\",\"imagePath\":\"/keep.png\"}}"}, {"holdWrite", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service); service.start(); QTRY_VERIFY(service.ready());
        const auto shown = [&] { return settings.controls().value("fallbackBackground").toMap(); };
        settings.chooseFallbackBackground("desktop"); QTRY_COMPARE(old.count("UpdateSettings"), 1);
        old.call("Relinquish"); QTRY_VERIFY(settings.reconnecting());
        SettingsPeer fresh; QVERIFY(fresh.start(paths));
        const auto persisted = QString("{\"fallbackBackground\":{\"mode\":\"%1\",\"imagePath\":\"/keep.png\"},\"theme\":\"Iceland.qml\"}")
            .arg(satisfied ? "desktop" : "image");
        fresh.call("Configure", {{"settings", persisted}, {"revision", "r3"}, {"holdRead", true}});
        QTRY_VERIFY(fresh.count("GetSettings") > 0);
        fresh.call("Configure", {{"holdRead", false}}); fresh.call("Release");
        QTRY_VERIFY(service.ready() && !shown().value("pending").toBool());
        QCOMPARE(settings.hasUnsavedEdits(), !satisfied);
        QCOMPARE(shown().value("error").toString().isEmpty(), satisfied);
        QCOMPARE(service.snapshot().user.value("fallbackBackground").toObject().value("mode").toString(), QString(satisfied ? "desktop" : "image"));
        QCOMPARE(service.snapshot().user.value("fallbackBackground").toObject().value("imagePath").toString(), QString("/keep.png"));
        QCOMPARE(service.snapshot().user.value("theme").toString(), QString("Iceland.qml"));
        old.call("Release");
        QSignalSpy samples(&service, &Client::ServiceConnection::changed);
        service.refresh(); QTRY_VERIFY(!samples.isEmpty() && service.ready());
        QCOMPARE(fresh.count("UpdateSettings"), 0);
        QCOMPARE(settings.hasUnsavedEdits(), !satisfied);
    }
    void sameModeReconcilesOnlyTheWholeRetainedPatch_data()
    {
        QTest::addColumn<bool>("sameImage");
        QTest::newRow("whole patch persisted") << true;
        QTest::newRow("different image remains unresolved") << false;
    }
    void sameModeReconcilesOnlyTheWholeRetainedPatch()
    {
        QFETCH(bool, sameImage);
        const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        SettingsPeer peer; QVERIFY(peer.start(paths));
        peer.call("Configure", {{"settings", "{\"fallbackBackground\":{\"mode\":\"image\",\"imagePath\":\"/old.png\"}}"}, {"reject", true}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        SettingsController settings(service); service.start(); QTRY_VERIFY(service.ready());
        const auto shown = [&] { return settings.controls().value("fallbackBackground").toMap(); };
        settings.edit("fallbackBackground", QVariantMap{{"mode", "image"}, {"imagePath", "/wanted.png"}});
        QTRY_VERIFY(!shown().value("pending").toBool());
        QVERIFY(settings.hasUnsavedEdits());
        QVERIFY(!shown().value("error").toString().isEmpty());
        const auto persisted = QString("{\"fallbackBackground\":{\"mode\":\"image\",\"imagePath\":\"%1\"},\"theme\":\"Iceland.qml\"}")
            .arg(sameImage ? "/wanted.png" : "/different.png");
        peer.call("Configure", {{"settings", persisted}, {"revision", "r3"}});
        service.refresh(); QTRY_COMPARE(service.snapshot().revision, QString("r3"));
        QVERIFY(settings.hasUnsavedEdits());
        QSignalSpy changed(&settings, &SettingsController::unsavedEditsChanged);
        settings.chooseFallbackBackground("image");
        QCOMPARE(settings.hasUnsavedEdits(), !sameImage);
        QCOMPARE(shown().value("error").toString().isEmpty(), sameImage);
        QCOMPARE(peer.count("UpdateSettings"), 1);
        if (sameImage) QVERIFY(!changed.isEmpty());
        else QCOMPARE(shown().value("value").toMap().value("imagePath").toString(), QString("/wanted.png"));
    }
    void invalidExistingFieldIsAnObservedDefault()
    {
        Fixture fixture; QVERIFY(fixture.start());
        const QByteArray invalid = "{\"sources\":[],\"acquisition\":{\"checkIntervalSeconds\":-1,\"automatic\":{\"enabled\":false}}}";
        QSaveFile file(fixture.paths.config); QVERIFY(file.open(QIODevice::WriteOnly)); file.write(invalid); QVERIFY(file.commit());
        QTRY_VERIFY(fixture.control("acquisition.checkIntervalSeconds").value("error").toString().contains("service default"));
        bool found = false;
        for (const auto &entry : fixture.controller->notices()->entries()) {
            const auto notice = entry.toMap();
            if (notice.value("id").toString().startsWith("config:")) { found = true; QCOMPARE(notice.value("actionId").toString(), QString("open-settings-folder")); QVERIFY(notice.value("message").toString().contains("acquisition.checkIntervalSeconds")); }
        }
        QVERIFY(found);
        QCOMPARE(fixture.controller->panel(), QString("settings"));
        QVERIFY(fixture.control("acquisition.checkIntervalSeconds").value("inherited").toBool());
        QCOMPARE(fixture.control("acquisition.checkIntervalSeconds").value("value").toInt(), 3600);
        QFile check(fixture.paths.config); QVERIFY(check.open(QIODevice::ReadOnly)); QCOMPARE(check.readAll(), invalid);
    }
    void automaticDiagnosticUsesTheFullSettingPath()
    {
        Fixture f; QVERIFY(f.start()); QSaveFile file(f.paths.config); QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"sources\":[],\"acquisition\":{\"automatic\":{\"enabled\":\"wrong\"}}}"); QVERIFY(file.commit());
        QTRY_VERIFY(f.control("automatic").value("error").toString().contains("acquisition.automatic.enabled"));
    }
    void acceptedCleanupReadFailureIsActionableAndRecoverable_data()
    {
        QTest::addColumn<bool>("omitted"); QTest::newRow("present") << false; QTest::newRow("omitted") << true;
    }
    void acceptedCleanupReadFailureIsActionableAndRecoverable()
    {
        QFETCH(bool, omitted);
        const auto bus = QDBusConnection::sessionBus(); const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        QProcess peer; peer.start(QCoreApplication::applicationDirPath() + "/settings-client-probe", {"--peer", readConfig(paths).profile, QString::number(QCoreApplication::applicationPid())});
        struct Retire { QProcess &peer; ~Retire() { peer.terminate(); peer.waitForFinished(5000); } } retire{peer};
        QVERIFY(peer.waitForStarted()); QVERIFY(peer.waitForReadyRead()); QCOMPARE(peer.readAllStandardOutput().trimmed(), QByteArray("READY"));
        const auto name = "org.aeriallock.TestPeer.p" + QString::number(peer.processId());
        auto call = [&](const QString &method, const QVariantMap &flags = QVariantMap()) {
            auto message = QDBusMessage::createMethodCall(name, "/control", "org.aeriallock.TestPeer", method);
            if (method == "Configure") message << flags;
            return bus.call(message);
        };
        Client::ServiceConnection service(bus, paths, paths.bundle); service.start(); QTRY_VERIFY(service.ready()); CacheController cache(service);
        call("Configure", {{"failJob", true}}); cache.prepareCleanup();
        QTRY_COMPARE(cache.cleanup().value("state").toString(), QString("error"));
        QVERIFY(cache.cleanup().value("error").toString().contains("accepted"));
        QVERIFY(service.ready()); QVERIFY(!service.jobsFresh()); QVERIFY(service.sourcesFresh());
        call("Configure", {{"failJob", false}, {"noJobs", omitted}, {"jobDetails", QVariantMap{{"prune", QVariantMap{{"removedFiles", 0}, {"removedBytes", 0}, {"dryRun", true}}}}}});
        service.refresh(); QTRY_VERIFY(service.jobsFresh());
        if (omitted) {
            QTRY_VERIFY(cache.cleanup().value("error").toString().contains("no longer available"));
            QDBusReply<QVariantMap> before(call("Stats")); QCOMPARE(before.value().value("Prune").toInt(), 1);
            call("Configure", {{"noJobs", false}}); service.refresh(); QTRY_VERIFY(service.ready());
            cache.prepareCleanup(); QTRY_COMPARE(cache.cleanup().value("state").toString(), QString("confirm"));
        } else { QTRY_COMPARE(cache.cleanup().value("state").toString(), QString("confirm")); }
        QVERIFY(cache.cleanup().value("error").toString().isEmpty());
        QDBusReply<QVariantMap> stats(call("Stats")); QVERIFY(stats.isValid()); QCOMPARE(stats.value().value("Prune").toInt(), omitted ? 2 : 1);
    }
    void cleanupFactsSeparateTotalsAndPolicy()
    {
        const FormatSettings binary({{"region", "de_DE"}, {"sizes", "binary"}});
        const FormatSettings decimal({{"region", "en_US"}, {"sizes", "decimal"}});
        QVERIFY(CacheController::cleanupFacts({}, binary, true).isEmpty());
        const QVariantMap clip{{"key", "winter"}, {"name", "Winter"}, {"bytes", 1048576}, {"posterPath", "/cache/posters/winter.jpg"}};
        const QVariantMap result{{"removedFiles", 1}, {"removedBytes", 1048576}, {"removed", QVariantList{clip}}, {"protected", false}};
        const auto preview = CacheController::cleanupFacts(result, binary, true);
        QCOMPARE(preview.value("heading").toString(), QString("1 video, 1,0 MiB"));
        QCOMPARE(preview.value("count").toUInt(), 1u);
        QCOMPARE(preview.value("size").toString(), QString("1,0 MiB"));
        QVERIFY(preview.value("policy").toString().contains("One video stays"));
        QVERIFY(preview.value("policy").toString().contains("Nothing is removed while the screen is locked"));
        const auto row = preview.value("removed").toList().first().toMap();
        QCOMPARE(row.value("size").toString(), QString("1,0 MiB"));
        QCOMPARE(row.value("poster").toString(), QString("image://posters/winter"));
        auto protectedResult = result;
        protectedResult["protected"] = true;
        const auto applied = CacheController::cleanupFacts(protectedResult, decimal, false);
        QCOMPARE(applied.value("heading").toString(), QString("Removed 1 video, 1.0 MB"));
        QVERIFY(applied.value("policy").toString().contains("Videos in use are protected"));
        QCOMPARE(applied.value("removed").toList().first().toMap().value("poster").toString(), QString());
        const auto many = CacheController::cleanupFacts({{"removedFiles", 1234}, {"removedBytes", 0}}, binary, true);
        QCOMPARE(many.value("heading").toString(), QString("1.234 videos, 0 bytes"));
    }
    void cleanupRejectsNonPreviewReceipt()
    {
        const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        SettingsPeer peer; QVERIFY(peer.start(paths));
        peer.call("Configure", {{"jobDetails", QVariantMap{{"prune", QVariantMap{{"removedFiles", 1}, {"removedBytes", 2000}, {"dryRun", false}}}}}});
        Client::ServiceConnection service(QDBusConnection::sessionBus(), paths, paths.bundle);
        CacheController cache(service);
        service.start(); QTRY_VERIFY(service.jobsFresh());
        cache.prepareCleanup();
        QTRY_COMPARE(cache.cleanup().value("state").toString(), QString("error"));
        QVERIFY(!cache.cleanup().value("canConfirm").toBool());
        QCOMPARE(cache.cleanup().value("heading").toString(), QString());
        cache.confirmCleanup();
        QCOMPARE(peer.count("Prune"), 1);
    }
    void sectionFailureDoesNotBlockSettings_data()
    {
        QTest::addColumn<bool>("sourcesFail"); QTest::newRow("sources") << true; QTest::newRow("jobs") << false;
    }
    void sectionFailureDoesNotBlockSettings()
    {
        QFETCH(bool, sourcesFail);
        const auto bus = QDBusConnection::sessionBus(); QTemporaryDir root;
        const auto paths = ConfigPaths::environment(QString(AERIAL_SETTINGS_TEST_SOURCE));
        QProcess peer; peer.start(QCoreApplication::applicationDirPath() + "/settings-client-probe", {"--peer", readConfig(paths).profile, QString::number(QCoreApplication::applicationPid())});
        struct Retire { QProcess &peer; ~Retire() { peer.terminate(); peer.waitForFinished(5000); } } retire{peer};
        QVERIFY(peer.waitForStarted()); QVERIFY(peer.waitForReadyRead()); QCOMPARE(peer.readAllStandardOutput().trimmed(), QByteArray("READY"));
        const auto name = "org.aeriallock.TestPeer.p" + QString::number(peer.processId());
        auto control = [&](const QString &method, const QVariantMap &flags = QVariantMap()) {
            auto call = QDBusMessage::createMethodCall(name, "/control", "org.aeriallock.TestPeer", method);
            if (method == "Configure") call << flags;
            return bus.call(call);
        };
        control("Configure", {{"settings", "{\"acquisition\":{\"checkIntervalSeconds\":3600,\"automatic\":{\"enabled\":false,\"allowMetered\":false}}}"}, {"failSources", true}});
        Client::ServiceConnection service(bus, paths, paths.bundle); service.start();
        control("Configure", {{"failSources", false}}); service.refresh(); QTRY_VERIFY(service.ready());
        SettingsController settings(service);
        const QString failure = sourcesFail ? "failSources" : "failJob";
        control("Configure", {{failure, true}});
        settings.edit("acquisition.checkIntervalSeconds", 21600); settings.edit("acquisition.automatic.allowMetered", true);
        QTRY_VERIFY(!settings.controls().value("acquisition.automatic.allowMetered").toMap().value("pending").toBool());
        QVERIFY(service.ready()); QVERIFY(!settings.reconnecting());
        QCOMPARE(service.sourcesFresh(), !sourcesFail); QCOMPARE(service.jobsFresh(), sourcesFail);
        const auto acquisition = service.snapshot().effective.value("acquisition").toObject();
        QVERIFY(acquisition.value("automatic").toObject().value("allowMetered").toBool());
        QCOMPARE(acquisition.value("checkIntervalSeconds").toInt(), 21600);
        QCOMPARE(QDBusReply<QVariantMap>(control("Stats")).value().value("UpdateSettings").toInt(), 2);
        control("Configure", {{failure, false}}); settings.retry();
        QTRY_VERIFY(service.sourcesFresh() && service.jobsFresh());
    }
    void conflictValidationAndBrokenFile()
    {
        Fixture fixture; QVERIFY(fixture.start());
        // Do not pump this client's events while the external client commits:
        // our edit must use the revision the control actually displayed.
        const auto old = fixture.service->snapshot().revision;
        fixture.cli({"config", "set", "acquisition.checkIntervalSeconds", "21600"});
        QCOMPARE(fixture.service->snapshot().revision, old);
        fixture.controller->edit("acquisition.checkIntervalSeconds", 86400);
        QTRY_VERIFY(fixture.control("acquisition.checkIntervalSeconds").value("error").toString().contains("Changed elsewhere"));
        QCOMPARE(fixture.control("acquisition.checkIntervalSeconds").value("value").toInt(), 86400);
        QCOMPARE(fixture.service->snapshot().effective.value("acquisition").toObject().value("checkIntervalSeconds").toInt(), 21600);
        fixture.controller->edit("acquisition.checkIntervalSeconds", -1);
        QTRY_VERIFY(fixture.control("acquisition.checkIntervalSeconds").value("error").toString().contains("rejected"));
        QCOMPARE(fixture.control("acquisition.checkIntervalSeconds").value("value").toInt(), -1);
        QCOMPARE(fixture.service->snapshot().effective.value("acquisition").toObject().value("checkIntervalSeconds").toInt(), 21600);
        QSaveFile file(fixture.paths.config); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("{\n\"broken\":\n}"); QVERIFY(file.commit());
        QTRY_COMPARE(fixture.controller->panel(), QString("diagnostic"));
        QVERIFY(fixture.controller->diagnostic().contains("line"));
        fixture.controller->edit("automatic", true);
        QFile check(fixture.paths.config); QVERIFY(check.open(QIODevice::ReadOnly)); QCOMPARE(check.readAll(), QByteArray("{\n\"broken\":\n}")); check.close();
        QSaveFile repaired(fixture.paths.config); QVERIFY(repaired.open(QIODevice::WriteOnly)); repaired.write("{\"sources\":[],\"acquisition\":{\"automatic\":{\"enabled\":false}}}"); QVERIFY(repaired.commit());
        QTRY_COMPARE(fixture.controller->panel(), QString("settings"));
    }
};
QTEST_GUILESS_MAIN(ModelTest)
#include "model.moc"
