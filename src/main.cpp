#include "kairos/console.hpp"
#include "kairos/nvml_gpu.hpp"
#include "kairos/owner_lock.hpp"
#include "kairos/shutdown.hpp"
#include "kairos/state_file.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <thread>

#ifndef KAIROS_VERSION
#define KAIROS_VERSION "dev"
#endif

namespace {

namespace term = kairos::term;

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

// One aligned "label   value" line. The value can have a colour.
void row(const std::string& label, const std::string& value, const char* colour = "") {
    std::cout << "  " << std::left << std::setw(12) << label
              << colour << value << term::reset() << "\n";
}

}  // namespace

int main(int argc, char** argv) {
    kairos::install_shutdown_handler();
    term::init();
    int exit_code = 0;

    std::cout << "\n" << term::bold() << term::accent() << "kairos" << term::reset() << " "
              << term::dim() << KAIROS_VERSION << term::reset() << "\n"
              << term::dim() << std::string(44, '-') << term::reset() << "\n";

    try {
        std::optional<kairos::OwnerLock> owner;  // declared first, destroyed last
        kairos::NvmlGpu gpu;
        row("GPU", gpu.name(), term::bold());
        row("Bus ID", gpu.bus_id());
        row("SM clock", std::to_string(gpu.min_clock_mhz()) + " - " +
                            std::to_string(gpu.max_clock_mhz()) + " MHz");

        std::cout << std::fixed << std::setprecision(1);
        for (int i = 0; i < 5; ++i) {
            const char* label = (i == 0) ? "Power (W)" : "";
            std::cout << "  " << std::left << std::setw(12) << label
                      << std::right << std::setw(6) << gpu.power_watts()
                      << "\n"
                      << std::flush;
            if (!sleep_unless_stopped(std::chrono::milliseconds(500))) break;
        }

        if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--lock") == 0) {
            const int mhz = std::atoi(argv[2]);
            const int secs = (argc == 4) ? std::atoi(argv[3]) : 5;
            std::cout << "\n";

            owner.emplace(gpu.bus_id());
            if (!owner->acquired()) {
                std::cerr << "  " << term::yellow() << "[busy]" << term::reset()
                          << "  another Kairos process controls this GPU\n"
                          << "          " << term::dim() << "lock: " << owner->name()
                          << term::reset() << "\n";
                exit_code = 2;
            } else {
                kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());

                // A state file here means a previous Kairos stopped without a reset.
                if (const auto old = state.read()) {
                    gpu.reset_clocks();
                    state.remove();
                    row("Recovered",
                        "process " + std::to_string(old->pid) + " left " +
                            std::to_string(old->mhz) + " MHz locked: reset",
                        term::yellow());
                }

                // Record first, then lock: a crash between the two leaves a
                // record without a lock, which is safe to recover.
                state.write({kairos::current_pid(), mhz});
                try {
                    gpu.lock_clocks(mhz);
                } catch (...) {
                    state.remove();
                    throw;
                }

                row("Lock", std::to_string(mhz) + " MHz for " + std::to_string(secs) + " s",
                    term::accent());
                row("", "Ctrl+C to stop. A lock set by another program is replaced.",
                    term::dim());
                const bool finished = sleep_unless_stopped(std::chrono::seconds(secs));
                gpu.reset_clocks();
                state.remove();
                row(finished ? "Reset" : "Stopped", "clock back to driver default",
                    term::green());
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "  " << term::red() << "[error]" << term::reset() << " " << e.what()
                  << "\n";
        exit_code = 1;
    }

    std::cout << "\n";
    kairos::notify_cleanup_done();
    return exit_code;
}
