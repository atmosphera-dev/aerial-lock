#pragma once

#include "common/config-document.h"
#include <QFileSystemWatcher>
#include <QJsonObject>

namespace Aerial::Settings {

class DecodeWarning : public QObject {
    Q_OBJECT
public:
    explicit DecodeWarning(ConfigPaths paths);
    bool visible() const { return m_visible; }
    QString error() const { return m_error; }
    void dismiss();

signals:
    void changed();

private:
    void refresh();
    void watchPaths();
    ConfigPaths m_paths;
    QFileSystemWatcher m_watch;
    QJsonObject m_current;
    QString m_error;
    bool m_visible = false;
};

} // namespace Aerial::Settings
