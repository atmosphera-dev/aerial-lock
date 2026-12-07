#include "viewfinder-fonts.h"
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace Aerial::Settings {
void registerViewfinderFonts(const QString &bundle)
{
    const QDir fonts(bundle + "/Themes/fonts");
    QFile catalogue(fonts.filePath("catalog.json"));
    if (!catalogue.open(QIODevice::ReadOnly) || catalogue.size() > 32 * 1024) return;
    static QSet<QString> loaded;
    const auto entries = QJsonDocument::fromJson(catalogue.readAll()).array();
    for (const auto &value : entries) {
        const auto entry = value.toObject();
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
