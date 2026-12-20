#include "kairos/dvfs/clocks.hpp"
#include "kairos/common/console.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"
#include "kairos/device/nvml_gpu.hpp"
#include "kairos/platform/owner_lock.hpp"
#include "kairos/platform/shutdown.hpp"
#include "kairos/platform/state_file.hpp"
#include "kairos/profiler/energy_meter.hpp"
#include "kairos/profiler/load.hpp"
#include "kairos/profiler/sensor.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef KAIROS_VERSION
#define KAIROS_VERSION "dev"
#endif

namespace {

namespace term = kairos::term;
namespace klog = kairos::log;
using kairos::Code;
using kairos::Error;

// Exit codes.
constexpr int kOk = 0;
constexpr int kError = 1;
constexpr int kBusy = 2;
constexpr int kUsage = 64;  // BSD EX_USAGE: the command line is wrong

// ---------------------------------------------------------------------------
// Command line

enum class Command { Status, Lock, Reset, BenchSensor, BenchEnergy, BenchSweep, Help, Version };

struct Args {
    Command cmd = Command::Status;
    int mhz = 0;
    int secs = 5;
    bool verbose = false;
    kairos::LoadKind load = kairos::LoadKind::Compute;
    bool both_loads = false;  // bench sweep: compute and memory
};

// The exit code for an error: 64 for the command line, 2 for "busy", else 1.
int exit_code_for(Code c) {
    const int n = static_cast<int>(c);
    if (n >= 100 && n < 200) return kUsage;
    if (c == Code::Busy) return kBusy;
    return kError;
}

// Reads a whole decimal number. "abc" or "900x" is an error, not a silent 0.
int parse_int(const std::string& text, const char* what) {
    char* end = nullptr;
    errno = 0;
    const long v = std::strtol(text.c_str(), &end, 10);
    if (text.empty() || *end != '\0' || errno == ERANGE || v < INT_MIN || v > INT_MAX)
        throw Error(Code::NotANumber, std::string(what) + " must be a whole number",
                    "got \"" + text + "\"");
    return static_cast<int>(v);
}

// Reads the command line. Does not touch the GPU, so a typo fails fast.
// -v / --verbose can be anywhere.
Args parse_args(int argc, char** argv) {
    Args a;
    std::vector<std::string> words;
    for (int i = 1; i < argc; ++i) {
        const std::string w = argv[i];
        if (w == "-v" || w == "--verbose") a.verbose = true;
        else words.push_back(w);
    }
    if (words.empty()) return a;  // no command: status

    const std::string& cmd = words[0];
    const std::size_t extra = words.size() - 1;

    if (cmd == "status") {
        if (extra != 0) throw Error(Code::ArgumentCount, "status takes no arguments");
        a.cmd = Command::Status;
    } else if (cmd == "lock") {
        if (extra < 1 || extra > 2)
            throw Error(Code::ArgumentCount, "lock needs <MHz> and an optional [seconds]");
        a.cmd = Command::Lock;
        a.mhz = parse_int(words[1], "MHz");
        if (extra == 2) a.secs = parse_int(words[2], "seconds");
        if (a.secs <= 0)
            throw Error(Code::OutOfRange, "seconds must be more than 0",
                        "got " + std::to_string(a.secs));
    } else if (cmd == "reset") {
        if (extra != 0) throw Error(Code::ArgumentCount, "reset takes no arguments");
        a.cmd = Command::Reset;
    } else if (cmd == "bench") {
        const std::string test = extra >= 1 ? words[1] : "";
        if (test == "sensor") {
            if (extra > 2)
                throw Error(Code::ArgumentCount, "bench sensor takes an optional [seconds]");
            a.cmd = Command::BenchSensor;
            if (extra == 2) a.secs = parse_int(words[2], "seconds");
        } else if (test == "energy") {
            // [seconds] and [compute|memory], in any order.
            if (extra > 3)
                throw Error(Code::ArgumentCount,
                            "bench energy takes an optional [seconds] and [compute|memory]");
            a.cmd = Command::BenchEnergy;
            for (std::size_t i = 2; i < words.size(); ++i) {
                if (words[i] == "compute") a.load = kairos::LoadKind::Compute;
                else if (words[i] == "memory") a.load = kairos::LoadKind::Memory;
                else a.secs = parse_int(words[i], "seconds");
            }
        } else if (test == "sweep") {
            // [compute|memory|both] and [seconds per step], in any order.
            if (extra > 3)
                throw Error(Code::ArgumentCount,
                            "bench sweep takes an optional [compute|memory|both] and [seconds]");
            a.cmd = Command::BenchSweep;
            a.secs = 3;
            a.both_loads = true;
            for (std::size_t i = 2; i < words.size(); ++i) {
                if (words[i] == "compute") { a.load = kairos::LoadKind::Compute; a.both_loads = false; }
                else if (words[i] == "memory") { a.load = kairos::LoadKind::Memory; a.both_loads = false; }
                else if (words[i] == "both") a.both_loads = true;
                else a.secs = parse_int(words[i], "seconds");
            }
        } else {
            throw Error(Code::UnknownCommand,
                        test.empty() ? "bench needs a test name" : "unknown bench test \"" + test + "\"",
                        "", "kairos bench sensor, energy or sweep");
        }
        if (a.secs <= 0)
            throw Error(Code::OutOfRange, "seconds must be more than 0",
                        "got " + std::to_string(a.secs));
    } else if (cmd == "help" || cmd == "-h" || cmd == "--help") {
        a.cmd = Command::Help;
    } else if (cmd == "version" || cmd == "--version") {
        a.cmd = Command::Version;
    } else {
        throw Error(Code::UnknownCommand, "unknown command \"" + cmd + "\"", "",
                    "run \"kairos help\" for the commands");
    }
    return a;
}

void print_usage(std::ostream& out) {
    const std::string lf = klog::file().empty() ? klog::default_path() : klog::file();
    out << "  " << term::bold() << "Usage" << term::reset() << "\n"
        << "    kairos [status]              GPU, clocks, power, owner\n"
        << "    kairos lock <MHz> [seconds]  lock the SM clock (default 5 s)\n"
        << "    kairos reset                 reset the SM clock to the driver default\n"
        << "    kairos bench sensor [secs]   how often the power sensor updates (default 5 s)\n"
        << "    kairos bench energy [secs] [compute|memory]\n"
        << "                                 GPU energy of a load, from every source\n"
        << "    kairos bench sweep [compute|memory|both] [secs]\n"
        << "                                 energy and time per launch at a range of\n"
        << "                                 locked clocks; saves a JSON file (default 3 s)\n"
        << "    kairos help                  show this text\n"
        << "    kairos version               show the version\n"
        << "\n"
        << "  " << term::bold() << "Options" << term::reset() << "\n"
        << "    -v, --verbose                show the log on the console (stderr)\n"
        << "\n"
        << "  " << term::dim() << "lock, reset and bench sweep need administrator rights.\n"
        << "  Log file: " << lf << term::reset() << "\n";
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
    row("SM range", std::to_string(gpu.min_clock_mhz()) + " - " +
                        std::to_string(gpu.max_clock_mhz()) + " MHz");
    row("SM clock", std::to_string(gpu.sm_clock_mhz()) + " MHz");
}

// An error or a warning, in this layout:
//
//   error[KRS-204]: cannot lock the SM clock to 900 MHz
//     cause: NVML_ERROR_NO_PERMISSION in nvmlDeviceSetGpuLockedClocks
//       fix: run the terminal as administrator
//
// Only the first word has a colour: red for an error, yellow for a warning.
// The message is bold. Cause and fix are plain and shown only if not empty.
void print_diag(bool warning, Code code, const std::string& message, const std::string& cause,
                const std::string& fix) {
    std::cout.flush();
    std::cerr << "  " << term::bold() << (warning ? term::yellow() : term::red())
              << (warning ? "warning" : "error") << "[" << kairos::code_str(code) << "]:"
              << term::reset() << " " << term::bold() << message << term::reset() << "\n";
    if (!cause.empty()) std::cerr << "    cause: " << cause << "\n";
    if (!fix.empty()) std::cerr << "      fix: " << fix << "\n";
}

void print_error(const Error& e) { print_diag(false, e.code(), e.what(), e.cause(), e.fix()); }

// A warning: shown and logged with its code. Kairos continues.
void warn(const char* comp, Code code, const std::string& message, const std::string& cause = "",
          const std::string& fix = "") {
    klog::warn(comp, message, {{"code", kairos::code_str(code)}, {"cause", cause}});
    print_diag(true, code, message, cause, fix);
}

// Another Kairos process owns the GPU: stop with code KRS-301 (exit code 2).
[[noreturn]] void throw_busy(const kairos::OwnerLock& owner) {
    throw Error(Code::Busy, "another Kairos process controls this GPU", "owner lock " + owner.name(),
                "wait until it stops, or stop it with Ctrl+C");
}

std::string fixed(double v, int decimals) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
    return buf;
}
std::string fixed1(double v) { return fixed(v, 1); }

