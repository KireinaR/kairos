#pragma once
#include <string>

namespace kairos::log {

enum class Level { Error, Warn, Info, Debug };

// Open the log file (empty path: no file) and set verbose mode.
// If the file cannot be opened, Kairos continues without it.
void init(const std::string& path, bool verbose);

// The open log file, or "" if there is none.
const std::string& file();

void write(Level level, const char* component, const std::string& message);

inline void error(const char* c, const std::string& m) { write(Level::Error, c, m); }
inline void warn(const char* c, const std::string& m)  { write(Level::Warn, c, m); }
inline void info(const char* c, const std::string& m)  { write(Level::Info, c, m); }
inline void debug(const char* c, const std::string& m) { write(Level::Debug, c, m); }

// Windows: %ProgramData%\kairos\kairos.log
// Linux:   /var/log/kairos.log as root, else $XDG_STATE_HOME/kairos/kairos.log
//          (default ~/.local/state/kairos/kairos.log)
std::string default_path();

}  // namespace kairos::log
