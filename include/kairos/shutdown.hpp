#pragma once

namespace kairos {

// Catch Ctrl+C, closing the console window, and termination requests,
// so the program can stop normally and its destructors reset the clock.
void install_shutdown_handler();

// True after the user or the system asked the program to stop.
bool shutdown_requested();

// Call after all clean-up (clock reset) is finished.
// On Windows, closing the window waits for this before the process ends.
void notify_cleanup_done();

}  // namespace kairos