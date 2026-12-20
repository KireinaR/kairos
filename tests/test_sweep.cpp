#include <doctest/doctest.h>

#include "kairos/profiler/sweep.hpp"

#include <sstream>
#include <string>
#include <initializer_list>
#include <tuple>
#include <vector>

using namespace kairos;

TEST_CASE("sweep: clocks are spread over the list, lowest and highest included") {
    std::vector<int> supported;
    for (int c = 400; c <= 2100; c += 100) supported.push_back(c);  // 18 clocks
    const auto c = sweep_clocks(supported, 8);
    REQUIRE(c.size() == 8);
    CHECK(c.front() == 400);
    CHECK(c.back() == 2100);
    for (std::size_t i = 1; i < c.size(); ++i) CHECK(c[i] > c[i - 1]);  // sorted, no clock twice
}

TEST_CASE("sweep: a short list gives each clock once") {
    CHECK(sweep_clocks({500, 900, 1300}, 8) == std::vector<int>{500, 900, 1300});
    CHECK(sweep_clocks({700}, 8) == std::vector<int>{700});
    CHECK(sweep_clocks({}, 8).empty());
    CHECK(sweep_clocks({500, 900}, 1) == std::vector<int>{900});
}

TEST_CASE("sweep: mean and spread") {
    CHECK(mean_of({}) == 0.0);
    CHECK(mean_of({2.0, 4.0}) == doctest::Approx(3.0));
    CHECK(spread_of({10.0}) == 0.0);
    CHECK(spread_of({9.0, 10.0, 11.0}) == doctest::Approx(20.0));  // (11 - 9) / 10
}

TEST_CASE("sweep: JSON text is escaped") {
    CHECK(json_quote("RTX 3050") == "\"RTX 3050\"");
    CHECK(json_quote("a\"b") == "\"a\\\"b\"");
    CHECK(json_quote("C:\\x") == "\"C:\\\\x\"");
    CHECK(json_quote("two\nlines") == "\"two\\nlines\"");
}

TEST_CASE("sweep: the result file has every run and the test settings") {
    SweepInfo info;
    info.kairos_version = "0.1.0";
    info.gpu_name = "Fake GPU";
    info.energy_source = "energy counter";
    SweepSettings set;
    SweepKernel k;
    k.kind = LoadKind::Memory;
    k.batch = 12;
    SweepPoint def;
    def.mj = {47.1, 48.2};
    SweepPoint p;
    p.mhz = 1372;
    p.mj = {29.5, 30.4};
    k.points = {def, p};

    std::ostringstream out;
    write_sweep_json(out, info, set, {k}, false);
    const std::string j = out.str();
    CHECK(j.find("\"complete\": false") != std::string::npos);
    CHECK(j.find("\"name\": \"Fake GPU\"") != std::string::npos);
    CHECK(j.find("\"load\": \"memory\"") != std::string::npos);
    CHECK(j.find("\"batch\": 12") != std::string::npos);
    CHECK(j.find("\"mhz\": 1372") != std::string::npos);
    CHECK(j.find("[29.5000, 30.4000]") != std::string::npos);
    CHECK(j.find("\"repeats\": 3") != std::string::npos);
    // Balanced brackets: a simple check that the file is whole.
    int depth = 0;
    for (char c : j) depth += (c == '{' || c == '[') - (c == '}' || c == ']');
    CHECK(depth == 0);
}

TEST_CASE("sweep: the temperature is stable when it stops rising") {
    // Needs more readings than the window.
    CHECK_FALSE(temperature_stable({50, 50, 50}, 10, 1.0));
    // Rising 1 C per second: not stable.
    std::vector<int> rising;
    for (int i = 0; i < 20; ++i) rising.push_back(50 + i);
    CHECK_FALSE(temperature_stable(rising, 10, 1.0));
    // Flat for the last 10 s: stable.
    std::vector<int> flat = rising;
    for (int i = 0; i < 10; ++i) flat.push_back(69);
    CHECK(temperature_stable(flat, 10, 1.0));
    // A rise of exactly the limit is still stable; falling is stable.
    std::vector<int> edge(11, 60);
    edge.back() = 61;
    CHECK(temperature_stable(edge, 10, 1.0));
    std::vector<int> falling{70, 69, 68, 67, 66, 65, 64, 63, 62, 61, 60};
    CHECK(temperature_stable(falling, 10, 1.0));
    CHECK_FALSE(temperature_stable(flat, 0, 1.0));
}

TEST_CASE("sweep: the result file records the warm-up and the temperatures") {
    SweepKernel k;
    k.warmup.measured = true;
    k.warmup.stable = true;
    k.warmup.seconds = 74;
    k.warmup.start_c = 52;
    k.warmup.end_c = 68;
    SweepPoint p;
    p.temp = {67.5, 68.0};
    k.points = {p};
    std::ostringstream out;
    write_sweep_json(out, SweepInfo{}, SweepSettings{}, {k}, true);
    const std::string j = out.str();
    CHECK(j.find("\"warmup\": {\"measured\": true, \"stable\": true, \"seconds\": 74, \"start_c\": 52, \"end_c\": 68}") != std::string::npos);
    CHECK(j.find("\"temperature_c\": [67.5000, 68.0000]") != std::string::npos);
    CHECK(j.find("\"max_warmup_s\": 120") != std::string::npos);
}

// A memory kernel with one run per clock: {mhz, mj, us}.
static SweepKernel memory_with(std::initializer_list<std::tuple<int, double, double>> pts) {
    SweepKernel k;
    k.kind = LoadKind::Memory;
    for (const auto& [mhz, mj, us] : pts) {
        SweepPoint p;
        p.mhz = mhz;
        p.mj = {mj};
        p.us = {us};
        k.points.push_back(p);
    }
    return k;
}

TEST_CASE("sweep: the decode clock is the lowest energy within the time limit") {
    // Data like the RTX 3050 sweep: default 47.8 mJ, 815 us.
    const auto k = memory_with({{0, 47.8, 815.1},
                                {885, 28.5, 950.8},    // -40 %, but +16.6 % time
                                {1125, 26.0, 835.3},   // -45.6 %, +2.5 % time
                                {1372, 28.9, 823.2},   // -39.5 %, +1.0 % time
                                {1852, 44.1, 812.8}});
    const auto c = choose_decode_clock(k, 5.0);
    REQUIRE(c);
    CHECK(c->mhz == 1125);
    CHECK(c->energy_pct == doctest::Approx(-45.6).epsilon(0.01));
    CHECK(c->time_pct == doctest::Approx(2.48).epsilon(0.01));

    // A stricter limit picks a faster clock.
    const auto strict = choose_decode_clock(k, 2.0);
    REQUIRE(strict);
    CHECK(strict->mhz == 1372);
}

TEST_CASE("sweep: no decode clock when nothing saves energy, or no default") {
    CHECK_FALSE(choose_decode_clock(memory_with({{0, 10.0, 100.0}, {900, 11.0, 101.0}}), 5.0));
    CHECK_FALSE(choose_decode_clock(memory_with({{0, 10.0, 100.0}, {900, 5.0, 200.0}}), 5.0));
    CHECK_FALSE(choose_decode_clock(memory_with({{900, 5.0, 100.0}}), 5.0));  // no default
    CHECK_FALSE(choose_decode_clock(SweepKernel{}, 5.0));
}
