#include <kairos/nvml_gpu.hpp>
#include <nvml.h>
#include <stdexcept>
#include <string>

namespace kairos {

namespace {

void check(nvmlReturn_t r, const char* what) {
    if(r != NVML_SUCCESS)
        throw std::runtime_error(std::string(what) + ": " + nvmlErrorString(r));
}
} //namespace

NvmlGpu::NvmlGpu(unsigned index) {
    check(nvmlInit_v2(), "nvmlInit");
    try {
        check(nvmlDeviceGetHandleByIndex_v2(index, &dev_), "nvmlDeviceGetHandleByIndex");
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

} //namespace kairos