#include "kairos/platform/process.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"

#include <cerrno>
#include <cstring>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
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

namespace {

#ifdef _WIN32
using Fd = HANDLE;
const Fd kNoFd = nullptr;
void close_fd(Fd& f) { if (f) { CloseHandle(f); f = nullptr; } }
#else
using Fd = int;
const Fd kNoFd = -1;
void close_fd(Fd& f) { if (f >= 0) { ::close(f); f = -1; } }
#endif

// Reads a pipe until the program closes it, into `text`.
void read_all(Fd fd, std::string* text) {
    char buf[4096];
    for (;;) {
#ifdef _WIN32
        DWORD n = 0;
        if (!ReadFile(fd, buf, sizeof(buf), &n, nullptr) || n == 0) break;
#else
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
#endif
        text->append(buf, static_cast<std::size_t>(n));
    }
}

// A pipe: the program writes to `write`, Kairos reads from `read`.
struct Pipe {
    Fd read = kNoFd;
    Fd write = kNoFd;

    explicit Pipe(const std::string& program) {
#ifdef _WIN32
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};  // the program inherits the write end
        if (!CreatePipe(&read, &write, &sa, 0))
            throw Error(Code::ProcessStart, "cannot start " + program,
                        "CreatePipe failed, Windows error " + std::to_string(GetLastError()));
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);  // only Kairos reads
#else
        int fds[2];
        if (pipe2(fds, O_CLOEXEC) != 0)
            throw Error(Code::ProcessStart, "cannot start " + program,
                        std::string("pipe: ") + std::strerror(errno));
        read = fds[0];
        write = fds[1];
#endif
    }
    ~Pipe() {
        close_fd(read);
        close_fd(write);
    }
    Pipe(const Pipe&) = delete;
    Pipe& operator=(const Pipe&) = delete;
};

}  // namespace

struct ChildProcess::Pipes {
    Pipe out_pipe, err_pipe;
    std::string out, err;
    std::thread out_reader, err_reader;

    explicit Pipes(const std::string& program) : out_pipe(program), err_pipe(program) {}

    // After the program has started: close our copy of the write ends, so a
    // read ends when the program ends, then read in the background.
    void start_reading() {
        close_fd(out_pipe.write);
        close_fd(err_pipe.write);
        out_reader = std::thread(read_all, out_pipe.read, &out);
        err_reader = std::thread(read_all, err_pipe.read, &err);
    }

    void finish() {
        if (out_reader.joinable()) out_reader.join();
        if (err_reader.joinable()) err_reader.join();
    }

    ~Pipes() { finish(); }
};

ChildProcess::ChildProcess(const std::vector<std::string>& args, Output output) {
    if (args.empty()) throw Error(Code::ProcessStart, "no program to start");
    if (output == Output::Capture) pipes_ = std::make_unique<Pipes>(args[0]);
#ifdef _WIN32
    std::string cmd = windows_command_line(args);
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    if (pipes_) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = pipes_->out_pipe.write;
        si.hStdError = pipes_->err_pipe.write;
    }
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
        if (pipes_) {  // dup2 clears O_CLOEXEC on the new descriptors
            dup2(pipes_->out_pipe.write, STDOUT_FILENO);
            dup2(pipes_->err_pipe.write, STDERR_FILENO);
        }
        execvp(argv[0], argv.data());
        _exit(127);  // the shell convention for "command not found"
    }
    pid_ = static_cast<long>(p);
#endif
    if (pipes_) pipes_->start_reading();
    log::info("process", "started",
              {{"pid", pid_}, {"program", args[0]}, {"capture", output == Output::Capture}});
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
    if (pipes_) pipes_->finish();  // the rest of the output
    log::info("process", "stopped", {{"pid", pid_}, {"exit_code", *exit_code_}});
    return exit_code_;
}

const std::string& ChildProcess::out() const {
    static const std::string empty;
    return pipes_ ? pipes_->out : empty;
}

const std::string& ChildProcess::err() const {
    static const std::string empty;
    return pipes_ ? pipes_->err : empty;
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
    // pipes_ is destroyed after this: its threads end when the program has ended.
}

}  // namespace kairos
