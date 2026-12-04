#include "still-image-resolver.h"
#include <QThreadPool>

namespace Aerial {
StillImageResolver::StillImageResolver(QObject *parent) : QObject(parent)
{
    connect(&worker, &QFutureWatcherBase::finished, this, &StillImageResolver::publish);
}

void StillImageResolver::refresh(const QString &nextMode, const QString &nextPath, const QStringList &nextConnectors)
{
    const bool changedSource = mode != nextMode || path != nextPath;
    mode = nextMode;
    path = nextPath;
    connectors = nextConnectors;
    if (changedSource) resolved.clear();
    queued = mode == "desktop" || mode == "image";
    // Active until its finished notification is delivered, not merely until
    // the worker returns. Only the most recent refresh may publish a result.
    if (!active) resolve();
    emit changed();
}

void StillImageResolver::resolve()
{
    if (!queued) return;
    queued = false;
    active = true;
    const auto env = QProcessEnvironment::systemEnvironment();
    QPromise<QVariantMap> promise;
    promise.start();
    worker.setFuture(promise.future());
    QThreadPool::globalInstance()->start([promise = std::move(promise), env, mode = mode, path = path, names = connectors]() mutable {
        const auto wallpaper = mode == "desktop" ? desktopWallpaper(env, names) : WallpaperSnapshot{{}, localStillImage(path)};
        QVariantMap result;
        for (const auto &name : names) {
            const auto url = wallpaper.forOutput(name);
            if (!url.isEmpty()) result.insert(name, url);
        }
        promise.addResult(result);
        promise.finish();
    });
}

void StillImageResolver::publish()
{
    if (!queued && (mode == "desktop" || mode == "image")) resolved = worker.result();
    active = false;
    resolve();
    emit changed();
}
}
