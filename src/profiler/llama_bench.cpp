#include "kairos/profiler/llama_bench.hpp"
#include "kairos/common/error.hpp"

#include <cctype>
#include <cstdlib>
#include <string_view>

namespace kairos {

namespace {

// Returns the position after the string that starts at s[i] (a quote).
std::size_t skip_string(std::string_view s, std::size_t i) {
    for (++i; i < s.size(); ++i) {
        if (s[i] == '\\') ++i;
        else if (s[i] == '"') return i + 1;
    }
    return s.size();
}

std::size_t skip_space(std::string_view s, std::size_t i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return i;
}

// Returns the position after the value (number, string, array or object) at s[i].
std::size_t skip_value(std::string_view s, std::size_t i) {
    if (i >= s.size()) return i;
    if (s[i] == '"') return skip_string(s, i);
    if (s[i] == '[' || s[i] == '{') {
        int depth = 0;
        while (i < s.size()) {
            const char c = s[i];
            if (c == '"') { i = skip_string(s, i); continue; }
            if (c == '[' || c == '{') ++depth;
            else if (c == ']' || c == '}') {
                if (--depth == 0) return i + 1;
            }
            ++i;
        }
        return i;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' &&
           !std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
    return i;
}

// The objects of the first top-level JSON array in the text. llama-bench may
// write log lines before or after it, so the array is searched for.
std::vector<std::string_view> objects_of_array(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    for (;; ++i) {
        i = s.find('[', i);
        if (i == std::string_view::npos) return out;
        const std::size_t j = skip_space(s, i + 1);
        if (j < s.size() && (s[j] == '{' || s[j] == ']')) {
            i = j;
            break;
        }
    }
    while (i < s.size() && s[i] == '{') {
        const std::size_t end = skip_value(s, i);
        out.push_back(s.substr(i, end - i));
        i = skip_space(s, end);
        if (i < s.size() && s[i] == ',') i = skip_space(s, i + 1);
    }
    return out;
}

// The text of the value of `key` in a JSON object. Empty if it is not there.
std::string_view field(std::string_view obj, std::string_view key) {
    std::size_t i = skip_space(obj, 1);  // after '{'
    while (i < obj.size() && obj[i] == '"') {
        const std::size_t name_end = skip_string(obj, i);
        const std::string_view name = obj.substr(i + 1, name_end - i - 2);
        i = skip_space(obj, name_end);
        if (i >= obj.size() || obj[i] != ':') return {};
        i = skip_space(obj, i + 1);
        const std::size_t value_end = skip_value(obj, i);
        if (name == key) return obj.substr(i, value_end - i);
        i = skip_space(obj, value_end);
        if (i < obj.size() && obj[i] == ',') i = skip_space(obj, i + 1);
    }
    return {};
}

bool to_number(std::string_view v, double& out) {
    if (v.empty()) return false;
    const std::string text(v);
    char* end = nullptr;
    out = std::strtod(text.c_str(), &end);
    return end == text.c_str() + text.size();
}

std::vector<double> to_numbers(std::string_view v) {
    std::vector<double> out;
    if (v.size() < 2 || v.front() != '[') return out;
    std::size_t i = skip_space(v, 1);
    while (i < v.size() && v[i] != ']') {
        const std::size_t end = skip_value(v, i);
        double d = 0;
        if (to_number(v.substr(i, end - i), d)) out.push_back(d);
        i = skip_space(v, end);
        if (i < v.size() && v[i] == ',') i = skip_space(v, i + 1);
    }
    return out;
}

// The text of a JSON string value ("..." with escapes). Empty if v is not a string.
std::string to_text(std::string_view v) {
    std::string out;
    if (v.size() < 2 || v.front() != '"' || v.back() != '"') return out;
    for (std::size_t i = 1; i + 1 < v.size(); ++i) {
        char c = v[i];
        if (c == '\\' && i + 2 < v.size()) {
            const char e = v[++i];
            switch (e) {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'u': i += 4; continue;  // not in model names: skip it
                default:  c = e;             // \" \\ \/
            }
        }
        out += c;
    }
    return out;
}

}  // namespace

std::vector<BenchTest> parse_llama_bench_json(const std::string& text) {
    const auto objects = objects_of_array(text);
    if (objects.empty())
        throw Error(Code::BenchOutput, "no llama-bench results in the output",
                    "the output has no JSON array of tests",
                    "add -o json to the llama-bench command");

    std::vector<BenchTest> tests;
    for (const auto obj : objects) {
        BenchTest t;
        double d = 0;
        if (!to_number(field(obj, "avg_ts"), t.avg_ts))
            throw Error(Code::BenchOutput, "a llama-bench result has no avg_ts",
                        "the JSON format is different from the one Kairos knows",
                        "check the llama.cpp version");
        if (to_number(field(obj, "stddev_ts"), d)) t.stddev_ts = d;
        if (to_number(field(obj, "n_prompt"), d)) t.n_prompt = static_cast<int>(d);
        if (to_number(field(obj, "n_gen"), d)) t.n_gen = static_cast<int>(d);
        t.samples_ts = to_numbers(field(obj, "samples_ts"));
        t.model_type = to_text(field(obj, "model_type"));
        tests.push_back(std::move(t));
    }
    return tests;
}

bool asks_for_json(const std::vector<std::string>& args) {
    for (std::size_t i = 0; i + 1 < args.size(); ++i)
        if ((args[i] == "-o" || args[i] == "--output") && args[i + 1] == "json") return true;
    return false;
}

std::vector<std::string> with_json_output(std::vector<std::string> args) {
    if (!asks_for_json(args)) {
        args.push_back("-o");
        args.push_back("json");
    }
    return args;
}

std::optional<int> gen_tokens(const std::vector<std::string>& args) {
    std::optional<int> smallest;
    for (std::size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] != "-n" && args[i] != "--n-gen") continue;
        const std::string& v = args[i + 1];
        std::size_t start = 0;
        while (start <= v.size()) {
            const std::size_t comma = v.find(',', start);
            const std::string part = v.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            char* end = nullptr;
            const long n = std::strtol(part.c_str(), &end, 10);
            if (!part.empty() && *end == '\0' && n > 0 && (!smallest || n < *smallest))
                smallest = static_cast<int>(n);
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
    }
    return smallest;
}

std::optional<double> decode_speed(const std::vector<BenchTest>& tests) {
    double sum = 0;
    int n = 0;
    for (const auto& t : tests)
        if (t.n_gen > 0 && t.n_prompt == 0) {
            sum += t.avg_ts;
            ++n;
        }
    if (n == 0) return std::nullopt;
    return sum / n;
}

std::string decode_model(const std::vector<BenchTest>& tests) {
    for (const auto& t : tests)
        if (t.n_gen > 0 && t.n_prompt == 0) return t.model_type;
    return "";
}

}  // namespace kairos
