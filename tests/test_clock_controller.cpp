#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "fake_gpu.hpp"
#include "kairos/clock_controller.hpp"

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
