#include "kairos/nvml_gpu.hpp"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <thread>

int main(int argc, char** argv) {
    try {
        kairos::NvmlGpu gpu;
        std::cout << "GPU: " << gpu.name() << "\n";

        std::cout << "max clock: " << gpu.max_clock_mhz() << " MHz\n";
        std::cout << "min clock: " << gpu.min_clock_mhz() << " MHz\n";

        for(int i = 0; i < 5; i++) {
            std::cout << "power: " << gpu.power_watts() << "W\n";
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }

        if(argc == 3 && std::strcmp(argv[1], "--lock") == 0) {
            int mhz = std::atoi(argv[2]);
            gpu.lock_clocks(mhz);
            std::cout << "locked to " << mhz << "MHz for 5s\n";
            std::this_thread::sleep_for(std::chrono::seconds(5));
            gpu.reset_clocks();
            std::cout << "reset\n";
        }

    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    
    return 0;
}