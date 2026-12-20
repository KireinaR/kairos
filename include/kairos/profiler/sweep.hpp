#pragma once
// The logic of "kairos bench sweep" that needs no GPU: which clocks to test,
// statistics of the runs, and the JSON result file.
#include "kairos/profiler/load.hpp"

#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace kairos {

// Fixed choices of the experiment (not properties of the GPU).
struct SweepSettings {
    int steps = 8;           // clocks, spread over the supported list
    int repeats = 3;         // runs of every clock, to see the spread
    int warmup_seconds = 1;  // after each clock change, before measuring
    int seconds = 3;         // measurement time of each run

    // Warm-up before the first run of each kernel: run the load until the
    // temperature rose by no more than stable_rise_c in the last
    // stable_window_s seconds, or for at most max_warmup_s seconds.
    double stable_rise_c = 1.0;
    int stable_window_s = 10;
    int max_warmup_s = 120;

    // The decode clock is the clock with the lowest energy per launch of the
    // memory kernel that is at most this much slower than the driver default.
    double max_decode_slowdown_pct = 5.0;

    // Start and stop each run at an energy counter update. Off: on the RTX
    // 3050 test laptop, aligned runs gave approximately 50 % more power than
    // instant power and the unaligned counter (results/kairos-sweep-20261220T163408Z.md).
    bool align_counter = false;
};

// One clock and every run of it.
struct SweepPoint {
    int mhz = 0;  // 0: the driver default (no lock)
    std::vector<double> mj, us, watts, actual;  // per run: energy and time per launch
    std::vector<double> temp;                   // per run: mean temperature (C); empty if unknown
    int unaligned = 0;  // runs where the energy counter could not be aligned
};

// The warm-up before the first run of one kernel.
struct Warmup {
    bool measured = false;  // false: the GPU has no temperature reading
    bool stable = false;    // false: max_warmup_s ended first
    int seconds = 0;
    int start_c = 0;
    int end_c = 0;
};

struct SweepKernel {
    LoadKind kind = LoadKind::Compute;
    int batch = 0;
    Warmup warmup;
    std::vector<SweepPoint> points;  // [0] is the driver default
};

// What the result file records about the test.
struct SweepInfo {
    std::string kairos_version, time;
    std::string gpu_name, gpu_uuid, bus_id, driver, nvml;
    std::string energy_source;
};

double mean_of(const std::vector<double>& v);

// (largest - smallest) / mean, in %: how much the runs of one clock differ.
double spread_of(const std::vector<double>& v);

// True if the temperature has become stable: there are more than window_s
// readings (one per second), and the last one is no more than max_rise_c
// higher than the one window_s seconds before it.
bool temperature_stable(const std::vector<int>& per_second, int window_s, double max_rise_c);

// `steps` clocks spread evenly over the supported list (sorted low to high),
// lowest and highest included, no clock twice. Empty if the list is empty.
std::vector<int> sweep_clocks(const std::vector<int>& supported, int steps);

// The decode clock that a memory-kernel sweep gives.
struct DecodeChoice {
    int mhz = 0;
    double energy_pct = 0.0;  // energy per launch vs the driver default
    double time_pct = 0.0;    // time per launch vs the driver default
};

// From the memory kernel of a sweep: the locked clock with the lowest mean
// energy per launch, among the clocks whose mean time per launch is at most
// max_slowdown_pct above the driver default. Empty if there is no default
// point, or if no clock uses less energy than the default within this limit.
std::optional<DecodeChoice> choose_decode_clock(const SweepKernel& memory, double max_slowdown_pct);

// Text for JSON: in quotes, with " \ and control characters escaped.
std::string json_quote(const std::string& v);

// Every run, as JSON. complete is false if the sweep was stopped early.
void write_sweep_json(std::ostream& out, const SweepInfo& info, const SweepSettings& settings,
                      const std::vector<SweepKernel>& kernels, bool complete);

}  // namespace kairos
