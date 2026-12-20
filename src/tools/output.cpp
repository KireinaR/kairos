#include "output.hpp"

#include <cstdio>

namespace kairos::tools {

void row(const std::string& label, const std::string& value, const char* colour) {
    std::cout << "  " << std::left << std::setw(12) << label << colour << value
              << term::reset() << "\n";
}

void print_header() {
    std::cout << "\n"
              << term::bold() << term::accent() << "kairos" << term::reset() << " "
              << term::dim() << KAIROS_VERSION << term::reset() << "\n"
              << term::dim() << std::string(44, '-') << term::reset() << "\n";
}

void print_gpu(kairos::NvmlGpu& gpu) {
    row("GPU", gpu.name(), term::bold());
    row("Bus ID", gpu.bus_id());
    row("SM range", std::to_string(gpu.min_clock_mhz()) + " - " +
                        std::to_string(gpu.max_clock_mhz()) + " MHz");
    row("SM clock", std::to_string(gpu.sm_clock_mhz()) + " MHz");
}

void print_diag(bool warning, Code code, const std::string& message, const std::string& cause,
                const std::string& fix) {
    std::cout.flush();
    std::cerr << "  " << term::bold() << (warning ? term::yellow() : term::red())
              << (warning ? "warning" : "error") << "[" << kairos::code_str(code) << "]:"
              << term::reset() << " " << term::bold() << message << term::reset() << "\n";
    if (!cause.empty()) std::cerr << "    cause: " << cause << "\n";
    if (!fix.empty()) std::cerr << "      fix: " << fix << "\n";
}

void print_error(const Error& e) { print_diag(false, e.code(), e.what(), e.cause(), e.fix()); }

void warn(const char* comp, Code code, const std::string& message, const std::string& cause,
          const std::string& fix) {
    klog::warn(comp, message, {{"code", kairos::code_str(code)}, {"cause", cause}});
    print_diag(true, code, message, cause, fix);
}

std::string fixed(double v, int decimals) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
    return buf;
}
std::string fixed1(double v) { return fixed(v, 1); }
}  // namespace kairos::tools
