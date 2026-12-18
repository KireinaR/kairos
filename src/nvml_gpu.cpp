#include <kairos/nvml_gpu.hpp>
#include <nvml.h>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <vector>

namespace kairos {

namespace {

void check(nvmlReturn_t r, const char* what) {
    if(r != NVML_SUCCESS)
        throw std::runtime_error(std::string(what) + ": " + nvmlErrorString(r));
}

std::string query_bus_id(nvmlDevice_t dev) {
    nvmlPciInfo_t pci{};
    check(nvmlDeviceGetPciInfo(dev, &pci), "nvmlDeviceGetPciInfo");
    return pci.busId;
}

int query_max_mhz(nvmlDevice_t dev) {
    unsigned int mhz = 0;
    check(nvmlDeviceGetMaxClockInfo(dev, NVML_CLOCK_SM, &mhz), "nvmlDeviceGetMaxClockInfo");
    return static_cast<int>(mhz);
}

// Returns 0 if the GPU does not report its supported clocks.
int query_min_mhz(nvmlDevice_t dev) {
    std::vector<unsigned int> mem(64);
    unsigned int n = static_cast<unsigned int>(mem.size());
    nvmlReturn_t r = nvmlDeviceGetSupportedMemoryClocks(dev, &n, mem.data());
    if(r == NVML_ERROR_INSUFFICIENT_SIZE) {
        mem.resize(n);
        r = nvmlDeviceGetSupportedMemoryClocks(dev, &n, mem.data());
    }
    if(r == NVML_ERROR_NOT_SUPPORTED) return 0;
    check(r, "nvmlDeviceGetSupportedMemoryClocks");
    if(n == 0) return 0;
    mem.resize(n);
    const unsigned int top_mem = *std::max_element(mem.begin(), mem.end());

    std::vector<unsigned int> sm(512);
    n = static_cast<unsigned int>(sm.size());
    r = nvmlDeviceGetSupportedGraphicsClocks(dev, top_mem, &n, sm.data());
    if(r == NVML_ERROR_INSUFFICIENT_SIZE) {
        sm.resize(n);
        r = nvmlDeviceGetSupportedGraphicsClocks(dev, top_mem, &n, sm.data());
    }
    if(r == NVML_ERROR_NOT_SUPPORTED) return 0;
    check(r, "nvmlDeviceGetSupportedGraphicsClocks");
    if(n == 0) return 0;
    sm.resize(n);
    return static_cast<int>(*std::min_element(sm.begin(), sm.end()));
}

} //namespace

NvmlGpu::NvmlGpu(unsigned index) {
    check(nvmlInit_v2(), "nvmlInit");
    try {
        check(nvmlDeviceGetHandleByIndex_v2(index, &dev_), "nvmlDeviceGetHandleByIndex");
        bus_id_ = query_bus_id(dev_);
        max_mhz_ = query_max_mhz(dev_);
        min_mhz_ = query_min_mhz(dev_);
    } catch (...) {
        nvmlShutdown();
        throw;
    }
}

NvmlGpu::~NvmlGpu() {
    if(locked_) {
        try { reset_clocks(); } catch (...) {}
    }
    nvmlShutdown();
}

std::string NvmlGpu::name() {
    char buf[NVML_DEVICE_NAME_V2_BUFFER_SIZE];
    check(nvmlDeviceGetName(dev_, buf, sizeof(buf)), "nvmlDeviceGetName");
    return buf;
}

double NvmlGpu::power_watts() {
    unsigned int mw = 0;
    check(nvmlDeviceGetPowerUsage(dev_, &mw), "nvmlDeviceGetPowerUsage");
    return mw / 1000.0;
}

void NvmlGpu::lock_clocks(int mhz) {
    if(mhz <= 0) throw std::invalid_argument("lock_clocks: mhz must be positive");
    auto m = static_cast<unsigned>(mhz);
    check(nvmlDeviceSetGpuLockedClocks(dev_, m, m), "nvmlDeviceSetGpuLockedClocks");
    locked_ = true;
}

void NvmlGpu::reset_clocks() {
    check(nvmlDeviceResetGpuLockedClocks(dev_), "nvmlDeviceResetGpuLockedClocks");
    locked_ = false;
}

int NvmlGpu::max_clock_mhz() { return max_mhz_; }
int NvmlGpu::min_clock_mhz() { return min_mhz_; }
std::string NvmlGpu::bus_id() { return bus_id_; }

} //namespace kairos
