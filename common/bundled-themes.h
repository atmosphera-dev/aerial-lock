#pragma once

#include <QDir>
#include <QStringList>

namespace Aerial {
inline const QStringList &bundledThemeIds()
{
    static const QStringList ids{"Macintosh.qml", "Windows7.qml", "MaterialYou.qml", "Enfield.qml", "Clockwork.qml",
                                 "Minimal.qml"};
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

inline bool validThemeFilename(const QString &name)
{
    return name.toUtf8().size() <= 255 && name.endsWith(".qml") && !name.contains("..")
        && !name.contains('/') && !name.contains('\\') && !name.contains(':') && !name.contains(QChar::Null);
}

inline QStringList userThemeNames(const QString &configDir)
{
    if (configDir.isEmpty()) return {};
    auto names = QDir(configDir + "/themes").entryList({"*.qml"}, QDir::Files | QDir::CaseSensitive, QDir::Name);
    names.removeIf([](const QString &name) { return !validThemeFilename(name); });
    return names;
}
}
