#include "kairos/console.hpp"
#include "kairos/nvml_gpu.hpp"
#include "kairos/owner_lock.hpp"
#include "kairos/shutdown.hpp"
#include "kairos/state_file.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <exception>
#include <iomanip>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

#ifndef KAIROS_VERSION
#define KAIROS_VERSION "dev"
#endif

namespace {

namespace term = kairos::term;

// Exit codes.
constexpr int kOk = 0;
constexpr int kError = 1;
constexpr int kBusy = 2;
constexpr int kUsage = 64;  // BSD EX_USAGE: the command line is wrong

// ---------------------------------------------------------------------------
// Command line

enum class Command { Status, Lock, Reset, Help, Version };

struct Args {
    Command cmd = Command::Status;
    int mhz = 0;
    int secs = 5;
};

// A mistake in the command line. main() prints the usage text after it.
struct UsageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Reads a whole decimal number. "abc" or "900x" is an error, not a silent 0.
int parse_int(const std::string& text, const char* what) {
    char* end = nullptr;
    errno = 0;
    const long v = std::strtol(text.c_str(), &end, 10);
    if (text.empty() || *end != '\0' || errno == ERANGE || v < INT_MIN || v > INT_MAX)
        throw UsageError(std::string(what) + " must be a whole number, got \"" + text + "\"");
    return static_cast<int>(v);
}

// Reads the command line. Does not touch the GPU, so a typo fails fast.
Args parse_args(int argc, char** argv) {
    Args a;
    if (argc < 2) return a;  // no command: status
    const std::string cmd = argv[1];
    const int extra = argc - 2;

    if (cmd == "status") {
        if (extra != 0) throw UsageError("status takes no arguments");
        a.cmd = Command::Status;
    } else if (cmd == "lock") {
        if (extra < 1 || extra > 2) throw UsageError("lock needs <MHz> and an optional [seconds]");
        a.cmd = Command::Lock;
        a.mhz = parse_int(argv[2], "MHz");
        if (extra == 2) a.secs = parse_int(argv[3], "seconds");
        if (a.secs <= 0) throw UsageError("seconds must be more than 0");
    } else if (cmd == "reset") {
        if (extra != 0) throw UsageError("reset takes no arguments");
        a.cmd = Command::Reset;
    } else if (cmd == "help" || cmd == "-h" || cmd == "--help") {
        a.cmd = Command::Help;
    } else if (cmd == "version" || cmd == "--version") {
        a.cmd = Command::Version;
    } else {
        throw UsageError("unknown command \"" + cmd + "\"");
    }
    return a;
}

void print_usage(std::ostream& out) {
    out << "  " << term::bold() << "Usage" << term::reset() << "\n"
        << "    kairos [status]              GPU, clock limits, power, owner\n"
        << "    kairos lock <MHz> [seconds]  lock the SM clock (default 5 s)\n"
        << "    kairos reset                 reset the SM clock to the driver default\n"
        << "    kairos help                  show this text\n"
        << "    kairos version               show the version\n"
        << "\n"
        << "  " << term::dim() << "lock and reset need administrator rights." << term::reset()
        << "\n";
}

// ---------------------------------------------------------------------------
// Output

// Sleep in short steps, so a shutdown request is noticed quickly.
// Returns false if a shutdown was requested.
bool sleep_unless_stopped(std::chrono::milliseconds total) {
    const std::chrono::milliseconds step(100);
    for (std::chrono::milliseconds slept(0); slept < total; slept += step) {
        if (kairos::shutdown_requested()) return false;
        std::this_thread::sleep_for(std::min(step, total - slept));
    }
    return !kairos::shutdown_requested();
}

// One aligned "label   value" line. The value can have a colour.
void row(const std::string& label, const std::string& value, const char* colour = "") {
    std::cout << "  " << std::left << std::setw(12) << label << colour << value
              << term::reset() << "\n";
}

void print_header() {
    std::cout << "\n"
              << term::bold() << term::accent() << "kairos" << term::reset() << " "
              << term::dim() << KAIROS_VERSION << term::reset() << "\n"
              << term::dim() << std::string(44, '-') << term::reset() << "\n";
}

void print_gpu(kairos::NvmlGpu& gpu) {
    row("GPU", gpu.name(), term::bold());
    row("Bus ID", gpu.bus_id());
    row("SM clock", std::to_string(gpu.min_clock_mhz()) + " - " +
                        std::to_string(gpu.max_clock_mhz()) + " MHz");
}

void print_busy(const kairos::OwnerLock& owner) {
    std::cerr << "  " << term::yellow() << "[busy]" << term::reset()
              << "  another Kairos process controls this GPU\n"
              << "          " << term::dim() << "lock: " << owner.name() << term::reset()
              << "\n";
}

// ---------------------------------------------------------------------------
// Commands

// Read only: it does not change the clock and does not remove a state file.
int cmd_status(kairos::NvmlGpu& gpu) {
    print_gpu(gpu);

    // Five readings on one line, printed as they arrive, then the average.
    const int samples = 5;
    double sum = 0.0;
    int taken = 0;
    std::cout << std::fixed << std::setprecision(1) << "  " << std::left << std::setw(12)
              << "Power" << std::flush;
    for (int i = 0; i < samples; ++i) {
        const double w = gpu.power_watts();
        sum += w;
        ++taken;
        std::cout << std::right << std::setw(6) << w << std::flush;
        if (i + 1 < samples && !sleep_unless_stopped(std::chrono::milliseconds(500))) break;
    }
    std::cout << "  W   " << term::dim() << "avg " << (sum / taken) << " W, every 0.5 s"
              << term::reset() << "\n";

    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());

