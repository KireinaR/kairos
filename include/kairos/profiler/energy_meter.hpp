#pragma once
#include "kairos/device/gpu.hpp"

#include <cstdint>
#include <functional>

namespace kairos {

//   Counter: the driver's energy counter. Exact over the run; needs only a
//      reading at start and at stop.
//   Instant: instant power, added up over time (power x time).
//   Average: the normal power reading. On Ampere and newer it is a 1 s
//      average, so fast changes are smoothed out.

enum class EnergySource { Counter, Instant, Average };

const char* source_name(EnergySource s);

struct EnergyResult {
    double joules = 0.0;
    double seconds = 0.0;
    double watts = 0.0;  // joules / seconds
    EnergySource source = EnergySource::Average;
    int samples = 0;     // power readings used (0 for the counter)
    bool aligned = false;  // counter: start and stop were at a counter update
};

// Measures the GPU energy between start() and stop().
// For Instant and Average, call sample() often while it runs (the more often,
// the more exact). For Counter, sample() does nothing and is not needed.
class EnergyMeter {
public:
    using NowFn = std::function<std::int64_t()>;  // microseconds, steady clock

    // Uses the best source the GPU supports, or the one given in force.
    explicit EnergyMeter(Gpu& gpu, NowFn now_us = {});
    EnergyMeter(Gpu& gpu, EnergySource force, NowFn now_us = {});

    EnergySource source() const { return source_; }

    // Counter only. The counter changes only every ~100 ms, so a start or stop
    // between two updates can miss up to one update at each end. With this
    // on, start() and stop() wait for the next counter update and take the
    // time at that moment: energy and time then cover exactly the same
    // interval. Waits at most timeout_ms at each end; if the counter does not
    // change in time, the result is measured without alignment.
    // Not trusted yet: on one GPU, aligned results were approximately 50 %
    // higher than instant power. "kairos bench sweep" does not use it.
    void align_to_counter(bool on, int timeout_ms = 1000);

    void start();
    void sample();
    EnergyResult stop();

private:
    double read_power();  // from the Instant or Average source

    // Waits until the counter is no longer `from`. On success, t and mj are
    // the time and the counter at that moment.
    bool wait_counter_change(std::uint64_t from, std::int64_t& t, std::uint64_t& mj);

    Gpu& gpu_;
    EnergySource source_;
    NowFn now_us_;

    bool running_ = false;
    std::int64_t t_start_ = 0;
    std::uint64_t mj_start_ = 0;  // counter at start
    std::int64_t t_last_ = 0;     // last power reading
    double w_last_ = 0.0;
    double joules_ = 0.0;         // power sources: running total
    int samples_ = 0;
    bool align_ = false;
    int align_timeout_ms_ = 1000;
    bool aligned_start_ = false;
};

}