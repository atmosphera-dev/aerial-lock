#pragma once

#include <QVariantMap>

namespace Aerial::Settings {
class ClipsModel {
public:
    void sample(const QVariantList &clips);
    QVariantMap newest() const;
    QVariantMap newestBySource() const;
    QVariantMap readyBySource() const;
    QVariantMap byKey(const QString &key) const;
private:
    QVariantMap latest;
    QVariantMap perSource, counts, keys;
};
}
