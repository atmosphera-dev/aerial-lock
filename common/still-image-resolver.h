#pragma once

#include "still-image.h"
#include <QFutureWatcher>
#include <QObject>
#include <QVariantMap>

namespace Aerial {
// One cached scenery snapshot for a lock episode (or the settings process).
class StillImageResolver : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap sources READ sources NOTIFY changed)
public:
    explicit StillImageResolver(QObject *parent = nullptr);
    QVariantMap sources() const { return resolved; }
    bool available() const { return !resolved.isEmpty(); }
    bool pending() const { return queued || active; }
    Q_INVOKABLE void refresh(const QString &mode, const QString &imagePath, const QStringList &connectors);
signals:
    void changed();
private:
    void resolve();
    void publish();
    QString mode, path;
    QStringList connectors;
    QVariantMap resolved;
    bool queued = false;
    bool active = false;
    QFutureWatcher<QVariantMap> worker;
};
}
