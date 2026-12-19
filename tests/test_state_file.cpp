#include <doctest/doctest.h>

#include "kairos/platform/names.hpp"
#include "kairos/platform/state_file.hpp"

#include <filesystem>
#include <fstream>

using namespace kairos;
namespace fs = std::filesystem;

namespace {
// A fresh, empty folder for each test. Removed again at the end of the test.
struct TempDir {
    fs::path path;
    TempDir() : path(fs::temp_directory_path() / ("kairos_test_" + std::to_string(current_pid()))) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
}  // namespace

TEST_CASE("safe_name keeps letters and digits and replaces the rest") {
    CHECK(safe_name("00000000:01:00.0") == "00000000_01_00_0");
    CHECK(safe_name("abcXYZ019") == "abcXYZ019");
}

TEST_CASE("no state file means no record") {
    TempDir dir;
    StateFile f(dir.path.string(), "00000000:FF:00.0");
    CHECK_FALSE(f.read().has_value());
}

TEST_CASE("a written record reads back the same") {
    TempDir dir;
    StateFile f(dir.path.string(), "00000000:FF:00.0");
    f.write({1234, 900});
    const auto r = f.read();
    REQUIRE(r.has_value());
    CHECK(r->pid == 1234);
    CHECK(r->mhz == 900);
}

TEST_CASE("remove deletes the record, and a second remove is not an error") {
    TempDir dir;
    StateFile f(dir.path.string(), "00000000:FF:00.0");
    f.write({1234, 900});
    f.remove();
    CHECK_FALSE(f.read().has_value());
    CHECK_NOTHROW(f.remove());
}

TEST_CASE("a damaged state file gives no record") {
    TempDir dir;
    StateFile f(dir.path.string(), "00000000:FF:00.0");
    { std::ofstream(f.path()) << "not a record"; }
    CHECK_FALSE(f.read().has_value());
}

TEST_CASE("each GPU has its own state file") {
    TempDir dir;
    StateFile a(dir.path.string(), "00000000:01:00.0");
    StateFile b(dir.path.string(), "00000000:02:00.0");
    CHECK(a.path() != b.path());
    a.write({1, 900});
    CHECK_FALSE(b.read().has_value());
}
