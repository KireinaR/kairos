#include "kairos/dvfs/clock_controller.hpp"
#include "kairos/dvfs/clocks.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"

#include <algorithm>
#include <exception>
#include <string>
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
    if (policy_.decode_mhz > 0) {
        int mhz = std::min(policy_.decode_mhz, gpu_.max_clock_mhz());
        if (gpu_.min_clock_mhz() > 0) mhz = std::max(mhz, gpu_.min_clock_mhz());
        // Use a clock the GPU really supports, so the lock gives the value we expect.
        decode_mhz_ = nearest_supported(mhz, gpu_.supported_clocks_mhz());
    }
    // else decode_mhz_ stays 0: no decode lock. Kairos does not guess a clock.
    log::debug("control", "policy", {{"decode_mhz", decode_mhz_},
                                     {"min_prefill_tokens", policy_.min_prefill_tokens},
                                     {"min_switch_ms", policy_.min_switch_interval_ms}});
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
            } catch(const std::exception& e) {
                ++errors_;
                log::warn("control", "cannot reset the clock for prefill",
                          {{"code", code_str(Code::ControlResetFailed)}, {"cause", e.what()}});
                return;
            }
        }
        if (phase_ != Phase::Prefill)
            log::debug("control", "prefill", {{"tokens", n_tokens}});
        phase_ = Phase::Prefill;
        return;
    }

    //Decode
    if(locked_ || decode_mhz_ == 0) {  // already locked, or no decode clock to lock
        phase_ = Phase::Decode;
        return;
    }

    const std::int64_t now = now_ms_();
    if(locked_before_ && now - last_lock_ms_ < policy_.min_switch_interval_ms) {
        log::debug("control", "decode lock skipped: too soon after the last switch",
                   {{"since_ms", now - last_lock_ms_}});
        return;
    }

    try {
        gpu_.lock_clocks(decode_mhz_);
    } catch(const std::exception& e) {
        ++errors_;
        log::warn("control", "cannot lock the decode clock",
                  {{"code", code_str(Code::DecodeLockFailed)}, {"mhz", decode_mhz_}, {"cause", e.what()}});
        return;
    }
    log::debug("control", "decode", {{"tokens", n_tokens}, {"mhz", decode_mhz_}});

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
        } catch(const std::exception& e) {
            errors_++;
            log::warn("control", "cannot reset the clock for idle",
                      {{"code", code_str(Code::ControlResetFailed)}, {"cause", e.what()}});
        }
    }
    if (phase_ != Phase::Idle) log::debug("control", "idle");
    phase_ = Phase::Idle;
}

}  // namespace kairos