#include "kairos/device/nvml_gpu.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"
#include <nvml.h>
#include <string>
#include <algorithm>
#include <vector>

namespace kairos {

namespace {

// What the user can do about an NVML error. Empty if there is nothing.
const char* fix_for(nvmlReturn_t r) {
    switch(r) {
#ifdef _WIN32
        case NVML_ERROR_NO_PERMISSION:     return "run the terminal as administrator";
#else
        case NVML_ERROR_NO_PERMISSION:     return "run with sudo";
#endif
        case NVML_ERROR_NOT_SUPPORTED:     return "this GPU or driver does not allow this operation";
        case NVML_ERROR_DRIVER_NOT_LOADED: return "start or reinstall the NVIDIA driver";
        case NVML_ERROR_LIBRARY_NOT_FOUND: return "install the NVIDIA driver (it contains NVML)";
        case NVML_ERROR_GPU_IS_LOST:       return "the GPU stopped responding: restart the computer";
        default:                           return "";
    }
}

// The name of an NVML code, for example NVML_ERROR_NO_PERMISSION. Names can be
// searched; nvmlErrorString() gives only a sentence.
std::string nvml_name(nvmlReturn_t r) {
    switch(r) {
        case NVML_ERROR_UNINITIALIZED:     return "NVML_ERROR_UNINITIALIZED";
        case NVML_ERROR_INVALID_ARGUMENT:  return "NVML_ERROR_INVALID_ARGUMENT";
        case NVML_ERROR_NOT_SUPPORTED:     return "NVML_ERROR_NOT_SUPPORTED";
        case NVML_ERROR_NO_PERMISSION:     return "NVML_ERROR_NO_PERMISSION";
        case NVML_ERROR_NOT_FOUND:         return "NVML_ERROR_NOT_FOUND";
        case NVML_ERROR_INSUFFICIENT_SIZE: return "NVML_ERROR_INSUFFICIENT_SIZE";
        case NVML_ERROR_DRIVER_NOT_LOADED: return "NVML_ERROR_DRIVER_NOT_LOADED";
        case NVML_ERROR_TIMEOUT:           return "NVML_ERROR_TIMEOUT";
        case NVML_ERROR_LIBRARY_NOT_FOUND: return "NVML_ERROR_LIBRARY_NOT_FOUND";
        case NVML_ERROR_GPU_IS_LOST:       return "NVML_ERROR_GPU_IS_LOST";
        case NVML_ERROR_UNKNOWN:           return "NVML_ERROR_UNKNOWN";
        default:                           return "NVML error " + std::to_string(static_cast<int>(r));
    }
}

// Throws a kairos::Error if r is not success.
//   code, message: what Kairos was doing (for example LockFailed, "cannot lock ...")
//   call:          the NVML function, for the cause line
void check(nvmlReturn_t r, Code code, const std::string& message, const char* call) {
    if(r == NVML_SUCCESS) return;
    throw Error(code, message,
                nvml_name(r) + " in " + call + " (" + nvmlErrorString(r) + ")",
                fix_for(r));
}

std::string query_bus_id(nvmlDevice_t dev) {
    nvmlPciInfo_t pci{};
    check(nvmlDeviceGetPciInfo(dev, &pci), Code::GpuQuery, "cannot read the PCI bus ID", "nvmlDeviceGetPciInfo");
    return pci.busId;
}

int query_max_mhz(nvmlDevice_t dev) {
    unsigned int mhz = 0;
    check(nvmlDeviceGetMaxClockInfo(dev, NVML_CLOCK_SM, &mhz), Code::GpuQuery,
          "cannot read the maximum SM clock", "nvmlDeviceGetMaxClockInfo");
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
    check(r, Code::GpuQuery, "cannot read the supported memory clocks",
          "nvmlDeviceGetSupportedMemoryClocks");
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
    check(r, Code::GpuQuery, "cannot read the supported SM clocks",
          "nvmlDeviceGetSupportedGraphicsClocks");
    sm.resize(n);

    std::vector<int> out(sm.begin(), sm.end());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

} //namespace

NvmlGpu::NvmlGpu(unsigned index) {
    check(nvmlInit_v2(), Code::NvmlStart, "cannot start NVML", "nvmlInit_v2");
    try {
        check(nvmlDeviceGetHandleByIndex_v2(index, &dev_), Code::NoGpu,
              "cannot open GPU " + std::to_string(index), "nvmlDeviceGetHandleByIndex_v2");
        bus_id_ = query_bus_id(dev_);
        max_mhz_ = query_max_mhz(dev_);
        supported_ = query_supported(dev_);
        min_mhz_ = supported_.empty() ? 0 : supported_.front();
        // Name, driver and NVML version, so every log line can be tied to the
        // GPU and driver that produced it. Not fatal if one is missing.
        char name[NVML_DEVICE_NAME_V2_BUFFER_SIZE] = "";
        char driver[NVML_SYSTEM_DRIVER_VERSION_BUFFER_SIZE] = "";
        char nvml[NVML_SYSTEM_NVML_VERSION_BUFFER_SIZE] = "";
        if (nvmlDeviceGetName(dev_, name, sizeof(name)) != NVML_SUCCESS) name[0] = '\0';
        if (nvmlSystemGetDriverVersion(driver, sizeof(driver)) != NVML_SUCCESS) driver[0] = '\0';
        if (nvmlSystemGetNVMLVersion(nvml, sizeof(nvml)) != NVML_SUCCESS) nvml[0] = '\0';
        log::info("gpu", "opened", {{"index", index}, {"name", name}, {"bus", bus_id_},
                                    {"driver", driver}, {"nvml", nvml}, {"min_mhz", min_mhz_},
                                    {"max_mhz", max_mhz_}, {"steps", supported_.size()}});
    } catch (...) {
        nvmlShutdown();  // main() logs and shows the error
        throw;
    }
}

NvmlGpu::~NvmlGpu() {
    if(locked_) {
        log::warn("gpu", "clock still locked at close, resetting");
        try {
            reset_clocks();
        } catch (const Error& e) {
            log::error("gpu", e.what(), {{"code", code_str(e.code())}, {"cause", e.cause()}});
        }
    }
    nvmlShutdown();
    log::debug("gpu", "closed");
}

std::string NvmlGpu::name() {
    char buf[NVML_DEVICE_NAME_V2_BUFFER_SIZE];
    check(nvmlDeviceGetName(dev_, buf, sizeof(buf)), Code::GpuQuery, "cannot read the GPU name",
          "nvmlDeviceGetName");
    return buf;
}

double NvmlGpu::power_watts() {
    unsigned int mw = 0;
    check(nvmlDeviceGetPowerUsage(dev_, &mw), Code::GpuQuery, "cannot read the GPU power",
          "nvmlDeviceGetPowerUsage");
    return mw / 1000.0;
}

std::optional<double> NvmlGpu::power_instant_watts() {
#ifdef NVML_FI_DEV_POWER_INSTANT
    nvmlFieldValue_t fv{};
    fv.fieldId = NVML_FI_DEV_POWER_INSTANT;
    const nvmlReturn_t r = nvmlDeviceGetFieldValues(dev_, 1, &fv);
    if (r == NVML_ERROR_NOT_SUPPORTED || fv.nvmlReturn == NVML_ERROR_NOT_SUPPORTED)
        return std::nullopt;
    check(r, Code::GpuQuery, "cannot read the instant power", "nvmlDeviceGetFieldValues");
    check(fv.nvmlReturn, Code::GpuQuery, "cannot read the instant power",
          "nvmlDeviceGetFieldValues(NVML_FI_DEV_POWER_INSTANT)");
    return fv.value.uiVal / 1000.0;  // milliwatts
#else
    return std::nullopt;  // nvml.h is too old to know this field
#endif
}

std::optional<std::uint64_t> NvmlGpu::energy_mj() {
    unsigned long long mj = 0;
    const nvmlReturn_t r = nvmlDeviceGetTotalEnergyConsumption(dev_, &mj);
    if (r == NVML_ERROR_NOT_SUPPORTED) return std::nullopt;
    check(r, Code::GpuQuery, "cannot read the energy counter", "nvmlDeviceGetTotalEnergyConsumption");
    return static_cast<std::uint64_t>(mj);
}

std::optional<int> NvmlGpu::temperature_c() {
    unsigned int t = 0;
    const nvmlReturn_t r = nvmlDeviceGetTemperature(dev_, NVML_TEMPERATURE_GPU, &t);
    if (r == NVML_ERROR_NOT_SUPPORTED) return std::nullopt;
    check(r, Code::GpuQuery, "cannot read the GPU temperature", "nvmlDeviceGetTemperature");
    return static_cast<int>(t);
}

namespace {

// One NVML process list. Returns false if NVML does not support it.
template <typename Fn>
bool add_processes(Fn list, nvmlDevice_t dev, bool graphics, std::vector<GpuProcess>& out) {
    std::vector<nvmlProcessInfo_t> infos(16);
    for (int tries = 0; tries < 4; ++tries) {
        unsigned int count = static_cast<unsigned int>(infos.size());
        const nvmlReturn_t r = list(dev, &count, infos.data());
        if (r == NVML_ERROR_INSUFFICIENT_SIZE) {
            infos.resize(count + 16);  // more programs started: try again
            continue;
        }
        if (r != NVML_SUCCESS) return false;
        for (unsigned int i = 0; i < count; ++i) {
            GpuProcess p;
            p.pid = static_cast<long>(infos[i].pid);
            p.graphics = graphics;
            char name[256] = {};
            if (nvmlSystemGetProcessName(infos[i].pid, name, sizeof(name)) == NVML_SUCCESS) {
                p.name = name;
                // Only the file name: "C:\...\chrome.exe" becomes "chrome.exe".
                const auto slash = p.name.find_last_of("/\\");
                if (slash != std::string::npos) p.name = p.name.substr(slash + 1);
            }
            out.push_back(std::move(p));
        }
        return true;
    }
    return false;
}

}  // namespace

std::optional<std::vector<GpuProcess>> NvmlGpu::processes() {
    std::vector<GpuProcess> out;
    const bool compute = add_processes(
        [](nvmlDevice_t d, unsigned int* n, nvmlProcessInfo_t* p) { return nvmlDeviceGetComputeRunningProcesses(d, n, p); },
        dev_, false, out);
    const bool graphics = add_processes(
        [](nvmlDevice_t d, unsigned int* n, nvmlProcessInfo_t* p) { return nvmlDeviceGetGraphicsRunningProcesses(d, n, p); },
        dev_, true, out);
    if (!compute && !graphics) return std::nullopt;
    return out;
}

std::optional<int> NvmlGpu::utilization_pct() {
    nvmlUtilization_t u{};
    if (nvmlDeviceGetUtilizationRates(dev_, &u) != NVML_SUCCESS) return std::nullopt;
    // The video engines have their own counters: video playback and video
    // calls use them, often with the main counter near 0 %.
    unsigned int busy = u.gpu, video = 0, period = 0;
    if (nvmlDeviceGetDecoderUtilization(dev_, &video, &period) == NVML_SUCCESS) busy = std::max(busy, video);
    if (nvmlDeviceGetEncoderUtilization(dev_, &video, &period) == NVML_SUCCESS) busy = std::max(busy, video);
    return static_cast<int>(busy);
}

int NvmlGpu::sm_clock_mhz() {
    unsigned int mhz = 0;
    check(nvmlDeviceGetClockInfo(dev_, NVML_CLOCK_SM, &mhz), Code::GpuQuery,
          "cannot read the SM clock", "nvmlDeviceGetClockInfo");
    return static_cast<int>(mhz);
}

void NvmlGpu::lock_clocks(int mhz) {
    if(mhz <= 0)
        throw Error(Code::Internal, "lock_clocks() called with " + std::to_string(mhz) + " MHz");
    auto m = static_cast<unsigned>(mhz);
    check(nvmlDeviceSetGpuLockedClocks(dev_, m, m), Code::LockFailed,
          "cannot lock the SM clock to " + std::to_string(mhz) + " MHz", "nvmlDeviceSetGpuLockedClocks");
    locked_ = true;
    log::info("gpu", "locked SM clock", {{"mhz", mhz}});
}

void NvmlGpu::reset_clocks() {
    check(nvmlDeviceResetGpuLockedClocks(dev_), Code::ResetFailed,
          "cannot reset the SM clock to the driver default", "nvmlDeviceResetGpuLockedClocks");
    locked_ = false;
    log::info("gpu", "reset SM clock to driver default");
}

int NvmlGpu::max_clock_mhz() { return max_mhz_; }
int NvmlGpu::min_clock_mhz() { return min_mhz_; }
std::vector<int> NvmlGpu::supported_clocks_mhz() { return supported_; }
std::string NvmlGpu::bus_id() { return bus_id_; }

std::string NvmlGpu::uuid() {
    char buf[NVML_DEVICE_UUID_V2_BUFFER_SIZE] = "";
    return nvmlDeviceGetUUID(dev_, buf, sizeof(buf)) == NVML_SUCCESS ? buf : "";
}

std::string NvmlGpu::driver_version() {
    char buf[NVML_SYSTEM_DRIVER_VERSION_BUFFER_SIZE] = "";
    return nvmlSystemGetDriverVersion(buf, sizeof(buf)) == NVML_SUCCESS ? buf : "";
}

std::string NvmlGpu::nvml_version() {
    char buf[NVML_SYSTEM_NVML_VERSION_BUFFER_SIZE] = "";
    return nvmlSystemGetNVMLVersion(buf, sizeof(buf)) == NVML_SUCCESS ? buf : "";
}

} //namespace kairos
