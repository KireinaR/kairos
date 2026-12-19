#include "kairos/platform/owner_lock.hpp"
#include "kairos/common/log.hpp"
#include "kairos/platform/names.hpp"
#include "kairos/platform/state_file.hpp"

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

OwnerLock::OwnerLock(const std::string& bus_id) {
#ifdef _WIN32
    name_ = "Global\\kairos-gpu-" + safe_name(bus_id);
    HANDLE h = CreateMutexA(nullptr, FALSE, name_.c_str());
    if(h == nullptr) {
        throw std::runtime_error("CreateMutex failed for " + name_ + " (error " + std::to_string(GetLastError()) + ")");
    }
    if(GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(h);
        log::debug("owner", "busy: " + name_);
        return;
    }
    handle_ = h;
    acquired_ = true;
    log::debug("owner", "acquired " + name_);
#else
    const std::string dir = default_state_dir();
    name_ = dir + "/kairos-gpu-" + safe_name(bus_id) + ".lock";

    if (geteuid() == 0) {
        ensure_safe_dir(dir);
        fd_ = open(name_.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
    } else {
        // A normal user cannot create files in /run/kairos. It can only check
        // a lock file that root made. No file means no Kairos owns the GPU.
        fd_ = open(name_.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd_ < 0 && errno == ENOENT) {
            acquired_ = true;
            log::debug("owner", "free (no lock file): " + name_);
            return;
        }
    }
    if (fd_ < 0) {
        throw std::runtime_error("cannot open " + name_ + ": " + std::strerror(errno));
    }
    if (flock(fd_, LOCK_EX | LOCK_NB) != 0) {
        const int err = errno;
        close(fd_);
        fd_ = -1;
        if (err == EWOULDBLOCK) {  // another process owns this GPU
            log::debug("owner", "busy: " + name_);
            return;
        }
        throw std::runtime_error("flock failed for " + name_ + ": " + std::strerror(err));
    }
    acquired_ = true;
    log::debug("owner", "acquired " + name_);
#endif
}

OwnerLock::~OwnerLock() {
    if (acquired_) log::debug("owner", "released " + name_);
#ifdef _WIN32
    if (handle_ != nullptr) CloseHandle(static_cast<HANDLE>(handle_));
#else
    if (fd_ >= 0) close(fd_);
#endif
}

}