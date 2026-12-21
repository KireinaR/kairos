#pragma once
#include "kairos/device/gpu.hpp"

typedef struct nvmlDevice_st* nvmlDevice_t;

namespace kairos {

class NvmlGpu : public Gpu {
public:
    explicit NvmlGpu(unsigned index = 0);
    ~NvmlGpu() override;

    NvmlGpu(const NvmlGpu&) = delete;
    NvmlGpu& operator=(const NvmlGpu&) = delete;

    std::string name() override;
    std::string bus_id() override;
    double power_watts() override;
    int sm_clock_mhz() override;
    std::optional<double> power_instant_watts() override;
    std::optional<std::uint64_t> energy_mj() override;
    std::optional<int> temperature_c() override;
    std::optional<std::vector<GpuProcess>> processes() override;
    std::optional<int> utilization_pct() override;
    void lock_clocks(int mhz) override;
    void reset_clocks() override;
    int max_clock_mhz() override;
    int min_clock_mhz() override;
    std::vector<int> supported_clocks_mhz() override;

    // For result files, so a result can be tied to one GPU and driver.
    // Empty if NVML cannot give the value.
    std::string uuid();
    std::string driver_version();
    std::string nvml_version();

private:
    nvmlDevice_t dev_ = nullptr;
    bool locked_ = false;
    int max_mhz_ = 0;
    int min_mhz_ = 0;
    std::vector<int> supported_;
    std::string bus_id_;
};

}
