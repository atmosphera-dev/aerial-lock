#pragma once

#include <QMap>
#include <QProcessEnvironment>
#include <QUrl>

namespace Aerial {
struct WallpaperSnapshot {
    QMap<QString, QUrl> outputs;
    QUrl defaultImage;

    QUrl forOutput(const QString &connector) const;
};

// All provider I/O is synchronous here; callers run it on a scenery worker.
WallpaperSnapshot desktopWallpaper(const QProcessEnvironment &environment, const QStringList &connectors);
QUrl localStillImage(const QString &path);
}
