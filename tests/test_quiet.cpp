#include <doctest/doctest.h>

#include "fake_gpu.hpp"
#include "kairos/profiler/quiet.hpp"

#include <chrono>

using kairos::FakeGpu;
using kairos::GpuProcess;

namespace {
const auto kNoWait = std::chrono::milliseconds(0);
}

TEST_CASE("quiet: an idle GPU with no other programs is quiet") {
    FakeGpu gpu;
    gpu.scripted_processes = std::vector<GpuProcess>{};
    gpu.scripted_utilization = {0};
    const auto r = kairos::check_quiet(gpu, {}, kNoWait);
    CHECK(r.listed);
    CHECK(r.others.empty());
    REQUIRE(r.busy_pct);
    CHECK(*r.busy_pct == doctest::Approx(0));
    CHECK(kairos::is_quiet(r));
}

TEST_CASE("quiet: idle programs on the GPU do not make it busy (Windows lists them all)") {
    FakeGpu gpu;
    gpu.scripted_processes = std::vector<GpuProcess>{{100, "kairos.exe", false}, {200, "chrome.exe", true}};
    gpu.scripted_utilization = {1};
    const auto r = kairos::check_quiet(gpu, {100}, kNoWait);
    REQUIRE(r.others.size() == 1);
    CHECK(r.others[0].name == "chrome.exe");
    CHECK(kairos::is_quiet(r));
}

TEST_CASE("quiet: without the GPU use, another program means not quiet") {
    FakeGpu gpu;
    gpu.scripted_processes = std::vector<GpuProcess>{{200, "chrome.exe", true}};
    CHECK_FALSE(kairos::is_quiet(kairos::check_quiet(gpu, {}, kNoWait)));
}

TEST_CASE("quiet: a program in both lists is kept once, compute programs first") {
    FakeGpu gpu;
    gpu.scripted_processes = std::vector<GpuProcess>{
        {1, "explorer.exe", true}, {2, "llama-bench.exe", true}, {3, "chrome.exe", true},
        {2, "llama-bench.exe", false}, {4, "a.exe", true}, {5, "b.exe", true}};
    const auto r = kairos::check_quiet(gpu, {}, kNoWait);
    REQUIRE(r.others.size() == 5);
    CHECK(r.others[0].name == "llama-bench.exe");
    CHECK_FALSE(r.others[0].graphics);
    CHECK(kairos::describe_others(r) == "llama-bench.exe");  // only CUDA programs are named
}

TEST_CASE("quiet: without a CUDA program the work is described as graphics") {
    FakeGpu gpu;
    gpu.scripted_processes = std::vector<GpuProcess>{{1, "dwm.exe", true}, {2, "chrome.exe", true}};
    CHECK(kairos::describe_others(kairos::check_quiet(gpu, {}, kNoWait)) ==
          "no CUDA program: graphics work (a window, a video or a game)");
    gpu.scripted_processes = std::vector<GpuProcess>{{1, "a.exe", false}, {2, "b.exe", false},
                                                     {3, "c.exe", false}, {4, "d.exe", false}};
    CHECK(kairos::describe_others(kairos::check_quiet(gpu, {}, kNoWait)) == "a.exe, b.exe, c.exe and 1 more");
    gpu.scripted_processes = std::vector<GpuProcess>{{1, "a.exe", false}, {2, "b.exe", false}};
    CHECK(kairos::describe_others(kairos::check_quiet(gpu, {}, kNoWait)) == "a.exe and b.exe");
}

TEST_CASE("quiet: a busy GPU is not quiet, even when no program is listed") {
    FakeGpu gpu;  // the driver does not list programs (Windows laptops)
    gpu.scripted_utilization = {30};
    const auto r = kairos::check_quiet(gpu, {}, kNoWait);
    CHECK_FALSE(r.listed);
    CHECK_FALSE(kairos::is_quiet(r));
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::High);
}

TEST_CASE("quiet: the GPU use is the mean of the reads") {
    FakeGpu gpu;
    gpu.scripted_utilization = {0, 10, 20};
    const auto r = kairos::check_quiet(gpu, {}, std::chrono::milliseconds(250));
    REQUIRE(r.busy_pct);
    CHECK(*r.busy_pct >= 5.0);  // 3 reads (0, 10, 20): mean 10
    CHECK(*r.busy_pct <= 20.0);
}

TEST_CASE("quiet: a GPU that cannot check anything counts as quiet") {
    FakeGpu gpu;
    const auto r = kairos::check_quiet(gpu, {}, kNoWait);
    CHECK_FALSE(r.busy_pct);
    CHECK(kairos::is_quiet(r));
}

TEST_CASE("quiet: the three busy levels") {
    kairos::QuietReport r;
    r.busy_pct = 1.0;
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::Quiet);
    r.busy_pct = 2.0;
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::Quiet);
    r.busy_pct = 6.0;
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::Some);
    r.busy_pct = 10.0;
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::Some);
    r.busy_pct = 11.0;
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::High);
    r.busy_pct.reset();  // no GPU use: the program list decides
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::Quiet);
    r.others.push_back({5, "game.exe", false});
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::Some);
}

TEST_CASE("quiet: the peak catches a short burst that the mean misses") {
    FakeGpu gpu;
    gpu.scripted_utilization = {0, 0, 0, 15, 0};  // the last value repeats
    const auto r = kairos::check_quiet(gpu, {}, std::chrono::milliseconds(950));  // about 10 reads
    REQUIRE(r.peak_pct);
    CHECK(*r.peak_pct == doctest::Approx(15));
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::Quiet);
    CHECK(kairos::peak_level(r) == kairos::BusyLevel::Some);
}

TEST_CASE("quiet: an idle desktop peak of 3 % is quiet") {
    kairos::QuietReport r;
    r.busy_pct = 0.5;
    r.peak_pct = 3.0;
    CHECK(kairos::peak_level(r) == kairos::BusyLevel::Quiet);
    r.peak_pct = 12.0;
    CHECK(kairos::peak_level(r) == kairos::BusyLevel::Some);
}

TEST_CASE("quiet: wait until the use of the last program has gone") {
    FakeGpu gpu;
    gpu.scripted_utilization = {70, 40, 0};  // the end of the last run, then idle
    const auto r = kairos::wait_until_quiet(gpu, {}, std::chrono::milliseconds(0), std::chrono::milliseconds(5000));
    REQUIRE(r.busy_pct);
    CHECK(*r.busy_pct == doctest::Approx(0));
    CHECK(gpu.utilization_reads == 3);
}

TEST_CASE("quiet: waiting stops after max_wait") {
    FakeGpu gpu;
    gpu.scripted_utilization = {50};  // always busy
    const auto r = kairos::wait_until_quiet(gpu, {}, std::chrono::milliseconds(100), std::chrono::milliseconds(300));
    REQUIRE(r.busy_pct);
    CHECK(kairos::busy_level(r) == kairos::BusyLevel::High);
}
