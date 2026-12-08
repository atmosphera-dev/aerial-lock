#pragma once

#include <Qt>

namespace Aerial::Settings {
template<typename Window>
void requestWindowPresentation(Window &window, bool canRaise, bool activatesOnShow)
{
    window.setWindowStates(window.windowStates() & ~Qt::WindowMinimized);
    window.setVisible(true);
    if (canRaise) window.raise();
    if (!activatesOnShow) window.requestActivate();
}
}
