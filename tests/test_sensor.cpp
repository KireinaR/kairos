#include <doctest/doctest.h>

#include "kairos/profiler/sensor.hpp"

#include <vector>

using kairos::PowerSample;
using kairos::analyze_updates;

// Readings every step_us for duration_us. The value changes every period_us,
// like a sensor that updates on a fixed timer.
static std::vector<PowerSample> regular(int period_us, int step_us, int duration_us) {
    std::vector<PowerSample> out;
    for (int t = 0; t < duration_us; t += step_us) {
        const int update = t / period_us;  // which sensor update is current
        out.push_back({t, 10.0 + update * 0.001});
    }
    return out;
}

TEST_CASE("sensor: a fixed update period is measured exactly") {
    // Sensor every 100 ms, reading every 2 ms, for 1 s.
    const auto s = analyze_updates(regular(100000, 2000, 1000000));
    CHECK(s.updates == 9);
    CHECK(s.median_ms == doctest::Approx(100.0));
    CHECK(s.min_ms == doctest::Approx(100.0));
    CHECK(s.max_ms == doctest::Approx(100.0));
}

TEST_CASE("sensor: fewer than 3 changes gives no times") {
    const std::vector<PowerSample> two_changes{{0, 1.0}, {1000, 2.0}, {2000, 3.0}};
    const auto s = analyze_updates(two_changes);
    CHECK(s.updates == 2);
    CHECK(s.median_ms == 0.0);
    CHECK(s.min_ms == 0.0);
    CHECK(s.max_ms == 0.0);

    CHECK(analyze_updates({}).updates == 0);
    CHECK(analyze_updates({{0, 5.0}}).updates == 0);
}

TEST_CASE("sensor: a value that does not change is not an update") {
    const std::vector<PowerSample> flat{{0, 4.2}, {2000, 4.2}, {4000, 4.2}, {6000, 4.2}};
    CHECK(analyze_updates(flat).updates == 0);
}

TEST_CASE("sensor: one missed update does not move the median") {
    // Updates at 100, 200, (300 has the same value: missed), 400, 500 ms.
    const std::vector<PowerSample> s{{0, 1.0},      {100000, 2.0}, {200000, 3.0},
                                     {300000, 3.0}, {400000, 4.0}, {500000, 5.0}};
    const auto r = analyze_updates(s);
    CHECK(r.updates == 4);
    CHECK(r.median_ms == doctest::Approx(100.0));
    CHECK(r.max_ms == doctest::Approx(200.0));  // the missed one shows here
}

TEST_CASE("sensor: median of an even number of gaps is the mean of the middle two") {
    // Changes at 10, 30, 60, 100, 150 ms: gaps 20, 30, 40, 50.
    const std::vector<PowerSample> s{{0, 1.0},     {10000, 2.0},  {30000, 3.0},
                                     {60000, 4.0}, {100000, 5.0}, {150000, 6.0}};
    CHECK(analyze_updates(s).median_ms == doctest::Approx(35.0));
}

TEST_CASE("sensor: a second write right after an update is merged into it") {
    // Updates every 250 ms; most are followed by a second value 0.7 ms later.
    std::vector<PowerSample> s{{0, 9.0}};
    double v = 10.0;
    for (int k = 1; k <= 8; ++k) {
        s.push_back({k * 250000, v += 1.0});
        if (k % 2 == 0) s.push_back({k * 250000 + 700, v += 0.5});
    }
    const auto r = analyze_updates(s);
    CHECK(r.updates == 8);
    CHECK(r.merged == 4);
    CHECK(r.median_ms == doctest::Approx(250.0));
    CHECK(r.min_ms == doctest::Approx(250.0));  // the gap counts from the first write
    CHECK(r.max_ms == doctest::Approx(250.0));
}
