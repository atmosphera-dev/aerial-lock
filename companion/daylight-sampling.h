#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace Aerial {
enum class Daylight { Unknown, Night, Day, Mixed };
struct LumaPercentiles { int p50 = 0, p75 = 0; };

inline LumaPercentiles lumaPercentiles(const uint8_t *pixels, int width, int height, int stride, bool fullRange)
{
    std::array<int, 256> bins{};
    const int x = (width + 10) / 20, y = (height + 10) / 20;
    for (int row = y; row < height - y; ++row) {
        const auto *line = pixels + std::ptrdiff_t(row) * stride;
        for (int col = x; col < width - x; ++col) {
            const int luma = line[col];
            ++bins[fullRange ? luma : std::clamp(((luma - 16) * 255 + 109) / 219, 0, 255)];
        }
    }
    const int count = (width - 2 * x) * (height - 2 * y);
    const auto rank = [&bins](int remaining) {
        for (int i = 0; i < int(bins.size()); ++i) if ((remaining -= bins[i]) <= 0) return i;
        return 255;
    };
    return {rank((count + 1) / 2), rank((count * 3 + 3) / 4)};
}

inline Daylight frameVote(int p50, int p75)
{
    if (p50 <= 65 && p75 <= 107) return Daylight::Night;
    if (p50 >= 70 && p75 >= 105) return Daylight::Day;
    return Daylight::Mixed; // Neither vote.
}

inline Daylight clipDaylight(const std::array<Daylight, 5> &votes)
{
    if (std::count(votes.begin(), votes.end(), Daylight::Unknown)) return Daylight::Unknown;
    const auto nights = std::count(votes.begin(), votes.end(), Daylight::Night);
    const auto days = std::count(votes.begin(), votes.end(), Daylight::Day);
    if (nights >= 4 && days == 0) return Daylight::Night;
    if (days >= 4 && nights == 0) return Daylight::Day;
    return Daylight::Mixed;
}

struct DaylightSample { int64_t timestamp; LumaPercentiles luma; };

template<class SampleKeyframe, class WithinBudget>
Daylight sampleDaylight(int64_t start, int64_t duration, SampleKeyframe sampleKeyframe, WithinBudget withinBudget)
{
    if (duration <= 0 || start > std::numeric_limits<int64_t>::max() - duration) return Daylight::Unknown;
    constexpr std::array<int, 5> tenths{1, 3, 5, 7, 9};
    std::array<Daylight, tenths.size()> votes{};
    std::optional<int64_t> previous;
    for (std::size_t i = 0; i < tenths.size(); ++i) {
        if (!withinBudget()) return Daylight::Unknown;
        const auto offset = (duration / 10) * tenths[i] + (duration % 10) * tenths[i] / 10;
        const auto sample = sampleKeyframe(start + offset);
        if (!sample || !withinBudget() || sample->timestamp < start || sample->timestamp >= start + duration
            || (previous && sample->timestamp <= *previous)) return Daylight::Unknown;
        previous = sample->timestamp;
        votes[i] = frameVote(sample->luma.p50, sample->luma.p75);
    }
    return clipDaylight(votes);
}
}
