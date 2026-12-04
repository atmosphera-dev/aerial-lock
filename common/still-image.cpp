#include "still-image.h"

#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Aerial {
namespace {
bool openRegular(QFile &file)
{
    const int fd = ::open(QFile::encodeName(file.fileName()).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
    if (fd < 0) return false;
    struct stat info{};
    if (::fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && file.open(fd, QIODevice::ReadOnly, QFile::AutoCloseHandle))
        return true;
    ::close(fd);
    return false;
}

QJsonObject readObject(const QString &path)
{
    QFile file(path);
    constexpr qint64 limit = 4 * 1024 * 1024;
    if (!openRegular(file)) return {};
    const auto bytes = file.read(limit + 1);
    return bytes.size() <= limit ? QJsonDocument::fromJson(bytes).object() : QJsonObject{};
}

QString envOr(const QProcessEnvironment &env, const QString &key, const QString &fallback)
{
    const auto value = env.value(key);
    return value.isEmpty() ? fallback : value;
}

bool layeredBool(const QJsonObject &section, const QJsonObject &overrides, const QString &key, bool fallback)
{
    return overrides.value(key).toBool(section.value(key).toBool(fallback));
}

QString wallpaperSlot(const QJsonValue &entry, bool dark)
{
    if (entry.isString()) return entry.toString();
    const auto images = entry.toObject();
    const auto primary = images.value(dark ? "dark" : "light").toString();
    return primary.isEmpty() ? images.value(dark ? "light" : "dark").toString() : primary;
}

WallpaperSnapshot atmospheraWallpaper(const QProcessEnvironment &env, const QStringList &connectors)
{
    const auto home = envOr(env, "HOME", QDir::homePath());
    const auto cache = envOr(env, "ATMOSPHERA_CACHE_DIR", envOr(env, "XDG_CACHE_HOME", home + "/.cache") + "/atmosphera");
    const auto document = readObject(cache + "/wallpapers.json");
    if (document.isEmpty()) return {};

    const auto config = envOr(env, "ATMOSPHERA_CONFIG_DIR", envOr(env, "XDG_CONFIG_HOME", home + "/.config") + "/atmosphera");
    const auto legacy = readObject(envOr(env, "ATMOSPHERA_SETTINGS_FILE", config + "/settings.json"));
    const auto wallpaper = legacy.value("wallpaper").toObject();
    const auto wallpaperOverrides = readObject(config + "/settings/wallpaper.json");
    if (!layeredBool(wallpaper, wallpaperOverrides, "enabled", true)
        || layeredBool(wallpaper, wallpaperOverrides, "useSolidColor", false)) return {};
    const bool dark = layeredBool(legacy.value("colorSchemes").toObject(),
        readObject(config + "/settings/colorSchemes.json"), "darkMode", true);

    WallpaperSnapshot result;
    result.defaultImage = localStillImage(document.value("defaultWallpaper").toString());
    const auto entries = document.value("wallpapers").toObject();
    for (const auto &name : connectors) {
        const auto candidate = localStillImage(wallpaperSlot(entries.value(name), dark));
        if (!candidate.isEmpty()) result.outputs.insert(name, candidate);
    }
    return result;
}
}

QUrl localStillImage(const QString &path)
{
    if (!QDir::isAbsolutePath(path) || path.contains(QChar(0))) return {};
    QFile file(path);
    if (!openRegular(file)) return {};
    QImageReader reader(&file);
    // Raster files only; vector documents may refer to other resources.
    const auto format = reader.format();
    if (format.isEmpty() || format == "svg" || format == "svgz" || !reader.size().isValid()
        || (reader.supportsAnimation() && reader.imageCount() != 1)) return {};
    return QUrl::fromLocalFile(path);
}

QUrl WallpaperSnapshot::forOutput(const QString &connector) const
{
    return outputs.value(connector, defaultImage);
}

WallpaperSnapshot desktopWallpaper(const QProcessEnvironment &env, const QStringList &connectors)
{
    return atmospheraWallpaper(env, connectors);
}
}
