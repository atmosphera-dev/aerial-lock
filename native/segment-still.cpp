#include "segment-still.h"
#include "../common/still-record.h"
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QImageReader>
#include <QMutex>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QtConcurrentRun>
#include <algorithm>
#include <array>
#include <cmath>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace Aerial {
class SegmentStillImages {
public:
    int insert(const QImage &image)
    {
        const QMutexLocker lock(&mutex);
        const int generation = ++lastGeneration;
        frames.insert(generation, image);
        return generation;
    }

    void release(int generation)
    {
        const QMutexLocker lock(&mutex);
        frames.remove(generation);
    }

    QImage get(int generation) const
    {
        const QMutexLocker lock(&mutex);
        return frames.value(generation);
    }

private:
    mutable QMutex mutex;
    QHash<int, QImage> frames;
    int lastGeneration = 0;
};

namespace {
const auto providerId = QStringLiteral("aerial-segment-still");

class SegmentStillProvider : public QQuickImageProvider {
public:
    SegmentStillProvider() : QQuickImageProvider(Image), images(std::make_shared<SegmentStillImages>()) {}

    QImage requestImage(const QString &id, QSize *size, const QSize &request) override
    {
        const auto image = images->get(id.toInt());
        if (size) *size = image.size();
        if (!image.isNull() && !request.isEmpty() && request != image.size())
            return image.scaled(request, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return image;
    }

    const std::shared_ptr<SegmentStillImages> images;
};

struct OpenFile {
    explicit OpenFile(int fd) : fd(fd) {}
    ~OpenFile() { if (fd >= 0) close(fd); }
    int fd;
};

std::shared_ptr<OpenFile> openRegularFile(const QString &path)
{
    if (!QDir::isAbsolutePath(path) || path.contains(QChar(0))) return {};
    auto input = std::make_shared<OpenFile>(open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    struct stat metadata{};
    if (input->fd < 0 || fstat(input->fd, &metadata) != 0 || !S_ISREG(metadata.st_mode) || metadata.st_size <= 0)
        return {};
    return input;
}

QImage decodeJpeg(const QByteArray &bytes)
{
    if (bytes.size() > maximumStillBytes || !bytes.startsWith(QByteArrayLiteral("\xff\xd8\xff"))
        || !bytes.endsWith(QByteArrayLiteral("\xff\xd9"))) return {};
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "jpeg");
    const QSize size = reader.size();
    if (size.isEmpty() || std::max(size.width(), size.height()) > stillExtent) return {};
    return reader.read();
}

QColor sampleImageAccent(const QImage &source)
{
    if (source.isNull()) return Qt::transparent;
    // Match the 64x40 sample, HSL gates and weighted hue bins in AccentTone.js.
    constexpr int bins = 12;
    struct Bucket { double weight = 0, red = 0, green = 0, blue = 0; };
    std::array<Bucket, bins> histogram{};
    const auto image = source.scaled(64, 40, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = row[x];
            if (qAlpha(pixel) < 128) continue;
            const double r = qRed(pixel) / 255., g = qGreen(pixel) / 255., b = qBlue(pixel) / 255.;
            const auto [lo, hi] = std::minmax({r, g, b});
            const double lightness = (lo + hi) / 2.;
            if (lightness < 0.12 || lightness > 0.92 || lo == hi) continue;
            const double chroma = hi - lo;
            const double saturation = chroma / (1. - std::abs(2. * lightness - 1.));
            if (saturation < 0.15) continue;
            double hue = hi == r ? (g - b) / chroma : hi == g ? (b - r) / chroma + 2. : (r - g) / chroma + 4.;
            hue /= 6.;
            if (hue < 0.) hue += 1.;
            const double weight = saturation * std::min(1., 2. * (1. - std::abs(lightness - 0.5)));
            auto &bucket = histogram[std::min(bins - 1, int(hue * bins))];
            bucket.weight += weight;
            bucket.red += r * weight;
            bucket.green += g * weight;
            bucket.blue += b * weight;
        }
    }
    const auto &best = *std::max_element(histogram.begin(), histogram.end(),
        [](const Bucket &a, const Bucket &b) { return a.weight < b.weight; });
    if (best.weight < image.width() * image.height() * 0.02) return Qt::transparent;
    return QColor::fromRgbF(best.red / best.weight, best.green / best.weight, best.blue / best.weight);
}

struct DecodedStill {
    QImage image;
    QColor accent;
};

DecodedStill decodeStill(const QByteArray &bytes)
{
    const auto image = decodeJpeg(bytes);
    return {image, sampleImageAccent(image)};
}

QColor sampleSavedStill(const QString &path)
{
    const auto input = openRegularFile(path);
    QFile file;
    if (!input || !file.open(input->fd, QIODevice::ReadOnly)) return {};
    const auto still = decodeStill(file.read(maximumStillBytes + 1));
    return still.image.isNull() ? QColor() : still.accent;
}
}

