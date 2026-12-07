#include "viewfinder-fonts.h"
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

namespace Aerial::Settings {
QVariantList readClockFontCatalogue(const QString &bundle)
{
    if (bundle.isEmpty()) return {};
    QFile file(bundle + "/Themes/fonts/catalog.json");
    if (!file.open(QIODevice::ReadOnly) || file.size() > 32 * 1024) return {};
    return QJsonDocument::fromJson(file.readAll()).array().toVariantList();
}

void registerViewfinderFonts(const QString &bundle)
{
    const QDir fonts(bundle + "/Themes/fonts");
    static QSet<QString> loaded;
    for (const auto &value : readClockFontCatalogue(bundle)) {
        const auto entry = value.toMap();
        const auto family = entry.value("family").toString();
        const auto file = entry.value("file").toString();
        QStringList paths;
        if (family == "Barlow Condensed" && file == "barlowcondensed/BarlowCondensed-Regular.ttf") {
            const QDir directory(fonts.filePath("barlowcondensed"));
            for (const auto &face : directory.entryList({"BarlowCondensed-*.ttf"}, QDir::Files))
                paths.append(directory.filePath(face));
        } else if (family == "IBM Plex Sans" && file == "ibmplexsans/IBMPlexSansVariable.ttf") {
            paths.append(fonts.filePath(file));
        }
        for (const auto &path : paths)
            if (!loaded.contains(path) && QFontDatabase::addApplicationFont(path) >= 0) loaded.insert(path);
    }
}
}
