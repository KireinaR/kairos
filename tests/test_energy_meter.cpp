#include <doctest/doctest.h>

#include "fake_gpu.hpp"
#include "kairos/common/error.hpp"
#include "kairos/profiler/energy_meter.hpp"

#include <cstdint>

using kairos::Code;
using kairos::EnergyMeter;
using kairos::EnergySource;
using kairos::FakeGpu;

// A clock the test moves by hand, in microseconds.
struct FakeClock {
    std::int64_t us = 0;
    EnergyMeter::NowFn fn() {
        return [this] { return us; };
    }
};

// Runs f and checks that it throws a kairos::Error with this code.
template <class F>
void check_code(F f, Code expected) {
    try {
        f();
        FAIL("no error");
    } catch (const kairos::Error& e) {
        CHECK(e.code() == expected);
    }
}

TEST_CASE("energy: the best source the GPU has is used") {
    FakeGpu gpu;
    CHECK(EnergyMeter(gpu).source() == EnergySource::Average);

    gpu.scripted_instant = 10.0;
    CHECK(EnergyMeter(gpu).source() == EnergySource::Instant);

    gpu.scripted_energy_mj = 0;
    CHECK(EnergyMeter(gpu).source() == EnergySource::Counter);
}

TEST_CASE("energy: a forced source the GPU does not have is an error") {
    FakeGpu gpu;
    check_code([&] { EnergyMeter m(gpu, EnergySource::Counter); }, Code::NoEnergySource);
    check_code([&] { EnergyMeter m(gpu, EnergySource::Instant); }, Code::NoEnergySource);
    CHECK_NOTHROW(EnergyMeter(gpu, EnergySource::Average));
}

TEST_CASE("energy: the counter gives the difference, in joules") {
    FakeGpu gpu;
    FakeClock clock;
    gpu.scripted_energy_mj = 1000;
    EnergyMeter m(gpu, EnergySource::Counter, clock.fn());

    m.start();
    gpu.scripted_energy_mj = 6000;  // 5000 mJ later
    clock.us = 2'000'000;           // 2 s later
    const auto r = m.stop();

    CHECK(r.source == EnergySource::Counter);
    CHECK(r.joules == doctest::Approx(5.0));
    CHECK(r.seconds == doctest::Approx(2.0));
    CHECK(r.watts == doctest::Approx(2.5));
    CHECK(r.samples == 0);
}

TEST_CASE("energy: a counter that goes backwards is an error") {
    FakeGpu gpu;
    gpu.scripted_energy_mj = 5000;
    EnergyMeter m(gpu, EnergySource::Counter);
    m.start();
    gpu.scripted_energy_mj = 100;  // the driver restarted
    check_code([&] { m.stop(); }, Code::EnergyBackwards);
}

TEST_CASE("energy: constant power x time") {
    FakeGpu gpu;
    FakeClock clock;
    gpu.scripted_power = 10.0;
    EnergyMeter m(gpu, EnergySource::Average, clock.fn());

    m.start();
    clock.us = 1'000'000;
    m.sample();
    clock.us = 3'000'000;
    const auto r = m.stop();  // stop() adds the last piece

    CHECK(r.joules == doctest::Approx(30.0));  // 10 W for 3 s
    CHECK(r.seconds == doctest::Approx(3.0));
    CHECK(r.watts == doctest::Approx(10.0));
    CHECK(r.samples == 3);  // start, one sample, stop
}

TEST_CASE("energy: changing power uses trapezoids") {
    FakeGpu gpu;
    FakeClock clock;
    gpu.scripted_power = 10.0;
    EnergyMeter m(gpu, EnergySource::Average, clock.fn());

    m.start();                // 10 W at 0 s
    clock.us = 1'000'000;
    gpu.scripted_power = 30.0;
    const auto r = m.stop();  // 30 W at 1 s

    // The mean of 10 W and 30 W for 1 s. One reading alone would give 10 or 30.
    CHECK(r.joules == doctest::Approx(20.0));
}

TEST_CASE("energy: the instant source reads instant power, not the average") {
    FakeGpu gpu;
    FakeClock clock;
    gpu.scripted_power = 10.0;    // average
    gpu.scripted_instant = 40.0;  // instant
    EnergyMeter m(gpu, EnergySource::Instant, clock.fn());

    m.start();
    clock.us = 1'000'000;
    CHECK(m.stop().joules == doctest::Approx(40.0));
}

TEST_CASE("energy: sample() does nothing for the counter, and before start()") {
    FakeGpu gpu;
    FakeClock clock;
    gpu.scripted_energy_mj = 0;
    EnergyMeter counter(gpu, EnergySource::Counter, clock.fn());
    counter.sample();  // before start: no effect, no error
    counter.start();
    counter.sample();  // counter: no effect
    gpu.scripted_energy_mj = 2000;
    clock.us = 1'000'000;
    CHECK(counter.stop().joules == doctest::Approx(2.0));
}

TEST_CASE("energy: stop() without start() is a bug in the caller") {
    FakeGpu gpu;
    EnergyMeter m(gpu, EnergySource::Average);
    check_code([&] { m.stop(); }, Code::Internal);
}

// A clock that moves forward by step_us every time it is read.
struct TickingClock {
    std::int64_t us = 0;
    std::int64_t step_us = 1000;
    EnergyMeter::NowFn fn() {
        return [this] { return us += step_us; };
    }
};

TEST_CASE("energy: aligned counter measures between two counter updates") {
    FakeGpu gpu;
    TickingClock clock;              // 1 ms per clock read
    gpu.scripted_energy_mj = 0;
    gpu.energy_step_reads = 10;      // the counter moves every 10 reads...
    gpu.energy_step_mj = 100;        // ...by 100 mJ
    EnergyMeter m(gpu, EnergySource::Counter, clock.fn());
    m.align_to_counter(true);

    m.start();
    for (int i = 0; i < 37; ++i) gpu.energy_mj();  // time passes; not a whole number of steps
    const auto r = m.stop();

    CHECK(r.aligned);
    // Both ends are at a counter update, so the energy is a whole number of steps.
    const double steps = r.joules / 0.1;
    CHECK(steps == doctest::Approx(static_cast<double>(static_cast<long>(steps + 0.5))));
    CHECK(r.joules > 0.0);
    CHECK(r.seconds > 0.0);
}

TEST_CASE("energy: a counter that does not change gives an unaligned result") {
    FakeGpu gpu;
    TickingClock clock;
    clock.step_us = 10'000;        // 10 ms per read: the 1 s limit comes quickly
    gpu.scripted_energy_mj = 500;  // never changes
    EnergyMeter m(gpu, EnergySource::Counter, clock.fn());
    m.align_to_counter(true, 100);
    m.start();
    const auto r = m.stop();
    CHECK_FALSE(r.aligned);
    CHECK(r.joules == doctest::Approx(0.0));
}

TEST_CASE("energy: without alignment the meter does not wait") {
    FakeGpu gpu;
    FakeClock clock;  // does not move by itself
    gpu.scripted_energy_mj = 0;
    gpu.energy_step_reads = 1000;
    gpu.energy_step_mj = 1;
    EnergyMeter m(gpu, EnergySource::Counter, clock.fn());
    m.start();
    clock.us = 1'000'000;
    const auto r = m.stop();
    CHECK_FALSE(r.aligned);
    CHECK(r.seconds == doctest::Approx(1.0));
}
