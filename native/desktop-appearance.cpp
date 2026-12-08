#include "desktop-appearance.h"

namespace Aerial {
void DesktopAppearance::start()
{
    if (portal) return;
    portal = std::make_unique<AppearancePortal>(QDBusConnection::sessionBus(), false);
    connect(portal.get(), &AppearancePortal::changed, this, &DesktopAppearance::changed);
    portal->start();
}
}
