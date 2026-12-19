#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "fake_gpu.hpp"
#include "kairos/dvfs/clock_controller.hpp"
#include "kairos/dvfs/clocks.hpp"

#include <cstdint>
#include <vector>

using namespace kairos;

namespace {
struct FakeTime {
    std::int64_t t = 1000;
    ClockController::NowFn fn() { return [this] { return t; }; }
};
}  // namespace

TEST_CASE("starts idle and makes no GPU calls") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());
    CHECK(c.phase() == Phase::Idle);
    CHECK(gpu.calls.empty());
}

TEST_CASE("default decode clock is 45% of max") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());
    CHECK(c.decode_mhz() == 900);
}

TEST_CASE("a large batch is prefill and does not lock the clock") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());
    c.on_batch(500);
    CHECK(c.phase() == Phase::Prefill);
    CHECK(gpu.calls.empty());
}

TEST_CASE("a one-token batch is decode and locks the decode clock") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());
    c.on_batch(1);
    CHECK(c.phase() == Phase::Decode);
    CHECK(gpu.calls == std::vector<int>{900});
}

TEST_CASE("a failed lock is counted and not thrown") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());
    gpu.fail_next_lock = true;
    CHECK_NOTHROW(c.on_batch(1));
    CHECK(c.errors() == 1);
    CHECK(c.phase() == Phase::Idle);
    CHECK(gpu.calls.empty());

    c.on_batch(1);
    CHECK(c.phase() == Phase::Decode);
    CHECK(gpu.calls == std::vector<int>{900});
}

TEST_CASE("a lock sooner than min_switch_interval_ms is held back") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());

    c.on_batch(1);                    // t = 1000: first lock, always allowed
    c.on_batch(500);                  // prefill: reset, never rate-limited
    CHECK(gpu.calls == std::vector<int>{900, 0});

    time.t += 10;
    c.on_batch(1);                    // t = 1010: only 10 ms since the last lock
    CHECK(c.phase() == Phase::Prefill);
    CHECK(gpu.calls == std::vector<int>{900, 0});

    time.t += 40;
    c.on_batch(1);                    // t = 1050: 50 ms since the last lock
    CHECK(c.phase() == Phase::Decode);
    CHECK(gpu.calls == std::vector<int>{900, 0, 900});
}

TEST_CASE("on_idle resets a locked clock and goes idle") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());
    c.on_batch(1);
    c.on_idle();
    CHECK(c.phase() == Phase::Idle);
    CHECK(gpu.calls == std::vector<int>{900, 0});
}

TEST_CASE("on_idle after prefill only goes idle, with no GPU call") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());
    c.on_batch(500);
    c.on_idle();
    CHECK(c.phase() == Phase::Idle);
    CHECK(gpu.calls.empty());
}

TEST_CASE("destroying the controller mid-decode resets the clock") {
    FakeGpu gpu;
    FakeTime time;
    {
        ClockController c(gpu, {}, time.fn());
        c.on_batch(1);
    }
    CHECK(gpu.calls == std::vector<int>{900, 0});
}

TEST_CASE("destroying an idle controller makes no GPU call") {
    FakeGpu gpu;
    FakeTime time;
    {
        ClockController c(gpu, {}, time.fn());
        c.on_batch(500);
    }
    CHECK(gpu.calls.empty());
}

TEST_CASE("zero or negative batch sizes are ignored") {
    FakeGpu gpu;
    FakeTime time;
    ClockController c(gpu, {}, time.fn());
    c.on_batch(0);
    c.on_batch(-5);
    CHECK(c.phase() == Phase::Idle);
    CHECK(gpu.calls.empty());
}

TEST_CASE("a user decode clock is clamped to the GPU range") {
    FakeGpu gpu;
    FakeTime time;
    Policy p;

    SUBCASE("inside the range: used as given") {
        p.decode_mhz = 1200;
        ClockController c(gpu, p, time.fn());
        CHECK(c.decode_mhz() == 1200);
    }
    SUBCASE("below the minimum: raised to the minimum") {
        p.decode_mhz = 100;
        ClockController c(gpu, p, time.fn());
        CHECK(c.decode_mhz() == 400);
    }
    SUBCASE("above the maximum: lowered to the maximum") {
        p.decode_mhz = 5000;
        ClockController c(gpu, p, time.fn());
        CHECK(c.decode_mhz() == 2000);
    }
    SUBCASE("unknown minimum (0): only the maximum applies") {
        gpu.scripted_min_mhz = 0;
        p.decode_mhz = 100;
        ClockController c(gpu, p, time.fn());
        CHECK(c.decode_mhz() == 100);
    }
}

TEST_CASE("the default decode clock follows the GPU, not a fixed number") {
    FakeGpu gpu;
    FakeTime time;
    gpu.scripted_max_mhz = 2800;
    ClockController c(gpu, {}, time.fn());
    CHECK(c.decode_mhz() == 1260);
}

TEST_CASE("nearest_supported picks the nearest step, the higher one on a tie") {
    const std::vector<int> steps{900, 907, 915};
    CHECK(kairos::nearest_supported(901, steps) == 900);
    CHECK(kairos::nearest_supported(905, steps) == 907);
    CHECK(kairos::nearest_supported(911, steps) == 915);  // tie: 907 and 915
    CHECK(kairos::nearest_supported(100, steps) == 900);
    CHECK(kairos::nearest_supported(5000, steps) == 915);
    CHECK(kairos::nearest_supported(901, {}) == 901);
}

TEST_CASE("decode clock uses a supported step when the GPU reports them") {
    kairos::FakeGpu gpu;
    gpu.scripted_supported = {885, 892, 900, 907};
    kairos::ClockController ctl(gpu);  // 45% of 2000 = 900
    CHECK(ctl.decode_mhz() == 900);

    kairos::FakeGpu gpu2;
    gpu2.scripted_supported = {880, 910};
    kairos::ClockController ctl2(gpu2);
    CHECK(ctl2.decode_mhz() == 910);  // 900 is 20 from 880 and 10 from 910
}
