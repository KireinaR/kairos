#pragma once
#include "kairos/device/gpu.hpp"

#include <cstdint>
#include <functional>

namespace kairos {

enum class Phase { Idle, Prefill, Decode };

struct Policy {
    // The SM clock for decode. Take it from a measurement of this GPU (see
    // "kairos bench sweep" and calibration.hpp), not from a fixed rule.
    // 0: no decode lock: the clock stays at the driver default.
    int decode_mhz = 0;
    int min_prefill_tokens = 32;
    int min_switch_interval_ms = 50;
};

class ClockController {
public:
    using NowFn = std::function<std::int64_t()>;

    ClockController(Gpu& gpu, Policy policy = {}, NowFn now_ms = {});
    ~ClockController();

    ClockController(const ClockController&) = delete;
    ClockController& operator=(const ClockController&) = delete;

    void on_batch(int n_tokens);
    void on_idle();

    Phase phase() const { return phase_; }
    int decode_mhz() const { return decode_mhz_;}
    int errors() const { return errors_; }

private:
    Gpu& gpu_;
    Policy policy_;
    NowFn now_ms_;
    int decode_mhz_ = 0;
    Phase phase_ = Phase::Idle;
    bool locked_ = false;
    std::int64_t last_lock_ms_ = 0;
    bool locked_before_ = false;
    int errors_ = 0;
};

} //namespace kairos