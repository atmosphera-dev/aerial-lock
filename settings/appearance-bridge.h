#pragma once
#include "../common/appearance-portal.h"
#include <QVariantMap>

class QQmlEngine;
namespace InterActive { class Appearance; }
namespace Aerial::Settings {
// The only application writer for this engine's IA singleton.
class AppearanceBridge : public QObject {
    Q_OBJECT
public:
    explicit AppearanceBridge(QQmlEngine &engine, QDBusConnection bus = QDBusConnection::sessionBus());
    QVariantMap input() const;
protected:
    bool eventFilter(QObject *, QEvent *event) override;
private:
    void publish();
    AppearancePortal portal;
    InterActive::Appearance *appearance;
};
}
