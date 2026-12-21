#include <doctest/doctest.h>

#include "kairos/dvfs/decode_calibration.hpp"

#include <vector>

using kairos::ClockRuns;

namespace {

// Clocks from 210 to 2100 MHz in 15 MHz steps, like a real GPU list.
std::vector<int> supported() {
    std::vector<int> s;
    for (int c = 210; c <= 2100; c += 15) s.push_back(c);
    return s;
}

// The real llama-bench sweep (results/kairos-llama-sweep-20261220T204300Z).
std::vector<ClockRuns> last_night() {
    return {
        {0, {147.03, 147.50, 148.47}, {435.4, 431.1, 430.6}},
        {1125, {120.63, 121.48, 120.91}, {279.2, 272.9, 289.5}},
        {1372, {132.87, 134.13, 134.95}, {309.0, 295.7, 294.2}},
        {1500, {139.56, 140.54, 140.46}, {321.9, 316.1, 321.0}},
        {1650, {143.48, 146.14, 143.34}, {354.9, 351.8, 364.3}},
    };
}

}  // namespace

TEST_CASE("decode calibration: coarse clocks are spread and supported") {
    const auto c = kairos::coarse_clocks(supported(), 6, 0.5);
    CHECK(c == std::vector<int>{1050, 1230, 1395, 1575, 1755, 1920});
    CHECK(kairos::coarse_clocks({}, 6, 0.5).empty());
    CHECK(kairos::coarse_clocks(supported(), 0, 0.5).empty());
}

TEST_CASE("decode calibration: the real sweep chooses 1650 MHz") {
    const auto choice = kairos::choose_decode(last_night(), 5.0);
    REQUIRE(choice);
    CHECK(choice->mhz == 1650);
    CHECK(choice->speed_pct == doctest::Approx(-2.3).epsilon(0.02));
    CHECK(choice->energy_pct == doctest::Approx(-17.4).epsilon(0.02));
}

TEST_CASE("decode calibration: a larger limit allows a lower clock") {
    const auto choice = kairos::choose_decode(last_night(), 10.0);
    REQUIRE(choice);
    CHECK(choice->mhz == 1372);
}

TEST_CASE("decode calibration: refine tests between the last pass and the first fail") {
    const auto r = kairos::refine_clocks(supported(), last_night(), 5.0, 2);
    CHECK(r == std::vector<int>{1545, 1590});  // between 1500 (fail) and 1650 (pass)
}

TEST_CASE("decode calibration: nothing to refine when every clock passes") {
    std::vector<ClockRuns> runs = {{0, {100, 100}, {50, 50}}, {1500, {99, 99}, {40, 40}}};
    CHECK(kairos::refine_clocks(supported(), runs, 5.0, 2).empty());
}

TEST_CASE("decode calibration: keep the default when no clock is good enough") {
    std::vector<ClockRuns> runs = {{0, {100, 100}, {50, 50}}, {1125, {80, 80}, {30, 30}}};
    const auto choice = kairos::choose_decode(runs, 5.0);
    REQUIRE(choice);
    CHECK(choice->mhz == 0);
    // Nothing passed, so refine looks between the failed clock and the highest clock.
    const auto r = kairos::refine_clocks(supported(), runs, 5.0, 2);
    CHECK_FALSE(r.empty());
    CHECK(r.front() > 1125);
}

TEST_CASE("decode calibration: a saving inside the noise is not chosen") {
    // 2% less energy, but the runs spread over about 10%.
    std::vector<ClockRuns> runs = {{0, {100, 100, 100}, {50, 55, 50}}, {1800, {99, 99, 99}, {50, 52, 49}}};
    const auto choice = kairos::choose_decode(runs, 5.0);
    REQUIRE(choice);
    CHECK(choice->mhz == 0);
}

TEST_CASE("decode calibration: no default run is an error") {
    std::vector<ClockRuns> runs = {{1500, {99}, {40}}};
    CHECK_FALSE(kairos::choose_decode(runs, 5.0));
    CHECK(kairos::refine_clocks(supported(), runs, 5.0, 2).empty());
}