// ---------------------------------------------------------------------------
// A box in the style of nvidia-smi. Its width comes from the content, so a
// long GPU name never breaks the frame.

struct Cell {
    std::string label;
    std::string value;
    const char* colour = "";
};

class Box {
public:
    void title(std::string left, std::string right) {
        title_left_ = std::move(left);
        title_right_ = std::move(right);
    }
    void pair(Cell a, Cell b) { lines_.push_back({Kind::Pair, std::move(a), std::move(b)}); }
    void span(Cell a) { lines_.push_back({Kind::Span, std::move(a), {}}); }
    void separator() { lines_.push_back({Kind::Sep, {}, {}}); }

    void print() const {
        // Label widths, per column.
        std::size_t la = 0, lb = 0;
        for (const auto& l : lines_) {
            if (l.kind == Kind::Sep) continue;
            la = std::max(la, l.a.label.size());
            if (l.kind == Kind::Pair) lb = std::max(lb, l.b.label.size());
        }
        // Column widths.
        std::size_t ca = 0, cb = 0, span_w = 0;
        for (const auto& l : lines_) {
            if (l.kind == Kind::Pair) {
                ca = std::max(ca, text_len(l.a, la));
                cb = std::max(cb, text_len(l.b, lb));
            } else if (l.kind == Kind::Span) {
                span_w = std::max(span_w, text_len(l.a, la));
            }
        }
        std::size_t inner = std::max({ca + 3 + cb, span_w,
                                      title_left_.size() + 2 + title_right_.size()});
        cb = inner - 3 - ca;  // the right column takes any extra width

        const std::string d = term::dim();
        const std::string r = term::reset();
        const std::string bar = "|";

        auto rule = [&](char c) {
            std::cout << "  " << d << '+' << std::string(inner + 2, c) << '+' << r << "\n";
        };

        rule('-');
        // Title: name in accent on the left, info on the right.
        const std::size_t gap = inner - title_left_.size() - title_right_.size();
        std::cout << "  " << d << bar << r << ' ' << term::bold() << term::accent() << title_left_
                  << r << std::string(gap, ' ') << d << title_right_ << r << ' ' << d << bar << r
                  << "\n";
        rule('=');

        for (const auto& l : lines_) {
            if (l.kind == Kind::Sep) {
                // Line up the column break with the "|" in the rows. A box with
                // no two-column rows has no column break.
                if (ca == 0)
                    std::cout << "  " << d << '|' << std::string(inner + 2, '-') << '|' << r << "\n";
                else
                    std::cout << "  " << d << '|' << std::string(ca + 2, '-') << '+'
                              << std::string(cb + 2, '-') << '|' << r << "\n";
                continue;
            }
            std::cout << "  " << d << bar << r << ' ';
            if (l.kind == Kind::Pair) {
                cell(l.a, la, ca);
                std::cout << ' ' << d << bar << r << ' ';
                cell(l.b, lb, cb);
            } else {
                cell(l.a, la, inner);
            }
            std::cout << ' ' << d << bar << r << "\n";
        }
        rule('-');
    }

private:
    enum class Kind { Pair, Span, Sep };
    struct Line {
        Kind kind;
        Cell a, b;
    };

