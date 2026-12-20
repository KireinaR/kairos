#include "commands.hpp"
#include "output.hpp"

#include "kairos/platform/shutdown.hpp"

#include <algorithm>
#include <thread>

namespace kairos::tools {


// Sleep in short steps, so a shutdown request is noticed quickly.
// Returns false if a shutdown was requested.
bool sleep_unless_stopped(std::chrono::milliseconds total) {
    const std::chrono::milliseconds step(100);
    for (std::chrono::milliseconds slept(0); slept < total; slept += step) {
        if (kairos::shutdown_requested()) return false;
        std::this_thread::sleep_for(std::min(step, total - slept));
    }
    return !kairos::shutdown_requested();
}

void recover(kairos::NvmlGpu& gpu, const kairos::StateFile& state) {
    if (const auto old = state.read()) {
        gpu.reset_clocks();
        state.remove();
        warn("lock", Code::Recovered, "reset a clock lock left by a stopped Kairos",
             "process " + std::to_string(old->pid) + " stopped with " + std::to_string(old->mhz) +
                 " MHz locked");
    }
}

[[noreturn]] void throw_busy(const kairos::OwnerLock& owner) {
    throw Error(Code::Busy, "another Kairos process controls this GPU", "owner lock " + owner.name(),
                "wait until it stops, or stop it with Ctrl+C");
}
}  // namespace kairos::tools
