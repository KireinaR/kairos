#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kairos {

class Gpu {
public:
  virtual ~Gpu() = default;

  virtual std::string name() = 0;
  virtual std::string bus_id() = 0;
  virtual double power_watts() = 0;
  virtual int sm_clock_mhz() = 0;
  virtual void lock_clocks(int mhz) = 0;
  virtual void reset_clocks() = 0;
  virtual int max_clock_mhz() = 0;
  virtual int min_clock_mhz() = 0;
  // SM clocks the GPU can lock to, at the highest memory clock, sorted from
  // low to high. Empty if the GPU does not report them.
  virtual std::vector<int> supported_clocks_mhz() = 0;

  // Other power sources. Not every GPU or driver has them: empty means not
  // supported. power_watts() can be an average (1 s on Ampere and newer).
  virtual std::optional<double> power_instant_watts() { return std::nullopt; }
  // Energy used since the driver was loaded, in millijoules.
  virtual std::optional<std::uint64_t> energy_mj() { return std::nullopt; }
  // GPU core temperature in degrees Celsius. Empty if not supported.
  virtual std::optional<int> temperature_c() { return std::nullopt; }
};

}
