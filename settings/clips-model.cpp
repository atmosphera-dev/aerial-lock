#include "clips-model.h"
#include <QUrl>
#include <algorithm>

namespace Aerial::Settings {
void ClipsModel::sample(const QVariantList &clips)
{
    latest.clear(); perSource.clear(); counts.clear(); keys.clear();
    auto sorted = clips;
    std::stable_sort(sorted.begin(), sorted.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("completedAt").toLongLong() > b.toMap().value("completedAt").toLongLong();
    });
    for (const auto &value : std::as_const(sorted)) {
        auto row = value.toMap();
        const auto key = row.value("key").toString(), source = row.value("sourceId").toString();
        if (key.isEmpty() || keys.contains(key)) continue;
        if (!row.value("posterPath").toString().isEmpty()) row["poster"] = "image://posters/" + key;
        keys[key] = row;
        if (latest.isEmpty()) latest = row;
        counts[source] = counts.value(source).toUInt() + 1;
        if (row.contains("poster") && !perSource.contains(source)) perSource[source] = row;
    }
}
QVariantMap ClipsModel::newest() const { return latest; }
QVariantMap ClipsModel::newestBySource() const { return perSource; }
QVariantMap ClipsModel::readyBySource() const { return counts; }
QVariantMap ClipsModel::byKey(const QString &key) const { return keys.value(key).toMap(); }
}
