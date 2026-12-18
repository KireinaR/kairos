#include <kairos/nvml_gpu.hpp>
#include <nvml.h>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <vector>

namespace kairos {

namespace {

// Short advice for the errors that users can fix. Empty if there is none.
const char* hint(nvmlReturn_t r) {
    switch(r) {
#ifdef _WIN32
        case NVML_ERROR_NO_PERMISSION:     return "Run as administrator.";
#else
        case NVML_ERROR_NO_PERMISSION:     return "Run with sudo.";
#endif
        case NVML_ERROR_NOT_SUPPORTED:     return "This GPU or driver does not allow this operation.";
        case NVML_ERROR_DRIVER_NOT_LOADED: return "The NVIDIA driver is not running.";
        case NVML_ERROR_LIBRARY_NOT_FOUND: return "NVML not found. Install the NVIDIA driver.";
        case NVML_ERROR_INVALID_ARGUMENT:  return "Check the GPU index or the clock value.";
        case NVML_ERROR_GPU_IS_LOST:       return "The GPU stopped responding. Restart the computer.";
        default:                           return "";
    }
}

void check(nvmlReturn_t r, const char* what) {
    if(r == NVML_SUCCESS) return;
    std::string msg = std::string(what) + ": " + nvmlErrorString(r);
    const std::string h = hint(r);
    if(!h.empty()) msg += ". " + h;
    throw std::runtime_error(msg);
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
