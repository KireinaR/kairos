#pragma once
#include "kairos/gpu.hpp"

#include <cstdint>
#include <functional>

namespace kairos {

enum class Phase { Idle, Prefill, Decode };

struct Policy {
    int prefill_mhz = 1957;
    int decode_mhz = 900;
    int min_prefill_tokens = 32;
    int min_switch_interval_ms = 50;
};

class ClockController {
public:
    using NowFn = std::function<std::int64_t()>;

    ClockController(Gpu& gpu, Policy policy, NowFn now_ms = {});
    ~ClockController();

    ClockController(const ClockController&) = delete;
    ClockController& operator=(const ClockController&) = delete;

    void on_batch(int n_tokens);
    void on_idle();

    Phase phase() const { return phase_; }
    int errors() const { return errors_; }

private:
    Gpu& gpu_;
    Policy policy_;
    NowFn now_ms_;
    Phase phase_ = Phase::Idle;
    std::int64_t last_switch_ms_ = 0;
    bool switched_before_ = false;
    int errors_ = 0;
};

} //namespace kairos