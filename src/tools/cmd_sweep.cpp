#include "commands.hpp"
#include "output.hpp"

#include "kairos/dvfs/calibration.hpp"
#include "kairos/platform/shutdown.hpp"
#include "kairos/profiler/energy_meter.hpp"
#include "kairos/profiler/load.hpp"
#include "kairos/profiler/sweep.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace kairos::tools {

namespace {

// Runs the load at the driver default clock until the temperature is stable
// (see SweepSettings). Returns false if Ctrl+C stopped it.
bool warm_up(kairos::NvmlGpu& gpu, const kairos::SweepSettings& set, kairos::SweepKernel& k) {
    gpu.reset_clocks();
    auto& w = k.warmup;
    const auto first = gpu.temperature_c();
    if (!first) {
        // No temperature: warm up for the window time, without a check.
        klog::warn("sweep", "no GPU temperature: fixed warm-up", {{"seconds", set.stable_window_s}});
        w.seconds = set.stable_window_s;
        return sleep_unless_stopped(std::chrono::seconds(set.stable_window_s));
    }
    w.measured = true;
    w.start_c = *first;
    std::vector<int> temps{*first};
    while (true) {
        if (!sleep_unless_stopped(std::chrono::seconds(1))) return false;
        temps.push_back(gpu.temperature_c().value_or(temps.back()));
        w.seconds = static_cast<int>(temps.size()) - 1;
        std::cout << "\r  warm-up  " << std::left << std::setw(8) << load_name(k.kind) << std::right
                  << std::setw(4) << temps.back() << " C   " << std::setw(3) << w.seconds << " s   "
                  << std::flush;
        if (kairos::temperature_stable(temps, set.stable_window_s, set.stable_rise_c)) {
            w.stable = true;
            break;
        }
        if (w.seconds >= set.max_warmup_s) break;
    }
    w.end_c = temps.back();
    klog::info("sweep", "warm-up done", {{"load", load_name(k.kind)}, {"seconds", w.seconds},
                                         {"start_c", w.start_c}, {"end_c", w.end_c},
                                         {"stable", w.stable}});
    if (!w.stable) {
        std::cout << "\n";
        warn("sweep", Code::WarmupUnstable,
             "the GPU temperature was still rising after " + std::to_string(w.seconds) + " s",
             std::to_string(w.start_c) + " C to " + std::to_string(w.end_c) + " C",
             "the results can drift with temperature; compare the temperature column");
    }
    return true;
}

// Measures one kernel at every clock, set.repeats times, after a warm-up. Odd runs go from high to
// low, even runs from low to high: if the GPU slowly gets hotter, that affects
// all clocks the same way, not only the last ones.
// Returns false if Ctrl+C stopped it. Throws on an error.
bool sweep_kernel(kairos::NvmlGpu& gpu, const kairos::StateFile& state,
                  kairos::EnergySource source, const kairos::SweepSettings& set, kairos::SweepKernel& k,
                  int& done, int total) {
    kairos::GpuLoad load(k.kind);
    k.batch = load.batch();
    klog::info("sweep", "kernel started", {{"load", load_name(k.kind)}, {"batch", k.batch}});
    if (!warm_up(gpu, set, k)) return false;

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
            meter.align_to_counter(set.align_counter);  // only acts on the counter source
            double clock_sum = 0, temp_sum = 0;
            int clock_n = 0, temp_n = 0;
            meter.start();
            // Count launches from the moment start() returns: with alignment,
            // that is the moment of the counter update.
            const std::uint64_t l0 = load.launches();
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(set.seconds);
            bool stopped = false;
            while (std::chrono::steady_clock::now() < end) {
                if (!sleep_unless_stopped(std::chrono::milliseconds(10))) { stopped = true; break; }
                meter.sample();
                clock_sum += gpu.sm_clock_mhz();
                ++clock_n;
                if (clock_n % 50 == 0) {  // about twice per second is enough for temperature
                    if (const auto t = gpu.temperature_c()) { temp_sum += *t; ++temp_n; }
                }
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
            if (source == kairos::EnergySource::Counter && !r.aligned) ++p.unaligned;
            if (temp_n > 0) p.temp.push_back(temp_sum / temp_n);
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

// Mean temperature of the runs of one clock, for the table. "-" if unknown.
std::string temp_text(const kairos::SweepPoint& p) {
    return p.temp.empty() ? std::string("-") : fixed(kairos::mean_of(p.temp), 0) + " C";
}

// A table for one kernel, with every clock compared to the driver default.
void print_sweep(const kairos::SweepKernel& k) {
    const kairos::SweepPoint& def = k.points.front();
    const double def_mj = kairos::mean_of(def.mj), def_us = kairos::mean_of(def.us);

    Box box;
    box.title(std::string("bench sweep: ") + load_name(k.kind), "GPU 0");
    char head[160];
    std::snprintf(head, sizeof(head), "%8s  %5s  %12s  %12s  %7s  %9s  %9s", "Actual", "Temp",
                  "Time/launch", "Energy/launch", "Spread", "Energy", "Time");
    const auto& w = k.warmup;
    if (w.measured)
        box.span({"Warm-up", std::to_string(w.start_c) + " C to " + std::to_string(w.end_c) + " C in " +
                                 std::to_string(w.seconds) + " s" + (w.stable ? ", stable" : ", still rising"),
                  w.stable ? "" : term::yellow()});
    else
        box.span({"Warm-up", std::to_string(w.seconds) + " s, no temperature reading", term::dim()});
    box.separator();
    box.span({"Clock", head, term::bold()});
    box.separator();

    const kairos::SweepPoint* best = nullptr;
    for (const auto& p : k.points) {
        if (p.mj.empty()) continue;
        const double mj = kairos::mean_of(p.mj), us = kairos::mean_of(p.us);
        char line[160];
        if (&p == &def || def_mj <= 0) {
            std::snprintf(line, sizeof(line), "%4.0f MHz  %5s  %9.1f us  %10.3f mJ  %6.1f%%  %9s  %9s",
                          kairos::mean_of(p.actual), temp_text(p).c_str(), us, mj,
                          kairos::spread_of(p.mj), "-", "-");
        } else {
            std::snprintf(line, sizeof(line), "%4.0f MHz  %5s  %9.1f us  %10.3f mJ  %6.1f%%  %+8.1f%%  %+8.1f%%",
                          kairos::mean_of(p.actual), temp_text(p).c_str(), us, mj, kairos::spread_of(p.mj),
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
    row("Warm-up", "before each kernel, until the temperature rises by at most " +
                       fixed(set.stable_rise_c, 0) + " C in " + std::to_string(set.stable_window_s) +
                       " s (at most " + std::to_string(set.max_warmup_s) + " s)");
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
    std::error_code ec;
    const std::string full = std::filesystem::absolute(path, ec).string();
    klog::info("sweep", "saved", {{"path", full}, {"complete", complete}});
    std::cout << "\n";
    row("Saved", ec ? path : full, term::green());

    // The decode clock for this GPU, from the memory kernel. Only from a
    // complete sweep: a stopped sweep may miss the best clock.
    for (const auto& k : kernels) {
        if (k.kind != kairos::LoadKind::Memory) continue;
        if (!complete) {
            row("Decode", "not chosen: the sweep was stopped", term::yellow());
            break;
        }
        const auto choice = kairos::choose_decode_clock(k, set.max_decode_slowdown_pct);
        if (!choice) {
            row("Decode", "no clock uses less energy within +" + fixed(set.max_decode_slowdown_pct, 0) +
                              " % time: Kairos keeps the driver default",
                term::yellow());
            break;
        }
        kairos::Calibration cal;
        cal.decode_mhz = choice->mhz;
        cal.max_slowdown_pct = set.max_decode_slowdown_pct;
        cal.energy_pct = choice->energy_pct;
        cal.time_pct = choice->time_pct;
        cal.gpu_uuid = gpu.uuid();
        cal.driver = gpu.driver_version();
        cal.time = klog::utc_now();
        cal.source = ec ? path : full;
        const std::string cal_path = kairos::calibration_path(kairos::default_data_dir(), cal.gpu_uuid);
        kairos::write_calibration(cal_path, cal);
        row("Decode", std::to_string(choice->mhz) + " MHz: " + fixed(choice->energy_pct, 1) +
                          " % energy, " + (choice->time_pct >= 0 ? "+" : "") + fixed(choice->time_pct, 1) +
                          " % time (limit +" + fixed(set.max_decode_slowdown_pct, 0) + " %)",
            term::green());
        row("", "Saved as the decode clock for this GPU and driver: " + cal_path, term::dim());
    }
    return kOk;
}

}  // namespace kairos::tools
