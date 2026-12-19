#pragma once
#include <cstdlib>
#include <vector>

namespace kairos {

// The supported clock nearest to mhz. If two are equally near, the higher one,
// because the driver also rounds up. Returns mhz if the list is empty.
inline int nearest_supported(int mhz, const std::vector<int>& supported) {
    if (supported.empty()) return mhz;
    int best = supported.front();
    for (int c : supported) {
        const int d = std::abs(c - mhz), bd = std::abs(best - mhz);
        if (d < bd || (d == bd && c > best)) best = c;
    }
    return best;
}

}  // namespace kairos
