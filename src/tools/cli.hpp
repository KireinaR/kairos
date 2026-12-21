#pragma once
// The command line of the kairos program: commands, options, help text and
// exit codes. Pure logic, no GPU: the unit tests use it.
#include "kairos/common/error.hpp"
#include "kairos/profiler/load.hpp"

#include <ostream>
#include <string>
#include <vector>

namespace kairos::tools {

// Exit codes.
constexpr int kOk = 0;
constexpr int kError = 1;
constexpr int kBusy = 2;
constexpr int kUsage = 64;  // BSD EX_USAGE: the command line is wrong

// ---------------------------------------------------------------------------
// Command line

enum class Command { Status, Lock, Reset, BenchSensor, BenchEnergy, BenchSweep, BenchRun, Calibrate, Help, Version };

struct Args {
    Command cmd = Command::Status;
    int mhz = 0;
    int secs = 5;
    bool verbose = false;
    kairos::LoadKind load = kairos::LoadKind::Compute;
    bool both_loads = false;  // bench sweep: compute and memory
    std::vector<std::string> command;  // bench run, calibrate: the program and its arguments, after "--"
    int max_slowdown_pct = 5;          // calibrate: the most decode may slow down
    bool force = false;                // calibrate: continue when the GPU is busy
};

// The exit code for an error: 64 for the command line, 2 for "busy", else 1.
int exit_code_for(Code c);

// Reads the command line. Does not touch the GPU, so a typo fails fast.
// Throws kairos::Error with a 1xx code if the command line is not correct.
// -v / --verbose can be anywhere.
Args parse_args(int argc, char** argv);

void print_usage(std::ostream& out);

const char* command_name(Command c);

}  // namespace kairos::tools
