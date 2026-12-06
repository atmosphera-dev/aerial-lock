#pragma once

#include <QtGlobal>
#include <algorithm>
#include <cmath>

namespace Aerial {
// All timestamps come from the HTTP operation's monotonic clock. Fractional
// credit carries across timer ticks, but idle time can only buy a small burst.
class DownloadBudget {
public:
    static constexpr qint64 ChunkBytes = 64 * 1024;
    static constexpr qint64 BurstBytes = 2 * ChunkBytes;

    void setLimit(double mebibytesPerSecond, qint64 now)
    {
        refill(now);
        if (!bytesPerMs) credit = BurstBytes;
        bytesPerMs = mebibytesPerSecond * (1024 * 1024 / 1000.0);
    }

    int delayFor(qint64 bytes, qint64 now)
    {
        if (!bytesPerMs) return 0;
        refill(now);
        return int(std::ceil(std::max(0.0, bytes - credit) / bytesPerMs));
    }

    void consume(qint64 bytes)
    {
        if (bytesPerMs) credit -= bytes;
    }

private:
    void refill(qint64 now)
    {
        credit = std::min<double>(BurstBytes, credit + (now - lastTick) * bytesPerMs);
        lastTick = now;
    }

    double bytesPerMs = 0, credit = BurstBytes;
    qint64 lastTick = 0;
};
}
