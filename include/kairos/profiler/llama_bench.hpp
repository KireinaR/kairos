#pragma once
// Reads the results of llama-bench (llama.cpp) from its JSON output
// (llama-bench -o json). Only the fields that Kairos uses are read.
#include <optional>
#include <string>
#include <vector>

namespace kairos {

// One test of llama-bench, for example tg256 (n_gen = 256) or pp512 (n_prompt = 512).
struct BenchTest {
    int n_prompt = 0;
    int n_gen = 0;
    double avg_ts = 0;               // tokens/s, the mean of the repeats
    double stddev_ts = 0;
    std::vector<double> samples_ts;  // tokens/s of each repeat
    std::string model_type;          // as llama.cpp describes the model, e.g. "qwen2 1.5B Q4_K - Medium"
};

// All tests in the output. Throws kairos::Error (KRS-407) if the text has no
// JSON array of tests, or a test has no avg_ts.
std::vector<BenchTest> parse_llama_bench_json(const std::string& text);

// True if the arguments already ask for JSON output ("-o json" or "--output json").
bool asks_for_json(const std::vector<std::string>& args);

// The arguments with "-o json" added if they do not ask for it.
std::vector<std::string> with_json_output(std::vector<std::string> args);

// The smallest token count after -n or --n-gen ("-n 128,256" gives 128).
// Empty if the arguments do not give one (llama-bench then uses 128).
std::optional<int> gen_tokens(const std::vector<std::string>& args);

// The decode speed: the mean avg_ts of the tests that only generate tokens
// (n_gen > 0, n_prompt == 0). Empty if there is no such test.
std::optional<double> decode_speed(const std::vector<BenchTest>& tests);

// The model of the decode tests: the model_type of the first one. Empty if
// there is no decode test or it has no model_type.
std::string decode_model(const std::vector<BenchTest>& tests);

}  // namespace kairos
