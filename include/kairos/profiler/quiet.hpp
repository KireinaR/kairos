#pragma once
// Checks that nothing else uses the GPU before a measurement. Other programs
// (a video call, a browser video) change the speed and energy that Kairos
// measures: on the RTX 3050 Laptop they made a slowdown look like -28 %
// instead of -18 %.
//
// The main test is how busy the GPU is. The list of programs is only for the
// message: on Windows the driver lists every program that opened the GPU,
// even when it does nothing (about 30 on a normal desktop).
#include "kairos/device/gpu.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace kairos {

struct QuietReport {
    bool listed = false;              // false: the driver does not list programs
    std::vector<GpuProcess> others;   // the programs other than Kairos, one per PID, compute first
    std::optional<double> busy_pct;   // the mean GPU use while nothing was measured
};

// Lists the other programs and reads the GPU use for `window`. `ignore` holds
// the PIDs that are not "other" (Kairos itself).
QuietReport check_quiet(Gpu& gpu, const std::vector<long>& ignore,
                        std::chrono::milliseconds window = std::chrono::milliseconds(1000));

// How busy the GPU is, in three levels. An idle desktop reads 0-1 %.
enum class BusyLevel {
    Quiet,  // at most kQuietMaxPct: measurements are good
    Some,   // up to kSomeMaxPct: measurements may be a little wrong
    High,   // above kSomeMaxPct: measurements are wrong
};
constexpr double kQuietMaxPct = 2.0;
constexpr double kSomeMaxPct = 10.0;

// The level from the GPU use. Only if the GPU cannot give its use: Quiet if no
// other program is listed, else Some.
BusyLevel busy_level(const QuietReport& r);

// True if the level is Quiet.
bool is_quiet(const QuietReport& r);

// The programs as a short text, for example "llama-bench.exe, chrome.exe and
// 28 more". Compute programs come first: they are the most likely cause.
std::string describe_others(const QuietReport& r, std::size_t max_names = 3);

}  // namespace kairos
