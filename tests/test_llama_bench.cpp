#include <doctest/doctest.h>

#include "kairos/common/error.hpp"
#include "kairos/profiler/llama_bench.hpp"

#include <string>

using kairos::parse_llama_bench_json;

namespace {

// The shape of llama-bench -o json, with fewer fields.
const char* kOutput = R"(ggml_cuda_init: found 1 CUDA devices:
[
  {
    "build_commit": "9a618ae3f",
    "model_filename": "C:\\models\\qwen \"q4\".gguf",
    "n_prompt": 0,
    "n_gen": 256,
    "test_time": "2026-12-21T03:00:00Z",
    "avg_ns": 1733430000,
    "stddev_ns": 7790000,
    "avg_ts": 147.680000,
    "stddev_ts": 0.660000,
    "samples_ns": [ 1737000000, 1729000000, 1734000000 ],
    "samples_ts": [ 147.38, 148.06, 147.6 ]
  },
  {
    "n_prompt": 512,
    "n_gen": 0,
    "avg_ts": 4781.5,
    "samples_ts": [4781.5]
  }
]
)";

}  // namespace

TEST_CASE("llama-bench: tests are read from the JSON output") {
    const auto t = parse_llama_bench_json(kOutput);
    REQUIRE(t.size() == 2);
    CHECK(t[0].n_gen == 256);
    CHECK(t[0].n_prompt == 0);
    CHECK(t[0].avg_ts == doctest::Approx(147.68));
    CHECK(t[0].stddev_ts == doctest::Approx(0.66));
    CHECK(t[0].samples_ts == std::vector<double>{147.38, 148.06, 147.6});
    CHECK(t[1].n_prompt == 512);
    CHECK(t[1].avg_ts == doctest::Approx(4781.5));
}

TEST_CASE("llama-bench: no JSON is an error") {
    try {
        parse_llama_bench_json("| model | size |\n| qwen2 | 1 GiB |\n");
        FAIL("no error");
    } catch (const kairos::Error& e) {
        CHECK(e.code() == kairos::Code::BenchOutput);
    }
}

TEST_CASE("llama-bench: a test without avg_ts is an error") {
    CHECK_THROWS_AS(parse_llama_bench_json(R"([{"n_gen": 256}])"), kairos::Error);
}

TEST_CASE("llama-bench: -o json is found in the arguments") {
    CHECK(kairos::asks_for_json({"llama-bench", "-m", "m.gguf", "-o", "json"}));
    CHECK(kairos::asks_for_json({"llama-bench", "--output", "json"}));
    CHECK_FALSE(kairos::asks_for_json({"llama-bench", "-o", "md"}));
    CHECK_FALSE(kairos::asks_for_json({"llama-bench", "-o"}));
}

