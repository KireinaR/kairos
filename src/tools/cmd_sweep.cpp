#include "commands.hpp"
#include "output.hpp"

#include "kairos/platform/shutdown.hpp"
#include "kairos/profiler/energy_meter.hpp"
#include "kairos/profiler/load.hpp"
#include "kairos/profiler/sweep.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace kairos::tools {

namespace {

// Measures one kernel at every clock, set.repeats times. Odd runs go from high to
// low, even runs from low to high: if the GPU slowly gets hotter, that affects
// all clocks the same way, not only the last ones.
// Returns false if Ctrl+C stopped it. Throws on an error.
bool sweep_kernel(kairos::NvmlGpu& gpu, const kairos::StateFile& state,
                  kairos::EnergySource source, const kairos::SweepSettings& set, kairos::SweepKernel& k,
                  int& done, int total) {
    kairos::GpuLoad load(k.kind);
    k.batch = load.batch();
    klog::info("sweep", "kernel started", {{"load", load_name(k.kind)}, {"batch", k.batch}});

    for (int rep = 0; rep < set.repeats; ++rep) {
        for (std::size_t j = 0; j < k.points.size(); ++j) {
            kairos::SweepPoint& p = k.points[rep % 2 == 0 ? j : k.points.size() - 1 - j];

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
                      << "   run " << rep + 1 << "/" << set.repeats << "   " << std::flush;

            if (!sleep_unless_stopped(std::chrono::seconds(set.warmup_seconds))) return false;

            // Measure: energy, launches and the real clock, over secs seconds.
            kairos::EnergyMeter meter(gpu, source);
            double clock_sum = 0;
            int clock_n = 0;
            const std::uint64_t l0 = load.launches();
            meter.start();
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(set.seconds);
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
void print_sweep(const kairos::SweepKernel& k) {
    const kairos::SweepPoint& def = k.points.front();
    const double def_mj = kairos::mean_of(def.mj), def_us = kairos::mean_of(def.us);

    Box box;
    box.title(std::string("bench sweep: ") + load_name(k.kind), "GPU 0");
    char head[160];
    std::snprintf(head, sizeof(head), "%8s  %12s  %12s  %7s  %9s  %9s", "Actual", "Time/launch",
                  "Energy/launch", "Spread", "Energy", "Time");
    box.span({"Clock", head, term::bold()});
    box.separator();

    const kairos::SweepPoint* best = nullptr;
    for (const auto& p : k.points) {
        if (p.mj.empty()) continue;
        const double mj = kairos::mean_of(p.mj), us = kairos::mean_of(p.us);
        char line[160];
        if (&p == &def || def_mj <= 0) {
            std::snprintf(line, sizeof(line), "%4.0f MHz  %9.1f us  %10.3f mJ  %6.1f%%  %9s  %9s",
                          kairos::mean_of(p.actual), us, mj, kairos::spread_of(p.mj), "-", "-");
        } else {
            std::snprintf(line, sizeof(line), "%4.0f MHz  %9.1f us  %10.3f mJ  %6.1f%%  %+8.1f%%  %+8.1f%%",
                          kairos::mean_of(p.actual), us, mj, kairos::spread_of(p.mj),
                          (mj - def_mj) / def_mj * 100.0, (us - def_us) / def_us * 100.0);
        }
        box.span({p.mhz ? std::to_string(p.mhz) + " MHz" : "default", line,
                  &p == &def ? term::dim() : ""});
        if (!best || mj < kairos::mean_of(best->mj)) best = &p;
    }
    if (best && best != &def && def_mj > 0) {
        const double mj = kairos::mean_of(best->mj), us = kairos::mean_of(best->us);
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
std::string save_sweep(kairos::NvmlGpu& gpu, kairos::EnergySource source,
                       const kairos::SweepSettings& set, const std::vector<kairos::SweepKernel>& kernels,
                       bool complete) {
    kairos::SweepInfo info;
    info.kairos_version = KAIROS_VERSION;
    info.time = klog::utc_now();  // 2026-12-20T13:25:01.589Z
    info.gpu_name = gpu.name();
    info.gpu_uuid = gpu.uuid();
    info.bus_id = gpu.bus_id();
    info.driver = gpu.driver_version();
    info.nvml = gpu.nvml_version();
    info.energy_source = kairos::source_name(source);

    std::string stamp;
    for (char c : info.time.substr(0, 19)) if (c != '-' && c != ':') stamp += c;  // 20261220T132501
    const std::string path = "kairos-sweep-" + stamp + "Z.json";

    std::ofstream out(path);
    if (!out) throw Error(Code::StateWrite, "cannot write the result file " + path,
                          "the file cannot be created in the current folder");
    kairos::write_sweep_json(out, info, set, kernels, complete);
    if (!out) throw Error(Code::StateWrite, "cannot write the result file " + path, "the write failed");
    return path;
}

}  // namespace

int cmd_bench_sweep(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner, const Args& a) {
    print_gpu(gpu);
    std::cout << "\n";

    const auto supported = gpu.supported_clocks_mhz();
    if (supported.size() < 2)
        throw Error(Code::GpuQuery, "cannot choose the clocks for the sweep",
                    "the GPU does not report its supported clocks");
    kairos::SweepSettings set;
    set.seconds = a.secs;
    const std::vector<int> clocks = kairos::sweep_clocks(supported, set.steps);
    const kairos::EnergySource source = kairos::EnergyMeter(gpu).source();

    std::vector<kairos::SweepKernel> kernels;
    for (auto kind : {kairos::LoadKind::Compute, kairos::LoadKind::Memory}) {
        if (!a.both_loads && kind != a.load) continue;
        kairos::SweepKernel k;
        k.kind = kind;
        k.points.push_back({});  // the driver default
        for (int c : clocks) { kairos::SweepPoint p; p.mhz = c; k.points.push_back(p); }
        kernels.push_back(k);
    }
    const int runs = static_cast<int>(kernels.size() * set.repeats * (clocks.size() + 1));
    const int total_s = runs * (set.warmup_seconds + set.seconds);

    std::string list;
    for (int c : clocks) list += (list.empty() ? "" : ", ") + std::to_string(c);
    row("Clocks", list + " MHz, and the driver default");
    row("Energy", kairos::source_name(source));
    row("Runs", std::to_string(runs) + " (" + std::to_string(set.repeats) + " per clock), about " +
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
            if (!sweep_kernel(gpu, state, source, set, k, done, runs)) { complete = false; break; }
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
    const std::string path = save_sweep(gpu, source, set, kernels, complete);
    klog::info("sweep", "saved", {{"path", path}, {"complete", complete}});
    std::cout << "\n";
    row("Saved", path, term::green());
    return kOk;
}

}  // namespace kairos::tools
