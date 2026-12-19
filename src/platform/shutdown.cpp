#include "kairos/platform/shutdown.hpp"
#include <atomic>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <csignal>
#endif

namespace kairos {

namespace {

std::atomic<bool> g_stop{false};
std::atomic<bool> g_cleanup_done{false};

static_assert(std::atomic<bool>::is_always_lock_free, "signal handlers need lock-free atomics");
#ifdef _WIN32
BOOL WINAPI on_console_event(DWORD type) {
    switch(type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
            g_stop = true;
            return TRUE;
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            g_stop = true;
            for(int i = 0; i < 40 && !g_cleanup_done; ++i) Sleep(100);
            return TRUE;
        default:
            return FALSE;
    }
}
#else
void on_signal(int) { g_stop = true; }
#endif

} //namespace

void install_shutdown_handler() {
#ifdef _WIN32
SetConsoleCtrlHandler(on_console_event, TRUE);
#else
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    std::signal(SIGHUP, on_signal);
#endif
}

bool shutdown_requested() { return g_stop; }

void notify_cleanup_done() { g_cleanup_done = true; }

} //namespace kairos