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

TEST_CASE("calibration: one file per GPU and model, with the model inside") {
    CalDir dir;
    const std::string uuid = "GPU-a000d5b2-2020-1665-f2cd-00c30b103d3d";
    const std::string small = "qwen2 1.5B Q4_K - Medium", big = "qwen2 3B Q4_K - Medium";
    CHECK(calibration_path(dir.path.string(), uuid, small) != calibration_path(dir.path.string(), uuid, big));
    CHECK(calibration_path(dir.path.string(), uuid, small) != calibration_path(dir.path.string(), uuid));
    const auto name = std::filesystem::path(calibration_path(dir.path.string(), uuid, small)).filename().string();
    CHECK(name.find(' ') == std::string::npos);  // safe as a file name

    Calibration a; a.gpu_uuid = uuid; a.driver = "621.47"; a.model = small; a.decode_mhz = 1575;
    Calibration b = a; b.model = big; b.decode_mhz = 1402;
    write_calibration(calibration_path(dir.path.string(), uuid, small), a);
    write_calibration(calibration_path(dir.path.string(), uuid, big), b);
    const auto ra = read_calibration(calibration_path(dir.path.string(), uuid, small));
    const auto rb = read_calibration(calibration_path(dir.path.string(), uuid, big));
    REQUIRE(ra);
    REQUIRE(rb);
    CHECK(ra->decode_mhz == 1575);
    CHECK(ra->model == small);
    CHECK(rb->decode_mhz == 1402);
    CHECK(rb->model == big);
}

TEST_CASE("calibration: every model of one GPU is listed, other GPUs are not") {
    CalDir dir;
    const std::string d = dir.path.string(), uuid = "GPU-aaaa";
    Calibration any; any.gpu_uuid = uuid; any.driver = "621.47"; any.decode_mhz = 1125;
    Calibration a = any; a.model = "qwen2 3B Q4_K - Medium"; a.decode_mhz = 1402;
    Calibration b = any; b.model = "qwen2 1.5B Q4_K - Medium"; b.decode_mhz = 1575;
    Calibration other = any; other.gpu_uuid = "GPU-aaaab"; other.decode_mhz = 900;  // id starts the same
    write_calibration(calibration_path(d, uuid), any);
    write_calibration(calibration_path(d, uuid, a.model), a);
    write_calibration(calibration_path(d, uuid, b.model), b);
    write_calibration(calibration_path(d, other.gpu_uuid), other);

    const auto all = read_calibrations(d, uuid);
    REQUIRE(all.size() == 3);
    CHECK(all[0].model.empty());  // sorted by model: "any model" first
    CHECK(all[1].decode_mhz == 1575);
    CHECK(all[2].decode_mhz == 1402);
}

TEST_CASE("calibration: a model uses its own, else the one for any model") {
    CalDir dir;
    const std::string d = dir.path.string(), uuid = "GPU-bbbb";
    Calibration any; any.gpu_uuid = uuid; any.driver = "621.47"; any.decode_mhz = 1125;
    Calibration a = any; a.model = "qwen2 3B Q4_K - Medium"; a.decode_mhz = 1402;
    CHECK_FALSE(find_calibration(d, uuid, a.model));  // nothing yet
    write_calibration(calibration_path(d, uuid, a.model), a);
    CHECK(find_calibration(d, uuid, a.model)->decode_mhz == 1402);
    CHECK_FALSE(find_calibration(d, uuid, "llama 8B Q4_0"));  // no own, no "any model"
    write_calibration(calibration_path(d, uuid), any);
    CHECK(find_calibration(d, uuid, "llama 8B Q4_0")->decode_mhz == 1125);
    CHECK(find_calibration(d, uuid, "")->decode_mhz == 1125);
}
