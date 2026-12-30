#pragma once
#include "system-monitor-sleep.h"

namespace Aerial::IdleToolConfig {
QString identify(const IdleToolProcess &process);
int swayidle(const IdleToolProcess &process, bool onBattery);
int hypridle(const IdleToolProcess &process, bool onBattery);
int atmosphera(const IdleToolProcess &process, bool onBattery);
int legacyNoctalia(const IdleToolProcess &process, bool onBattery);
int noctalia(const IdleToolProcess &process, bool onBattery);
int dank(const IdleToolProcess &process, bool onBattery);
int caelestia(const IdleToolProcess &process, bool onBattery);
}
