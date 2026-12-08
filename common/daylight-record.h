#pragma once

#include "content-snapshot.h"
#include "owned-directory.h"
#include <QJsonDocument>

namespace Aerial {
inline constexpr int daylightVersion = 1;

inline QString daylightFileName(const QString &key) { return key + QStringLiteral(".json"); }

inline bool classifiedDaylight(const QString &value)
{
    return value == QLatin1String("day") || value == QLatin1String("night") || value == QLatin1String("mixed");
}

inline QString readDaylight(const OwnedDirectory &directory, const QString &key)
{
    if (!contentKey(key)) return {};
    const auto record = QJsonDocument::fromJson(directory.read(daylightFileName(key), 256)).object();
    const auto value = record.value("class").toString();
    return record.value("version").toInt() == daylightVersion && classifiedDaylight(value) ? value : QString();
}
}
