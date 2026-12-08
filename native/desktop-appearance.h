#pragma once
#include "../common/appearance-portal.h"
#include <memory>

namespace Aerial {
class DesktopAppearance : public QObject {
    Q_OBJECT
    Q_PROPERTY(uint scheme READ scheme NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
public:
    explicit DesktopAppearance(QObject *parent = nullptr) : QObject(parent) {}
    uint scheme() const { return portal ? portal->scheme() : 0; }
    bool ready() const { return portal && portal->schemeReady(); }
    Q_INVOKABLE void start();
signals:
    void changed();
private:
    std::unique_ptr<AppearancePortal> portal;
};
}
