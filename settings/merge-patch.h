#pragma once
#include <QJsonObject>
#include <QJsonValue>

namespace Aerial::Settings {
inline bool mergePatchSatisfied(const QJsonValue &readback, const QJsonValue &patch)
{
    if (patch.isNull()) return readback.isUndefined();
    if (!patch.isObject()) return readback == patch;
    if (!readback.isObject()) return false;
    const auto expected = patch.toObject();
    const auto actual = readback.toObject();
    for (auto it = expected.constBegin(); it != expected.constEnd(); ++it)
        if (!mergePatchSatisfied(actual.value(it.key()), it.value())) return false;
    return true;
}
}