    static std::size_t text_len(const Cell& c, std::size_t label_w) {
        return label_w + 2 + c.value.size();
    }
    static void cell(const Cell& c, std::size_t label_w, std::size_t width) {
        std::cout << std::left << std::setw(static_cast<int>(label_w)) << c.label << "  "
                  << c.colour << c.value << term::reset()
                  << std::string(width - text_len(c, label_w), ' ');
    }

    std::string title_left_, title_right_;
    std::vector<Line> lines_;
};

// ---------------------------------------------------------------------------
// Commands

// Read only: it does not change the clock and does not remove a state file.
int cmd_status(kairos::NvmlGpu& gpu) {
    const auto supported = gpu.supported_clocks_mhz();
    const double watts = gpu.power_watts();
    const int clock = gpu.sm_clock_mhz();

    Box box;
    box.title(std::string("kairos ") + KAIROS_VERSION, "GPU 0");
    box.pair({"Name", gpu.name(), term::bold()}, {"Bus ID", gpu.bus_id()});
    box.separator();
    box.pair({"SM clock", std::to_string(clock) + " MHz"},
             {"Lockable", std::to_string(gpu.min_clock_mhz()) + " - " +
                              std::to_string(gpu.max_clock_mhz()) + " MHz"});
    box.pair({"Power", fixed1(watts) + " W"},
             {"Steps", supported.empty() ? std::string("not reported")
                                         : std::to_string(supported.size()) + " clocks"});
    klog::info("status", "read", {{"sm_mhz", clock}, {"watts", watts}});

    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());

    // Try the owner lock for a moment to see if another Kairos runs.
    // The lock is released at the end of this function.
    kairos::OwnerLock probe(gpu.bus_id());
    if (!probe.acquired()) {
        // The owner writes its PID to the state file while the clock is locked.
        std::string who = "another Kairos process";
        if (const auto rec = state.read())
            who += " (PID " + std::to_string(rec->pid) + ", " + std::to_string(rec->mhz) +
                   " MHz locked)";
        box.separator();
        box.span({"Owner", who, term::yellow()});
        klog::info("status", "another Kairos owns the GPU", {{"owner", who}});
    } else if (const auto old = state.read()) {
        box.separator();
        box.span({"Stale lock",
                  "process " + std::to_string(old->pid) + " left " + std::to_string(old->mhz) +
                      " MHz locked",
                  term::yellow()});
        box.span({"", "Run \"kairos reset\" to reset the clock.", term::dim()});
        klog::warn("status", "a stopped Kairos left the clock locked",
                   {{"pid", old->pid}, {"mhz", old->mhz}});
    }

    std::cout << "\n";
    box.print();
    return kOk;
}

