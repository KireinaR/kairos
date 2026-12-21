#include <doctest/doctest.h>

#include "cli.hpp"

#include <initializer_list>
#include <string>
#include <vector>

using kairos::Code;
using kairos::LoadKind;
using namespace kairos::tools;

// parse_args with a command line written as words, without "kairos".
static Args parse(std::initializer_list<const char*> words) {
    std::vector<std::string> store{"kairos"};
    for (const char* w : words) store.emplace_back(w);
    std::vector<char*> argv;
    for (auto& s : store) argv.push_back(s.data());
    return parse_args(static_cast<int>(argv.size()), argv.data());
}

// The code of the kairos::Error that parse throws, or 0 if it does not throw.
static int error_code(std::initializer_list<const char*> words) {
    try {
        parse(words);
        return 0;
    } catch (const kairos::Error& e) {
        return static_cast<int>(e.code());
    }
}

TEST_CASE("cli: no command is status") {
    CHECK(parse({}).cmd == Command::Status);
    CHECK(parse({"status"}).cmd == Command::Status);
}

TEST_CASE("cli: lock reads MHz and seconds") {
    const auto a = parse({"lock", "900", "10"});
    CHECK(a.cmd == Command::Lock);
    CHECK(a.mhz == 900);
    CHECK(a.secs == 10);
    CHECK(parse({"lock", "900"}).secs == 5);  // default
}

TEST_CASE("cli: -v can be anywhere") {
    CHECK(parse({"-v", "lock", "900"}).verbose);
    CHECK(parse({"lock", "--verbose", "900"}).mhz == 900);
    CHECK_FALSE(parse({"lock", "900"}).verbose);
}

TEST_CASE("cli: bench energy and sweep take their values in any order") {
    const auto a = parse({"bench", "energy", "memory", "7"});
    const auto b = parse({"bench", "energy", "7", "memory"});
    CHECK(a.cmd == Command::BenchEnergy);
    CHECK(a.load == LoadKind::Memory);
    CHECK(a.secs == 7);
    CHECK(b.load == a.load);
    CHECK(b.secs == a.secs);

    const auto s = parse({"bench", "sweep"});
    CHECK(s.cmd == Command::BenchSweep);
    CHECK(s.both_loads);
    CHECK(s.secs == 3);  // the sweep default
    const auto m = parse({"bench", "sweep", "5", "compute"});
    CHECK_FALSE(m.both_loads);
    CHECK(m.load == LoadKind::Compute);
    CHECK(m.secs == 5);
}

TEST_CASE("cli: mistakes give the right code") {
    CHECK(error_code({"lokc"}) == 101);                // unknown command
    CHECK(error_code({"bench"}) == 101);               // no test name
    CHECK(error_code({"bench", "xyz"}) == 101);        // unknown test
    CHECK(error_code({"status", "x"}) == 102);         // too many arguments
    CHECK(error_code({"lock"}) == 102);                // MHz missing
    CHECK(error_code({"lock", "abc"}) == 103);         // not a number
    CHECK(error_code({"lock", "900x"}) == 103);        // not a whole number
    CHECK(error_code({"lock", "900", "0"}) == 104);    // seconds must be > 0
    CHECK(error_code({"bench", "sweep", "-1"}) == 104);
    CHECK(error_code({"lock", "900", "5"}) == 0);
}

TEST_CASE("cli: exit codes follow the error code") {
    CHECK(exit_code_for(Code::UnknownCommand) == kUsage);
    CHECK(exit_code_for(Code::ClockOutOfRange) == kUsage);
    CHECK(exit_code_for(Code::Busy) == kBusy);
    CHECK(exit_code_for(Code::LockFailed) == kError);
}

TEST_CASE("cli: bench run takes the program after --, unchanged") {
    const auto a = parse({"bench", "run", "--", "llama-bench.exe", "-m", "m.gguf", "-v", "--", "x"});
    CHECK(a.cmd == Command::BenchRun);
    CHECK(a.command == std::vector<std::string>{"llama-bench.exe", "-m", "m.gguf", "-v", "--", "x"});
    CHECK_FALSE(a.verbose);  // -v after -- belongs to the program
    CHECK(parse({"-v", "bench", "run", "--", "p"}).verbose);
    CHECK(error_code({"bench", "run"}) == 102);        // no program
    CHECK(error_code({"bench", "run", "x", "--", "p"}) == 102);
}

TEST_CASE("cli: calibrate takes options before -- and the command after") {
    const auto a = parse({"calibrate", "--max-slowdown", "3", "--force", "--", "llama-bench", "-m", "m.gguf"});
    CHECK(a.cmd == Command::Calibrate);
    CHECK(a.max_slowdown_pct == 3);
    CHECK(a.force);
    CHECK(a.command == std::vector<std::string>{"llama-bench", "-m", "m.gguf"});
    const auto d = parse({"calibrate", "--", "llama-bench"});
    CHECK(d.max_slowdown_pct == 5);
    CHECK_FALSE(d.force);
    CHECK(error_code({"calibrate"}) == 102);                                  // no command
    CHECK(error_code({"calibrate", "--max-slowdown", "--", "x"}) == 102);    // no value
    CHECK(error_code({"calibrate", "--max-slowdown", "0", "--", "x"}) == 104);
    CHECK(error_code({"calibrate", "--max-slowdown", "abc", "--", "x"}) == 103);
    CHECK(error_code({"calibrate", "--fast", "--", "x"}) == 101);
}
