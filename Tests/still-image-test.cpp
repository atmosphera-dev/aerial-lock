#include "../common/still-image-resolver.h"
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>

using namespace Aerial;

namespace {
bool writeFile(const QString &path, const QByteArray &body)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(body) == body.size();
}

bool writeImage(const QString &path)
{
    QImage image(12, 8, QImage::Format_RGB32);
    image.fill(Qt::blue);
    return image.save(path);
}
}

class StillImageTest : public QObject {
    Q_OBJECT
private slots:
    void localOnly()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto image = dir.filePath("still #%.png");
        QVERIFY(writeImage(image));
        QCOMPARE(localStillImage(image), QUrl::fromLocalFile(image));
        const auto junk = dir.filePath("broken.png");
        QVERIFY(writeFile(junk, "not an image"));
        const auto fifo = dir.filePath("pipe.png");
        QVERIFY(::mkfifo(QFile::encodeName(fifo), 0600) == 0);
        for (const auto &path : {junk, fifo, dir.path(), dir.filePath("absent.png"), QString("relative.png"),
                                QString("https://example.org/still.png"), QString("solid://#000000"),
                                image + QChar(0)})
            QVERIFY2(localStillImage(path).isEmpty(), qPrintable(path));
    }

    void atmospheraStorage()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto cache = dir.filePath("cache/atmosphera");
        const auto config = dir.filePath("config/settings");
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QDir().mkpath(config));
        QProcessEnvironment env;
        env.insert("XDG_CACHE_HOME", dir.filePath("cache"));
        env.insert("ATMOSPHERA_CONFIG_DIR", dir.filePath("config"));
        env.insert("ATMOSPHERA_SETTINGS_FILE", dir.filePath("legacy.json"));
        const QStringList names{"DP-2", "DP-1", "HDMI-A-1", "eDP-1"};
        QVERIFY(desktopWallpaper(env, names).outputs.isEmpty());
        for (const auto *name : {"dark", "light", "second", "default"})
            QVERIFY(writeImage(dir.filePath(QString(name) + ".png")));
        const auto base = dir.path().toUtf8();
        const auto entries = "{\"wallpapers\":{\"DP-1\":{\"light\":\"" + base + "/light.png\",\"dark\":\""
            + base + "/dark.png\"},\"DP-2\":\"" + base + "/second.png\",\"HDMI-A-1\":\"" + base + "/gone.png\"}";
        const auto file = cache + "/wallpapers.json";
        QVERIFY(writeFile(file, entries + ",\"defaultWallpaper\":\"" + base + "/default.png\"}"));
        auto snapshot = desktopWallpaper(env, names);
        QCOMPARE(snapshot.forOutput("DP-1").toLocalFile(), dir.filePath("dark.png"));
        QCOMPARE(snapshot.forOutput("DP-2").toLocalFile(), dir.filePath("second.png"));
        QCOMPARE(snapshot.forOutput("HDMI-A-1").toLocalFile(), dir.filePath("default.png"));
        QCOMPARE(snapshot.forOutput("eDP-1").toLocalFile(), dir.filePath("default.png"));
        QVERIFY(writeFile(dir.filePath("legacy.json"), R"({"colorSchemes":{"darkMode":false},"wallpaper":{"enabled":true}})"));
        QVERIFY(writeFile(file, entries + '}'));
        snapshot = desktopWallpaper(env, names);
        QCOMPARE(snapshot.forOutput("DP-1").toLocalFile(), dir.filePath("light.png"));
        QVERIFY(snapshot.forOutput("HDMI-A-1").isEmpty());
        QVERIFY(snapshot.forOutput("eDP-1").isEmpty());
        QVERIFY(writeFile(config + "/colorSchemes.json", R"({"darkMode":true})"));
        QCOMPARE(desktopWallpaper(env, names).forOutput("DP-1").toLocalFile(), dir.filePath("dark.png"));
        for (const auto *settings : {R"({"enabled":false})", R"({"useSolidColor":true})"}) {
            QVERIFY(writeFile(config + "/wallpaper.json", settings));
            QVERIFY(desktopWallpaper(env, names).outputs.isEmpty());
        }
        env.insert("ATMOSPHERA_CACHE_DIR", dir.path());
        QVERIFY(desktopWallpaper(env, names).outputs.isEmpty());
    }

    void newestSnapshotWins()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a = dir.filePath("a.png");
        const auto b = dir.filePath("b.png");
        QVERIFY(writeImage(a) && writeImage(b));
        StillImageResolver resolver;
        QStringList names{"DP-1", "DP-2"};
        resolver.refresh("image", a, {"DP-1"});
        QVERIFY(resolver.pending());
        QVERIFY(resolver.sources().isEmpty());
        resolver.refresh("image", b, names);
        QTRY_VERIFY(!resolver.pending());
        QCOMPARE(resolver.sources().size(), 2);
        for (const auto &name : names) QCOMPARE(resolver.sources().value(name).toUrl(), QUrl::fromLocalFile(b));
        resolver.refresh("image", a, names);
        resolver.refresh("solid", {}, names);
        QVERIFY(resolver.sources().isEmpty());
        QTRY_VERIFY(!resolver.pending());
        QVERIFY(resolver.sources().isEmpty());
    }

    void orderedCandidatesPerOutput()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto still = dir.filePath("still.png");
        const auto image = dir.filePath("image.png");
        const auto wall = dir.filePath("wall.png");
        QVERIFY(writeImage(still) && writeImage(image) && writeImage(wall));
        QVERIFY(writeFile(dir.filePath("wallpapers.json"), QJsonDocument(QJsonObject{
            {"wallpapers", QJsonObject{{"DP-1", wall}}}}).toJson()));
        const auto oldCache = qgetenv("ATMOSPHERA_CACHE_DIR");
        const auto oldSettings = qgetenv("ATMOSPHERA_SETTINGS_FILE");
        const auto oldConfig = qgetenv("ATMOSPHERA_CONFIG_DIR");
        qputenv("ATMOSPHERA_CACHE_DIR", dir.path().toUtf8());
        qputenv("ATMOSPHERA_SETTINGS_FILE", dir.filePath("missing.json").toUtf8());
        qputenv("ATMOSPHERA_CONFIG_DIR", dir.filePath("missing").toUtf8());
        const auto restore = qScopeGuard([&] {
            for (const auto &entry : {std::pair{"ATMOSPHERA_CACHE_DIR", oldCache},
                                     std::pair{"ATMOSPHERA_SETTINGS_FILE", oldSettings},
                                     std::pair{"ATMOSPHERA_CONFIG_DIR", oldConfig}}) {
                if (entry.second.isNull()) qunsetenv(entry.first);
                else qputenv(entry.first, entry.second);
            }
        });
        StillImageResolver resolver;
        const QStringList names{"DP-1", "DP-2"};
        const QStringList steps{"still", "desktop", "image", "solid"};
        resolver.refreshCandidates(steps, still, image, names);
        QTRY_VERIFY(!resolver.pending());
        for (const auto &name : names) {
            QCOMPARE(resolver.sources().value(name).toUrl(), QUrl::fromLocalFile(still));
            QCOMPARE(resolver.kinds().value(name).toString(), "still");
        }
        QCOMPARE(resolver.candidates().value("image").toMap().value("DP-1").toUrl(), QUrl::fromLocalFile(image));
        resolver.refreshCandidates(steps, {}, image, names);
        QTRY_VERIFY(!resolver.pending());
        QCOMPARE(resolver.sources().value("DP-1").toUrl(), QUrl::fromLocalFile(wall));
        QCOMPARE(resolver.kinds().value("DP-1").toString(), "desktop");
        QCOMPARE(resolver.sources().value("DP-2").toUrl(), QUrl::fromLocalFile(image));
        QCOMPARE(resolver.kinds().value("DP-2").toString(), "image");
        resolver.refreshCandidates(steps, {}, dir.filePath("unreadable.png"), names);
        QTRY_VERIFY(!resolver.pending());
        QVERIFY(!resolver.kinds().contains("DP-2"));
        QVERIFY(!resolver.sources().contains("DP-2"));
    }
};
QTEST_GUILESS_MAIN(StillImageTest)
#include "still-image-test.moc"
