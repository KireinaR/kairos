#include "kairos/state_file.hpp"
#include "kairos/log.hpp"
#include "kairos/names.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace kairos {

StateFile::StateFile(const std::string &dir, const std::string &bus_id)
    : path_((fs::path(dir) / ("kairos-gpu-" + safe_name(bus_id) + ".state")).string()) {}

std::optional<LockRecord> StateFile::read() const {
    std::ifstream in(path_);
    if(!in) return std::nullopt;
    LockRecord r;
    if (!(in >> r.pid >> r.mhz)) {
        log::warn("state", "ignored a damaged file: " + path_);
        return std::nullopt;
    }
    log::debug("state", "read pid " + std::to_string(r.pid) + ", " + std::to_string(r.mhz) +
                            " MHz from " + path_);
    return r;
}

void StateFile::write(const LockRecord& record) const {
    std::error_code ec;
    fs::create_directories(fs::path(path_).parent_path(), ec);
    std::ofstream out(path_, std::ios::trunc);
    if (!out) throw std::runtime_error("cannot write " + path_);
    out << record.pid << ' ' << record.mhz << '\n';
    if (!out) throw std::runtime_error("cannot write " + path_);
    log::debug("state", "wrote pid " + std::to_string(record.pid) + ", " +
                            std::to_string(record.mhz) + " MHz to " + path_);
}

void StateFile::remove() const {
    std::error_code ec;
    if (fs::remove(path_, ec)) log::debug("state", "removed " + path_);
}

std::string default_state_dir() {
#ifdef _WIN32
    char* base = std::getenv("ProgramData");
    return (fs::path(base ? base : "C:\\ProgramData") / "kairos").string();
#else
    return "/tmp";
#endif
}

long current_pid() {
    #ifdef _WIN32
        return static_cast<long>(GetCurrentProcessId());
    #else
        return static_cast<long>(getpid());
    #endif
}

} //namespace kairos