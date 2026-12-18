#pragma once
#include "kairos/gpu.hpp"

#include <stdexcept>
#include <vector>

namespace kairos {

class FakeGpu : public Gpu {
public:
    std::vector<int> calls;
    std::string scripted_bus_id = "00000000:01:00.0";
    double scripted_power = 30.0;
    bool fail_next_lock = false;
    int scripted_max_mhz = 2000;
    int scripted_min_mhz = 400;

    std::string name() override { return "FakeGpu"; }
    std::string bus_id() override { return scripted_bus_id; }

    double power_watts() override { return scripted_power; }
    int max_clock_mhz() override { return scripted_max_mhz; }
    int min_clock_mhz() override { return scripted_min_mhz; }

    void lock_clocks(int mhz) override {
        if(fail_next_lock) {
            fail_next_lock = false;
            throw std::runtime_error("NVML_ERROR_NO_PERMISSION (fake)");
        }
        calls.push_back(mhz);
    }

    void reset_clocks() override { calls.push_back(0); }
};

} //namespace kairos