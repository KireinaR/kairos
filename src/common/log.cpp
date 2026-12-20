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
        case Level::Error: return "error";
        case Level::Warn:  return "warn";
        case Level::Info:  return "info";
        case Level::Debug: return "debug";
    }
    return "?";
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
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900,
                  tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
    return buf;
}

// The fields after ts=... level=..., as one logfmt text.
std::string body(const char* component, const std::string& message, Fields fields) {
    std::string out = std::string("comp=") + quote(component) + " msg=" + quote(message);
    for (const auto& f : fields) out += ' ' + f.key + '=' + quote(f.value);
    return out;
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

std::string utc_now() { return timestamp(); }

std::string Field::format_double(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    return buf;
}

std::string quote(const std::string& value) {
    bool plain = !value.empty();
    for (unsigned char c : value)
        if (c <= ' ' || c == '=' || c == '"' || c == '\\' || c >= 0x7f) plain = false;
    if (plain) return value;

    std::string out = "\"";
    for (char c : value) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out + '"';
}

void write(Level level, const char* component, const std::string& message, Fields fields) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_active) return;
    const std::string ts = timestamp();
    const std::string rest = body(component, message, fields);

    if (g_file) {
        g_file << "ts=" << ts << " level=" << level_name(level) << ' ' << rest << '\n';
        g_file.flush();  // a crash must not lose the last lines
    }
    if (g_verbose) {
        std::cout.flush();  // keep the order of normal output and log lines
        std::cerr << term::dim() << "ts=" << ts << term::reset() << " level="
                  << level_colour(level) << level_name(level) << term::reset() << ' ' << rest
                  << '\n';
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
