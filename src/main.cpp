#include "kairos/nvml_gpu.hpp"
#include "kairos/owner_lock.hpp"
#include "kairos/shutdown.hpp"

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

// One aligned "label   value" line.
void row(const std::string& label, const std::string& value) {
    std::cout << "  " << std::left << std::setw(12) << label << value << "\n";
}

}  // namespace

int main(int argc, char** argv) {
    kairos::install_shutdown_handler();
    int exit_code = 0;

    std::cout << "\nkairos " << KAIROS_VERSION << "\n"
              << std::string(44, '-') << "\n";

    try {
        std::optional<kairos::OwnerLock> owner;  // declared first, destroyed last
        kairos::NvmlGpu gpu;
        row("GPU", gpu.name());
        row("Bus ID", gpu.bus_id());
        row("SM clock", std::to_string(gpu.min_clock_mhz()) + " - " +
                            std::to_string(gpu.max_clock_mhz()) + " MHz");

        std::cout << std::fixed << std::setprecision(1);
        for (int i = 0; i < 5; ++i) {
            const char* label = (i == 0) ? "Power (W)" : "";
            std::cout << "  " << std::left << std::setw(12) << label
                      << std::right << std::setw(6) << gpu.power_watts() << "\n"
                      << std::flush;
            if (!sleep_unless_stopped(std::chrono::milliseconds(500))) break;
        }

        if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--lock") == 0) {
            const int mhz = std::atoi(argv[2]);
            const int secs = (argc == 4) ? std::atoi(argv[3]) : 5;
            std::cout << "\n";

            owner.emplace(gpu.bus_id());
            if (!owner->acquired()) {
                std::cerr << "  [busy]  another Kairos process controls this GPU\n"
                          << "          lock: " << owner->name() << "\n";
                exit_code = 2;
            } else {
                gpu.lock_clocks(mhz);
                row("Lock", std::to_string(mhz) + " MHz for " + std::to_string(secs) +
                                " s  (Ctrl+C to stop)");
                if (sleep_unless_stopped(std::chrono::seconds(secs))) {
                    gpu.reset_clocks();
                    row("Reset", "clock back to driver default");
                } else {
                    row("Stopped", "resetting the clock");
                }
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "  [error] " << e.what() << "\n";
        exit_code = 1;
    }

    std::cout << "\n";
    kairos::notify_cleanup_done();
    return exit_code;
}