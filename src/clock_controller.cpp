#include "kairos/clock_controller.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace kairos {

ClockController::ClockController(Gpu& gpu, Policy policy, NowFn now_ms)
    : gpu_(gpu), policy_(policy), now_ms_(std::move(now_ms)) {
    if (!now_ms_) {
        now_ms_ = [] {
            using namespace std::chrono;
            return duration_cast<milliseconds>(
                       steady_clock::now().time_since_epoch()).count();
        };
    }
    int mhz = (policy_.decode_mhz > 0) ? policy_.decode_mhz : gpu_.max_clock_mhz() * 45 / 100;
    mhz = std::min(mhz, gpu_.max_clock_mhz());
    if (gpu_.min_clock_mhz() > 0) mhz = std::max(mhz, gpu_.min_clock_mhz());
    decode_mhz_ = mhz;
}

ClockController::~ClockController() {
     if (locked_) {
        try { gpu_.reset_clocks(); } catch (...) {}
    }
}

void ClockController::on_batch(int n_tokens) {
    if(n_tokens <= 0) return;

    const bool is_prefill = n_tokens >= policy_.min_prefill_tokens;

    if(is_prefill) {
        if(locked_) {
            try {
                gpu_.reset_clocks();
                locked_ = false;
            } catch(...) {
                ++errors_;
                return;
            }
        }
        phase_ = Phase::Prefill;
        return;
    }

    //Decode
    if(locked_) {
        phase_ = Phase::Decode;
        return;
    }

    const std::int64_t now = now_ms_();
    if(locked_before_ && now - last_lock_ms_ < policy_.min_switch_interval_ms)
        return;

    try {
        gpu_.lock_clocks(decode_mhz_);
    } catch(...) {
        ++errors_;
        return;
    }

    locked_ = true;
    locked_before_ = true;
    last_lock_ms_ = now;
    phase_ = Phase::Decode;
}

void ClockController::on_idle() {
    if(locked_) {
        try {
            gpu_.reset_clocks();
            locked_ = false;
        } catch(...) {
            errors_++;
        }
    }
    phase_ = Phase::Idle;
}

}  // namespace kairos