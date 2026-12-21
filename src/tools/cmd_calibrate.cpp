// kairos calibrate -- <llama-bench command>
//
// Chooses the decode clock from real llama.cpp runs, not from a synthetic
// kernel: on the RTX 3050 Laptop the memory kernel said 1125 MHz costs +2 %
// time, but real decode was 18 % slower there.
//
// 1. Check that the GPU is quiet.
// 2. Run the command at the driver default and at a spread of locked clocks,
//    3 times each, in alternating order (low-high, high-low, low-high).
// 3. Test more clocks between the last clock that passed the limit and the
//    first that failed.
// 4. Choose the lowest-energy clock within the limit, if its saving is larger
//    than the run-to-run spread; save it as the calibration and a JSON file.
#include "commands.hpp"
#include "output.hpp"

#include "kairos/dvfs/calibration.hpp"
#include "kairos/dvfs/decode_calibration.hpp"
#include "kairos/platform/process.hpp"
#include "kairos/platform/shutdown.hpp"
#include "kairos/profiler/energy_meter.hpp"
#include "kairos/profiler/llama_bench.hpp"
#include "kairos/profiler/quiet.hpp"
#include "kairos/profiler/sweep.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace kairos::tools {

namespace {

constexpr int kRepeats = 3;         // runs per clock
constexpr int kCoarseClocks = 6;    // the first pass
constexpr double kLowestFrac = 0.5; // the lowest clock tested, as a part of the highest
constexpr int kRefineClocks = 2;    // the second pass
constexpr int kMinGenTokens = 128;  // shorter runs are noisy (8 % with -n 32)
const auto kFirstCheck = std::chrono::milliseconds(3000);
const auto kRunCheck = std::chrono::milliseconds(1000);
// The GPU use stays high for a moment after llama-bench ends (NVML gives the
// use over its last sample period): wait for it to go down before a run.
const auto kSettleMax = std::chrono::milliseconds(10000);

// One run of the command.
struct Run {
    int mhz = 0;           // 0: driver default
    double speed = 0;      // decode tokens/s from llama-bench
    double joules = 0;
    double seconds = 0;
    double mean_mhz = 0;   // the real SM clock during the run
    double busy_peak = -1; // the GPU use just before the run, -1 if not known
    std::string model;     // llama-bench's model_type, e.g. "qwen2 1.5B Q4_K - Medium"
};

// The child must not start its own Kairos: Kairos holds the GPU.
void remove_kairos_env() {
#ifdef _WIN32
    _putenv_s("KAIROS", "");
#else
    unsetenv("KAIROS");
#endif
}

std::string clock_name(int mhz) { return mhz == 0 ? "default" : std::to_string(mhz) + " MHz"; }

// The last lines of a text, for an error message.
std::string tail(const std::string& text, std::size_t lines = 3) {
    std::size_t pos = text.size();
    while (pos > 0 && (text[pos - 1] == '\n' || text[pos - 1] == '\r')) --pos;
    std::size_t start = pos;
    for (std::size_t n = 0; start > 0 && n < lines; ) {
        --start;
        if (text[start] == '\n') ++n;
    }
    std::string out = text.substr(start, pos - start);
    while (!out.empty() && (out.front() == '\n' || out.front() == '\r')) out.erase(out.begin());
    for (auto& c : out) if (c == '\r') c = ' ';
    return out;
}

// Locks the clock (0: reset to the default), runs the command once and
// measures it. Returns false if Ctrl+C stopped it.
bool run_once(kairos::NvmlGpu& gpu, kairos::StateFile& state, const std::vector<std::string>& cmd,
              int mhz, bool force, Run& out) {
    out = {};
    out.mhz = mhz;

    if (mhz == 0) {
        gpu.reset_clocks();
        state.remove();
    } else {
        state.write({kairos::current_pid(), mhz});  // record first, then lock
        gpu.lock_clocks(mhz);
    }

    // Other work on the GPU just before the run. The mean decides here: the
    // peak can still hold the end of the last run.
    const auto quiet = kairos::wait_until_quiet(gpu, {kairos::current_pid()}, kRunCheck, kSettleMax);
    if (quiet.peak_pct) out.busy_peak = *quiet.peak_pct;
    if (kairos::busy_level(quiet) == kairos::BusyLevel::High && !force)
        throw Error(Code::GpuTooBusy, "the GPU became busy during the calibration",
                    "other work used the GPU (" + fixed(quiet.busy_pct.value_or(0), 0) + " % for 10 s): " +
                        kairos::describe_others(quiet),
                    "close the programs and run the calibration again");

    kairos::EnergyMeter meter(gpu);
    double clock_sum = 0;
    int clock_n = 0, loops = 0;
    std::optional<int> code;
    meter.start();
    kairos::ChildProcess child(cmd, kairos::Output::Capture);
    while (!(code = child.poll())) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        meter.sample();
        if (++loops % 10 == 0) {
            clock_sum += gpu.sm_clock_mhz();
            ++clock_n;
        }
    }
    const auto e = meter.stop();
    if (kairos::shutdown_requested()) return false;  // Ctrl+C reached the child too

