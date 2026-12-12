#pragma once

#include "owned-directory.h"
#include "content-snapshot.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>

namespace Aerial {
inline constexpr qsizetype maximumStillBytes = 32 * 1024 * 1024;
inline constexpr int stillExtent = 3840;

struct StillRecord {
    QString path;
    double time = -1.;
};

inline QJsonObject stillIdentity(const struct stat &st)
{
    return {{"inode", qint64(st.st_ino)}, {"bytes", qint64(st.st_size)},
        {"seconds", qint64(st.st_mtim.tv_sec)}, {"nanoseconds", qint64(st.st_mtim.tv_nsec)}};
}

inline StillRecord readStill(const OwnedDirectory &directory, const QString &key)
{
    if (!contentKey(key)) return {};
    const auto name = key + ".jpg";
    const auto receipt = QJsonDocument::fromJson(directory.read(key + ".json", 512)).object();
    const double time = receipt.value("time").toDouble(-1.);
    struct stat st{};
    if (receipt.value("version").toInt() != 1 || !std::isfinite(time) || time < 0.
        || !directory.identity(name, st) || st.st_size <= 0 || st.st_size > maximumStillBytes
        || receipt.value("identity").toObject() != stillIdentity(st)) return {};
    return {directory.path() + '/' + name, time};
}
}
