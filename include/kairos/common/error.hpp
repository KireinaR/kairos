#pragma once
#include <stdexcept>
#include <string>
#include <vector>

namespace kairos {

// Every error and warning that Kairos reports has a fixed code, for example
// KRS-204. A code never changes its meaning and is never used again for
// something else, so people can search for it. Groups:
//   1xx command line   2xx device (NVML)   3xx platform (owner lock, state)
//   4xx profiler       5xx dvfs            9xx internal (a bug in Kairos)
// The README lists every code; a unit test checks that it does.
enum class Code : int {
    UnknownCommand = 101,
    ArgumentCount = 102,
    NotANumber = 103,
    OutOfRange = 104,
    ClockOutOfRange = 105,

    NvmlStart = 201,
    NoGpu = 202,
    GpuQuery = 203,
    LockFailed = 204,
    ResetFailed = 205,
    ClockLimited = 206,  // warning

    Busy = 301,
    OwnerLock = 302,
    StateWrite = 303,
    StateUnsafe = 304,
    Recovered = 305,  // warning

    LoadCuda = 401,
    LoadMemory = 402,
    NoEnergySource = 403,
    EnergyBackwards = 404,
    WarmupUnstable = 405,  // warning
    ProcessStart = 406,
    BenchOutput = 407,
    GpuBusy = 408,  // warning
    GpuTooBusy = 409,
    BenchFailed = 410,

    DecodeLockFailed = 501,    // warning
    ControlResetFailed = 502,  // warning

    Internal = 901,
};

struct CodeInfo {
    Code code;
    bool warning;         // true: Kairos continues
    const char* meaning;  // one line, for the README and for logs
};

// All codes, sorted by number.
const std::vector<CodeInfo>& code_table();

// "KRS-204"
std::string code_str(Code c);

// The entry for a code, or nullptr if the code is not in the table.
const CodeInfo* code_info(Code c);

// An error with a code, what failed, why (cause) and what to do (fix).
// what() is the message: what Kairos was trying to do and that it failed.
class Error : public std::runtime_error {
public:
    Error(Code code, const std::string& message, std::string cause = {}, std::string fix = {});

    Code code() const { return code_; }
    const std::string& cause() const { return cause_; }
    const std::string& fix() const { return fix_; }

private:
    Code code_;
    std::string cause_;
    std::string fix_;
};

}  // namespace kairos
