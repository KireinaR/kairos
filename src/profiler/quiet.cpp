#include "kairos/profiler/quiet.hpp"
#include "kairos/common/log.hpp"

#include <algorithm>
#include <thread>

namespace kairos {

QuietReport check_quiet(Gpu& gpu, const std::vector<long>& ignore, std::chrono::milliseconds window) {
    QuietReport r;
    if (const auto all = gpu.processes()) {
        r.listed = true;
        for (const auto& p : *all) {
            if (std::find(ignore.begin(), ignore.end(), p.pid) != ignore.end()) continue;
            // A program can be in both lists (compute and graphics): keep it once.
            const auto same = std::find_if(r.others.begin(), r.others.end(),
                                           [&](const GpuProcess& o) { return o.pid == p.pid; });
            if (same == r.others.end()) r.others.push_back(p);
            else if (!p.graphics) same->graphics = false;  // compute wins
        }
        std::stable_partition(r.others.begin(), r.others.end(),
                              [](const GpuProcess& p) { return !p.graphics; });
    }

    // NVML gives the use over its last sample period, so read it a few times.
    double sum = 0;
    int n = 0;
    const auto step = std::chrono::milliseconds(100);
    const auto end = std::chrono::steady_clock::now() + window;
    do {
        if (const auto u = gpu.utilization_pct()) {
            sum += *u;
            ++n;
            if (!r.peak_pct || *u > *r.peak_pct) r.peak_pct = *u;
        }
        if (window.count() > 0) std::this_thread::sleep_for(step);
    } while (std::chrono::steady_clock::now() < end);
    if (n > 0) r.busy_pct = sum / n;

    log::info("quiet", "checked", {{"listed", r.listed}, {"others", static_cast<long>(r.others.size())},
                                   {"busy_pct", r.busy_pct ? *r.busy_pct : -1.0}});
    return r;
}

BusyLevel busy_level(const QuietReport& r) {
    if (!r.busy_pct) return r.others.empty() ? BusyLevel::Quiet : BusyLevel::Some;
    if (*r.busy_pct <= kQuietMaxPct) return BusyLevel::Quiet;
    if (*r.busy_pct <= kSomeMaxPct) return BusyLevel::Some;
    return BusyLevel::High;
}

BusyLevel peak_level(const QuietReport& r) {
    if (!r.peak_pct) return r.others.empty() ? BusyLevel::Quiet : BusyLevel::Some;
    if (*r.peak_pct <= kPeakQuietMaxPct) return BusyLevel::Quiet;
    if (*r.peak_pct <= kPeakSomeMaxPct) return BusyLevel::Some;
    return BusyLevel::High;
}

QuietReport wait_until_quiet(Gpu& gpu, const std::vector<long>& ignore,
                             std::chrono::milliseconds window, std::chrono::milliseconds max_wait) {
    const auto end = std::chrono::steady_clock::now() + max_wait;
    for (;;) {
        auto r = check_quiet(gpu, ignore, window);
        if (busy_level(r) == BusyLevel::Quiet || std::chrono::steady_clock::now() >= end) return r;
    }
}

bool is_quiet(const QuietReport& r) { return busy_level(r) == BusyLevel::Quiet; }

std::string describe_others(const QuietReport& r, std::size_t max_names) {
    if (!r.listed) return "not listed by the driver";
    std::vector<const GpuProcess*> compute;
    for (const auto& p : r.others)
        if (!p.graphics) compute.push_back(&p);
    if (compute.empty())
        return r.others.empty() ? "no other program"
                                : "no CUDA program: graphics work (a window, a video or a game)";
    std::string out;
    const std::size_t shown = std::min(max_names, compute.size());
    for (std::size_t i = 0; i < shown; ++i) {
        if (i > 0) out += (i + 1 == shown && shown == compute.size()) ? " and " : ", ";
        const auto& p = *compute[i];
        out += p.name.empty() ? "PID " + std::to_string(p.pid) : p.name;
    }
    if (compute.size() > shown) out += " and " + std::to_string(compute.size() - shown) + " more";
    return out;
}

}  // namespace kairos
