#pragma once

#include <QJsonArray>
#include <QVariantMap>

namespace Aerial {
// Read-only scenery facts. This does not decode clips, fetch content, or
// select an episode. Resolved managed entries come from ContentSnapshot.
QVariantMap readPlayableVideos(const QJsonArray &sources, const QJsonArray &managed,
                               const QString &cacheRoot, const QString &home);
}
