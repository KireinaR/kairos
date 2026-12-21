#pragma once

namespace kairos::term {

// Turn on colours if the output is a terminal that supports them.
// Colours stay off when the output goes to a file or a pipe, or when the
// NO_COLOR environment variable is set (https://no-color.org).
void init();

// ANSI colour codes, or "" when colours are off.
const char* bold();
const char* dim();
const char* green();   // #22C55E: success, and a chosen or best value
const char* yellow();
const char* red();
const char* info();    // cyan, the terminal's own: what Kairos does now (info lines and logs)
const char* reset();

}  // namespace kairos::term
