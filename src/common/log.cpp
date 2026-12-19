#include "kairos/common/log.hpp"
#include "kairos/common/console.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace kairos::log {

namespace {

// When the file is larger than this at start, it moves to kairos.log.1.
// One old file is kept, so the log never grows without limit.
constexpr std::uintmax_t kRotateBytes = 1024 * 1024;

std::mutex g_mutex;
std::ofstream g_file;
std::string g_path;
bool g_verbose = false;
bool g_active = false;

const char* level_name(Level l) {
    switch (l) {
        case Level::Error: return "ERROR";
        case Level::Warn:  return "WARN ";
        case Level::Info:  return "INFO ";
        case Level::Debug: return "DEBUG";
    }
    return "?    ";
}

const char* level_colour(Level l) {
    switch (l) {
        case Level::Error: return term::red();
        case Level::Warn:  return term::yellow();
        case Level::Info:  return term::accent();
        case Level::Debug: return term::dim();
    }
    return "";
}

// ISO 8601 in UTC with milliseconds, for example 2026-12-19T11:35:12.345Z.
std::string timestamp() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t t = system_clock::to_time_t(now);
    const int ms = static_cast<int>(duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900,
                  tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
    return buf;
}

// "gpu" -> "gpu     ", so the messages line up.
std::string pad(const char* s, std::size_t w) {
    std::string r = s;
    if (r.size() < w) r.append(w - r.size(), ' ');
    return r;
}

}  // namespace

void init(const std::string& path, bool verbose) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_verbose = verbose;
    g_active = true;
    g_path.clear();
    if (g_file.is_open()) g_file.close();
    if (path.empty()) return;

    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    if (fs::exists(path, ec) && fs::file_size(path, ec) > kRotateBytes) {
        fs::rename(path, path + ".1", ec);  // replaces an older .1
    }
    g_file.open(path, std::ios::app);
    if (g_file) g_path = path;
}

const std::string& file() { return g_path; }

void write(Level level, const char* component, const std::string& message) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_active) return;
    const std::string ts = timestamp();
    const std::string comp = pad(component, 8);

    if (g_file) {
        g_file << ts << ' ' << level_name(level) << ' ' << comp << ' ' << message << '\n';
        g_file.flush();  // a crash must not lose the last lines
    }
    if (g_verbose) {
        std::cout.flush();  // keep the order of normal output and log lines
        std::cerr << term::dim() << ts << term::reset() << ' ' << level_colour(level)
                  << level_name(level) << term::reset() << ' ' << comp << ' ' << message << '\n';
    }
}

std::string default_path() {
#ifdef _WIN32
    const char* base = std::getenv("ProgramData");
    return (fs::path(base ? base : "C:\\ProgramData") / "kairos" / "kairos.log").string();
#else
    if (geteuid() == 0) return "/var/log/kairos.log";
    if (const char* xdg = std::getenv("XDG_STATE_HOME"); xdg && *xdg)
        return (fs::path(xdg) / "kairos" / "kairos.log").string();
    const char* home = std::getenv("HOME");
    if (!home || !*home) return "";
    return (fs::path(home) / ".local" / "state" / "kairos" / "kairos.log").string();
#endif
}

}  // namespace kairos::log
