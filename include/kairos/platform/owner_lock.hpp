#pragma once
#include <string>

namespace kairos {

// A system-wide lock for one GPU. Only one process can hold the lock for a
// given GPU at a time. The operating system releases the lock when the
// process stops, also after a crash.
class OwnerLock {
public:
    // Try to take the lock for the GPU with this PCI bus ID.
    // Does not wait. Check acquired() for the result.
    // Throws std::runtime_error if the lock cannot be created at all.
    explicit OwnerLock(const std::string& bus_id);

    // Releases the lock.
    ~OwnerLock();

    OwnerLock(const OwnerLock&) = delete;
    OwnerLock& operator=(const OwnerLock&) = delete;

    // True if this process now owns the GPU.
    bool acquired() const { return acquired_; }

    // The name of the lock, for messages.
    const std::string& name() const { return name_; }

private:
    std::string name_;
    bool acquired_ = false;
    void* handle_ = nullptr;  // Windows: mutex handle
    int fd_ = -1;             // Linux: lock file descriptor
};

}  // namespace kairos