    // Try the owner lock for a moment to see if another Kairos runs.
    // The lock is released at the end of this function.
    kairos::OwnerLock probe(gpu.bus_id());
    if (!probe.acquired()) {
        // The owner writes its PID to the state file while the clock is locked.
        const auto rec = state.read();
        std::string who = "another Kairos process";
        if (rec) who += " (PID " + std::to_string(rec->pid) + ", " + std::to_string(rec->mhz) +
                        " MHz locked)";
        row("Owner", who, term::yellow());
        return kOk;
    }

    if (const auto old = state.read()) {
        row("Stale lock",
            "process " + std::to_string(old->pid) + " left " + std::to_string(old->mhz) +
                " MHz locked",
            term::yellow());
        row("", "Run \"kairos reset\" to reset the clock.", term::dim());
    }
    return kOk;
}

// If a previous Kairos stopped without a reset, reset now and remove its record.
// Call only while this process owns the GPU.
void recover(kairos::NvmlGpu& gpu, const kairos::StateFile& state) {
    if (const auto old = state.read()) {
        gpu.reset_clocks();
        state.remove();
        row("Recovered",
            "process " + std::to_string(old->pid) + " left " + std::to_string(old->mhz) +
                " MHz locked: reset",
            term::yellow());
    }
}

int cmd_lock(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner, const Args& a) {
    print_gpu(gpu);
    std::cout << "\n";

    // Check the value here, so a bad value gets a clear message and not a
    // general NVML error. A minimum of 0 means the GPU did not report it.
    const int lo = std::max(gpu.min_clock_mhz(), 1);
    const int hi = gpu.max_clock_mhz();
    if (a.mhz < lo || a.mhz > hi)
        throw std::invalid_argument(std::to_string(a.mhz) + " MHz is outside this GPU's range (" +
                                    std::to_string(lo) + " - " + std::to_string(hi) + " MHz)");

    owner.emplace(gpu.bus_id());
    if (!owner->acquired()) {
        print_busy(*owner);
        return kBusy;
    }

    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());
    recover(gpu, state);

    // Record first, then lock: a crash between the two leaves a record
    // without a lock, which is safe to recover.
    state.write({kairos::current_pid(), a.mhz});
    try {
        gpu.lock_clocks(a.mhz);
    } catch (...) {
        state.remove();
        throw;
    }

    row("Lock", std::to_string(a.mhz) + " MHz for " + std::to_string(a.secs) + " s",
        term::accent());
    row("", "Ctrl+C to stop. A lock set by another program is replaced.", term::dim());
    const bool finished = sleep_unless_stopped(std::chrono::seconds(a.secs));
    gpu.reset_clocks();
    state.remove();
    row(finished ? "Reset" : "Stopped", "clock back to driver default", term::green());
    return kOk;
}

int cmd_reset(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner) {
    print_gpu(gpu);
    std::cout << "\n";

    // Do not reset under a running Kairos: it would lock again at its next batch.
    owner.emplace(gpu.bus_id());
    if (!owner->acquired()) {
        print_busy(*owner);
        return kBusy;
    }

    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());
    if (const auto old = state.read())
        row("Stale lock", "process " + std::to_string(old->pid) + " left " +
                              std::to_string(old->mhz) + " MHz locked",
            term::yellow());

    gpu.reset_clocks();
    state.remove();
    row("Reset", "clock back to driver default", term::green());
    row("", "This also removes a lock set by another program.", term::dim());
    return kOk;
}

}  // namespace

int main(int argc, char** argv) {
    kairos::install_shutdown_handler();
    term::init();
    int exit_code = kOk;

    Args args;
    try {
        args = parse_args(argc, argv);
    } catch (const UsageError& e) {
        print_header();
        std::cerr << "  " << term::red() << "[error]" << term::reset() << " " << e.what()
                  << "\n\n";
        print_usage(std::cerr);
        std::cout << "\n";
        kairos::notify_cleanup_done();
        return kUsage;
    }

    print_header();

    if (args.cmd == Command::Help) {
        print_usage(std::cout);
    } else if (args.cmd == Command::Version) {
        // The header already shows the version.
    } else {
        try {
            std::optional<kairos::OwnerLock> owner;  // declared first, destroyed last
            kairos::NvmlGpu gpu;
            switch (args.cmd) {
                case Command::Status: exit_code = cmd_status(gpu); break;
                case Command::Lock:   exit_code = cmd_lock(gpu, owner, args); break;
                case Command::Reset:  exit_code = cmd_reset(gpu, owner); break;
                default: break;
            }
        } catch (const std::exception& e) {
            std::cerr << "  " << term::red() << "[error]" << term::reset() << " " << e.what()
                      << "\n";
            exit_code = kError;
        }
    }

    std::cout << "\n";
    kairos::notify_cleanup_done();
    return exit_code;
}
