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
    std::optional<double> peak_pct;   // the highest read: a video shows in short bursts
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
// The highest read is higher than the mean: an idle desktop reaches 3 % (window
// redraws), a video more. So the peak has its own limits.
constexpr double kPeakQuietMaxPct = 5.0;
constexpr double kPeakSomeMaxPct = 20.0;

// The level from the GPU use. Only if the GPU cannot give its use: Quiet if no
// other program is listed, else Some.
BusyLevel busy_level(const QuietReport& r);

// The level from the highest read (kPeak... limits), for measurements: a short
// burst counts.
BusyLevel peak_level(const QuietReport& r);

// After a program has used the GPU: NVML gives the use over its last sample
// period, so the reads stay high for a moment after the program ends. Checks
// for `window` again and again until the mean is Quiet, for at most `max_wait`.
// Returns the last check.
QuietReport wait_until_quiet(Gpu& gpu, const std::vector<long>& ignore,
                             std::chrono::milliseconds window, std::chrono::milliseconds max_wait);

// True if the level is Quiet.
bool is_quiet(const QuietReport& r);

// The programs as a short text, for example "llama-bench.exe and python.exe".
// Only compute (CUDA) programs are named: on Windows almost every program with
// a window is in the graphics list, so those names do not help. Without a
// compute program the text says that the work is graphics.
std::string describe_others(const QuietReport& r, std::size_t max_names = 3);

}  // namespace kairos
