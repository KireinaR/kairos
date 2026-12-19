#pragma once
#include <string>

namespace kairos {

// Make a string safe for file names and lock names on every platform:
// keep letters and digits, change every other character to '_'.
// Example: "00000000:01:00.0" -> "00000000_01_00_0"
inline std::string safe_name(const std::string& text) {
    std::string out;
    for (char ch : text) {
        const bool ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= 'A' && ch <= 'Z');
        out += ok ? ch : '_';
    }
    return out;
}

}  // namespace kairos