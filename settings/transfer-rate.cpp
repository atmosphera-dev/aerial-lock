#include "transfer-rate.h"
#include <cmath>
#include <limits>

namespace Aerial::Settings {
TransferRate::TransferRate(std::function<qint64()> clock) : clock(std::move(clock)) { elapsed.start(); }
qint64 TransferRate::now() const { return clock ? clock() : elapsed.elapsed(); }

void TransferRate::sample(const QString &transferId, quint64 received)
{
    const auto at = now();
    if (transferId.isEmpty() || transferId != transfer || received < lastBytes || at < lastAt) {
        transfer = transferId;
        lastBytes = received;
        lastAt = at;
        estimate = 0;
    } else if (at > lastAt && received > lastBytes) {
        const auto instantaneous = double(received - lastBytes) * 1000.0 / double(at - lastAt);
        estimate = estimate > 0 ? 0.7 * estimate + 0.3 * instantaneous : instantaneous;
        lastBytes = received;
        lastAt = at;
    }
}

double TransferRate::rate() const { return now() - lastAt > 5000 ? 0 : estimate; }

std::optional<quint64> TransferRate::timeLeft(quint64 total) const
{
    if (transfer.isEmpty() || !total) return std::nullopt;
    if (lastBytes >= total) return 0;
    const auto current = rate();
    if (current <= 0) return std::nullopt;
    const long double seconds = std::ceil(static_cast<long double>(total - lastBytes) / current);
    return seconds >= std::numeric_limits<quint64>::max() ? std::numeric_limits<quint64>::max() : quint64(seconds);
}
}
