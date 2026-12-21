#pragma once
// Console output of the kairos program: aligned rows, the nvidia-smi style
// box, and the layout of errors and warnings.
#include "kairos/common/console.hpp"
#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"
#include "kairos/device/nvml_gpu.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

// Set by CMake from the project version.
#ifndef KAIROS_VERSION
#define KAIROS_VERSION "dev"
#endif

namespace kairos::tools {

namespace term = kairos::term;
namespace klog = kairos::log;
using kairos::Code;
using kairos::Error;

// One aligned "label   value" line. The value can have a colour.
void row(const std::string& label, const std::string& value, const char* colour = "");

// "KAIROS 0.1.0" and a line below it.
void print_header();

// GPU name, bus ID, lockable range and current SM clock, as rows.
void print_gpu(kairos::NvmlGpu& gpu);

// An error or a warning, in this layout:
//
//   error[KRS-204]: cannot lock the SM clock to 900 MHz
//     cause: NVML_ERROR_NO_PERMISSION in nvmlDeviceSetGpuLockedClocks
//       fix: run the terminal as administrator
//
// Only the first word has a colour: red for an error, yellow for a warning.
// The message is bold. Cause and fix are plain and shown only if not empty.
void print_diag(bool warning, Code code, const std::string& message, const std::string& cause,
                const std::string& fix);

void print_error(const Error& e);

// A warning: shown and logged with its code. Kairos continues.
void warn(const char* comp, Code code, const std::string& message, const std::string& cause = "",
          const std::string& fix = "");

// A number with a fixed count of decimals.
std::string fixed(double v, int decimals);
std::string fixed1(double v);

// ---------------------------------------------------------------------------
// A box in the style of nvidia-smi. Its width comes from the content, so a
// long GPU name never breaks the frame.

struct Cell {
    std::string label;
    std::string value;
    const char* colour = "";
};

class Box {
public:
    void title(std::string left, std::string right) {
        title_left_ = std::move(left);
        title_right_ = std::move(right);
    }
    void pair(Cell a, Cell b) { lines_.push_back({Kind::Pair, std::move(a), std::move(b)}); }
    void span(Cell a) { lines_.push_back({Kind::Span, std::move(a), {}}); }
    void separator() { lines_.push_back({Kind::Sep, {}, {}}); }

    void print() const {
        // Label widths, per column.
        std::size_t la = 0, lb = 0;
        for (const auto& l : lines_) {
            if (l.kind == Kind::Sep) continue;
            la = std::max(la, l.a.label.size());
            if (l.kind == Kind::Pair) lb = std::max(lb, l.b.label.size());
        }
        // Column widths.
        std::size_t ca = 0, cb = 0, span_w = 0;
        for (const auto& l : lines_) {
            if (l.kind == Kind::Pair) {
                ca = std::max(ca, text_len(l.a, la));
                cb = std::max(cb, text_len(l.b, lb));
            } else if (l.kind == Kind::Span) {
                span_w = std::max(span_w, text_len(l.a, la));
            }
        }
        std::size_t inner = std::max({ca + 3 + cb, span_w,
                                      title_left_.size() + 2 + title_right_.size()});
        cb = inner - 3 - ca;  // the right column takes any extra width

        const std::string d = term::dim();
        const std::string r = term::reset();
        const std::string bar = "|";

        auto rule = [&](char c) {
            std::cout << "  " << d << '+' << std::string(inner + 2, c) << '+' << r << "\n";
        };

        rule('-');
        // Title: the name on the left, info on the right. No colour: colours
        // are only for success, warnings and errors.
        const std::size_t gap = inner - title_left_.size() - title_right_.size();
        std::cout << "  " << d << bar << r << ' ' << title_left_
                  << r << std::string(gap, ' ') << d << title_right_ << r << ' ' << d << bar << r
                  << "\n";
        rule('=');

        for (std::size_t i = 0; i < lines_.size(); ++i) {
            const auto& l = lines_[i];
            if (l.kind == Kind::Sep) {
                // Line up the column break with the "|" in the rows, but only
                // between two two-column rows. Next to a one-column row, or in a
                // box with no two-column rows, the line has no column break.
                const bool pair_above = i > 0 && lines_[i - 1].kind == Kind::Pair;
                const bool pair_below = i + 1 < lines_.size() && lines_[i + 1].kind == Kind::Pair;
                if (ca == 0 || !(pair_above && pair_below))
                    std::cout << "  " << d << '|' << std::string(inner + 2, '-') << '|' << r << "\n";
                else
                    std::cout << "  " << d << '|' << std::string(ca + 2, '-') << '+'
                              << std::string(cb + 2, '-') << '|' << r << "\n";
                continue;
            }
            std::cout << "  " << d << bar << r << ' ';
            if (l.kind == Kind::Pair) {
                cell(l.a, la, ca);
                std::cout << ' ' << d << bar << r << ' ';
                cell(l.b, lb, cb);
            } else {
                cell(l.a, la, inner);
            }
            std::cout << ' ' << d << bar << r << "\n";
        }
        rule('-');
    }

private:
    enum class Kind { Pair, Span, Sep };
    struct Line {
        Kind kind;
        Cell a, b;
    };

    static std::size_t text_len(const Cell& c, std::size_t label_w) {
        return label_w + 2 + c.value.size();
    }
    static void cell(const Cell& c, std::size_t label_w, std::size_t width) {
        std::cout << std::left << std::setw(static_cast<int>(label_w)) << c.label << "  "
                  << c.colour << c.value << term::reset()
                  << std::string(width - text_len(c, label_w), ' ');
    }

    std::string title_left_, title_right_;
    std::vector<Line> lines_;
};
}  // namespace kairos::tools
