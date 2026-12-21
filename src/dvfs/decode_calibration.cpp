#include "kairos/dvfs/decode_calibration.hpp"
#include "kairos/dvfs/clocks.hpp"

#include <algorithm>
#include <numeric>

namespace kairos {

namespace {

double mean(const std::vector<double>& v) {
    return v.empty() ? 0.0 : std::accumulate(v.begin(), v.end(), 0.0) / v.size();
}

// The difference between the highest and lowest run, in % of the mean.
double spread_pct(const std::vector<double>& v) {
    const double m = mean(v);
    if(v.size() < 2 || m <= 0) return 0.0;
    const auto [lo, hi] = std::minmax_element(v.begin(), v.end());
    return (*hi - *lo) / m * 100.0;
}

const ClockRuns* find_default(const std::vector<ClockRuns>& runs) {
    for (const auto& r : runs)
        if (r.mhz == 0 && !r.speed.empty() && !r.joules.empty()) return &r;
    return nullptr;
}

double speed_pct(const ClockRuns& r, const ClockRuns& base) {
    return (mean(r.speed) / mean(base.speed) - 1.0) * 100.0;
}

// Up to `count` supported clocks strictly between lo and hi, spread evenly.
std::vector<int> between(const std::vector<int>& supported, int lo, int hi, int count) {
    std::vector<int> gap;
    for (int c : supported)
        if (c > lo && c < hi) gap.push_back(c);
    if (static_cast<int>(gap.size()) <= count) return gap;
    std::vector<int> out;
    for (int i = 1; i <= count; ++i)  // evenly inside the gap, not at its ends
        out.push_back(gap[(gap.size() - 1) * i / (count + 1)]);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

} //namespace

std::vector<int> coarse_clocks(const std::vector<int>& supported, int count, double low_frac) {
    std::vector<int> out;
    if (supported.empty() || count <= 0) return out;
    const int hi = *std::max_element(supported.begin(), supported.end());
    const double lo = hi * low_frac;
    // The highest clock is left out: the default run already covers it.
    for (int i = 0; i < count; ++i) {
        const int target = static_cast<int>(lo + (hi - lo) * i / count);
        out.push_back(nearest_supported(target, supported));
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<int> refine_clocks(const std::vector<int>& supported, const std::vector<ClockRuns>& runs, double max_slowdown_pct, int count) {
    const ClockRuns* base = find_default(runs);
    if (!base || supported.empty()) return {};

    // The lowest clock that passed, and the highest clock below it that failed.
    int lowest_pass = *std::max_element(supported.begin(), supported.end()) + 1;  // the default
    for (const auto& r : runs)
        if (r.mhz > 0 && speed_pct(r, *base) >= -max_slowdown_pct) lowest_pass = std::min(lowest_pass, r.mhz);
    int highest_fail = 0;
    for (const auto& r : runs)
        if (r.mhz > 0 && r.mhz < lowest_pass && speed_pct(r, *base) < -max_slowdown_pct)
            highest_fail = std::max(highest_fail, r.mhz);

    if (highest_fail == 0) return {};  // every tested clock passed: nothing to refine
    return between(supported, highest_fail, lowest_pass, count);
}

std::optional<DecodeChoice> choose_decode(const std::vector<ClockRuns>& runs, double max_slowdown_pct) {
    const ClockRuns* base = find_default(runs);
    if (!base) return std::nullopt;

    const double base_j = mean(base->joules);
    DecodeChoice best;  // mhz 0: keep the default
    for (const auto& r : runs) {
        if (r.mhz <= 0 || r.speed.empty() || r.joules.empty()) continue;
        const double sp = speed_pct(r, *base);
        const double ep = (mean(r.joules) / base_j - 1.0) * 100.0;
        // A saving smaller than the noise of either clock is not a real saving.
        const double noise = std::max(spread_pct(base->joules), spread_pct(r.joules));
        if (sp < -max_slowdown_pct || -ep <= noise) continue;
        if (best.mhz == 0 || ep < best.energy_pct) best = {r.mhz, sp, ep};
    }
    return best;
}

} //namespace kairos