// If a previous Kairos stopped without a reset, reset now and remove its record.
// Call only while this process owns the GPU.
void recover(kairos::NvmlGpu& gpu, const kairos::StateFile& state) {
    if (const auto old = state.read()) {
        gpu.reset_clocks();
        state.remove();
        warn("lock", Code::Recovered, "reset a clock lock left by a stopped Kairos",
             "process " + std::to_string(old->pid) + " stopped with " + std::to_string(old->mhz) +
                 " MHz locked");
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
        throw Error(Code::ClockOutOfRange,
                    std::to_string(a.mhz) + " MHz is outside the lockable range of this GPU",
                    "the range is " + std::to_string(lo) + " - " + std::to_string(hi) + " MHz",
                    "use a clock from " + std::to_string(lo) + " to " + std::to_string(hi) + " MHz");

    // Use the nearest clock the GPU supports. Then a difference after the lock
    // means a real limit (power or temperature), not rounding.
    const int target = kairos::nearest_supported(a.mhz, gpu.supported_clocks_mhz());
    if (target != a.mhz)
        klog::info("lock", "rounded to the nearest supported clock",
                   {{"asked_mhz", a.mhz}, {"mhz", target}});

    owner.emplace(gpu.bus_id());
    if (!owner->acquired()) {
        throw_busy(*owner);
    }

    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());
    recover(gpu, state);

    // Record first, then lock: a crash between the two leaves a record
    // without a lock, which is safe to recover.
    state.write({kairos::current_pid(), target});
    try {
        gpu.lock_clocks(target);
    } catch (...) {
        state.remove();
        throw;
    }

    std::string lock_text = std::to_string(target) + " MHz for " + std::to_string(a.secs) + " s";
    if (target != a.mhz) lock_text += " (asked " + std::to_string(a.mhz) + ", nearest supported)";
    row("Lock", lock_text, term::accent());

    // The clock does not change at once. Read it until it reaches the
    // requested value, for at most 1 s.
    const auto t0 = std::chrono::steady_clock::now();
    int actual = gpu.sm_clock_mhz();
    while (actual != target && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(1)) {
        if (!sleep_unless_stopped(std::chrono::milliseconds(10))) break;
        actual = gpu.sm_clock_mhz();
    }
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0).count();

    if (actual == target) {
        klog::info("lock", "clock settled", {{"mhz", actual}, {"settle_ms", waited}});
        row("Actual", std::to_string(actual) + " MHz after " + std::to_string(waited) + " ms",
            term::green());
    } else {
        row("Actual", std::to_string(actual) + " MHz, not " + std::to_string(target),
            term::yellow());
        warn("lock", Code::ClockLimited,
             "the SM clock is " + std::to_string(actual) + " MHz, not " + std::to_string(target) +
                 " MHz",
             "the GPU limits the clock, most likely for power or temperature",
             "check the temperature and the power source");
    }

    row("", "Ctrl+C to stop. A lock set by another program is replaced.", term::dim());
    const bool finished = sleep_unless_stopped(std::chrono::seconds(a.secs));
    if (!finished) klog::info("lock", "stop requested");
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
        throw_busy(*owner);
    }

    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());
    if (const auto old = state.read()) {
        warn("reset", Code::Recovered, "found a clock lock left by a stopped Kairos",
             "process " + std::to_string(old->pid) + " stopped with " + std::to_string(old->mhz) +
                 " MHz locked");
    }

    gpu.reset_clocks();
    state.remove();
    row("Reset", "clock back to driver default", term::green());
    row("", "This also removes a lock set by another program.", term::dim());
    return kOk;
}

// One power source and the readings where its value changed.
struct Source {
    explicit Source(const char* n) : name(n) {}
    const char* name;
    bool supported = true;
    std::vector<kairos::PowerSample> changes;  // first reading + every change

    void add(std::int64_t t_us, double v) {
        if (changes.empty() || v != changes.back().watts) changes.push_back({t_us, v});
    }
};

// Runs a GPU load and reads every power source as fast as possible, to find
// how often each one gives a new value. Does not change the clock.
int cmd_bench_sensor(kairos::NvmlGpu& gpu, const Args& a) {
    row("GPU", gpu.name(), term::bold());
    row("Load", "compute, " + std::to_string(a.secs) + " s", term::accent());
    row("", "Reading the power sources as fast as possible. Ctrl+C to stop.", term::dim());
    std::cout << std::flush;

    // Which sources this GPU has. Asked once, before the load.
    Source average("Average"), instant("Instant"), energy("Energy");
    instant.supported = gpu.power_instant_watts().has_value();
    energy.supported = gpu.energy_mj().has_value();
    klog::info("bench", "sources", {{"average", true}, {"instant", instant.supported},
                                    {"energy_counter", energy.supported}});

    // Only changes are kept, so memory stays small even with millions of reads.
    std::uint64_t reads = 0;
    std::int64_t last_t = 0;
    std::uint64_t launches = 0;
    std::string load_error;
    {
        kairos::GpuLoad load(kairos::LoadKind::Compute);
        klog::info("bench", "sensor test started",
                   {{"load", "compute"}, {"seconds", a.secs}, {"batch", load.batch()}});

        // No sleep in this loop: on Windows, a short sleep can last ~15 ms,
        // which is longer than the gaps we want to measure.
        const auto t0 = std::chrono::steady_clock::now();
        const auto end = t0 + std::chrono::seconds(a.secs);
        while (!kairos::shutdown_requested() && std::chrono::steady_clock::now() < end) {
            const double w = gpu.power_watts();
            const auto wi = instant.supported ? gpu.power_instant_watts() : std::nullopt;
            const auto mj = energy.supported ? gpu.energy_mj() : std::nullopt;
            const auto t = std::chrono::duration_cast<std::chrono::microseconds>(
                               std::chrono::steady_clock::now() - t0).count();
            ++reads;
            last_t = t;
            average.add(t, w);
            if (wi) instant.add(t, *wi);
            if (mj) energy.add(t, static_cast<double>(*mj));
        }
        if (kairos::shutdown_requested()) klog::info("bench", "stop requested");
        load.stop();
        launches = load.launches();
        load_error = load.error();
    }  // the load frees its GPU memory here
    if (!load_error.empty())
        throw Error(Code::LoadCuda, "the GPU load stopped during the test", load_error);

    const double read_us = reads > 1 ? static_cast<double>(last_t) / (reads - 1) : 0.0;

    Box box;
    box.title("bench sensor", "GPU 0");
    box.pair({"Readings", std::to_string(reads)}, {"Every", fixed(read_us, 3) + " us"});
    box.span({"Launches", std::to_string(launches)});
    box.separator();
    for (Source* src : {&average, &instant, &energy}) {
        if (!src->supported) {
            box.span({src->name, "not supported on this GPU", term::dim()});
            continue;
        }
        const auto st = kairos::analyze_updates(src->changes);
        std::string text;
        const char* colour = term::green();
        if (st.updates < 3) {
            text = "fewer than 3 updates: not measured";
            colour = term::yellow();
        } else {
            text = fixed(st.median_ms, 1) + " ms  (" + fixed(st.min_ms, 1) + " - " +
                   fixed(st.max_ms, 1) + ", " + std::to_string(st.updates) + " updates";
            if (st.merged > 0) text += ", " + std::to_string(st.merged) + " double writes";
            text += ")";
        }
        box.span({src->name, text, colour});
        klog::info("bench", "sensor result",
                   {{"source", src->name}, {"updates", st.updates}, {"median_ms", st.median_ms},
                    {"min_ms", st.min_ms}, {"max_ms", st.max_ms}, {"double_writes", st.merged}});
    }
    std::cout << "\n";
    box.print();
    return kOk;
}