    if (*code != 0) {
        const std::string why = tail(child.err());
        throw Error(Code::BenchFailed, "llama-bench stopped with exit code " + std::to_string(*code),
                    why.empty() ? "it wrote no error message" : why,
                    "run the llama-bench command alone to see the full output");
    }
    const auto tests = kairos::parse_llama_bench_json(child.out());
    const auto speed = kairos::decode_speed(tests);
    if (!speed)
        throw Error(Code::BenchOutput, "the llama-bench results have no decode test",
                    "a decode test only generates tokens: -p 0 and -n with more than 0",
                    "use -p 0 -n 256 in the llama-bench command");

    out.speed = *speed;
    out.model = kairos::decode_model(tests);
    out.joules = e.joules;
    out.seconds = e.seconds;
    out.mean_mhz = clock_n ? clock_sum / clock_n : 0.0;
    klog::info("calibrate", "run", {{"mhz", mhz}, {"tps", out.speed}, {"joules", out.joules},
                                    {"seconds", out.seconds}, {"mean_sm_mhz", out.mean_mhz},
                                    {"busy_peak_pct", out.busy_peak}});
    return true;
}

// Runs every clock kRepeats times, the order changing each pass. Returns false
// if Ctrl+C stopped it.
bool run_clocks(kairos::NvmlGpu& gpu, kairos::StateFile& state, const std::vector<std::string>& cmd,
                std::vector<int> clocks, bool force, std::vector<Run>& runs, int& done, int total) {
    for (int pass = 0; pass < kRepeats; ++pass) {
        std::vector<int> order = clocks;
        if (pass % 2 == 1) std::reverse(order.begin(), order.end());
        for (int c : order) {
            Run r;
            if (!run_once(gpu, state, cmd, c, force, r)) return false;
            runs.push_back(r);
            ++done;
            std::printf("  [%2d/%2d]  %-9s  %7.1f t/s  %7.1f J  %5.2f s  SM %4.0f MHz\n", done, total,
                        clock_name(c).c_str(), r.speed, r.joules, r.seconds, r.mean_mhz);
            std::fflush(stdout);
        }
    }
    return true;
}

std::vector<kairos::ClockRuns> group(const std::vector<Run>& runs) {
    std::map<int, kairos::ClockRuns> by;
    for (const auto& r : runs) {
        auto& g = by[r.mhz];
        g.mhz = r.mhz;
        g.speed.push_back(r.speed);
        g.joules.push_back(r.joules);
    }
    std::vector<kairos::ClockRuns> out;
    for (auto& [mhz, g] : by) out.push_back(g);
    return out;
}

double mean(const std::vector<double>& v) {
    double s = 0;
    for (double x : v) s += x;
    return v.empty() ? 0 : s / v.size();
}

