#pragma once

#include <QObject>
#include <QDateTime>
#include <QVariantMap>

namespace Aerial {
class Formats : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    Q_INVOKABLE QVariantMap clockParts(const QDateTime &now, const QVariantMap &config) const;
};
}
