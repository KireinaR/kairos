#include "kairos/profiler/sensor.hpp"

#include <algorithm>
#include <cstddef>

namespace kairos {

namespace {

// Smallest, largest and middle value of a list. The list is sorted.
void summarize(std::vector<double>& v, UpdateStats& s) {
    std::sort(v.begin(), v.end());
    const std::size_t n = v.size();
    s.min_ms = v.front();
    s.max_ms = v.back();
    s.median_ms = (n % 2 == 1) ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

}  // namespace

UpdateStats analyze_updates(const std::vector<PowerSample>& samples) {
    UpdateStats stats;

    // 1. Find the moments the value changed.
    std::vector<std::int64_t> changes;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        if (samples[i].watts != samples[i - 1].watts) changes.push_back(samples[i].t_us);
    }

    // 2. The typical gap between changes: the 75th percentile. Double writes
    //    make very short gaps; as long as they are less than a quarter of all
    //    gaps, this stays at the real update period.
    std::vector<std::int64_t> kept;
    if (changes.size() >= 2) {
        std::vector<std::int64_t> raw;
        for (std::size_t i = 1; i < changes.size(); ++i) raw.push_back(changes[i] - changes[i - 1]);
        std::sort(raw.begin(), raw.end());
        const std::int64_t typical = raw[(raw.size() * 3) / 4];
        const std::int64_t min_gap = typical / 10;

        // 3. Keep a change only if it is far enough from the last kept one.
        kept.push_back(changes.front());
        for (std::size_t i = 1; i < changes.size(); ++i) {
            if (changes[i] - kept.back() >= min_gap) kept.push_back(changes[i]);
            else ++stats.merged;
        }
    } else {
        kept = changes;
    }

    stats.updates = static_cast<int>(kept.size());
    if (kept.size() < 3) return stats;  // too few to measure a period

    // 4. The time between each update and the next, in milliseconds.
    std::vector<double> gaps;
    for (std::size_t i = 1; i < kept.size(); ++i) gaps.push_back((kept[i] - kept[i - 1]) / 1000.0);
    summarize(gaps, stats);
    return stats;
}

}  // namespace kairos