double spread(const std::vector<double>& v) {
    if (v.size() < 2) return 0;
    const auto [lo, hi] = std::minmax_element(v.begin(), v.end());
    const double m = mean(v);
    return m > 0 ? (*hi - *lo) / m * 100.0 : 0;
}

void print_table(const std::vector<kairos::ClockRuns>& groups, int chosen) {
    const kairos::ClockRuns* base = nullptr;
    for (const auto& g : groups) if (g.mhz == 0) base = &g;
    if (!base) return;
    const double bs = mean(base->speed), be = mean(base->joules);

    std::printf("\n  %s%-10s %10s %8s %10s %8s %8s%s\n", term::bold(), "SM clock", "Decode t/s", "Speed",
                "Energy J", "Energy", "Spread", term::reset());
    std::printf("  %s\n", std::string(59, '-').c_str());
    // The default first, then from high to low.
    std::vector<const kairos::ClockRuns*> order{base};
    for (auto it = groups.rbegin(); it != groups.rend(); ++it) if (it->mhz != 0) order.push_back(&*it);
    for (const auto* g : order) {
        const double s = mean(g->speed), e = mean(g->joules);
        const bool mark = g->mhz == chosen && chosen != 0;
        std::printf("  %s%-10s %10.1f %+7.1f%% %10.1f %+7.1f%% %7.1f%%%s%s\n", mark ? term::green() : "",
                    clock_name(g->mhz).c_str(), s, (s / bs - 1) * 100, e, (e / be - 1) * 100,
                    std::max(spread(g->speed), spread(g->joules)), mark ? "  <- chosen" : "",
                    mark ? term::reset() : "");
    }
}

// The JSON result file in the current folder. Returns its name.
std::string save_json(kairos::NvmlGpu& gpu, const std::vector<std::string>& cmd, const std::vector<Run>& runs,
                      const std::vector<kairos::ClockRuns>& groups, const Args& a,
                      const std::optional<kairos::ClockChoice>& choice, const std::string& time) {
    std::string stamp;
    for (char c : time.substr(0, 19)) if (c != '-' && c != ':') stamp += c;
    const std::string path = "kairos-calibrate-" + stamp + "Z.json";
    std::ofstream o(path);
    if (!o) throw Error(Code::StateWrite, "cannot write the result file " + path,
                        "the file cannot be created in the current folder");
    using kairos::json_quote;
    std::string command;
    for (const auto& w : cmd) command += (command.empty() ? "" : " ") + w;
    o << "{\n"
      << "  \"kind\": \"kairos calibrate\",\n"
      << "  \"kairos\": " << json_quote(KAIROS_VERSION) << ",\n"
      << "  \"time\": " << json_quote(time) << ",\n"
      << "  \"gpu\": " << json_quote(gpu.name()) << ",\n"
      << "  \"gpu_uuid\": " << json_quote(gpu.uuid()) << ",\n"
      << "  \"driver\": " << json_quote(gpu.driver_version()) << ",\n"
      << "  \"command\": " << json_quote(command) << ",\n"
      << "  \"model\": " << json_quote(runs.empty() ? "" : runs.front().model) << ",\n"
      << "  \"max_slowdown_pct\": " << a.max_slowdown_pct << ",\n"
      << "  \"repeats\": " << kRepeats << ",\n"
      << "  \"energy\": \"full process, energy counter, not aligned\",\n"
      << "  \"chosen_mhz\": " << (choice ? choice->mhz : 0) << ",\n"
      << "  \"runs\": [\n";
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const auto& r = runs[i];
        o << "    {\"mhz\": " << r.mhz << ", \"tps\": " << r.speed << ", \"joules\": " << r.joules
          << ", \"seconds\": " << r.seconds << ", \"mean_sm_mhz\": " << r.mean_mhz
          << ", \"busy_peak_pct\": " << r.busy_peak << "}" << (i + 1 < runs.size() ? "," : "") << "\n";
    }
    o << "  ],\n  \"clocks\": [\n";
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const auto& g = groups[i];
        o << "    {\"mhz\": " << g.mhz << ", \"mean_tps\": " << mean(g.speed)
          << ", \"mean_joules\": " << mean(g.joules) << "}" << (i + 1 < groups.size() ? "," : "") << "\n";
    }
    o << "  ]\n}\n";
    if (!o) throw Error(Code::StateWrite, "cannot write the result file " + path, "the write failed");
    return path;
}

}  // namespace