SegmentStillExtractor::SegmentStillExtractor(QObject *parent)
    : SegmentStillExtractor(QStringLiteral(AERIAL_MEDIA_PROBE_PATH), parent)
{}

SegmentStillExtractor::SegmentStillExtractor(const QString &probeExecutable, QObject *parent)
    : QObject(parent), executable(probeExecutable)
{}

SegmentStillExtractor::~SegmentStillExtractor()
{
    cancel();
    clearAll();
}

void SegmentStillExtractor::componentComplete()
{
    auto *engine = qmlEngine(this);
    if (!engine) return;
    auto *existing = engine->imageProvider(providerId);
    auto *provider = dynamic_cast<SegmentStillProvider *>(existing);
    if (!existing) {
        provider = new SegmentStillProvider;
        engine->addImageProvider(providerId, provider);
    }
    if (provider) images = provider->images;
}

void SegmentStillExtractor::requestFrame(int requestId, const QString &filePath, double startSec, double endSec)
{
    startProbe(requestId, filePath, LocalProbe::Mode::Frame, startSec, endSec);
}

void SegmentStillExtractor::requestDuration(int requestId, const QString &filePath)
{
    startProbe(requestId, filePath, LocalProbe::Mode::Duration, 0., 0.);
}

void SegmentStillExtractor::startProbe(int requestId, const QString &path, LocalProbe::Mode mode,
                                       double startSec, double endSec)
{
    const auto ticket = ++probeEpoch;
    retireProbe();
    auto *watcher = new QFutureWatcher<std::shared_ptr<OpenFile>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [=] {
        const auto input = watcher->result();
        watcher->deleteLater();
        if (ticket != probeEpoch) return;
        if (!input) {
            emit frameFailed(requestId, QStringLiteral("Video is not a readable regular file"));
            return;
        }
        auto *worker = new LocalProbe(executable, this);
        probe = worker;
        connect(worker, &LocalProbe::finished, this, [=] { finishProbe(worker, ticket, requestId, mode, endSec); });
        worker->start(std::exchange(input->fd, -1), mode, startSec, endSec);
    });
    watcher->setFuture(QtConcurrent::run(openRegularFile, path));
}

void SegmentStillExtractor::finishProbe(LocalProbe *worker, quint64 ticket, int requestId,
                                        LocalProbe::Mode mode, double endSec)
{
    probe = nullptr;
    const auto result = worker->result();
    const auto bytes = worker->still();
    worker->deleteLater();
    if (ticket != probeEpoch) return;
    const double duration = result.value("duration").toDouble();
    if (!std::isfinite(duration) || duration <= 0.) {
        emit frameFailed(requestId, QStringLiteral("Media duration could not be read"));
        return;
    }
    if (mode == LocalProbe::Mode::Duration) {
        emit durationReady(requestId, duration);
        return;
    }
    const double at = result.value("at").toDouble(-1.);
    if (!images || !std::isfinite(at) || at < 0. || at >= endSec || at > duration || bytes.isEmpty()) {
        emit frameFailed(requestId, QStringLiteral("Media probe did not return a usable still"));
        return;
    }
    auto *watcher = new QFutureWatcher<DecodedStill>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [=] {
        const auto still = watcher->result();
        watcher->deleteLater();
        if (ticket != probeEpoch) return;
        if (still.image.isNull()) {
            emit frameFailed(requestId, QStringLiteral("Media probe returned an invalid JPEG"));
            return;
        }
        const int generation = images->insert(still.image);
        published.insert(generation);
        emit frameReady(requestId, QStringLiteral("image://aerial-segment-still/%1").arg(generation), duration, at, still.accent);
    });
    watcher->setFuture(QtConcurrent::run(decodeStill, bytes));
}

void SegmentStillExtractor::sampleFileAccent(int requestId, const QString &path)
{
    const auto ticket = ++accentEpoch;
    auto *watcher = new QFutureWatcher<QColor>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [=] {
        const auto accent = watcher->result();
        watcher->deleteLater();
        if (ticket != accentEpoch) return;
        if (accent.isValid()) emit accentReady(requestId, accent);
        else emit frameFailed(requestId, QStringLiteral("Saved still could not be read"));
    });
    watcher->setFuture(QtConcurrent::run(sampleSavedStill, path));
}

void SegmentStillExtractor::retireProbe()
{
    if (auto *worker = std::exchange(probe, nullptr)) {
        worker->disconnect(this);
        worker->cancel();
        worker->deleteLater();
    }
}

void SegmentStillExtractor::cancel()
{
    ++probeEpoch;
    ++accentEpoch;
    retireProbe();
}

void SegmentStillExtractor::releaseGeneration(int generation)
{
    if (published.remove(generation)) images->release(generation);
}

void SegmentStillExtractor::clearAll()
{
    for (const int generation : published) images->release(generation);
    published.clear();
}
}
