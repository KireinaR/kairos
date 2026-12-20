#pragma once
#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>

// A small log for Kairos, in logfmt (key=value) format. Every line has a UTC
// timestamp, a level, the part of Kairos that wrote it, a message, and any
// number of extra fields:
//
//   ts=2026-12-19T11:35:12.345Z level=info comp=gpu msg="lock SM clock" mhz=900
//
// People can read it, and scripts can filter it by any key.
// The log file gets every level. The console gets the lines only in verbose
// mode (-v), on stderr, so the normal output stays clean.
// Before init() is called, nothing is written (the unit tests use this).
// Safe to call from more than one thread. Not safe in a signal handler.
namespace kairos::log {

enum class Level { Error, Warn, Info, Debug };

// One key=value field. Numbers are converted to text.
struct Field {
    std::string key;
    std::string value;

    Field(std::string k, std::string v) : key(std::move(k)), value(std::move(v)) {}
    Field(std::string k, const char* v) : key(std::move(k)), value(v ? v : "") {}
    Field(std::string k, bool v) : key(std::move(k)), value(v ? "true" : "false") {}
    template <class T, std::enable_if_t<std::is_arithmetic_v<T> && !std::is_same_v<T, bool>, int> = 0>
    Field(std::string k, T v) : key(std::move(k)), value(number(v)) {}

private:
    template <class T>
    static std::string number(T v) {
        if constexpr (std::is_floating_point_v<T>) return format_double(static_cast<double>(v));
        else return std::to_string(v);
    }
    static std::string format_double(double v);
};

using Fields = std::initializer_list<Field>;

// Open the log file (empty path: no file) and set verbose mode.
// If the file cannot be opened, Kairos continues without it.
void init(const std::string& path, bool verbose);

// The open log file, or "" if there is none.
const std::string& file();

void write(Level level, const char* component, const std::string& message, Fields fields = {});

inline void error(const char* c, const std::string& m, Fields f = {}) { write(Level::Error, c, m, f); }
inline void warn(const char* c, const std::string& m, Fields f = {})  { write(Level::Warn, c, m, f); }
inline void info(const char* c, const std::string& m, Fields f = {})  { write(Level::Info, c, m, f); }
inline void debug(const char* c, const std::string& m, Fields f = {}) { write(Level::Debug, c, m, f); }

// A value as logfmt writes it: as is when it is a plain word, else in quotes
// with \" \\ and \n escaped. Empty text becomes "".
std::string quote(const std::string& value);

// The current UTC time, for example 2026-12-19T11:35:12.345Z.
std::string utc_now();

// Windows: %ProgramData%\kairos\kairos.log
// Linux:   /var/log/kairos.log as root, else $XDG_STATE_HOME/kairos/kairos.log
//          (default ~/.local/state/kairos/kairos.log)
std::string default_path();

}  // namespace kairos::log
