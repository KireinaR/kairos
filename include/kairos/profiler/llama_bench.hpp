#pragma once
// Reads the results of llama-bench (llama.cpp) from its JSON output
// (llama-bench -o json). Only the fields that Kairos uses are read.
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
};

// All tests in the output. Throws kairos::Error (KRS-407) if the text has no
// JSON array of tests, or a test has no avg_ts.
std::vector<BenchTest> parse_llama_bench_json(const std::string& text);

// True if the arguments already ask for JSON output ("-o json" or "--output json").
bool asks_for_json(const std::vector<std::string>& args);

}  // namespace kairos
