#include "still-image-resolver.h"
#include <QThreadPool>

namespace Aerial {
StillImageResolver::StillImageResolver(QObject *parent) : QObject(parent)
{
    connect(&worker, &QFutureWatcherBase::finished, this, &StillImageResolver::publish);
}

void StillImageResolver::refresh(const QString &nextMode, const QString &nextPath, const QStringList &nextConnectors)
{
    refreshCandidates({nextMode}, {}, nextPath, nextConnectors);
}

void StillImageResolver::refreshCandidates(const QStringList &nextSteps, const QString &nextStillPath,
                                           const QString &nextImagePath, const QStringList &nextConnectors)
{
    const bool changedSource = steps != nextSteps || stillPath != nextStillPath || imagePath != nextImagePath;
    steps = nextSteps;
    stillPath = nextStillPath;
    imagePath = nextImagePath;
    connectors = nextConnectors;
    if (changedSource) resolved = {};
    // A color-only request can settle immediately, invalidating any in-flight result.
    queued = steps.contains("still") || steps.contains("desktop") || steps.contains("image");
    // Active until its finished notification is delivered, not merely until
    // the worker returns. Only the most recent refresh may publish a result.
    if (!active) resolve();
    emit changed();
}

StillImageResolver::Resolution StillImageResolver::resolveCandidates(const QProcessEnvironment &env,
    const QStringList &steps, const QString &stillPath, const QString &imagePath, const QStringList &names)
{
    Resolution result;
    for (const auto &kind : steps) {
        if (kind == "solid") break;
        WallpaperSnapshot snapshot;
        if (kind == "desktop") snapshot = desktopWallpaper(env, names);
        else if (kind == "still") snapshot.defaultImage = localStillImage(stillPath);
        else if (kind == "image") snapshot.defaultImage = localStillImage(imagePath);
        else continue;

        QVariantMap sources;
        for (const auto &name : names) {
            const auto url = snapshot.forOutput(name);
            if (url.isEmpty()) continue;
            sources.insert(name, url);
            if (!result.sources.contains(name)) {
                result.sources.insert(name, url);
                result.kinds.insert(name, kind);
            }
        }
        result.candidates.insert(kind, sources);
    }
    return result;
}

void StillImageResolver::resolve()
{
    if (!queued) return;
    queued = false;
    active = true;
    const auto env = QProcessEnvironment::systemEnvironment();
    QPromise<Resolution> promise;
    promise.start();
    worker.setFuture(promise.future());
    QThreadPool::globalInstance()->start([promise = std::move(promise), env, steps = steps, stillPath = stillPath,
                                         imagePath = imagePath, names = connectors]() mutable {
        promise.addResult(resolveCandidates(env, steps, stillPath, imagePath, names));
        promise.finish();
    });
}

void StillImageResolver::publish()
{
    if (!queued && (steps.contains("still") || steps.contains("desktop") || steps.contains("image")))
        resolved = worker.result();
    active = false;
    resolve();
    emit changed();
}
}
