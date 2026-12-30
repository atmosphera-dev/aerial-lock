#pragma once
#include <QProcessEnvironment>
#include <QString>

namespace Aerial {
struct SleepTarget {
    enum Kind { None, Niri, Hyprland, Sway };
    Kind kind;
    QString socketPath;
};

inline SleepTarget selectSleepTarget(const QProcessEnvironment &env)
{
    const auto niri = env.value(QStringLiteral("NIRI_SOCKET"));
    if (!niri.isEmpty()) return {SleepTarget::Niri, niri};
    if (!env.value(QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE")).isEmpty())
        return {SleepTarget::Hyprland, {}};
    if (!env.value(QStringLiteral("SWAYSOCK")).isEmpty()) return {SleepTarget::Sway, {}};
    return {SleepTarget::None, {}};
}
}
