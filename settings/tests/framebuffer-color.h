#pragma once
#include <QColor>

namespace Aerial::Settings::Test {
inline bool framebufferColorEqual(const QColor &sample, const QColor &expected)
{
    // Readback is RGB8/ARGB8; round only the logical expectation, not the sample.
    return sample == QColor::fromRgba(expected.rgba());
}
}
