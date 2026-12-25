#include "../companion/local-probe.h"
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>
#include <fcntl.h>

using Aerial::LocalProbe;

class MediaProbeFrameTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QVERIFY(directory.isValid());
        QProcess encoder;
        encoder.start("ffmpeg", {"-nostdin", "-hide_banner", "-loglevel", "error",
            "-f", "lavfi", "-i", "color=red:s=96x64:r=10:d=2",
            "-f", "lavfi", "-i", "color=lime:s=96x64:r=10:d=2",
            "-f", "lavfi", "-i", "color=blue:s=96x64:r=10:d=2",
            "-filter_complex", "[0:v][1:v][2:v]concat=n=3:v=1:a=0",
            "-c:v", "libx264", "-threads", "1", "-g", "100", "-sc_threshold", "0",
            "-force_key_frames", "0,2,4", "-movflags", "+faststart", clipPath()});
        QVERIFY(encoder.waitForFinished(20000));
        QVERIFY2(encoder.exitStatus() == QProcess::NormalExit && encoder.exitCode() == 0,
                 encoder.readAllStandardError().constData());
    }

    void duration()
    {
        LocalProbe probe(AERIAL_TEST_MEDIA_PROBE);
        runProbe(probe, LocalProbe::Mode::Duration);
        QCOMPARE(probe.result().keys(), QStringList{"duration"});
        QCOMPARE(probe.result().value("duration").toDouble(), 6.);
        QVERIFY(probe.poster().isEmpty());
        QVERIFY(probe.still().isEmpty());
    }

    void normalProbeKeepsItsReceiptAndOutputs()
    {
        LocalProbe probe(AERIAL_TEST_MEDIA_PROBE);
        runProbe(probe, LocalProbe::Mode::Inspect);
        QVERIFY(probe.result().value("initialFrameDecoded").toBool());
        QCOMPARE(probe.result().value("duration").toDouble(), 6.);
        QVERIFY(!QImage::fromData(probe.poster(), "jpeg").isNull());
        QVERIFY(!QImage::fromData(probe.still(), "jpeg").isNull());
    }

    void segmentFrames_data()
    {
        QTest::addColumn<double>("start");
        QTest::addColumn<double>("end");
        QTest::addColumn<double>("actual");
        QTest::addColumn<int>("channel");
        QTest::newRow("red") << 0. << 2. << 0. << 0;
        QTest::newRow("green") << 2. << 4. << 2. << 1;
        QTest::newRow("blue") << 4. << 6. << 4. << 2;
        QTest::newRow("use-in-range-before-fallback") << 1. << 3. << 2. << 1;
        QTest::newRow("exclude-end-and-use-nearest-earlier") << 3. << 4. << 2. << 1;
        QTest::newRow("clamp-past-duration") << 7. << 8. << 4. << 2;
    }

    void segmentFrames()
    {
        QFETCH(double, start);
        QFETCH(double, end);
        QFETCH(double, actual);
        QFETCH(int, channel);
        LocalProbe probe(AERIAL_TEST_MEDIA_PROBE);
        runProbe(probe, LocalProbe::Mode::Frame, start, end);
        QCOMPARE(probe.result().value("duration").toDouble(), 6.);
        QCOMPARE(probe.result().value("at").toDouble(-1.), actual);
        QVERIFY(probe.poster().isEmpty());
        const auto image = QImage::fromData(probe.still(), "jpeg");
        QCOMPARE(image.size(), QSize(96, 64));
        const auto pixel = image.pixelColor(48, 32);
        const int rgb[] = {pixel.red(), pixel.green(), pixel.blue()};
        QVERIFY(rgb[channel] > 180);
        QVERIFY(rgb[(channel + 1) % 3] < 50);
        QVERIFY(rgb[(channel + 2) % 3] < 50);
    }

    void longClipFramesFollowItsDuration()
    {
        // One frame every ten minutes: a day of red, then two hours of blue.
        const auto path = directory.filePath("over-a-day.mp4");
        QProcess encoder;
        encoder.start("ffmpeg", {"-nostdin", "-hide_banner", "-loglevel", "error",
            "-f", "lavfi", "-i", "color=red:s=96x64:r=1/600:d=86400",
            "-f", "lavfi", "-i", "color=blue:s=96x64:r=1/600:d=7200",
            "-filter_complex", "[0:v][1:v]concat=n=2:v=1:a=0",
            "-c:v", "libx264", "-threads", "1", "-g", "1", "-movflags", "+faststart", path});
        QVERIFY(encoder.waitForFinished(20000));
        QVERIFY2(encoder.exitStatus() == QProcess::NormalExit && encoder.exitCode() == 0,
                 encoder.readAllStandardError().constData());

        LocalProbe length(AERIAL_TEST_MEDIA_PROBE);
        runProbe(length, LocalProbe::Mode::Duration, 0., 0., path);
        const double duration = length.result().value("duration").toDouble();
        QVERIFY(duration > 86400.);
        for (const double start : {0., 86400.}) {
            LocalProbe frame(AERIAL_TEST_MEDIA_PROBE);
            runProbe(frame, LocalProbe::Mode::Frame, start, duration, path);
            QCOMPARE(frame.result().value("at").toDouble(-1.), start);
            const auto pixel = QImage::fromData(frame.still(), "jpeg").pixelColor(48, 32);
            QVERIFY((start > 0. ? pixel.blue() : pixel.red()) > 180);
            QVERIFY((start > 0. ? pixel.red() : pixel.blue()) < 50);
        }
    }

    void invalidBounds()
    {
        for (const auto &bounds : {std::pair{-1., 1.}, std::pair{1., 1.},
                                  std::pair{0., qInf()}, std::pair{qQNaN(), 1.}}) {
            LocalProbe probe(AERIAL_TEST_MEDIA_PROBE);
            runProbe(probe, LocalProbe::Mode::Frame, bounds.first, bounds.second);
            QVERIFY(probe.result().isEmpty());
            QVERIFY(probe.still().isEmpty());
        }
    }

private:
    QString clipPath() const { return directory.filePath("three-bands.mp4"); }

    void runProbe(LocalProbe &probe, LocalProbe::Mode mode, double start = 0., double end = 0.,
                  const QString &path = {})
    {
        const int fd = open(QFile::encodeName(path.isEmpty() ? clipPath() : path).constData(), O_RDONLY | O_CLOEXEC);
        QVERIFY(fd >= 0);
        QSignalSpy finished(&probe, &LocalProbe::finished);
        probe.start(fd, mode, start, end);
        QVERIFY(finished.size() == 1 || finished.wait(10000));
        QCOMPARE(finished.size(), 1);
    }

    QTemporaryDir directory;
};

QTEST_GUILESS_MAIN(MediaProbeFrameTest)
#include "media-probe-frame-probe.moc"
