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
    void dismiss();

signals:
    void changed();

private:
    void refresh();
    void watchPaths();
    ConfigPaths m_paths;
    QFileSystemWatcher m_watch;
    QJsonObject m_current;
    bool m_visible = false;
};

} // namespace Aerial::Settings
