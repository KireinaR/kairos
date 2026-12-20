#include "kairos/platform/process.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"

#include <cerrno>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kairos {

std::string windows_command_line(const std::vector<std::string>& args) {
    std::string out;
    for (const auto& a : args) {
        if (!out.empty()) out += ' ';
        const bool quote = a.empty() || a.find_first_of(" \t\"") != std::string::npos;
        if (!quote) {
            out += a;
            continue;
        }
        // The rules of CommandLineToArgvW: backslashes are literal, except
        // before a quote, where they must be doubled.
        out += '"';
        std::size_t slashes = 0;
        for (char c : a) {
            if (c == '\\') {
                ++slashes;
            } else if (c == '"') {
                out.append(slashes * 2 + 1, '\\');
                out += '"';
                slashes = 0;
            } else {
                out.append(slashes, '\\');
                out += c;
                slashes = 0;
            }
        }
        out.append(slashes * 2, '\\');  // before the closing quote
        out += '"';
    }
    return out;
}

ChildProcess::ChildProcess(const std::vector<std::string>& args) {
    if (args.empty()) throw Error(Code::ProcessStart, "no program to start");
#ifdef _WIN32
    std::string cmd = windows_command_line(args);
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi))
        throw Error(Code::ProcessStart, "cannot start " + args[0],
                    "CreateProcess failed, Windows error " + std::to_string(GetLastError()),
                    "check the path of the program");
    CloseHandle(pi.hThread);
    handle_ = pi.hProcess;
    pid_ = static_cast<long>(pi.dwProcessId);
#else
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    const pid_t p = fork();
    if (p < 0)
        throw Error(Code::ProcessStart, "cannot start " + args[0],
                    std::string("fork: ") + std::strerror(errno));
    if (p == 0) {
        execvp(argv[0], argv.data());
        _exit(127);  // the shell convention for "command not found"
    }
    pid_ = static_cast<long>(p);
#endif
    log::info("process", "started", {{"pid", pid_}, {"program", args[0]}});
}

std::optional<int> ChildProcess::poll() {
    if (exit_code_) return exit_code_;
#ifdef _WIN32
    if (WaitForSingleObject(static_cast<HANDLE>(handle_), 0) != WAIT_OBJECT_0) return std::nullopt;
    DWORD code = 0;
    GetExitCodeProcess(static_cast<HANDLE>(handle_), &code);
    exit_code_ = static_cast<int>(code);
#else
    int status = 0;
    const pid_t r = waitpid(static_cast<pid_t>(pid_), &status, WNOHANG);
    if (r == 0) return std::nullopt;
    if (r < 0) exit_code_ = -1;
    else if (WIFEXITED(status)) exit_code_ = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) exit_code_ = 128 + WTERMSIG(status);  // the shell convention
    else exit_code_ = -1;
#endif
    log::info("process", "stopped", {{"pid", pid_}, {"exit_code", *exit_code_}});
    return exit_code_;
}

ChildProcess::~ChildProcess() {
#ifdef _WIN32
    if (handle_) {
        if (!exit_code_) WaitForSingleObject(static_cast<HANDLE>(handle_), INFINITE);
        CloseHandle(static_cast<HANDLE>(handle_));
    }
#else
    if (pid_ > 0 && !exit_code_) {
        int status = 0;
        waitpid(static_cast<pid_t>(pid_), &status, 0);
    }
#endif
}

}  // namespace kairos
