#pragma once
// Starts another program and waits for it, on Windows and Linux. The program
// uses the same console, environment and working folder as Kairos.
#include <optional>
#include <string>
#include <vector>

namespace kairos {

class ChildProcess {
public:
    // Starts the program. args[0] is the program, the rest are its arguments.
    // Throws kairos::Error (KRS-406) if it cannot start.
    explicit ChildProcess(const std::vector<std::string>& args);

    // Waits for the program if it still runs.
    ~ChildProcess();

    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    // The exit code if the program has stopped, else nothing. Does not wait.
    std::optional<int> poll();

    long pid() const { return pid_; }

private:
    long pid_ = 0;
    void* handle_ = nullptr;          // Windows: process handle
    std::optional<int> exit_code_;
};

// The arguments as one command line, as Windows programs read it: each
// argument in quotes if it has a space or a quote, with \ and " escaped.
std::string windows_command_line(const std::vector<std::string>& args);

}  // namespace kairos
