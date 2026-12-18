#include "kairos/owner_lock.hpp"

#include <cerrno>
#include <cstring>
#include <string>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace kairos {

namespace {

// "00000000:01:00.0" -> "00000000_01_00_0"
std::string safe_name(const std::string& bus_id) {
    std::string out;
    for(char ch : bus_id) {
        const bool ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        out += ok ? ch : '_';
    }
    return out;
    }

} //namespace

OwnerLock::OwnerLock(const std::string& bus_id) {
#ifdef _WIN32
    name_ = "Global\\kairos-gpu-" + safe_name(bus_id);
    HANDLE h = CreateMutexA(nullptr, FALSE, name_.c_str());
    if(h == nullptr) {
        throw std::runtime_error("CreateMutex failed for " + name_ + " (error " + std::to_string(GetLastError()) + ")");
    }
    if(GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(h);
        return;
    }
    handle_ = h;
    acquired_ = true;
#else
name_ = "/tmp/kairos-gpu-" + safe_name(bus_id) + ".lock";
    fd_ = open(name_.c_str(), O_RDWR | O_CREAT, 0644);
    if (fd_ < 0) {
        throw std::runtime_error("cannot open " + name_ + ": " + std::strerror(errno));
    }
    if (flock(fd_, LOCK_EX | LOCK_NB) != 0) {
        const int err = errno;
        close(fd_);
        fd_ = -1;
        if (err == EWOULDBLOCK) return;  // another process owns this GPU
        throw std::runtime_error("flock failed for " + name_ + ": " + std::strerror(err));
    }
    acquired_ = true;
#endif
}

OwnerLock::~OwnerLock() {
#ifdef _WIN32
    if (handle_ != nullptr) CloseHandle(static_cast<HANDLE>(handle_));
#else
    if (fd_ >= 0) close(fd_);
#endif
}

}