#include <doctest/doctest.h>

#include "kairos/common/error.hpp"
#include "kairos/platform/process.hpp"

#include <chrono>
#include <string>
#include <thread>
#include <vector>

using kairos::ChildProcess;
using kairos::windows_command_line;

TEST_CASE("process: Windows command line quoting") {
    CHECK(windows_command_line({"llama-bench.exe", "-m", "model.gguf"}) == "llama-bench.exe -m model.gguf");
    CHECK(windows_command_line({"C:\\My Files\\a.exe"}) == "\"C:\\My Files\\a.exe\"");
    CHECK(windows_command_line({"say", "a \"b\""}) == "say \"a \\\"b\\\"\"");
    CHECK(windows_command_line({"x", ""}) == "x \"\"");
    // A backslash before the closing quote is doubled, so it does not escape it.
    CHECK(windows_command_line({"C:\\dir with space\\"}) == "\"C:\\dir with space\\\\\"");
}

// Waits for the program, at most 10 s.
static int wait_for(ChildProcess& p) {
    for (int i = 0; i < 1000; ++i) {
        if (const auto c = p.poll()) return *c;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return -999;
}

TEST_CASE("process: the exit code of the program is returned") {
#ifdef _WIN32
    ChildProcess ok({"cmd", "/c", "exit 0"});
    ChildProcess three({"cmd", "/c", "exit 3"});
#else
    ChildProcess ok({"sh", "-c", "exit 0"});
    ChildProcess three({"sh", "-c", "exit 3"});
#endif
    CHECK(wait_for(ok) == 0);
    CHECK(wait_for(three) == 3);
    CHECK(three.poll() == 3);  // the same answer again
}

TEST_CASE("process: no program is an error") {
    try {
        ChildProcess p({});
        FAIL("no error");
    } catch (const kairos::Error& e) {
        CHECK(e.code() == kairos::Code::ProcessStart);
    }
}

TEST_CASE("process: output can be captured") {
#ifdef _WIN32
    ChildProcess p({"cmd", "/c", "echo out-text & echo err-text 1>&2"}, kairos::Output::Capture);
#else
    ChildProcess p({"sh", "-c", "echo out-text; echo err-text 1>&2"}, kairos::Output::Capture);
#endif
    CHECK(wait_for(p) == 0);
    CHECK(p.out().find("out-text") != std::string::npos);
    CHECK(p.out().find("err-text") == std::string::npos);
    CHECK(p.err().find("err-text") != std::string::npos);
}

TEST_CASE("process: a large output does not block the program") {
    // More than a pipe buffer (64 KiB): this hangs if nobody reads the pipe.
#ifdef _WIN32
    ChildProcess p({"cmd", "/c", "for /L %i in (1,1,20000) do @echo line-%i"}, kairos::Output::Capture);
#else
    ChildProcess p({"sh", "-c", "i=0; while [ $i -lt 20000 ]; do echo line-$i; i=$((i+1)); done"},
                   kairos::Output::Capture);
#endif
    CHECK(wait_for(p) == 0);
    CHECK(p.out().size() > 100000);
    CHECK(p.out().find("line-19999") != std::string::npos);
}

TEST_CASE("process: nothing is captured with the console") {
#ifdef _WIN32
    ChildProcess p({"cmd", "/c", "exit 0"});
#else
    ChildProcess p({"sh", "-c", "exit 0"});
#endif
    CHECK(wait_for(p) == 0);
    CHECK(p.out().empty());
}
