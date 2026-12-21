#pragma once

#include <optional>
#include <vector>

namespace kairos {

struct ClockRuns {
    int mhz = 0;
    std::vector<double> speed;  // tokens/s (or 1/time), one per run
    std::vector<double> joules; // energy, one per run
};

struct DecodeChoice {
    int mhz = 0;            // 0: no clock is good enough, keep the default
    double speed_pct = 0;   // vs the default, negative = slower
    double energy_pct = 0;  // vs the default, negative = less energy
};

// The first clocks to test: `count` clocks spread evenly from `low_frac` of the
// highest supported clock up to the highest, each one a supported clock.
std::vector<int> coarse_clocks(const std::vector<int>& supported, int count, double low_frac);

// After the coarse pass: up to `count` supported clocks strictly between the
// two tested clocks around the slowdown limit. Empty if there is no gap.
std::vector<int> refine_clocks(const std::vector<int>& supported, const std::vector<ClockRuns>& runs, double max_slowdown_pct, int count);

// The lowest-energy clock that is at most max_slowdown_pct slower than the
// default, and saves more energy than the run-to-run spread. runs must hold
// the default (mhz == 0).
std::optional<DecodeChoice> choose_decode(const std::vector<ClockRuns>& runs, double max_slowdown_pct);

} //namespace kairos