TEST_CASE("llama-bench: the real b13551 output is read") {
    // From llama-bench b13551 (9a618ae3f) on the RTX 3050 Laptop, -n 32 -r 2 -o json.
    const std::string out = R"(ggml_cuda_init: found 1 CUDA devices (Total VRAM: 4095 MiB):
  Device 0: NVIDIA GeForce RTX 3050 Laptop GPU, compute capability 8.6, VMM: yes, VRAM: 4095 MiB
[
  {
    "build_commit": "9a618ae3f",
    "build_number": 13551,
    "cpu_info": "AMD Ryzen 7 7435HS                             ",
    "gpu_info": "NVIDIA GeForce RTX 3050 Laptop GPU",
    "backends": "CUDA",
    "model_filename": "C:\\Users\\ujaan\\Documents\\models\\qwen2.5-1.5b-instruct-q4_k_m.gguf",
    "model_type": "qwen2 1.5B Q4_K - Medium",
    "model_size": 1111370240,
    "model_n_params": 1777088000,
    "n_batch": 2048,
    "n_ubatch": 512,
    "n_threads": 8,
    "cpu_mask": "0x0",
    "cpu_strict": false,
    "poll": 50,
    "type_k": "f16",
    "type_v": "f16",
    "n_gpu_layers": 99,
    "n_cpu_moe": 0,
    "split_mode": "layer",
    "main_gpu": 0,
    "no_kv_offload": false,
    "flash_attn": -1,
    "devices": "auto",
    "tensor_split": "0.00",
    "tensor_buft_overrides": "none",
    "load_mode": "auto",
    "lazy_mode": "auto",
    "embeddings": false,
    "no_op_offload": 0,
    "no_host": false,
    "repack": true,
    "fit_target": 0,
    "fit_min_ctx": 0,
    "n_prompt": 0,
    "n_gen": 32,
    "n_depth": 0,
    "test_time": "2026-12-21T03:36:26Z",
    "avg_ns": 226791450,
    "stddev_ns": 12353933,
    "avg_ts": 141.308444,
    "stddev_ts": 7.697447,
    "samples_ns": [ 235527000, 218055900 ],
    "samples_ts": [ 135.866, 146.751 ]
  }
]
)";
    const auto t = parse_llama_bench_json(out);
    REQUIRE(t.size() == 1);
    CHECK(t[0].n_gen == 32);
    CHECK(t[0].n_prompt == 0);
    CHECK(t[0].avg_ts == doctest::Approx(141.308444));
    CHECK(t[0].stddev_ts == doctest::Approx(7.697447));
    CHECK(t[0].samples_ts == std::vector<double>{135.866, 146.751});
    CHECK(t[0].model_type == "qwen2 1.5B Q4_K - Medium");
    CHECK(kairos::decode_model(t) == "qwen2 1.5B Q4_K - Medium");
}

TEST_CASE("llama-bench: -o json is added only when missing") {
    CHECK(kairos::with_json_output({"b", "-m", "x"}) == std::vector<std::string>{"b", "-m", "x", "-o", "json"});
    CHECK(kairos::with_json_output({"b", "-o", "json"}) == std::vector<std::string>{"b", "-o", "json"});
}

TEST_CASE("llama-bench: the generated token count is read from -n") {
    CHECK(kairos::gen_tokens({"b", "-n", "256"}) == 256);
    CHECK(kairos::gen_tokens({"b", "--n-gen", "512,128"}) == 128);
    CHECK_FALSE(kairos::gen_tokens({"b", "-p", "0"}));
    CHECK_FALSE(kairos::gen_tokens({"b", "-n"}));
}

TEST_CASE("llama-bench: the decode speed uses only generation tests") {
    std::vector<kairos::BenchTest> t(3);
    t[0].n_prompt = 512; t[0].avg_ts = 4800;            // prefill: not decode
    t[1].n_gen = 256; t[1].avg_ts = 140;
    t[2].n_gen = 128; t[2].avg_ts = 150;
    REQUIRE(kairos::decode_speed(t));
    CHECK(*kairos::decode_speed(t) == doctest::Approx(145));
    CHECK_FALSE(kairos::decode_speed({t[0]}));
}

TEST_CASE("llama-bench: the model comes from the decode tests, with JSON escapes read") {
    const auto t = parse_llama_bench_json(R"([
      {"model_type": "prefill \"model\"", "n_prompt": 512, "n_gen": 0, "avg_ts": 4800},
      {"model_type": "qwen2 3B Q4_K - Medium", "n_prompt": 0, "n_gen": 256, "avg_ts": 81.3}
    ])");
    REQUIRE(t.size() == 2);
    CHECK(t[0].model_type == "prefill \"model\"");
    CHECK(kairos::decode_model(t) == "qwen2 3B Q4_K - Medium");
}

TEST_CASE("llama-bench: no model without a decode test or a model_type") {
    CHECK(kairos::decode_model({}).empty());
    const auto t = parse_llama_bench_json(R"([{"n_prompt": 0, "n_gen": 32, "avg_ts": 140}])");
    CHECK(kairos::decode_model(t).empty());
}
