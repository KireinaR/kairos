#include "commands.hpp"
#include "output.hpp"

#include "kairos/dvfs/calibration.hpp"
#include "kairos/profiler/quiet.hpp"

namespace kairos::tools {

// ---------------------------------------------------------------------------
// Commands

// Read only: it does not change the clock and does not remove a state file.
int cmd_status(kairos::NvmlGpu& gpu) {
    const auto supported = gpu.supported_clocks_mhz();
    const double watts = gpu.power_watts();
    const int clock = gpu.sm_clock_mhz();

    Box box;
    box.title(std::string("KAIROS ") + KAIROS_VERSION, "GPU 0");
    box.pair({"Name", gpu.name(), term::bold()}, {"Bus ID", gpu.bus_id()});
    box.separator();
    box.pair({"SM clock", std::to_string(clock) + " MHz"},
             {"Lockable", std::to_string(gpu.min_clock_mhz()) + " - " +
                              std::to_string(gpu.max_clock_mhz()) + " MHz"});
    box.pair({"Power", fixed1(watts) + " W"},
             {"Steps", supported.empty() ? std::string("not reported")
                                         : std::to_string(supported.size()) + " clocks"});
    klog::info("status", "read", {{"sm_mhz", clock}, {"watts", watts}});

    // The decode clock of each calibrated model on this GPU.
    const std::string uuid = gpu.uuid();
    const std::string driver = gpu.driver_version();
    const auto cals = kairos::read_calibrations(kairos::default_data_dir(), uuid);
    box.separator();
    if (cals.empty())
        box.span({"Decode", "not calibrated: run \"kairos calibrate -- llama-bench ...\" as administrator",
                  term::dim()});
    for (std::size_t i = 0; i < cals.size(); ++i) {
        const auto& c = cals[i];
        const std::string label = i == 0 ? "Decode" : "";
        const std::string model = c.model.empty() ? "any model" : c.model;
        if (!kairos::calibration_matches(c, uuid, driver)) {
            box.span({label, model + ": for driver " + c.driver + ", calibrate again", term::yellow()});
            continue;
        }
        box.span({label, std::to_string(c.decode_mhz) + " MHz  " + model + "  (" + fixed(c.energy_pct, 1) +
                             " % energy, " + (c.time_pct >= 0 ? "+" : "") + fixed(c.time_pct, 1) + " % time)"});
    }

    // How busy the GPU is: other work changes what a sweep or a calibration
    // measures. Green: quiet. Yellow: some work. Red: too much to measure.
    const auto quiet = kairos::check_quiet(gpu, {kairos::current_pid()}, std::chrono::milliseconds(500));
    const auto level = kairos::busy_level(quiet);
    const std::string pct = quiet.busy_pct ? fixed(*quiet.busy_pct, 0) + " %" : std::string("not reported");
    box.separator();
    if (level == kairos::BusyLevel::Quiet) {
        box.span({"Busy", pct + ", quiet", term::green()});
    } else {
        box.span({"Busy", pct, level == kairos::BusyLevel::High ? term::red() : term::yellow()});
        box.span({"Programs", kairos::describe_others(quiet)});
    }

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

    if (level != kairos::BusyLevel::Quiet)
        warn("status", Code::GpuBusy,
             level == kairos::BusyLevel::High ? "the GPU is busy with other work (" + pct + ")"
                                              : "the GPU has some other work (" + pct + ")",
             "another program uses the GPU, for example a video, a game or a video call",
             "close the programs before \"kairos bench\" or a calibration");
    return kOk;
}
}  // namespace kairos::tools
