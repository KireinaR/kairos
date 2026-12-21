#include "cli.hpp"

#include "kairos/common/console.hpp"
#include "kairos/common/log.hpp"

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <string>
#include <vector>

namespace kairos::tools {

namespace term = kairos::term;
namespace klog = kairos::log;

int exit_code_for(Code c) {
    const int n = static_cast<int>(c);
    if (n >= 100 && n < 200) return kUsage;
    if (c == Code::Busy) return kBusy;
    return kError;
}

namespace {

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

}  // namespace

Args parse_args(int argc, char** argv) {
    Args a;
    std::vector<std::string> words;
    for (int i = 1; i < argc; ++i) {
        const std::string w = argv[i];
        if (w == "--") {  // the rest is a program and its arguments, unchanged
            for (int j = i + 1; j < argc; ++j) a.command.emplace_back(argv[j]);
            break;
        }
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
        } else if (test == "run") {
            if (extra != 1) throw Error(Code::ArgumentCount, "bench run takes no values before --");
            if (a.command.empty())
                throw Error(Code::ArgumentCount, "bench run needs a program after --", "",
                            "kairos bench run -- <program> [arguments]");
            a.cmd = Command::BenchRun;
        } else {
            throw Error(Code::UnknownCommand,
                        test.empty() ? "bench needs a test name" : "unknown bench test \"" + test + "\"",
                        "", "kairos bench sensor, energy, sweep or run");
        }
        if (a.secs <= 0)
            throw Error(Code::OutOfRange, "seconds must be more than 0",
                        "got " + std::to_string(a.secs));
    } else if (cmd == "calibrate") {
        a.cmd = Command::Calibrate;
        for (std::size_t i = 1; i < words.size(); ++i) {
            if (words[i] == "--force") {
                a.force = true;
            } else if (words[i] == "--max-slowdown") {
                if (i + 1 >= words.size())
                    throw Error(Code::ArgumentCount, "--max-slowdown needs a value in %", "",
                                "for example: kairos calibrate --max-slowdown 5 -- llama-bench ...");
                a.max_slowdown_pct = parse_int(words[++i], "--max-slowdown");
                if (a.max_slowdown_pct < 1 || a.max_slowdown_pct > 50)
                    throw Error(Code::OutOfRange, "--max-slowdown must be from 1 to 50 %",
                                "got " + std::to_string(a.max_slowdown_pct));
            } else {
                throw Error(Code::UnknownCommand, "unknown calibrate option \"" + words[i] + "\"", "",
                            "kairos calibrate [--max-slowdown %] [--force] -- llama-bench ...");
            }
        }
        if (a.command.empty())
            throw Error(Code::ArgumentCount, "calibrate needs a llama-bench command after --", "",
                        "kairos calibrate -- llama-bench -m model.gguf -ngl 99 -p 0 -n 256 -r 3");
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
        << "    kairos calibrate [--max-slowdown %] [--force] -- <llama-bench command>\n"
        << "                                 choose the decode clock from real llama.cpp\n"
        << "                                 runs (default limit 5 %); saves it and a JSON file\n"
        << "    kairos bench run -- <program> [arguments]\n"
        << "                                 GPU energy and time of a program, start to end\n"
        << "    kairos help                  show this text\n"
        << "    kairos version               show the version\n"
        << "\n"
        << "  " << term::bold() << "Options" << term::reset() << "\n"
        << "    -v, --verbose                show the log on the console (stderr)\n"
        << "\n"
        << "  " << term::dim() << "lock, reset and bench sweep need administrator rights.\n"
        << "  Log file: " << lf << term::reset() << "\n";
}

const char* command_name(Command c) {
    switch (c) {
        case Command::Status:  return "status";
        case Command::Lock:    return "lock";
        case Command::Reset:   return "reset";
        case Command::BenchSensor: return "bench sensor";
        case Command::BenchEnergy: return "bench energy";
        case Command::BenchSweep:  return "bench sweep";
        case Command::BenchRun:    return "bench run";
        case Command::Calibrate:   return "calibrate";
        case Command::Help:    return "help";
        case Command::Version: return "version";
    }
    return "?";
}
}  // namespace kairos::tools
