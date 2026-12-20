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
