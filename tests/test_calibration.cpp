#include <doctest/doctest.h>

#include "kairos/dvfs/calibration.hpp"

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace kairos;

namespace {
// A new, empty folder for one test, removed at the end.
struct CalDir {
    fs::path path;
    CalDir() {
        path = fs::temp_directory_path() / ("kairos-cal-test-" + std::to_string(std::rand()));
        fs::create_directories(path);
    }
    ~CalDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
}  // namespace

TEST_CASE("calibration: write and read give the same values") {
    CalDir dir;
    Calibration c;
    c.decode_mhz = 1125;
    c.max_slowdown_pct = 5;
    c.energy_pct = -45.6;
    c.time_pct = 2.5;
    c.gpu_uuid = "GPU-a000d5b2";
    c.driver = "621.47";
    c.time = "2026-12-20T15:59:11.000Z";
    c.source = "kairos-sweep-20261220T155911Z.json";
    const std::string p = calibration_path(dir.path.string(), c.gpu_uuid);
    write_calibration(p, c);

    const auto r = read_calibration(p);
    REQUIRE(r);
    CHECK(r->decode_mhz == 1125);
    CHECK(r->max_slowdown_pct == doctest::Approx(5.0));
    CHECK(r->energy_pct == doctest::Approx(-45.6));
    CHECK(r->time_pct == doctest::Approx(2.5));
    CHECK(r->gpu_uuid == c.gpu_uuid);
    CHECK(r->driver == c.driver);
    CHECK(r->source == c.source);
}

TEST_CASE("calibration: no file or a damaged file gives nothing") {
    CalDir dir;
    CHECK_FALSE(read_calibration((dir.path / "missing.txt").string()));
    const auto p = dir.path / "bad.txt";
    std::ofstream(p) << "decode_mhz=0\ngpu_uuid=GPU-x\n";  // no driver, no clock
    CHECK_FALSE(read_calibration(p.string()));
}

TEST_CASE("calibration: only for the same GPU and driver") {
    Calibration c;
    c.gpu_uuid = "GPU-1";
    c.driver = "621.47";
    CHECK(calibration_matches(c, "GPU-1", "621.47"));
    CHECK_FALSE(calibration_matches(c, "GPU-2", "621.47"));  // another GPU
    CHECK_FALSE(calibration_matches(c, "GPU-1", "630.10"));  // a new driver
}

TEST_CASE("calibration: one file per GPU") {
    CHECK(calibration_path("d", "GPU-1") != calibration_path("d", "GPU-2"));
}
