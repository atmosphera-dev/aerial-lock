#pragma once

#include <QMutex>
#include <QQuickImageProvider>
#include <QSet>
#include <memory>

namespace Aerial::Settings {
class PosterIndex {
public:
    void update(const QString &cacheRoot, const QVariantList &clips);
    QByteArray read(const QString &key) const;
private:
    mutable QMutex mutex;
    QString posters;
    QSet<QString> keys;
};

class PosterProvider : public QQuickImageProvider {
public:
    explicit PosterProvider(std::shared_ptr<PosterIndex> index);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
private:
    std::shared_ptr<PosterIndex> index;
};
}
