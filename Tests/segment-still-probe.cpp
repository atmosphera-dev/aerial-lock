#include "../native/segment-still.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <unistd.h>

using Aerial::LocalProbe;
using Aerial::SegmentStillExtractor;

namespace {
int helperFixture()
{
    char mode = 0;
    if (pread(3, &mode, 1, 0) != 1) return 1;
    if (mode == 'W') {
        // Cancel this live child and prove it was reaped, rather than let a
        // naturally completed probe make a cancellation test pass.
        for (;;) pause();
    }
    DIR *directory = opendir("/proc/self/fd");
    if (!directory) return 1;
    std::set<int> descriptors;
    while (const auto *entry = readdir(directory)) {
        char *end = nullptr;
        const auto fd = std::strtol(entry->d_name, &end, 10);
        if (*end == '\0' && end != entry->d_name && fd != dirfd(directory)) descriptors.insert(int(fd));
    }
    closedir(directory);
    if (descriptors != std::set<int>{0, 1, 2, 3, 5}) return 1;
    const char json[] = R"({"duration":6,"at":0})";
    return write(5, "x", 1) == 1 && write(1, json, sizeof(json) - 1) == sizeof(json) - 1 ? 0 : 1;
}

void writeMarker(const QString &path, char value)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(&value, 1), 1);
}

std::unique_ptr<SegmentStillExtractor> createExtractor(QQmlEngine &engine)
{
    QQmlComponent component(&engine);
    component.setData("import StillFixture 1.0\nSegmentStillExtractor {}", QUrl());
    return std::unique_ptr<SegmentStillExtractor>(qobject_cast<SegmentStillExtractor *>(component.create()));
}

QString runningProbeChild()
{
    QFile children("/proc/self/task/" + QString::number(getpid()) + "/children");
    if (!children.open(QIODevice::ReadOnly)) return {};
    for (const auto &pid : children.readAll().simplified().split(' ')) {
        if (pid.isEmpty()) continue;
        QString process = QStringLiteral("/proc/") + QString::fromLatin1(pid);
        QFile command(process + "/cmdline");
        if (command.open(QIODevice::ReadOnly) && command.readAll().contains("--frame-at")) return process;
    }
    return {};
}
}

class SegmentStillTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QVERIFY(directory.isValid());
        qmlRegisterType<SegmentStillExtractor>("StillFixture", 1, 0, "SegmentStillExtractor");
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", {"-nostdin", "-hide_banner", "-loglevel", "error",
            "-f", "lavfi", "-i", "color=red:s=96x64:r=10:d=2",
            "-f", "lavfi", "-i", "color=lime:s=96x64:r=10:d=2",
            "-f", "lavfi", "-i", "color=blue:s=96x64:r=10:d=2",
            "-filter_complex", "[0:v][1:v][2:v]concat=n=3:v=1:a=0",
            "-c:v", "libx264", "-threads", "1", "-g", "100", "-sc_threshold", "0",
            "-force_key_frames", "0,2,4", "-movflags", "+faststart", clipPath()});
        QVERIFY(ffmpeg.waitForFinished(20000));
        QVERIFY2(ffmpeg.exitStatus() == QProcess::NormalExit && ffmpeg.exitCode() == 0,
                 ffmpeg.readAllStandardError().constData());
    }

    void framesAndSharedProvider()
    {
        QQmlEngine engine;
        auto extractor = createExtractor(engine);
        QVERIFY(extractor);
        auto *provider = dynamic_cast<QQuickImageProvider *>(engine.imageProvider("aerial-segment-still"));
        QVERIFY(provider);
        auto second = createExtractor(engine);
        QVERIFY(second);
        QCOMPARE(engine.imageProvider("aerial-segment-still"), provider);
        QSignalSpy ready(extractor.get(), &SegmentStillExtractor::frameReady);
        const auto originalFiles = QDir(directory.path()).entryList(QDir::Files);

        for (int band = 0; band < 3; ++band) {
            const int request = band + 5;
            extractor->requestFrame(request, clipPath(), 2. * band, 2. * (band + 1));
            QTRY_COMPARE(ready.size(), 1);
            const auto result = ready.takeFirst();
            QCOMPARE(result[0].toInt(), request);
            QCOMPARE(result[2].toDouble(), 6.);
            QCOMPARE(result[3].toDouble(), 2. * band);
            const auto accent = result[4].value<QColor>();
            checkColor(accent, band);

            const auto url = result[1].toString();
            const auto id = url.section('/', -1);
            QSize size;
            const auto frame = provider->requestImage(id, &size, {});
            QCOMPARE(size, QSize(96, 64));
            QVERIFY(!frame.isNull());
            checkColor(frame.pixelColor(48, 32), band);

            QQmlComponent display(&engine);
            display.setData("import QtQuick\nImage { cache: false; asynchronous: true;"
                            " property bool ready: status === Image.Ready }", QUrl());
            std::unique_ptr<QObject> image(display.create());
            QVERIFY2(image, qPrintable(display.errorString()));
            QVERIFY(image->setProperty("source", QUrl(url)));
            QTRY_VERIFY(image->property("ready").toBool());
            second->clearAll(); // Another owner must not release these generations.
            QVERIFY(!provider->requestImage(id, nullptr, {}).isNull());
            image.reset();
            extractor->releaseGeneration(id.toInt());
            QVERIFY(provider->requestImage(id, nullptr, {}).isNull());
        }
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files), originalFiles);
    }

    void durationAndFileAccent()
    {
        SegmentStillExtractor extractor;
        const auto path = directory.filePath("saved.jpg");
        QImage image(96, 64, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(path));
        QSignalSpy duration(&extractor, &SegmentStillExtractor::durationReady);
        QSignalSpy accents(&extractor, &SegmentStillExtractor::accentReady);
        extractor.requestDuration(30, clipPath());
        extractor.sampleFileAccent(31, path);
        QTRY_COMPARE(duration.size(), 1);
        QCOMPARE(duration.first()[0].toInt(), 30);
        QCOMPARE(duration.first()[1].toDouble(), 6.);
        QTRY_COMPARE(accents.size(), 1);
        QCOMPARE(accents.first()[0].toInt(), 31);
        checkColor(accents.first()[1].value<QColor>(), 2);
    }

    void childDescriptorHygiene()
    {
        const auto marker = directory.filePath("fd-check");
        writeMarker(marker, 'H');
        const int input = open(QFile::encodeName(marker).constData(), O_RDONLY | O_CLOEXEC);
        QVERIFY(input >= 0);
        const int inherited = fcntl(input, F_DUPFD, 60);
        QVERIFY(inherited >= 60);
        const auto closeInherited = qScopeGuard([&] { close(inherited); });
        const int oldFlags = fcntl(4, F_GETFD);
        if (oldFlags >= 0) QVERIFY(fcntl(4, F_SETFD, oldFlags & ~FD_CLOEXEC) == 0);

        LocalProbe probe(QCoreApplication::applicationFilePath());
        QSignalSpy finished(&probe, &LocalProbe::finished);
        probe.start(input, LocalProbe::Mode::Frame, 0., 2.);
        if (oldFlags >= 0) QVERIFY(fcntl(4, F_SETFD, oldFlags) == 0);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(probe.result().value("duration").toDouble(), 6.);
        QCOMPARE(probe.still(), QByteArray("x"));
    }

    void cancelReapsBlockedChild()
    {
        const auto marker = directory.filePath("wait");
        writeMarker(marker, 'W');
        SegmentStillExtractor extractor(QCoreApplication::applicationFilePath());
        QSignalSpy frame(&extractor, &SegmentStillExtractor::frameReady);
        QSignalSpy error(&extractor, &SegmentStillExtractor::frameFailed);
        extractor.requestFrame(40, marker, 0., 2.);
        QString child;
        QTRY_VERIFY(!(child = runningProbeChild()).isEmpty());
        extractor.cancel();
        QTRY_VERIFY(!QFileInfo::exists(child));
        QCOMPARE(frame.size(), 0);
        QCOMPARE(error.size(), 0);
    }

private:
    QString clipPath() const { return directory.filePath("three-bands.mp4"); }

    void checkColor(const QColor &color, int band)
    {
        QVERIFY(color.isValid());
        QCOMPARE(color.alpha(), 255);
        const int rgb[] = {color.red(), color.green(), color.blue()};
        QVERIFY(rgb[band] > 180);
        QVERIFY(rgb[(band + 1) % 3] < 50);
        QVERIFY(rgb[(band + 2) % 3] < 50);
    }

    QTemporaryDir directory;
};

int main(int argc, char **argv)
{
    if (argc == 4 && QByteArrayView(argv[1]) == "--frame-at") return helperFixture();
    QGuiApplication app(argc, argv);
    SegmentStillTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "segment-still-probe.moc"
