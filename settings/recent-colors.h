#pragma once
#include <QObject>
#include <QStringList>

namespace Aerial::Settings {
class RecentColors : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList colors READ colors NOTIFY changed)
public:
    explicit RecentColors(QString statePath, QObject *parent = nullptr);
    QStringList colors() const { return m_colors; }
    void record(const QString &hex);
    void retry();
signals:
    void changed();
private:
    const QString m_statePath;
    QStringList m_colors, m_pending;
};
}