int cmd_calibrate(kairos::NvmlGpu& gpu, std::optional<kairos::OwnerLock>& owner, const Args& a) {
    print_gpu(gpu);
    std::cout << "\n";

    const auto supported = gpu.supported_clocks_mhz();
    if (supported.size() < 2)
        throw Error(Code::GpuQuery, "cannot choose the clocks to test",
                    "the GPU does not report its supported clocks");

    const std::vector<std::string> cmd = kairos::with_json_output(a.command);
    std::string shown;
    for (const auto& w : a.command) shown += (shown.empty() ? "" : " ") + w;
    const auto gen = kairos::gen_tokens(a.command);
    if (gen.value_or(128) < kMinGenTokens)
        warn("calibrate", Code::OutOfRange,
             "-n " + std::to_string(*gen) + " is short: the runs will be noisy",
             "short runs end before the GPU clock is steady (8 % spread with -n 32)",
             "use -n 256");

    const auto coarse = kairos::coarse_clocks(supported, kCoarseClocks, kLowestFrac);
    std::string list;
    for (int c : coarse) list += (list.empty() ? "" : ", ") + std::to_string(c);
    std::vector<int> first{0};
    first.insert(first.end(), coarse.begin(), coarse.end());
    const int total_first = static_cast<int>(first.size()) * kRepeats;

    row("Command", shown, term::info());
    row("Clocks", list + " MHz, and the driver default");
    row("Limit", "decode at most " + std::to_string(a.max_slowdown_pct) + " % slower than the default");
    row("Runs", std::to_string(total_first) + ", then up to " + std::to_string(kRefineClocks * kRepeats) +
                    " more between the best clocks");
    row("", "Ctrl+C to stop. The clock is reset at the end, also after an error.", term::dim());
    std::cout << "\n";

    owner.emplace(gpu.bus_id());
    if (!owner->acquired()) throw_busy(*owner);
    kairos::StateFile state(kairos::default_state_dir(), gpu.bus_id());
    recover(gpu, state);
    remove_kairos_env();

    // 1. The GPU must be quiet: other work changes the speed and the energy.
    gpu.reset_clocks();
    const auto quiet = kairos::check_quiet(gpu, {kairos::current_pid()}, kFirstCheck);
    const auto level = kairos::peak_level(quiet);
    const std::string peak = quiet.peak_pct ? fixed(*quiet.peak_pct, 0) + " %" : std::string("not reported");
    if (level == kairos::BusyLevel::Quiet) {
        row("GPU", "quiet (at most " + peak + " busy in 3 s)", term::green());
    } else if (level == kairos::BusyLevel::Some || a.force) {
        row("GPU", "busy " + peak + ": " + kairos::describe_others(quiet), term::yellow());
        warn("calibrate", Code::GpuBusy, "the GPU has other work (" + peak + ")",
             "other programs use the GPU: " + kairos::describe_others(quiet),
             "close them for a clean calibration");
    } else {
        throw Error(Code::GpuTooBusy, "the GPU is busy with other work (" + peak + ")",
                    "other programs use the GPU: " + kairos::describe_others(quiet),
                    "close them, or add --force to calibrate anyway");
    }
    std::cout << "\n";

    std::vector<Run> runs;
    int done = 0;
    bool complete = true;
    std::optional<kairos::ClockChoice> choice;
    try {
        // 2. The default and the coarse clocks.
        int total = total_first;
        complete = run_clocks(gpu, state, cmd, first, a.force, runs, done, total);

        // 3. More clocks between the last pass and the first fail.
        if (complete) {
            const auto more = kairos::refine_clocks(supported, group(runs), a.max_slowdown_pct, kRefineClocks);
            if (!more.empty()) {
                total += static_cast<int>(more.size()) * kRepeats;
                std::string m;
                for (int c : more) m += (m.empty() ? "" : ", ") + std::to_string(c);
                std::cout << "\n";
                row("Refine", m + " MHz, near the limit", term::info());
                complete = run_clocks(gpu, state, cmd, more, a.force, runs, done, total);
            }
        }
    } catch (...) {
        try { gpu.reset_clocks(); } catch (...) {}
        state.remove();
        throw;
    }
    gpu.reset_clocks();
    state.remove();

    if (!complete) {
        std::cout << "\n";
        row("Stopped", "after " + std::to_string(done) + " runs; the clock is reset; nothing is saved",
            term::yellow());
        klog::info("calibrate", "stop requested", {{"runs_done", done}});
        return kError;
    }

    // 4. Choose and save.
    // The model, from llama-bench. All runs must be of the same model: the
    // calibration is saved for it.
    const std::string model = runs.front().model;
    for (const auto& r : runs)
        if (r.model != model)
            throw Error(Code::BenchOutput, "the runs are of different models",
                        "\"" + model + "\" and \"" + r.model + "\"",
                        "use one model (one -m) in the llama-bench command");
    std::cout << "\n";
    row("Model", model.empty() ? "not given by llama-bench" : model);

    const auto groups = group(runs);
    choice = kairos::choose_decode(groups, a.max_slowdown_pct);
    print_table(groups, choice ? choice->mhz : 0);

    const std::string time = klog::utc_now();
    const std::string path = save_json(gpu, a.command, runs, groups, a, choice, time);
    std::error_code ec;
    const std::string full = std::filesystem::absolute(path, ec).string();
    std::cout << "\n";
    row("Saved", ec ? path : full, term::green());

    if (!choice || choice->mhz == 0) {
        row("Decode", "no clock saves more energy than the noise within " + std::to_string(a.max_slowdown_pct) +
                          " %: Kairos keeps the driver default", term::yellow());
        klog::info("calibrate", "no clock chosen", {{"path", full}});
        return kOk;
    }

    kairos::Calibration cal;
    cal.decode_mhz = choice->mhz;
    cal.max_slowdown_pct = a.max_slowdown_pct;
    cal.energy_pct = choice->energy_pct;
    // The calibration stores time: tokens/s 2 % lower is time 2.04 % higher.
    cal.time_pct = (1.0 / (1.0 + choice->speed_pct / 100.0) - 1.0) * 100.0;
    cal.gpu_uuid = gpu.uuid();
    cal.model = model;
    cal.driver = gpu.driver_version();
    cal.time = time;
    cal.source = ec ? path : full;
    const std::string cal_path =
        kairos::calibration_path(kairos::default_data_dir(), cal.gpu_uuid, cal.model);
    kairos::write_calibration(cal_path, cal);
    klog::info("calibrate", "chosen", {{"model", model}, {"mhz", choice->mhz}, {"speed_pct", choice->speed_pct},
                                       {"energy_pct", choice->energy_pct}, {"path", cal_path}});

    row("Decode", std::to_string(choice->mhz) + " MHz: " + fixed(choice->energy_pct, 1) + " % energy, " +
                      fixed(choice->speed_pct, 1) + " % speed (limit -" + std::to_string(a.max_slowdown_pct) +
                      " %)", term::green());
    if (model.empty())
        warn("calibrate", Code::BenchOutput, "llama-bench gave no model name",
             "the calibration is saved for any model on this GPU",
             "use a llama-bench that writes model_type in its JSON");
    row("", "Saved as the decode clock for this GPU, driver and model: " + cal_path, term::dim());
    return kOk;
}

}  // namespace kairos::tools
