#pragma once

#include <QDir>
#include <QStringList>

namespace Aerial {
inline const QStringList &bundledThemeIds()
{
    static const QStringList ids{"Macintosh.qml", "Windows7.qml", "MaterialYou.qml", "Enfield.qml", "Clockwork.qml"};
    return ids;
}

inline QStringList installedBundledThemes(const QString &bundleRoot)
{
    if (bundleRoot.isEmpty()) return {};
    const auto files = QDir(bundleRoot + "/Themes").entryList(bundledThemeIds(), QDir::Files | QDir::CaseSensitive);
    QStringList installed;
    for (const auto &id : bundledThemeIds()) if (files.contains(id)) installed << id;
    return installed;
}
}
