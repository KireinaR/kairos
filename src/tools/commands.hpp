#pragma once
// The commands of the kairos program, one function each, and the helpers
// that more than one command uses.
#include "cli.hpp"

#include "kairos/device/nvml_gpu.hpp"
#include "kairos/platform/owner_lock.hpp"
#include "kairos/platform/state_file.hpp"

#include <chrono>
#include <optional>

namespace kairos::tools {

// Read only: shows the GPU, clocks, power and the owner of the GPU.
int cmd_status(kairos::NvmlGpu& gpu);

// Lock the SM clock for a number of seconds, then reset it.
int cmd_lock(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner, const Args& a);

// Reset the SM clock to the driver default.
int cmd_reset(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner);

// How often each power source gives a new value.
int cmd_bench_sensor(kairos::NvmlGpu& gpu, const Args& a);

// The energy of a GPU load, from every energy source.
int cmd_bench_energy(kairos::NvmlGpu& gpu, const Args& a);

// The GPU energy and time of another program, from its start to its end.
int cmd_bench_run(kairos::NvmlGpu& gpu, const Args& a);

// Energy and time per launch at a range of locked clocks.
int cmd_bench_sweep(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner, const Args& a);

// The decode clock from real runs of llama-bench, saved as the calibration.
int cmd_calibrate(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner, const Args& a);

// --- Helpers for the commands

// Sleep in short steps, so a shutdown request is noticed quickly.
// Returns false if a shutdown was requested.
bool sleep_unless_stopped(std::chrono::milliseconds total);

// If a previous Kairos stopped without a reset, reset now and remove its record.
// Call only while this process owns the GPU.
void recover(kairos::NvmlGpu& gpu, const kairos::StateFile& state);

// Another Kairos process owns the GPU: stop with code KRS-301 (exit code 2).
[[noreturn]] void throw_busy(const kairos::OwnerLock& owner);

}  // namespace kairos::tools
