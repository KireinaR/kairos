#include "kairos/common/console.hpp"

#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace kairos::term {

namespace {

bool g_enabled = false;

#ifdef _WIN32
// Windows consoles show ANSI colours only after this mode is switched on.
bool enable_vt(DWORD which) {
    HANDLE h = GetStdHandle(which);
    DWORD mode = 0;
    if (h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) return false;  // not a console
    return SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}
#endif

const char* code(const char* ansi) { return g_enabled ? ansi : ""; }

}  // namespace

void init() {
    if (std::getenv("NO_COLOR") != nullptr) return;
#ifdef _WIN32
    g_enabled = enable_vt(STD_OUTPUT_HANDLE) && enable_vt(STD_ERROR_HANDLE);
#else
    const char* term = std::getenv("TERM");
    const bool dumb = term != nullptr && std::strcmp(term, "dumb") == 0;
    g_enabled = isatty(STDOUT_FILENO) && isatty(STDERR_FILENO) && !dumb;
#endif
}

const char* bold() { return code("\x1b[1m"); }
const char* dim() { return code("\x1b[2m"); }
const char* green() { return code("\x1b[38;2;34;197;94m"); }  // #22C55E, the Kairos green
const char* yellow() { return code("\x1b[33m"); }
const char* red() { return code("\x1b[31m"); }
const char* info() { return code("\x1b[36m"); }  // the terminal's own cyan
const char* reset() { return code("\x1b[0m"); }

}  // namespace kairos::term
