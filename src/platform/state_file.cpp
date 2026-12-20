#include "kairos/platform/state_file.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"
#include "kairos/platform/names.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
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
        log::warn("state", "ignored a damaged state file", {{"path", path_}});
        return std::nullopt;
    }
    log::debug("state", "read", {{"path", path_}, {"pid", r.pid}, {"mhz", r.mhz}});
    return r;
}

void StateFile::write(const LockRecord& record) const {
    ensure_safe_dir(fs::path(path_).parent_path().string());
    std::ofstream out(path_, std::ios::trunc);
    if (!out) throw Error(Code::StateWrite, "cannot write the state file " + path_, "the file cannot be opened",
                          "run as administrator");
    out << record.pid << ' ' << record.mhz << '\n';
    if (!out) throw Error(Code::StateWrite, "cannot write the state file " + path_, "the write failed");
    log::debug("state", "wrote", {{"path", path_}, {"pid", record.pid}, {"mhz", record.mhz}});
}

void StateFile::remove() const {
    std::error_code ec;
    if (fs::remove(path_, ec)) log::debug("state", "removed", {{"path", path_}});
}

std::string default_state_dir() {
#ifdef _WIN32
    char* base = std::getenv("ProgramData");
    return (fs::path(base ? base : "C:\\ProgramData") / "kairos").string();
#else
    return "/run/kairos";
#endif
}

void ensure_safe_dir(const std::string& dir) {
#ifdef _WIN32
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) throw Error(Code::StateWrite, "cannot create the state folder " + dir, ec.message(),
                        "run as administrator");
#else
    if (mkdir(dir.c_str(), 0755) != 0 && errno != EEXIST)
        throw Error(Code::StateWrite, "cannot create the state folder " + dir,
                    std::string("mkdir: ") + std::strerror(errno), "run with sudo");

    struct stat st{};
    if (lstat(dir.c_str(), &st) != 0)
        throw Error(Code::StateWrite, "cannot check the state folder " + dir,
                    std::string("lstat: ") + std::strerror(errno));
    if (!S_ISDIR(st.st_mode))
        throw Error(Code::StateUnsafe, "the state folder " + dir + " is not safe",
                    "it is not a real folder (it can be a link)", "remove it; Kairos creates it again");
    if (st.st_uid != 0 && st.st_uid != geteuid())
        throw Error(Code::StateUnsafe, "the state folder " + dir + " is not safe",
                    "it is owned by another user", "remove it; Kairos creates it again");
    if (st.st_mode & (S_IWGRP | S_IWOTH))
        throw Error(Code::StateUnsafe, "the state folder " + dir + " is not safe",
                    "other users can write to it", "chmod 755 " + dir);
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