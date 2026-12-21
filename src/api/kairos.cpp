#include "kairos/kairos.h"

#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"
#include "kairos/device/nvml_gpu.hpp"
#include "kairos/dvfs/calibration.hpp"
#include "kairos/dvfs/clock_controller.hpp"
#include "kairos/platform/owner_lock.hpp"
#include "kairos/platform/state_file.hpp"

#include <cstdlib>
#include <exception>
#include <memory>
#include <new>
#include <string>

#ifndef KAIROS_VERSION
#define KAIROS_VERSION "dev"
#endif

namespace {

// The text for kairos_last_error(). One per thread.
thread_local std::string g_last_error;

void set_error(const kairos::Error& e) {
    g_last_error = "error[" + kairos::code_str(e.code()) + "]: " + e.what();
    if (!e.cause().empty()) g_last_error += " (" + e.cause() + ")";
    kairos::log::error("api", e.what(), {{"code", kairos::code_str(e.code())}, {"cause", e.cause()}});
}

// A Gpu that writes the state file before each lock and removes it after each
// reset. Then a crash during decode leaves a record, and the next Kairos finds
// it and resets the clock (as with "kairos lock").
class RecordingGpu : public kairos::Gpu {
public:
    RecordingGpu(kairos::Gpu& gpu, const kairos::StateFile& state) : gpu_(gpu), state_(state) {}

    std::string name() override { return gpu_.name(); }
    std::string bus_id() override { return gpu_.bus_id(); }
    double power_watts() override { return gpu_.power_watts(); }
    int sm_clock_mhz() override { return gpu_.sm_clock_mhz(); }
    int max_clock_mhz() override { return gpu_.max_clock_mhz(); }
    int min_clock_mhz() override { return gpu_.min_clock_mhz(); }
    std::vector<int> supported_clocks_mhz() override { return gpu_.supported_clocks_mhz(); }

    void lock_clocks(int mhz) override {
        state_.write({kairos::current_pid(), mhz});  // record first, then lock
        try {
            gpu_.lock_clocks(mhz);
        } catch (...) {
            state_.remove();
            throw;
        }
    }
    void reset_clocks() override {
        gpu_.reset_clocks();
        state_.remove();
    }

private:
    kairos::Gpu& gpu_;
    const kairos::StateFile& state_;
};

}  // namespace

// The handle. Members are destroyed from the last to the first, so:
// control (resets the clock) -> recording -> state -> gpu (closes NVML) ->
// owner (releases the GPU last, after the clock is reset).
struct kairos_handle {
    std::unique_ptr<kairos::OwnerLock> owner;
    std::unique_ptr<kairos::NvmlGpu> gpu;
    std::unique_ptr<kairos::StateFile> state;
    std::unique_ptr<RecordingGpu> recording;
    std::unique_ptr<kairos::ClockController> control;
};

extern "C" {

kairos_status kairos_open(int gpu_index, kairos_t** out) { return kairos_open_model(gpu_index, nullptr, out); }

kairos_status kairos_open_model(int gpu_index, const char* model_desc, kairos_t** out) {
    if (!out) return KAIROS_ERROR;
    *out = nullptr;
    g_last_error.clear();

    // Log to the normal Kairos log file. KAIROS_VERBOSE=1 also shows it on stderr.
    if (kairos::log::file().empty()) {
        const char* v = std::getenv("KAIROS_VERBOSE");
        kairos::log::init(kairos::log::default_path(), v && *v && *v != '0');
    }

    try {
        auto k = std::make_unique<kairos_handle>();
        if (gpu_index < 0) throw kairos::Error(kairos::Code::NoGpu, "the GPU index is negative");
        k->gpu = std::make_unique<kairos::NvmlGpu>(static_cast<unsigned>(gpu_index));

        k->owner = std::make_unique<kairos::OwnerLock>(k->gpu->bus_id());
        if (!k->owner->acquired()) {
            g_last_error = "error[" + kairos::code_str(kairos::Code::Busy) +
                           "]: another Kairos process controls this GPU";
            kairos::log::warn("api", "busy", {{"lock", k->owner->name()}});
            return KAIROS_BUSY;
        }

        // A lock left by a stopped Kairos: reset it now.
        k->state = std::make_unique<kairos::StateFile>(kairos::default_state_dir(), k->gpu->bus_id());
        if (const auto old = k->state->read()) {
            k->gpu->reset_clocks();
            k->state->remove();
            kairos::log::warn("api", "reset a clock lock left by a stopped Kairos",
                              {{"code", kairos::code_str(kairos::Code::Recovered)},
                               {"pid", old->pid}, {"mhz", old->mhz}});
        }

        // The decode clock comes from a calibration of this GPU and driver
        // only: the model's own, else the one for any model.
        kairos::Policy policy;
        kairos_status status = KAIROS_NOT_CALIBRATED;
        const std::string uuid = k->gpu->uuid();
        const std::string model = model_desc ? model_desc : "";
        const auto cal = kairos::find_calibration(kairos::default_data_dir(), uuid, model);
        if (cal && kairos::calibration_matches(*cal, uuid, k->gpu->driver_version())) {
            policy.decode_mhz = cal->decode_mhz;
            status = KAIROS_OK;
        }
        kairos::log::info("api", "opened", {{"gpu", gpu_index}, {"model", model},
                                            {"calibration", cal ? (cal->model.empty() ? "any model" : cal->model) : ""},
                                            {"decode_mhz", policy.decode_mhz}, {"calibrated", status == KAIROS_OK}});

        k->recording = std::make_unique<RecordingGpu>(*k->gpu, *k->state);
        k->control = std::make_unique<kairos::ClockController>(*k->recording, policy);
        *out = k.release();
        return status;
    } catch (const kairos::Error& e) {
        set_error(e);
    } catch (const std::exception& e) {
        set_error(kairos::Error(kairos::Code::Internal, "unexpected error", e.what()));
    } catch (...) {
        set_error(kairos::Error(kairos::Code::Internal, "unexpected error"));
    }
    return KAIROS_ERROR;
}

void kairos_on_batch(kairos_t* k, int n_tokens) {
    if (!k) return;
    try { k->control->on_batch(n_tokens); } catch (...) {}  // never throw into the engine
}

void kairos_on_idle(kairos_t* k) {
    if (!k) return;
    try { k->control->on_idle(); } catch (...) {}
}

void kairos_close(kairos_t* k) {
    try {
        delete k;  // the destructors reset the clock and release the GPU
        kairos::log::info("api", "closed");
    } catch (...) {}
}

int kairos_decode_mhz(const kairos_t* k) { return k ? k->control->decode_mhz() : 0; }

int kairos_errors(const kairos_t* k) { return k ? k->control->errors() : 0; }

const char* kairos_last_error(void) { return g_last_error.c_str(); }

const char* kairos_version(void) { return KAIROS_VERSION; }

}  // extern "C"