const char* load_name(kairos::LoadKind k) {
    return k == kairos::LoadKind::Compute ? "compute" : "memory";
}

// Runs a GPU load and measures its energy with every source this GPU has, at
// the same time. If the sources agree, the meter can be trusted on this GPU.
// Does not change the clock.
int cmd_bench_energy(kairos::NvmlGpu& gpu, const Args& a) {
    using kairos::EnergyMeter;
    using kairos::EnergySource;

    row("GPU", gpu.name(), term::bold());
    row("Load", std::string(load_name(a.load)) + ", " + std::to_string(a.secs) + " s", term::accent());
    row("", "Measuring with every energy source. Ctrl+C to stop.", term::dim());
    std::cout << std::flush;

    // One meter for each source this GPU has, best first.
    std::vector<EnergyMeter> meters;
    if (gpu.energy_mj()) meters.emplace_back(gpu, EnergySource::Counter);
    if (gpu.power_instant_watts()) meters.emplace_back(gpu, EnergySource::Instant);
    meters.emplace_back(gpu, EnergySource::Average);

    std::vector<kairos::EnergyResult> results;
    std::uint64_t launches = 0;
    int batch = 1;
    std::string load_error;
    {
        kairos::GpuLoad load(a.load);
        klog::info("bench", "energy test started",
                   {{"load", load_name(a.load)}, {"seconds", a.secs}, {"batch", load.batch()},
                    {"sources", meters.size()}});
        for (auto& m : meters) m.start();

        // The power sources update every few hundred ms, so a reading every
        // 10 ms is more than enough, and leaves the CPU free.
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(a.secs);
        while (std::chrono::steady_clock::now() < end) {
            if (!sleep_unless_stopped(std::chrono::milliseconds(10))) break;
            for (auto& m : meters) m.sample();
        }
        if (kairos::shutdown_requested()) klog::info("bench", "stop requested");

        for (auto& m : meters) results.push_back(m.stop());
        launches = load.launches();  // the work done during the measurement
        batch = load.batch();
        load.stop();
        load_error = load.error();
    }
    if (!load_error.empty())
        throw Error(Code::LoadCuda, "the GPU load stopped during the test", load_error);

    const auto& best = results.front();
    Box box;
    box.title("bench energy", "GPU 0");
    box.pair({"Load", std::string(load_name(a.load)) + ", batch " + std::to_string(batch)},
             {"Time", fixed(best.seconds, 2) + " s"});
    box.pair({"Launches", std::to_string(launches)},
             {"Per launch", launches > 0 ? fixed(best.joules * 1000.0 / launches, 3) + " mJ" : "-"});
    box.separator();
    for (const auto& r : results) {
        std::string text = fixed(r.joules, 2) + " J  " + fixed(r.watts, 2) + " W";
        const char* colour = "";
        if (&r == &best) {
            text += "  (reference)";
            colour = term::green();
        } else if (best.joules > 0.0) {
            const double diff = (r.joules - best.joules) / best.joules * 100.0;
            text += "  " + std::string(diff >= 0 ? "+" : "") + fixed(diff, 1) + " %";
        }
        if (r.samples > 0) text += ", " + std::to_string(r.samples) + " readings";
        const char* label = r.source == EnergySource::Counter   ? "Counter"
                            : r.source == EnergySource::Instant ? "Instant"
                                                                : "Average";
        box.span({label, text, colour});
        klog::info("bench", "energy result",
                   {{"source", kairos::source_name(r.source)}, {"joules", r.joules},
                    {"seconds", r.seconds}, {"watts", r.watts}, {"samples", r.samples},
                    {"launches", launches}});
    }
    std::cout << "\n";
    box.print();
    return kOk;
}

// ---------------------------------------------------------------------------
// bench sweep: energy and time per launch at a range of locked clocks

// Fixed choices of the experiment (not properties of the GPU):
constexpr int kSweepSteps = 8;  // clocks, spread over the supported list
constexpr int kRepeats = 3;     // runs of every clock, to see the spread
constexpr int kWarmupSeconds = 1;  // after each clock change, before measuring

