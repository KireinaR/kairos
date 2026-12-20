#include "kairos/profiler/energy_meter.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"

#include <chrono>
#include <stdexcept>
#include <string>
#include <utility>

namespace kairos {

const char* source_name(EnergySource s) {
    switch(s) {
        case EnergySource::Counter: return "energy counter";
        case EnergySource::Instant: return "instant power";
        case EnergySource::Average: return "average power";
    }
    return "?";
}

namespace {

std::int64_t steady_us() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

EnergySource best_source(Gpu& gpu) {
    if(gpu.energy_mj()) return EnergySource::Counter;
    if (gpu.power_instant_watts()) return EnergySource::Instant;
    return EnergySource::Average;
}

} //namespace

EnergyMeter::EnergyMeter(Gpu& gpu, NowFn now_us) : EnergyMeter(gpu, best_source(gpu), std::move(now_us)) {}

EnergyMeter::EnergyMeter(Gpu& gpu, EnergySource force, NowFn now_us) : gpu_(gpu), source_(force), now_us_(std::move(now_us)) {
    if(!now_us_) now_us_ = steady_us;
    if(source_ == EnergySource::Counter && !gpu_.energy_mj())
        throw Error(Code::NoEnergySource, "cannot use the energy counter", "this GPU or driver has no energy counter", "use another source");
    if(source_ == EnergySource::Instant && !gpu_.power_instant_watts())
        throw Error(Code::NoEnergySource, "cannot use instant power",
                    "this GPU or driver has no instant power reading", "use another source");
    log::debug("energy", "source", {{"source", source_name(source_)}});
}

double EnergyMeter::read_power() {
    if(source_ == EnergySource::Instant) {
        const auto w = gpu_.power_instant_watts();
        if(!w) throw Error(Code::NoEnergySource, "instant power stopped working during the measurement");
        return *w;
    }
    return gpu_.power_watts();
}

void EnergyMeter::align_to_counter(bool on, int timeout_ms) {
    align_ = on;
    align_timeout_ms_ = timeout_ms;
}

bool EnergyMeter::wait_counter_change(std::uint64_t from, std::int64_t& t, std::uint64_t& mj) {
    const std::int64_t deadline = now_us_() + static_cast<std::int64_t>(align_timeout_ms_) * 1000;
    // No sleep: a sleep can last ~15 ms on Windows, much longer than one read.
    // The read limit stops the loop also when the clock does not move (tests).
    for (long reads = 0; reads < 10'000'000; ++reads) {
        const std::uint64_t v = gpu_.energy_mj().value();
        t = now_us_();
        if (v != from) {
            mj = v;
            return true;
        }
        if (t >= deadline) break;
    }
    return false;
}

void EnergyMeter::start() {
    t_start_ = now_us_();
    joules_ = 0.0;
    samples_ = 0;
    aligned_start_ = false;
    if(source_ == EnergySource::Counter) {
        mj_start_ = gpu_.energy_mj().value();
        if (align_) {
            std::int64_t t = 0;
            std::uint64_t mj = 0;
            if (wait_counter_change(mj_start_, t, mj)) {
                t_start_ = t;
                mj_start_ = mj;
                aligned_start_ = true;
            } else {
                log::warn("energy", "counter did not change: start not aligned",
                          {{"timeout_ms", align_timeout_ms_}});
            }
        }
    } else {
        w_last_ = read_power();
        t_last_ = t_start_;
        samples_ = 1;
    }
    running_ = true;
}

void EnergyMeter::sample() {
    if(!running_ || source_ == EnergySource::Counter) return;
    const std::int64_t t = now_us_();
    const double w = read_power();
    // One trapezoid: the mean power of the two readings x the time between them.
    joules_ += (w_last_ + w) / 2.0 * static_cast<double>(t - t_last_) / 1e6;
    w_last_ = w;
    t_last_ = t;
    ++samples_;
}

EnergyResult EnergyMeter::stop() {
    if(!running_) throw Error(Code::Internal, "EnergyMeter::stop() was called without start()");
    EnergyResult r;
    r.source = source_;

    if(source_ == EnergySource::Counter) {
        std::int64_t t = now_us_();
        std::uint64_t mj = gpu_.energy_mj().value();
        if (align_ && aligned_start_) {
            std::int64_t t2 = 0;
            std::uint64_t mj2 = 0;
            if (wait_counter_change(mj, t2, mj2)) {
                t = t2;
                mj = mj2;
                r.aligned = true;
            } else {
                log::warn("energy", "counter did not change: stop not aligned",
                          {{"timeout_ms", align_timeout_ms_}});
            }
        }
        running_ = false;
        if (mj < mj_start_)
            throw Error(Code::EnergyBackwards, "the energy measurement is not valid",
                        "the energy counter went backwards (the driver restarted)", "run the measurement again");
        r.joules = static_cast<double>(mj - mj_start_) / 1000.0;
        r.seconds = static_cast<double>(t - t_start_) / 1e6;
    } else {
        sample();  // the last piece, up to now
        running_ = false;
        r.joules = joules_;
        r.seconds = static_cast<double>(t_last_ - t_start_) / 1e6;
        r.samples = samples_;
    }
    r.watts = r.seconds > 0.0 ? r.joules / r.seconds : 0.0;

    log::debug("energy", "measured", {{"source", source_name(source_)}, {"joules", r.joules},
                                       {"seconds", r.seconds}, {"samples", r.samples},
                                       {"aligned", r.aligned}});
    return r;
}

}