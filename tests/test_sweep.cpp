#include <doctest/doctest.h>

#include "kairos/profiler/sweep.hpp"

#include <sstream>
#include <string>
#include <vector>

using namespace kairos;

TEST_CASE("sweep: clocks are spread over the list, lowest and highest included") {
    std::vector<int> supported;
    for (int c = 400; c <= 2100; c += 100) supported.push_back(c);  // 18 clocks
    const auto c = sweep_clocks(supported, 8);
    REQUIRE(c.size() == 8);
    CHECK(c.front() == 400);
    CHECK(c.back() == 2100);
    for (std::size_t i = 1; i < c.size(); ++i) CHECK(c[i] > c[i - 1]);  // sorted, no clock twice
}

TEST_CASE("sweep: a short list gives each clock once") {
    CHECK(sweep_clocks({500, 900, 1300}, 8) == std::vector<int>{500, 900, 1300});
    CHECK(sweep_clocks({700}, 8) == std::vector<int>{700});
    CHECK(sweep_clocks({}, 8).empty());
    CHECK(sweep_clocks({500, 900}, 1) == std::vector<int>{900});
}

TEST_CASE("sweep: mean and spread") {
    CHECK(mean_of({}) == 0.0);
    CHECK(mean_of({2.0, 4.0}) == doctest::Approx(3.0));
    CHECK(spread_of({10.0}) == 0.0);
    CHECK(spread_of({9.0, 10.0, 11.0}) == doctest::Approx(20.0));  // (11 - 9) / 10
}

TEST_CASE("sweep: JSON text is escaped") {
    CHECK(json_quote("RTX 3050") == "\"RTX 3050\"");
    CHECK(json_quote("a\"b") == "\"a\\\"b\"");
    CHECK(json_quote("C:\\x") == "\"C:\\\\x\"");
    CHECK(json_quote("two\nlines") == "\"two\\nlines\"");
}

TEST_CASE("sweep: the result file has every run and the test settings") {
    SweepInfo info;
    info.kairos_version = "0.1.0";
    info.gpu_name = "Fake GPU";
    info.energy_source = "energy counter";
    SweepSettings set;
    SweepKernel k;
    k.kind = LoadKind::Memory;
    k.batch = 12;
    SweepPoint def;
    def.mj = {47.1, 48.2};
    SweepPoint p;
    p.mhz = 1372;
    p.mj = {29.5, 30.4};
    k.points = {def, p};

    std::ostringstream out;
    write_sweep_json(out, info, set, {k}, false);
    const std::string j = out.str();
    CHECK(j.find("\"complete\": false") != std::string::npos);
    CHECK(j.find("\"name\": \"Fake GPU\"") != std::string::npos);
    CHECK(j.find("\"load\": \"memory\"") != std::string::npos);
    CHECK(j.find("\"batch\": 12") != std::string::npos);
    CHECK(j.find("\"mhz\": 1372") != std::string::npos);
    CHECK(j.find("[29.5000, 30.4000]") != std::string::npos);
    CHECK(j.find("\"repeats\": 3") != std::string::npos);
    // Balanced brackets: a simple check that the file is whole.
    int depth = 0;
    for (char c : j) depth += (c == '{' || c == '[') - (c == '}' || c == ']');
    CHECK(depth == 0);
}
