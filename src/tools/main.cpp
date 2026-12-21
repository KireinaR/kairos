// The kairos program: reads the command line, starts the log, runs one
// command and shows any error. The commands are in cmd_*.cpp.
#include "cli.hpp"
#include "commands.hpp"
#include "output.hpp"

#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"
#include "kairos/device/nvml_gpu.hpp"
#include "kairos/platform/owner_lock.hpp"
#include "kairos/platform/shutdown.hpp"
#include "kairos/platform/state_file.hpp"

#include <exception>
#include <iostream>
#include <optional>
#include <string>

using namespace kairos::tools;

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
                case Command::BenchRun:    exit_code = cmd_bench_run(gpu, args); break;
                case Command::Calibrate:   exit_code = cmd_calibrate(gpu, owner, args); break;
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
