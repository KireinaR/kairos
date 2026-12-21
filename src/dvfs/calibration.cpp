#include "kairos/dvfs/calibration.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"
#include "kairos/platform/names.hpp"
#include "kairos/platform/state_file.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <map>

namespace fs = std::filesystem;

namespace kairos {

std::string default_data_dir() {
#ifdef _WIN32
    const char* base = std::getenv("ProgramData");
    return (fs::path(base ? base : "C:\\ProgramData") / "kairos").string();
#else
    return "/var/lib/kairos";
#endif
}

std::string calibration_path(const std::string& dir, const std::string& gpu_uuid,
                             const std::string& model) {
    std::string name = "calibration-" + safe_name(gpu_uuid);
    if (!model.empty()) name += "-" + safe_name(model);
    return (fs::path(dir) / (name + ".txt")).string();
}

namespace {

std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    return buf;
}

}  // namespace

void write_calibration(const std::string& path, const Calibration& c) {
    ensure_safe_dir(fs::path(path).parent_path().string());
    std::ofstream out(path, std::ios::trunc);
    if (!out) throw Error(Code::StateWrite, "cannot write the calibration file " + path,
                          "the file cannot be opened", "run as administrator");
    out << "# Kairos calibration, written by \"kairos calibrate\". Calibrate again to change it.\n"
        << "gpu_uuid=" << c.gpu_uuid << "\n"
        << "model=" << c.model << "\n"
        << "driver=" << c.driver << "\n"
        << "decode_mhz=" << c.decode_mhz << "\n"
        << "max_slowdown_pct=" << num(c.max_slowdown_pct) << "\n"
        << "energy_pct=" << num(c.energy_pct) << "\n"
        << "time_pct=" << num(c.time_pct) << "\n"
        << "time=" << c.time << "\n"
        << "source=" << c.source << "\n";
    if (!out) throw Error(Code::StateWrite, "cannot write the calibration file " + path, "the write failed");
    log::info("calibration", "saved", {{"path", path}, {"model", c.model}, {"decode_mhz", c.decode_mhz}});
}

std::optional<Calibration> read_calibration(const std::string& path) {
    std::ifstream in(path);
    if (!in) return std::nullopt;
    std::map<std::string, std::string> kv;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();  // a file edited on Windows
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find('=');
        if (eq != std::string::npos) kv[line.substr(0, eq)] = line.substr(eq + 1);
    }
    Calibration c;
    c.gpu_uuid = kv["gpu_uuid"];
    c.driver = kv["driver"];
    c.model = kv["model"];  // not in files of Kairos 0.1: empty, any model
    c.time = kv["time"];
    c.source = kv["source"];
    c.decode_mhz = std::atoi(kv["decode_mhz"].c_str());
    c.max_slowdown_pct = std::atof(kv["max_slowdown_pct"].c_str());
    c.energy_pct = std::atof(kv["energy_pct"].c_str());
    c.time_pct = std::atof(kv["time_pct"].c_str());
    if (c.gpu_uuid.empty() || c.driver.empty() || c.decode_mhz <= 0) {
        log::warn("calibration", "ignored a damaged calibration file", {{"path", path}});
        return std::nullopt;
    }
    return c;
}

std::vector<Calibration> read_calibrations(const std::string& dir, const std::string& gpu_uuid) {
    std::vector<Calibration> out;
    const std::string prefix = "calibration-" + safe_name(gpu_uuid);
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        const std::string name = e.path().filename().string();
        // calibration-<uuid>.txt or calibration-<uuid>-<model>.txt
        if (name.rfind(prefix, 0) != 0 || e.path().extension() != ".txt") continue;
        const std::string rest = name.substr(prefix.size());
        if (rest != ".txt" && rest[0] != '-') continue;  // another GPU whose id starts the same
        if (auto c = read_calibration(e.path().string())) out.push_back(*c);
    }
    std::sort(out.begin(), out.end(), [](const Calibration& a, const Calibration& b) { return a.model < b.model; });
    return out;
}

std::optional<Calibration> find_calibration(const std::string& dir, const std::string& gpu_uuid,
                                            const std::string& model) {
    if (!model.empty())
        if (auto c = read_calibration(calibration_path(dir, gpu_uuid, model))) return c;
    return read_calibration(calibration_path(dir, gpu_uuid));
}

bool calibration_matches(const Calibration& c, const std::string& gpu_uuid,
                         const std::string& driver) {
    return c.gpu_uuid == gpu_uuid && c.driver == driver;
}

}  // namespace kairos
