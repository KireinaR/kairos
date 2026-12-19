#include "kairos/profiler/sensor.hpp"

#include <algorithm>
#include <cstddef>

namespace kairos {

UpdateStats analyze_updates(const std::vector<PowerSample>& samples) {
    UpdateStats stats;

    //finding the moment the value changed
    std::vector<std::int64_t> changes;
    for(std::size_t i = 1; i < samples.size(); ++i) {
        if(samples[i].watts != samples[i - 1].watts) {
            changes.push_back(samples[i].t_us);
        }
    }
    stats.updates = static_cast<int>(changes.size());
    if(changes.size() < 3) return stats; //too few to measure

    //time change between each change and the next (in ms)
    std::vector<double> gaps;
    for(std::size_t i = 1; i < changes.size(); ++i) {
        gaps.push_back((changes[i] - changes[i - 1]) / 1000.0);
    }

    //sort. then read: largest, smallest, middle
    std::sort(gaps.begin(), gaps.end());
    const std::size_t n = gaps.size();
    stats.min_ms = gaps.front();
    stats.max_ms = gaps.back();
    stats.median_ms = (n % 2 == 1) ? gaps[n / 2] : (gaps[n / 2 - 1] + gaps[n / 2]) / 2.0;

    return stats;
}

} //namespace kairos