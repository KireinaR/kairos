#include "kairos/common/error.hpp"

#include <cstdio>
#include <utility>

namespace kairos {

const std::vector<CodeInfo>& code_table() {
    static const std::vector<CodeInfo> table{
        {Code::UnknownCommand, false, "Unknown command"},
        {Code::ArgumentCount, false, "Wrong number of arguments for a command"},
        {Code::NotANumber, false, "A value is not a whole number"},
        {Code::OutOfRange, false, "A value is out of range"},
        {Code::ClockOutOfRange, false, "The clock is outside the lockable range of this GPU"},

        {Code::NvmlStart, false, "NVML could not start (no driver, or the driver is not running)"},
        {Code::NoGpu, false, "No GPU at this index"},
        {Code::GpuQuery, false, "Cannot read GPU information (name, clocks, power, energy)"},
        {Code::LockFailed, false, "Cannot lock the SM clock"},
        {Code::ResetFailed, false, "Cannot reset the SM clock"},
        {Code::ClockLimited, true, "The SM clock is lower than locked (power or temperature limit)"},

        {Code::Busy, false, "Another Kairos process controls this GPU"},
        {Code::OwnerLock, false, "Cannot create the owner lock"},
        {Code::StateWrite, false, "Cannot create or write the state folder or file"},
        {Code::StateUnsafe, false, "The state folder is not safe (a link, wrong owner, or writable by others)"},
        {Code::Recovered, true, "A stopped Kairos left the clock locked; Kairos reset it"},

        {Code::LoadCuda, false, "CUDA error in the GPU load"},
        {Code::LoadMemory, false, "Not enough free GPU memory for the GPU load"},
        {Code::NoEnergySource, false, "This energy source is not available on this GPU"},
        {Code::EnergyBackwards, false, "The energy counter went backwards (the driver restarted)"},
        {Code::WarmupUnstable, true, "The GPU temperature did not become stable during the warm-up"},
        {Code::ProcessStart, false, "Cannot start the program to measure (kairos bench run)"},
        {Code::BenchOutput, false, "Cannot read the results in the output of llama-bench"},
        {Code::GpuBusy, true, "Other work uses the GPU, so measurements can be wrong"},
        {Code::GpuTooBusy, false, "The GPU is too busy with other work to calibrate"},
        {Code::BenchFailed, false, "The benchmark program stopped with an error"},

        {Code::DecodeLockFailed, true, "The clock controller could not lock the decode clock"},
        {Code::ControlResetFailed, true, "The clock controller could not reset the clock"},

        {Code::Internal, false, "A bug in Kairos"},
    };
    return table;
}

std::string code_str(Code c) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "KRS-%03d", static_cast<int>(c));
    return buf;
}

const CodeInfo* code_info(Code c) {
    for (const auto& i : code_table())
        if (i.code == c) return &i;
    return nullptr;
}

Error::Error(Code code, const std::string& message, std::string cause, std::string fix)
    : std::runtime_error(message), code_(code), cause_(std::move(cause)), fix_(std::move(fix)) {}

}  // namespace kairos
