#include "kairos/profiler/sweep.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>

namespace kairos {

namespace {

std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.4f", v);
    return buf;
}

std::string json_list(const std::vector<double>& v) {
    std::string out = "[";
    for (std::size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + num(v[i]);
    return out + "]";
}

}  // namespace

double mean_of(const std::vector<double>& v) {
    double s = 0;
    for (double x : v) s += x;
    return v.empty() ? 0.0 : s / v.size();
}

double spread_of(const std::vector<double>& v) {
    if (v.size() < 2) return 0.0;
    const auto [lo, hi] = std::minmax_element(v.begin(), v.end());
    const double m = mean_of(v);
    return m > 0 ? (*hi - *lo) / m * 100.0 : 0.0;
}

std::vector<int> sweep_clocks(const std::vector<int>& supported, int steps) {
    if (supported.empty()) return {};
    if (steps < 2) return {supported.back()};
    std::vector<int> out;
    const std::size_t n = supported.size();
    for (int i = 0; i < steps; ++i) {
        const int c = supported[(n - 1) * static_cast<std::size_t>(i) / (steps - 1)];
        if (out.empty() || out.back() != c) out.push_back(c);
    }
    return out;
}

bool temperature_stable(const std::vector<int>& per_second, int window_s, double max_rise_c) {
    if (window_s <= 0 || static_cast<int>(per_second.size()) <= window_s) return false;
    const int now = per_second.back();
    const int before = per_second[per_second.size() - 1 - static_cast<std::size_t>(window_s)];
    return now - before <= max_rise_c;
}

std::optional<DecodeChoice> choose_decode_clock(const SweepKernel& memory, double max_slowdown_pct) {
    if (memory.points.empty() || memory.points.front().mhz != 0) return std::nullopt;
    const SweepPoint& def = memory.points.front();
    if (def.mj.empty() || def.us.empty()) return std::nullopt;
    const double def_mj = mean_of(def.mj), def_us = mean_of(def.us);
    if (def_mj <= 0 || def_us <= 0) return std::nullopt;

    std::optional<DecodeChoice> best;
    for (const auto& p : memory.points) {
        if (p.mhz == 0 || p.mj.empty() || p.us.empty()) continue;
        const double time_pct = (mean_of(p.us) - def_us) / def_us * 100.0;
        const double energy_pct = (mean_of(p.mj) - def_mj) / def_mj * 100.0;
        if (time_pct > max_slowdown_pct || energy_pct >= 0.0) continue;
        if (!best || energy_pct < best->energy_pct) best = DecodeChoice{p.mhz, energy_pct, time_pct};
    }
    return best;
}

std::string json_quote(const std::string& v) {
    std::string out = "\"";
    for (char c : v) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) out += ' ';
        else out += c;
    }
    return out + '"';
}

void write_sweep_json(std::ostream& out, const SweepInfo& info, const SweepSettings& settings,
                      const std::vector<SweepKernel>& kernels, bool complete) {
    out << "{\n"
        << "  \"kairos\": " << json_quote(info.kairos_version) << ",\n"
        << "  \"test\": \"sweep\",\n"
        << "  \"time\": " << json_quote(info.time) << ",\n"
        << "  \"complete\": " << (complete ? "true" : "false") << ",\n"
        << "  \"gpu\": {\"name\": " << json_quote(info.gpu_name) << ", \"uuid\": " << json_quote(info.gpu_uuid)
        << ", \"bus\": " << json_quote(info.bus_id) << ", \"driver\": " << json_quote(info.driver)
        << ", \"nvml\": " << json_quote(info.nvml) << "},\n"
        << "  \"energy_source\": " << json_quote(info.energy_source) << ",\n"
        << "  \"seconds_per_run\": " << settings.seconds << ",\n"
        << "  \"warmup_seconds\": " << settings.warmup_seconds << ",\n"
        << "  \"repeats\": " << settings.repeats << ",\n"
        << "  \"max_decode_slowdown_pct\": " << num(settings.max_decode_slowdown_pct) << ",\n"
        << "  \"counter_aligned\": " << (settings.align_counter ? "true" : "false") << ",\n"
        << "  \"warmup\": {\"stable_rise_c\": " << num(settings.stable_rise_c)
        << ", \"stable_window_s\": " << settings.stable_window_s
        << ", \"max_warmup_s\": " << settings.max_warmup_s << "},\n"
        << "  \"kernels\": [\n";
    for (std::size_t i = 0; i < kernels.size(); ++i) {
        const auto& k = kernels[i];
        out << "    {\"load\": " << json_quote(load_name(k.kind)) << ", \"batch\": " << k.batch
            << ", \"warmup\": {\"measured\": " << (k.warmup.measured ? "true" : "false")
            << ", \"stable\": " << (k.warmup.stable ? "true" : "false")
            << ", \"seconds\": " << k.warmup.seconds << ", \"start_c\": " << k.warmup.start_c
            << ", \"end_c\": " << k.warmup.end_c << "}"
            << ", \"points\": [\n";
        for (std::size_t j = 0; j < k.points.size(); ++j) {
            const auto& p = k.points[j];
            out << "      {\"mhz\": " << p.mhz << ", \"actual_mhz\": " << json_list(p.actual)
                << ", \"mj_per_launch\": " << json_list(p.mj) << ", \"us_per_launch\": "
                << json_list(p.us) << ", \"watts\": " << json_list(p.watts)
                << ", \"temperature_c\": " << json_list(p.temp)
                << ", \"unaligned_runs\": " << p.unaligned << "}"
                << (j + 1 < k.points.size() ? "," : "") << "\n";
        }
        out << "    ]}" << (i + 1 < kernels.size() ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
}

}  // namespace kairos
