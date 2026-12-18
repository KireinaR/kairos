#pragma once

namespace kairos::term {

// Turn on colours if the output is a terminal that supports them.
// Colours stay off when the output goes to a file or a pipe, or when the
// NO_COLOR environment variable is set (https://no-color.org).
void init();

// ANSI colour codes, or "" when colours are off.
const char* bold();
const char* dim();
const char* green();
const char* yellow();
const char* red();
const char* accent();  // the Kairos colour, #B8A6FF (lavender)
const char* reset();

}  // namespace kairos::term