// One clock and every run of it.
struct SweepPoint {
    int mhz = 0;  // 0: the driver default (no lock)
    std::vector<double> mj, us, watts, actual;  // per run: energy and time per launch
};

struct SweepKernel {
    kairos::LoadKind kind;
    int batch = 0;
    std::vector<SweepPoint> points;  // [0] is the driver default
};

double mean_of(const std::vector<double>& v) {
    double s = 0;
    for (double x : v) s += x;
    return v.empty() ? 0.0 : s / v.size();
}

// (largest - smallest) / mean, in %: how much the runs of one clock differ.
double spread_of(const std::vector<double>& v) {
    if (v.size() < 2) return 0.0;
    const auto [lo, hi] = std::minmax_element(v.begin(), v.end());
    const double m = mean_of(v);
    return m > 0 ? (*hi - *lo) / m * 100.0 : 0.0;
}

// kSweepSteps clocks spread evenly over the supported list, low to high.
std::vector<int> sweep_clocks(const std::vector<int>& supported) {
    std::vector<int> out;
    const std::size_t n = supported.size();
    for (int i = 0; i < kSweepSteps; ++i) {
        const int c = supported[(n - 1) * static_cast<std::size_t>(i) / (kSweepSteps - 1)];
        if (out.empty() || out.back() != c) out.push_back(c);
    }
    return out;
}

// Text for JSON: in quotes, with " \ and control characters escaped.
std::string json_str(const std::string& v) {
    std::string out = "\"";
    for (char c : v) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) out += ' ';
        else out += c;
    }
    return out + '"';
}

