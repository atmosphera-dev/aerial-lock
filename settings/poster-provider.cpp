#include "poster-provider.h"
#include "../common/owned-directory.h"
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QRegularExpression>

namespace Aerial::Settings {
namespace {
bool isKey(const QString &key)
{
    static const QRegularExpression pattern(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    return pattern.match(key).hasMatch();
}
}

void PosterIndex::update(const QString &cacheRoot, const QVariantList &clips)
{
    QMutexLocker lock(&mutex);
    posters.clear(); keys.clear();
    if (!QDir::isAbsolutePath(cacheRoot) || QDir::cleanPath(cacheRoot) != cacheRoot) return;
    // The quota-managed directory and the thumbnails are siblings, never a
    // path chosen by a ListClips row. Only rows advertising that exact name
    // are eligible; an empty or incompatible old service gets drawn art.
    posters = QFileInfo(cacheRoot).absolutePath() + "/posters";
    for (const auto &value : clips) {
        const auto row = value.toMap();
        const auto key = row.value("key").toString();
        if (isKey(key) && row.value("posterPath") == posters + '/' + key + ".jpg") keys.insert(key);
    }
}

QByteArray PosterIndex::read(const QString &key) const
{
    QString root;
    {
        QMutexLocker lock(&mutex);
        if (!keys.contains(key)) return {};
        root = posters;
    }
    OwnedDirectory directory(root);
    return directory.read(key + ".jpg", 256 * 1024);
}

PosterProvider::PosterProvider(std::shared_ptr<PosterIndex> index)
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading), index(std::move(index)) {}

QImage PosterProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    const auto bytes = index->read(id);
    // Reject absent/non-JPEG files without invoking the image plugin. The
    // extension and service row alone do not establish the content type.
    if (!bytes.startsWith(QByteArrayLiteral("\xff\xd8\xff")) || !bytes.endsWith(QByteArrayLiteral("\xff\xd9"))) return {};
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "jpeg");
    const auto input = reader.size();
    if (!input.isValid() || input.isEmpty() || std::max(input.width(), input.height()) > 480) return {};
    if (size) *size = input;
    if (requestedSize.isValid() && !requestedSize.isEmpty())
        reader.setScaledSize(input.scaled(requestedSize.boundedTo(input), Qt::KeepAspectRatio));
    return reader.read();
}
}
