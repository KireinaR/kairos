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

void EnergyMeter::start() {
    t_start_ = now_us_();
    joules_ = 0.0;
    samples_ = 0;
    if(source_ == EnergySource::Counter) {
        mj_start_ = gpu_.energy_mj().value();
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
        const std::int64_t t = now_us_();
        const std::uint64_t mj = gpu_.energy_mj().value();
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
                                       {"seconds", r.seconds}, {"samples", r.samples}});
    return r;
}

}