std::string json_list(const std::vector<double>& v) {
    std::string out = "[";
    for (std::size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + fixed(v[i], 4);
    return out + "]";
}

// Measures one kernel at every clock, kRepeats times. Odd runs go from high to
// low, even runs from low to high: if the GPU slowly gets hotter, that affects
// all clocks the same way, not only the last ones.
// Returns false if Ctrl+C stopped it. Throws on an error.
bool sweep_kernel(kairos::NvmlGpu& gpu, const kairos::StateFile& state,
                  kairos::EnergySource source, int secs, SweepKernel& k, int& done, int total) {
    kairos::GpuLoad load(k.kind);
    k.batch = load.batch();
    klog::info("sweep", "kernel started", {{"load", load_name(k.kind)}, {"batch", k.batch}});

    for (int rep = 0; rep < kRepeats; ++rep) {
        for (std::size_t j = 0; j < k.points.size(); ++j) {
            SweepPoint& p = k.points[rep % 2 == 0 ? j : k.points.size() - 1 - j];

            // Change the clock. Record first, then lock (as in "kairos lock").
            if (p.mhz == 0) {
                gpu.reset_clocks();
                state.remove();
            } else {
                state.write({kairos::current_pid(), p.mhz});
                gpu.lock_clocks(p.mhz);
            }

            ++done;
            std::cout << "\r  [" << std::right << std::setw(3) << done << "/" << total << "] "
                      << std::left << std::setw(8) << load_name(k.kind) << std::right
                      << std::setw(8) << (p.mhz ? std::to_string(p.mhz) + " MHz" : "default")
                      << "   run " << rep + 1 << "/" << kRepeats << "   " << std::flush;

            if (!sleep_unless_stopped(std::chrono::seconds(kWarmupSeconds))) return false;

            // Measure: energy, launches and the real clock, over secs seconds.
            kairos::EnergyMeter meter(gpu, source);
            double clock_sum = 0;
            int clock_n = 0;
            const std::uint64_t l0 = load.launches();
            meter.start();
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(secs);
            bool stopped = false;
            while (std::chrono::steady_clock::now() < end) {
                if (!sleep_unless_stopped(std::chrono::milliseconds(10))) { stopped = true; break; }
                meter.sample();
                clock_sum += gpu.sm_clock_mhz();
                ++clock_n;
            }
            const auto r = meter.stop();
            const std::uint64_t launches = load.launches() - l0;
            if (stopped) return false;
            if (launches == 0) {
                load.stop();
                throw Error(Code::LoadCuda, "the GPU load stopped during the sweep",
                            load.error().empty() ? "no launches finished" : load.error());
            }

            const double mj = r.joules * 1000.0 / launches;
            const double us = r.seconds * 1e6 / launches;
            const double actual = clock_n ? clock_sum / clock_n : 0.0;
            p.mj.push_back(mj);
            p.us.push_back(us);
            p.watts.push_back(r.watts);
            p.actual.push_back(actual);
            klog::info("sweep", "run", {{"load", load_name(k.kind)}, {"mhz", p.mhz}, {"run", rep + 1},
                                        {"actual_mhz", actual}, {"mj_per_launch", mj},
                                        {"us_per_launch", us}, {"watts", r.watts},
                                        {"launches", launches}});
        }
    }
    load.stop();
    if (!load.error().empty())
        throw Error(Code::LoadCuda, "the GPU load stopped during the sweep", load.error());
    return true;
}

// A table for one kernel, with every clock compared to the driver default.
void print_sweep(const SweepKernel& k) {
    const SweepPoint& def = k.points.front();
    const double def_mj = mean_of(def.mj), def_us = mean_of(def.us);

    Box box;
    box.title(std::string("bench sweep: ") + load_name(k.kind), "GPU 0");
    char head[160];
    std::snprintf(head, sizeof(head), "%8s  %12s  %12s  %7s  %9s  %9s", "Actual", "Time/launch",
                  "Energy/launch", "Spread", "Energy", "Time");
    box.span({"Clock", head, term::bold()});
    box.separator();

    const SweepPoint* best = nullptr;
    for (const auto& p : k.points) {
        if (p.mj.empty()) continue;
        const double mj = mean_of(p.mj), us = mean_of(p.us);
        char line[160];
        if (&p == &def || def_mj <= 0) {
            std::snprintf(line, sizeof(line), "%4.0f MHz  %9.1f us  %10.3f mJ  %6.1f%%  %9s  %9s",
                          mean_of(p.actual), us, mj, spread_of(p.mj), "-", "-");
        } else {
            std::snprintf(line, sizeof(line), "%4.0f MHz  %9.1f us  %10.3f mJ  %6.1f%%  %+8.1f%%  %+8.1f%%",
                          mean_of(p.actual), us, mj, spread_of(p.mj),
                          (mj - def_mj) / def_mj * 100.0, (us - def_us) / def_us * 100.0);
        }
        box.span({p.mhz ? std::to_string(p.mhz) + " MHz" : "default", line,
                  &p == &def ? term::dim() : ""});
        if (!best || mj < mean_of(best->mj)) best = &p;
    }
    if (best && best != &def && def_mj > 0) {
        const double mj = mean_of(best->mj), us = mean_of(best->us);
        box.separator();
        box.span({"Lowest", std::to_string(best->mhz) + " MHz: " + fixed((mj - def_mj) / def_mj * 100.0, 1) +
                                " % energy, " + fixed((us - def_us) / def_us * 100.0, 1) +
                                " % time per launch",
                  term::green()});
    }
    std::cout << "\n";
    box.print();
}

// Writes every run to a JSON file in the current folder. Returns its name.
std::string write_sweep_json(kairos::NvmlGpu& gpu, kairos::EnergySource source, int secs,
                             const std::vector<SweepKernel>& kernels, bool complete) {
    const std::string now = klog::utc_now();  // 2026-12-20T13:25:01.589Z
    std::string stamp;
    for (char c : now.substr(0, 19)) if (c != '-' && c != ':') stamp += c;  // 20261220T132501
    const std::string path = "kairos-sweep-" + stamp + "Z.json";

    std::ofstream out(path);
    if (!out) throw Error(Code::StateWrite, "cannot write the result file " + path,
                          "the file cannot be created in the current folder");
    out << "{\n"
        << "  \"kairos\": " << json_str(KAIROS_VERSION) << ",\n"
        << "  \"test\": \"sweep\",\n"
        << "  \"time\": " << json_str(now) << ",\n"
        << "  \"complete\": " << (complete ? "true" : "false") << ",\n"
        << "  \"gpu\": {\"name\": " << json_str(gpu.name()) << ", \"uuid\": " << json_str(gpu.uuid())
        << ", \"bus\": " << json_str(gpu.bus_id()) << ", \"driver\": " << json_str(gpu.driver_version())
        << ", \"nvml\": " << json_str(gpu.nvml_version()) << "},\n"
        << "  \"energy_source\": " << json_str(kairos::source_name(source)) << ",\n"
        << "  \"seconds_per_run\": " << secs << ",\n"
        << "  \"warmup_seconds\": " << kWarmupSeconds << ",\n"
        << "  \"repeats\": " << kRepeats << ",\n"
        << "  \"kernels\": [\n";
    for (std::size_t i = 0; i < kernels.size(); ++i) {
        const auto& k = kernels[i];
        out << "    {\"load\": " << json_str(load_name(k.kind)) << ", \"batch\": " << k.batch
            << ", \"points\": [\n";
        for (std::size_t j = 0; j < k.points.size(); ++j) {
            const auto& p = k.points[j];
            out << "      {\"mhz\": " << p.mhz << ", \"actual_mhz\": " << json_list(p.actual)
                << ", \"mj_per_launch\": " << json_list(p.mj) << ", \"us_per_launch\": "
                << json_list(p.us) << ", \"watts\": " << json_list(p.watts) << "}"
                << (j + 1 < k.points.size() ? "," : "") << "\n";
        }
        out << "    ]}" << (i + 1 < kernels.size() ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
    if (!out) throw Error(Code::StateWrite, "cannot write the result file " + path, "the write failed");
    return path;
}

int cmd_bench_sweep(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner, const Args& a) {
    print_gpu(gpu);
    std::cout << "\n";

    const auto supported = gpu.supported_clocks_mhz();
    if (supported.size() < 2)
        throw Error(Code::GpuQuery, "cannot choose the clocks for the sweep",
                    "the GPU does not report its supported clocks");
    const std::vector<int> clocks = sweep_clocks(supported);
    const kairos::EnergySource source = kairos::EnergyMeter(gpu).source();

    std::vector<SweepKernel> kernels;
    for (auto kind : {kairos::LoadKind::Compute, kairos::LoadKind::Memory}) {
        if (!a.both_loads && kind != a.load) continue;
        SweepKernel k{kind, 0, {}};
        k.points.push_back({});  // the driver default
        for (int c : clocks) { SweepPoint p; p.mhz = c; k.points.push_back(p); }
        kernels.push_back(k);
    }
    const int runs = static_cast<int>(kernels.size() * kRepeats * (clocks.size() + 1));
    const int total_s = runs * (kWarmupSeconds + a.secs);

    std::string list;
    for (int c : clocks) list += (list.empty() ? "" : ", ") + std::to_string(c);
    row("Clocks", list + " MHz, and the driver default");
    row("Energy", kairos::source_name(source));
    row("Runs", std::to_string(runs) + " (" + std::to_string(kRepeats) + " per clock), about " +
                    std::to_string((total_s + 59) / 60) + " min",
        term::accent());
    row("", "Ctrl+C to stop. The clock is reset at the end, also after an error.", term::dim());
    std::cout << "\n";
    klog::info("sweep", "started", {{"clocks", list}, {"source", kairos::source_name(source)},
                                    {"runs", runs}, {"seconds_per_run", a.secs}});

    owner.emplace(gpu.bus_id());
    if (!owner->acquired()) throw_busy(*owner);
    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());
    recover(gpu, state);

    bool complete = true;
    int done = 0;
    try {
        for (auto& k : kernels)
            if (!sweep_kernel(gpu, state, source, a.secs, k, done, runs)) { complete = false; break; }
    } catch (...) {
        try { gpu.reset_clocks(); } catch (...) {}
        state.remove();
        std::cout << "\n";
        throw;
    }
    gpu.reset_clocks();
    state.remove();
    std::cout << "\r" << std::string(60, ' ') << "\r";
    if (!complete) {
        klog::info("sweep", "stop requested", {{"runs_done", done}});
        row("Stopped", "after " + std::to_string(done) + " of " + std::to_string(runs) +
                           " runs; the clock is reset", term::yellow());
    }

    for (const auto& k : kernels) print_sweep(k);
    const std::string path = write_sweep_json(gpu, source, a.secs, kernels, complete);
    klog::info("sweep", "saved", {{"path", path}, {"complete", complete}});
    std::cout << "\n";
    row("Saved", path, term::green());
    return kOk;
}

const char* command_name(Command c) {
    switch (c) {
        case Command::Status:  return "status";
        case Command::Lock:    return "lock";
        case Command::Reset:   return "reset";
        case Command::BenchSensor: return "bench sensor";
        case Command::BenchEnergy: return "bench energy";
        case Command::BenchSweep:  return "bench sweep";
        case Command::Help:    return "help";
        case Command::Version: return "version";
    }
    return "?";
}

}  // namespace

int main(int argc, char** argv) {
    kairos::install_shutdown_handler();
    term::init();
    int exit_code = kOk;

    Args args;
    std::optional<Error> usage_error;
    try {
        args = parse_args(argc, argv);
    } catch (const Error& e) {
        usage_error = e;
    }

    klog::init(klog::default_path(), args.verbose);
    std::string cmdline;
    for (int i = 1; i < argc; ++i) cmdline += std::string(i > 1 ? " " : "") + argv[i];
    klog::info("main", "start", {{"version", KAIROS_VERSION}, {"pid", kairos::current_pid()},
                                 {"args", cmdline}});

    if (usage_error) {
        klog::error("main", usage_error->what(),
                    {{"code", kairos::code_str(usage_error->code())}, {"cause", usage_error->cause()}});
        print_header();
        print_error(*usage_error);
        std::cerr << "\n";
        print_usage(std::cerr);
        std::cout << "\n";
        klog::info("main", "exit", {{"exit_code", kUsage}});
        kairos::notify_cleanup_done();
        return kUsage;
    }
    klog::debug("main", "command", {{"command", command_name(args.cmd)}});

    if (args.cmd == Command::Help) {
        print_header();
        print_usage(std::cout);
    } else if (args.cmd == Command::Version) {
        print_header();
    } else {
        if (args.cmd != Command::Status) print_header();
        try {
            std::optional<kairos::OwnerLock> owner;  // declared first, destroyed last
            kairos::NvmlGpu gpu;
            switch (args.cmd) {
                case Command::Status: exit_code = cmd_status(gpu); break;
                case Command::Lock:   exit_code = cmd_lock(gpu, owner, args); break;
                case Command::Reset:  exit_code = cmd_reset(gpu, owner); break;
                case Command::BenchSensor: exit_code = cmd_bench_sensor(gpu, args); break;
                case Command::BenchEnergy: exit_code = cmd_bench_energy(gpu, args); break;
                case Command::BenchSweep:  exit_code = cmd_bench_sweep(gpu, owner, args); break;
                default: break;
            }
        } catch (const Error& e) {
            klog::error("main", e.what(), {{"code", kairos::code_str(e.code())}, {"cause", e.cause()}});
            print_error(e);
            exit_code = exit_code_for(e.code());
        } catch (const std::exception& e) {
            // Every error Kairos expects is a kairos::Error. Anything else is a bug.
            const Error bug(Code::Internal, "unexpected error", e.what(),
                            "please report it at https://github.com/KireinaR/kairos/issues");
            klog::error("main", bug.what(), {{"code", kairos::code_str(bug.code())}, {"cause", bug.cause()}});
            print_error(bug);
            exit_code = kError;
        }
    }

    std::cout << "\n";
    klog::info("main", "exit", {{"exit_code", exit_code}});
    kairos::notify_cleanup_done();
    return exit_code;
}
