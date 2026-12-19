#pragma once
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
};

}
