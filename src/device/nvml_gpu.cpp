#include "kairos/device/nvml_gpu.hpp"
#include "kairos/common/log.hpp"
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

// SM clocks the GPU can lock to at its highest memory clock, sorted low to high.
// Empty if the GPU does not report its supported clocks.
std::vector<int> query_supported(nvmlDevice_t dev) {
    std::vector<unsigned int> mem(64);
    unsigned int n = static_cast<unsigned int>(mem.size());
    nvmlReturn_t r = nvmlDeviceGetSupportedMemoryClocks(dev, &n, mem.data());
    if(r == NVML_ERROR_INSUFFICIENT_SIZE) {
        mem.resize(n);
        r = nvmlDeviceGetSupportedMemoryClocks(dev, &n, mem.data());
    }
    if(r == NVML_ERROR_NOT_SUPPORTED) return {};
    check(r, "nvmlDeviceGetSupportedMemoryClocks");
    if(n == 0) return {};
    mem.resize(n);
    const unsigned int top_mem = *std::max_element(mem.begin(), mem.end());

    std::vector<unsigned int> sm(512);
    n = static_cast<unsigned int>(sm.size());
    r = nvmlDeviceGetSupportedGraphicsClocks(dev, top_mem, &n, sm.data());
    if(r == NVML_ERROR_INSUFFICIENT_SIZE) {
        sm.resize(n);
        r = nvmlDeviceGetSupportedGraphicsClocks(dev, top_mem, &n, sm.data());
    }
    if(r == NVML_ERROR_NOT_SUPPORTED) return {};
    check(r, "nvmlDeviceGetSupportedGraphicsClocks");
    sm.resize(n);

    std::vector<int> out(sm.begin(), sm.end());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

} //namespace

NvmlGpu::NvmlGpu(unsigned index) {
    check(nvmlInit_v2(), "nvmlInit");
    try {
        check(nvmlDeviceGetHandleByIndex_v2(index, &dev_), "nvmlDeviceGetHandleByIndex");
        bus_id_ = query_bus_id(dev_);
        max_mhz_ = query_max_mhz(dev_);
        supported_ = query_supported(dev_);
        min_mhz_ = supported_.empty() ? 0 : supported_.front();
        log::debug("gpu", "open index " + std::to_string(index) + ", bus " + bus_id_ +
                              ", SM " + std::to_string(min_mhz_) + "-" + std::to_string(max_mhz_) +
                              " MHz, " + std::to_string(supported_.size()) + " supported clocks");
    } catch (const std::exception& e) {
        log::error("gpu", std::string("open failed: ") + e.what());
        nvmlShutdown();
        throw;
    }
}

NvmlGpu::~NvmlGpu() {
    if(locked_) {
        log::warn("gpu", "clock still locked at close: reset");
        try { reset_clocks(); } catch (const std::exception& e) {
            log::error("gpu", std::string("reset at close failed: ") + e.what());
        }
    }
    nvmlShutdown();
    log::debug("gpu", "closed");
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

std::optional<double> NvmlGpu::power_instant_watts() {
#ifdef NVML_FI_DEV_POWER_INSTANT
    nvmlFieldValue_t fv{};
    fv.fieldId = NVML_FI_DEV_POWER_INSTANT;
    const nvmlReturn_t r = nvmlDeviceGetFieldValues(dev_, 1, &fv);
    if (r == NVML_ERROR_NOT_SUPPORTED || fv.nvmlReturn == NVML_ERROR_NOT_SUPPORTED)
        return std::nullopt;
    check(r, "nvmlDeviceGetFieldValues");
    check(fv.nvmlReturn, "NVML_FI_DEV_POWER_INSTANT");
    return fv.value.uiVal / 1000.0;  // milliwatts
#else
    return std::nullopt;  // nvml.h is too old to know this field
#endif
}

std::optional<std::uint64_t> NvmlGpu::energy_mj() {
    unsigned long long mj = 0;
    const nvmlReturn_t r = nvmlDeviceGetTotalEnergyConsumption(dev_, &mj);
    if (r == NVML_ERROR_NOT_SUPPORTED) return std::nullopt;
    check(r, "nvmlDeviceGetTotalEnergyConsumption");
    return static_cast<std::uint64_t>(mj);
}

int NvmlGpu::sm_clock_mhz() {
    unsigned int mhz = 0;
    check(nvmlDeviceGetClockInfo(dev_, NVML_CLOCK_SM, &mhz), "nvmlDeviceGetClockInfo");
    return static_cast<int>(mhz);
}

void NvmlGpu::lock_clocks(int mhz) {
    if(mhz <= 0) throw std::invalid_argument("lock_clocks: mhz must be positive");
    auto m = static_cast<unsigned>(mhz);
    try {
        check(nvmlDeviceSetGpuLockedClocks(dev_, m, m), "nvmlDeviceSetGpuLockedClocks");
    } catch (const std::exception& e) {
        log::error("gpu", "lock " + std::to_string(mhz) + " MHz failed: " + e.what());
        throw;
    }
    locked_ = true;
    log::info("gpu", "lock SM clock " + std::to_string(mhz) + " MHz");
}

void NvmlGpu::reset_clocks() {
    try {
        check(nvmlDeviceResetGpuLockedClocks(dev_), "nvmlDeviceResetGpuLockedClocks");
    } catch (const std::exception& e) {
        log::error("gpu", std::string("reset failed: ") + e.what());
        throw;
    }
    locked_ = false;
    log::info("gpu", "reset SM clock to driver default");
}

int NvmlGpu::max_clock_mhz() { return max_mhz_; }
int NvmlGpu::min_clock_mhz() { return min_mhz_; }
std::vector<int> NvmlGpu::supported_clocks_mhz() { return supported_; }
std::string NvmlGpu::bus_id() { return bus_id_; }

} //namespace kairos
