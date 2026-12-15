#include "playable-videos.h"
#include "config-document.h"
#include "daylight-record.h"
#include "still-record.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSet>

namespace Aerial {
namespace {
QString expandHome(const QString &path, const QString &home)
{
    if (path == "~" || path == "$HOME") return home;
    if (path.startsWith("~/")) return home + path.mid(1);
    if (path.startsWith("$HOME/")) return home + path.mid(5);
    return path;
}

bool playable(const QFileInfo &file)
{
    return file.isAbsolute() && file.isFile() && file.isReadable() && file.size() > 0;
}

QVariantList localVideos(const QJsonObject &source, const QString &home)
{
    const auto path = expandHome(source.value("source").toString(), home);
    if (!QDir::isAbsolutePath(path)) return {};
    QFileInfoList files;
    if (source.value("type") == "file") files.append(QFileInfo(path));
    else files = QDir(path).entryInfoList({"*.mp4", "*.mkv", "*.webm", "*.mov"}, QDir::Files,
                                        QDir::Name | QDir::IgnoreCase);
    QVariantList rows;
    for (const auto &file : files) {
        if (!playable(file)) continue;
        rows.append(QVariantMap{{"path", file.filePath()}, {"matchText", file.completeBaseName()}, {"id", file.completeBaseName()},
            {"name", file.fileName()}, {"local", true}, {"sourceName", source.value("name").toString()}});
    }
    return rows;
}

QVariantList legacyVideos(const QJsonObject &source, const QString &base, const QSet<QString> &ownedIds)
{
    const auto name = source.value("safeName").toString();
    if (name.isEmpty() || name == "." || name == ".." || name.contains('/') || name.contains(QChar(0))) return {};
    const auto root = base + '/' + name;
    const auto manifest = QJsonDocument::fromJson(OwnedDirectory(root).read("entries.json", 8 * 1024 * 1024)).object();
    QHash<QString, QJsonObject> details;
    // Same existing catalogue projection; a manifest never supplies paths.
    for (const auto &item : manifest.value("assets").toArray()) {
        const auto asset = item.toObject();
        const auto id = asset.value("id").toString();
        if (!details.contains(id)) details.insert(id, asset);
    }
    QVariantList rows;
    const QDir videos(root + "/videos");
    for (const auto &file : videos.entryInfoList({"*.mp4"}, QDir::Files, QDir::Name | QDir::IgnoreCase)) {
        const auto stem = file.completeBaseName();
        if (!file.fileName().endsWith(".mp4") || ownedIds.contains(stem) || !playable(file)
            || !QFileInfo(file.filePath() + ".done").isFile()) continue;
        const auto asset = details.value(stem);
        const auto label = asset.value("accessibilityLabel").toString();
        const auto title = asset.value("title").toString();
        const auto scene = asset.value("scene").toString();
        rows.append(QVariantMap{{"path", file.filePath()}, {"matchText", label + ' ' + title + ' ' + scene}, {"cached", true},
            {"id", stem}, {"name", !label.isEmpty() ? label : !title.isEmpty() ? title : file.fileName()},
            {"secondaryName", title}, {"scene", scene}, {"timeOfDay", asset.value("timeOfDay").toString()},
            {"poi", source.value("type") == "community" ? asset.value("pointsOfInterest").toObject().toVariantMap() : QVariantMap{}},
            {"sourceName", source.value("name").toString()}});
    }
    return rows;
}

QVariantMap managedVideo(const QJsonObject &entry, const OwnedDirectory &daylight, const OwnedDirectory &stills)
{
    const auto key = entry.value("key").toString();
    const auto metadata = entry.value("metadata").toObject();
    const auto details = entry.value("details").toObject();
    const auto category = readDaylight(daylight, key);
    const auto still = readStill(stills, key);
    return {{"path", entry.value("path").toString()}, {"assetId", entry.value("assetId").toString()}, {"assetKey", key},
        {"matchText", metadata.value("accessibilityLabel").toString() + ' ' + metadata.value("title").toString() + ' ' + metadata.value("scene").toString()},
        {"name", details.value("name").toString()}, {"sourceName", entry.value("sourceName").toString()},
        {"completedAt", entry.value("completedAt").toInteger()}, {"cached", true},
        {"daylight", category.isEmpty() ? QStringLiteral("unknown") : category},
        {"stillPath", still.path}, {"stillTime", still.time}};
}
}

QVariantMap readPlayableVideos(const QJsonArray &sources, const QJsonArray &managed, const QString &cacheRoot, const QString &home)
{
    const auto base = QFileInfo(cacheRoot).absolutePath();
    const OwnedDirectory daylight(base + "/daylight"), stills(base + "/stills");
    QVariantMap result;
    for (const auto &value : sources) {
        const auto source = value.toObject();
        const auto id = source.value("id").toString();
        const auto type = source.value("type").toString();
        if (id.isEmpty() || !sourceEnabled(source)) continue;
        QVariantList rows;
        if (type == "file" || type == "folder") rows = localVideos(source, home);
        else if (type == "apple" || type == "community") {
            QSet<QString> ownedIds;
            for (const auto &item : managed) {
                const auto entry = item.toObject();
                if (entry.value("sourceId") != id) continue;
                ownedIds.insert(entry.value("assetId").toString());
                rows.append(managedVideo(entry, daylight, stills));
            }
            rows.append(legacyVideos(source, base, ownedIds));
        }
        if (!rows.isEmpty()) result.insert(id, rows);
    }
    return result;
}
}
