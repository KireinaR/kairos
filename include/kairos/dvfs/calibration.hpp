#pragma once
// The decode clock that Kairos measured for one GPU, driver and model.
// "kairos calibrate" writes it; Kairos reads it to choose the decode clock.
// Without a calibration, Kairos does not lower the clock: it does not guess a
// value. Each model has its own: on the RTX 3050 Laptop, Qwen2.5 1.5B needs
// 1575 MHz and Qwen2.5 3B 1402 MHz.
#include <optional>
#include <string>
#include <vector>

namespace kairos {

struct Calibration {
    int decode_mhz = 0;
    double max_slowdown_pct = 0.0;  // the limit used to choose decode_mhz
    double energy_pct = 0.0;        // measured energy per launch vs the driver default
    double time_pct = 0.0;          // measured time per launch vs the driver default
    std::string gpu_uuid;
    std::string model;   // as llama.cpp describes it, e.g. "qwen2 1.5B Q4_K - Medium"; empty: any model
    std::string driver;
    std::string time;    // when it was measured (UTC)
    std::string source;  // the sweep result file
};

// Windows: %ProgramData%\kairos   Linux: /var/lib/kairos
// (not /run: a calibration must stay after a reboot).
std::string default_data_dir();

// The calibration file for one GPU and model, in dir. An empty model gives the
// file of Kairos 0.1, which is for any model.
std::string calibration_path(const std::string& dir, const std::string& gpu_uuid,
                             const std::string& model = "");

// Writes the file (key=value lines). Throws kairos::Error (KRS-303) on failure.
void write_calibration(const std::string& path, const Calibration& c);

// The calibration, or nothing if there is no file or it is not valid.
std::optional<Calibration> read_calibration(const std::string& path);

// Every calibration of one GPU in dir (each model, and the one for any model),
// sorted by model. Damaged files are left out.
std::vector<Calibration> read_calibrations(const std::string& dir, const std::string& gpu_uuid);

// The calibration to use for a model: its own if there is one, else the one
// for any model (Kairos 0.1). Nothing if neither exists.
std::optional<Calibration> find_calibration(const std::string& dir, const std::string& gpu_uuid,
                                            const std::string& model);

// True if c was measured on this GPU with this driver. A new driver can
// change the clocks and the power, so Kairos does not use an old calibration.
bool calibration_matches(const Calibration& c, const std::string& gpu_uuid,
                         const std::string& driver);

}  // namespace kairos
