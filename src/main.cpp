#include "kairos/nvml_gpu.hpp"
#include "kairos/shutdown.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <thread>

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

}  // namespace

int main(int argc, char** argv) {
    kairos::install_shutdown_handler();
    int exit_code = 0;

    try {
        kairos::NvmlGpu gpu;
        std::cout << "GPU: " << gpu.name() << "\n";
        std::cout << "max clock: " << gpu.max_clock_mhz() << " MHz\n";
        std::cout << "min clock: " << gpu.min_clock_mhz() << " MHz\n";

        for (int i = 0; i < 5; ++i) {
            std::cout << "power: " << gpu.power_watts() << " W\n";
            if (!sleep_unless_stopped(std::chrono::milliseconds(500))) break;
        }

        if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "--lock") == 0) {
            const int mhz = std::atoi(argv[2]);
            const int secs = (argc == 4) ? std::atoi(argv[3]) : 5;
            gpu.lock_clocks(mhz);
            std::cout << "locked to " << mhz << " MHz for " << secs << " s (Ctrl+C to stop)\n";
            if (sleep_unless_stopped(std::chrono::seconds(secs))) {
                gpu.reset_clocks();
                std::cout << "reset\n";
            } else {
                std::cout << "stop requested: resetting the clock\n";
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        exit_code = 1;
    }

    kairos::notify_cleanup_done();
    return exit_code;
}