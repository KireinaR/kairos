#include "commands.hpp"
#include "output.hpp"

#include "kairos/platform/process.hpp"
#include "kairos/platform/shutdown.hpp"
#include "kairos/profiler/energy_meter.hpp"
#include "kairos/profiler/load.hpp"
#include "kairos/profiler/sensor.hpp"

#include <chrono>
#include <optional>
#include <thread>
#include <cstdint>
#include <vector>

namespace kairos::tools {

namespace {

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

}  // namespace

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
int cmd_bench_run(kairos::NvmlGpu& gpu, const Args& a) {
    std::string cmdline;
    for (const auto& w : a.command) cmdline += (cmdline.empty() ? "" : " ") + w;

    row("GPU", gpu.name(), term::bold());
    row("Program", cmdline, term::accent());
    row("", "Measuring the GPU energy until the program stops.", term::dim());
    std::cout << "\n" << std::flush;  // the program's own output comes next

    // The best source (the counter on most GPUs). Not aligned (see sweep.hpp).
    kairos::EnergyMeter meter(gpu);
    klog::info("bench", "run started", {{"program", cmdline}, {"source", kairos::source_name(meter.source())}});

    double clock_sum = 0;
    int clock_n = 0, loops = 0;
    std::optional<int> code;
    meter.start();
    {
        kairos::ChildProcess child(a.command);
        // Measure until the program stops. Ctrl+C goes to the program too, and
        // Kairos keeps measuring until it has stopped.
        while (!(code = child.poll())) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            meter.sample();
            if (++loops % 10 == 0) {  // the real SM clock, about 10 times per second
                clock_sum += gpu.sm_clock_mhz();
                ++clock_n;
            }
        }
    }
    const auto r = meter.stop();
    const double mean_clock = clock_n ? clock_sum / clock_n : 0.0;

    klog::info("bench", "run result",
               {{"program", cmdline}, {"exit_code", *code}, {"joules", r.joules}, {"seconds", r.seconds},
                {"watts", r.watts}, {"mean_sm_mhz", mean_clock}, {"source", kairos::source_name(r.source)}});

    Box box;
    box.title("bench run", "GPU 0");
    box.pair({"Exit code", std::to_string(*code), *code == 0 ? "" : term::yellow()},
             {"Time", fixed(r.seconds, 2) + " s"});
    box.pair({"Energy", fixed(r.joules, 1) + " J", term::bold()}, {"Power", fixed(r.watts, 1) + " W"});
    box.pair({"Source", kairos::source_name(r.source)}, {"SM clock", fixed(mean_clock, 0) + " MHz mean"});
    std::cout << "\n";
    box.print();
    return *code;  // the exit code of the program, so scripts can check it
}

}  // namespace kairos::tools
