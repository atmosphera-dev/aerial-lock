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
    Q_PROPERTY(QVariantMap kinds READ kinds NOTIFY changed)
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
public:
    explicit StillImageResolver(QObject *parent = nullptr);
    QVariantMap sources() const { return resolved.sources; }
    QVariantMap kinds() const { return resolved.kinds; }
    QVariantMap candidates() const { return resolved.candidates; }
    bool available() const { return !resolved.sources.isEmpty(); }
    bool pending() const { return queued || active; }
    Q_INVOKABLE void refresh(const QString &mode, const QString &imagePath, const QStringList &connectors);
    Q_INVOKABLE void refreshCandidates(const QStringList &steps, const QString &stillPath,
                                      const QString &imagePath, const QStringList &connectors);
signals:
    void changed();
private:
    struct Resolution {
        QVariantMap sources;
        QVariantMap kinds;
        QVariantMap candidates;  // kind -> output -> URL, including lower-priority choices
    };
    static Resolution resolveCandidates(const QProcessEnvironment &env, const QStringList &steps,
                                        const QString &stillPath, const QString &imagePath,
                                        const QStringList &names);
    void resolve();
    void publish();
    QStringList steps;
    QString stillPath, imagePath;
    QStringList connectors;
    Resolution resolved;
    bool queued = false;
    bool active = false;
    QFutureWatcher<Resolution> worker;
};
}
