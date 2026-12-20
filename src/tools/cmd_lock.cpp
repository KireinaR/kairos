#include "commands.hpp"
#include "output.hpp"

#include "kairos/dvfs/clocks.hpp"

#include <chrono>

namespace kairos::tools {

int cmd_lock(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner, const Args& a) {
    print_gpu(gpu);
    std::cout << "\n";

    // Check the value here, so a bad value gets a clear message and not a
    // general NVML error. A minimum of 0 means the GPU did not report it.
    const int lo = std::max(gpu.min_clock_mhz(), 1);
    const int hi = gpu.max_clock_mhz();
    if (a.mhz < lo || a.mhz > hi)
        throw Error(Code::ClockOutOfRange,
                    std::to_string(a.mhz) + " MHz is outside the lockable range of this GPU",
                    "the range is " + std::to_string(lo) + " - " + std::to_string(hi) + " MHz",
                    "use a clock from " + std::to_string(lo) + " to " + std::to_string(hi) + " MHz");

    // Use the nearest clock the GPU supports. Then a difference after the lock
    // means a real limit (power or temperature), not rounding.
    const int target = kairos::nearest_supported(a.mhz, gpu.supported_clocks_mhz());
    if (target != a.mhz)
        klog::info("lock", "rounded to the nearest supported clock",
                   {{"asked_mhz", a.mhz}, {"mhz", target}});

    owner.emplace(gpu.bus_id());
    if (!owner->acquired()) {
        throw_busy(*owner);
    }

    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());
    recover(gpu, state);

    // Record first, then lock: a crash between the two leaves a record
    // without a lock, which is safe to recover.
    state.write({kairos::current_pid(), target});
    try {
        gpu.lock_clocks(target);
    } catch (...) {
        state.remove();
        throw;
    }

    std::string lock_text = std::to_string(target) + " MHz for " + std::to_string(a.secs) + " s";
    if (target != a.mhz) lock_text += " (asked " + std::to_string(a.mhz) + ", nearest supported)";
    row("Lock", lock_text, term::accent());

    // The clock does not change at once. Read it until it reaches the
    // requested value, for at most 1 s.
    const auto t0 = std::chrono::steady_clock::now();
    int actual = gpu.sm_clock_mhz();
    while (actual != target && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(1)) {
        if (!sleep_unless_stopped(std::chrono::milliseconds(10))) break;
        actual = gpu.sm_clock_mhz();
    }
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0).count();

    if (actual == target) {
        klog::info("lock", "clock settled", {{"mhz", actual}, {"settle_ms", waited}});
        row("Actual", std::to_string(actual) + " MHz after " + std::to_string(waited) + " ms",
            term::green());
    } else {
        row("Actual", std::to_string(actual) + " MHz, not " + std::to_string(target),
            term::yellow());
        warn("lock", Code::ClockLimited,
             "the SM clock is " + std::to_string(actual) + " MHz, not " + std::to_string(target) +
                 " MHz",
             "the GPU limits the clock, most likely for power or temperature",
             "check the temperature and the power source");
    }

    row("", "Ctrl+C to stop. A lock set by another program is replaced.", term::dim());
    const bool finished = sleep_unless_stopped(std::chrono::seconds(a.secs));
    if (!finished) klog::info("lock", "stop requested");
    gpu.reset_clocks();
    state.remove();
    row(finished ? "Reset" : "Stopped", "clock back to driver default", term::green());
    return kOk;
}

int cmd_reset(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner) {
    print_gpu(gpu);
    std::cout << "\n";

    // Do not reset under a running Kairos: it would lock again at its next batch.
    owner.emplace(gpu.bus_id());
    if (!owner->acquired()) {
        throw_busy(*owner);
    }

    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());
    if (const auto old = state.read()) {
        warn("reset", Code::Recovered, "found a clock lock left by a stopped Kairos",
             "process " + std::to_string(old->pid) + " stopped with " + std::to_string(old->mhz) +
                 " MHz locked");
    }

    gpu.reset_clocks();
    state.remove();
    row("Reset", "clock back to driver default", term::green());
    row("", "This also removes a lock set by another program.", term::dim());
    return kOk;
}
}  // namespace kairos::tools
