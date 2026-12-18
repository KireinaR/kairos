#pragma once
#include <optional>
#include <string>

namespace kairos {

// What Kairos records while it holds a clock lock.
struct LockRecord {
    long pid = 0; // the process id that locked the clock
    int mhz = 0; // the locked SM clock
};

// A small file that exists only while Kairos has a clock lock on one GPU.
// If Kairos stops without a reset (for example "End task"), the file stays.
// The next Kairos that owns the GPU finds it, resets the clock and removes it.
class StateFile {
public:
    StateFile(const std::string& dir, const std::string& bus_id);

    // The record, or nothing if there is no file or the file is not valid.
    std::optional<LockRecord> read() const;
    // Write the record. Throws std::runtime_error on failure.
    void write(const LockRecord& record) const;

    // Remove the file. No error if there is no file.
    void remove() const;

    const std::string& path() const { return path_; }

private:
    std::string path_;

};

// The folder for state files on this platform.
std::string default_state_dir();

// The ID of this process.
long current_pid();

} //namespace kairos