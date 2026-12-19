#pragma once
#include <cstdint>
#include <vector>

namespace kairos {

// One power reading and when it was taken.
struct PowerSample {
    std::int64_t t_us = 0;  // time in microseconds, from a steady clock
    double watts = 0.0;
};

// How often the power value changed, from a series of fast readings.
struct UpdateStats {
    int updates = 0;       // number of changes seen
    double median_ms = 0;  // typical time between changes
    double min_ms = 0;
    double max_ms = 0;
    int merged = 0;        // changes so close to the previous one that they
                           // belong to the same update (a double write)
};

// Finds the moments the value changed and measures the time between them.
// A change that comes less than a tenth of the typical gap after the previous
// one is part of the same update (some drivers write two values in a row).
// The typical gap is the 75th percentile of all gaps, taken from the data.
// Needs at least 3 updates for a result; otherwise updates is the count and
// the times are 0.
UpdateStats analyze_updates(const std::vector<PowerSample>& samples);

}  // namespace kairos