#pragma once
// The logic of "kairos bench sweep" that needs no GPU: which clocks to test,
// statistics of the runs, and the JSON result file.
#include "kairos/profiler/load.hpp"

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
};

// One clock and every run of it.
struct SweepPoint {
    int mhz = 0;  // 0: the driver default (no lock)
    std::vector<double> mj, us, watts, actual;  // per run: energy and time per launch
};

struct SweepKernel {
    LoadKind kind = LoadKind::Compute;
    int batch = 0;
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

// `steps` clocks spread evenly over the supported list (sorted low to high),
// lowest and highest included, no clock twice. Empty if the list is empty.
std::vector<int> sweep_clocks(const std::vector<int>& supported, int steps);

// Text for JSON: in quotes, with " \ and control characters escaped.
std::string json_quote(const std::string& v);

// Every run, as JSON. complete is false if the sweep was stopped early.
void write_sweep_json(std::ostream& out, const SweepInfo& info, const SweepSettings& settings,
                      const std::vector<SweepKernel>& kernels, bool complete);

}  // namespace kairos
