#pragma once

#include <QList>
#include <algorithm>

namespace Aerial {
inline qsizetype posterFrameIndex(const QList<double> &lumas)
{
    const auto first = std::find_if(lumas.cbegin(), lumas.cend(), [](double luma) { return luma > 16; });
    return first == lumas.cend() ? 0 : first - lumas.cbegin();
}
}
