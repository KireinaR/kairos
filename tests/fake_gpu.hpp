#pragma once
#include "kairos/device/gpu.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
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
    std::vector<int> scripted_supported;  // empty: the GPU does not report them
    std::optional<double> scripted_instant;          // empty: no instant power
    std::optional<std::uint64_t> scripted_energy_mj; // empty: no energy counter
    std::optional<int> scripted_temp_c;             // empty: no temperature
    // If > 0: the energy counter grows by energy_step_mj every energy_step_reads reads.
    int energy_step_reads = 0;
    std::uint64_t energy_step_mj = 0;
    int energy_reads = 0;
    int scripted_idle_mhz = 0;
    int scripted_sm_mhz = 0;
    std::optional<std::vector<GpuProcess>> scripted_processes;  // empty: not reported
    std::vector<int> scripted_utilization;  // one value per read, the last one repeats
    std::size_t utilization_reads = 0;

    std::string name() override { return "FakeGpu"; }
    std::string bus_id() override { return scripted_bus_id; }

    double power_watts() override { return scripted_power; }
    int max_clock_mhz() override { return scripted_max_mhz; }
    int min_clock_mhz() override { return scripted_min_mhz; }
    int sm_clock_mhz() override { return scripted_sm_mhz; }
    std::vector<int> supported_clocks_mhz() override { return scripted_supported; }
    std::optional<double> power_instant_watts() override { return scripted_instant; }
    std::optional<std::uint64_t> energy_mj() override {
        if (scripted_energy_mj && energy_step_reads > 0 && ++energy_reads % energy_step_reads == 0)
            *scripted_energy_mj += energy_step_mj;
        return scripted_energy_mj;
    }
    std::optional<int> temperature_c() override { return scripted_temp_c; }
    std::optional<std::vector<GpuProcess>> processes() override { return scripted_processes; }
    std::optional<int> utilization_pct() override {
        if (scripted_utilization.empty()) return std::nullopt;
        const std::size_t i = std::min(utilization_reads++, scripted_utilization.size() - 1);
        return scripted_utilization[i];
    }

    void lock_clocks(int mhz) override {
        if(fail_next_lock) {
            fail_next_lock = false;
            throw std::runtime_error("NVML_ERROR_NO_PERMISSION (fake)");
        }
        calls.push_back(mhz);
        scripted_sm_mhz = mhz;
    }

    void reset_clocks() override {
        calls.push_back(0); 
        scripted_sm_mhz = scripted_idle_mhz;
    }
};

} //namespace kairos