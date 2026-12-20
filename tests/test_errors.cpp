#include <doctest/doctest.h>

#include "kairos/common/error.hpp"
#include "kairos/common/log.hpp"

#include <fstream>
#include <set>
#include <sstream>
#include <string>

using kairos::Code;

TEST_CASE("errors: every code is unique, in its group and has a meaning") {
    std::set<int> seen;
    for (const auto& info : kairos::code_table()) {
        const int n = static_cast<int>(info.code);
        CHECK(seen.insert(n).second);  // no code twice
        CHECK(n >= 100);
        CHECK(n <= 999);
        CHECK(std::string(info.meaning).size() > 0);
        CHECK(kairos::code_info(info.code) == &info);
    }
}

TEST_CASE("errors: code text has the form KRS-nnn") {
    CHECK(kairos::code_str(Code::LockFailed) == "KRS-204");
    CHECK(kairos::code_str(Code::UnknownCommand) == "KRS-101");
    CHECK(kairos::code_str(Code::Internal) == "KRS-901");
}

TEST_CASE("errors: warnings are marked as warnings") {
    for (Code c : {Code::ClockLimited, Code::Recovered, Code::DecodeLockFailed, Code::ControlResetFailed})
        CHECK(kairos::code_info(c)->warning);
    CHECK_FALSE(kairos::code_info(Code::LockFailed)->warning);
}

TEST_CASE("errors: an Error keeps its code, message, cause and fix") {
    const kairos::Error e(Code::LockFailed, "cannot lock", "NVML_ERROR_NO_PERMISSION", "run as admin");
    CHECK(e.code() == Code::LockFailed);
    CHECK(std::string(e.what()) == "cannot lock");
    CHECK(e.cause() == "NVML_ERROR_NO_PERMISSION");
    CHECK(e.fix() == "run as admin");
}

#ifdef KAIROS_SOURCE_DIR
TEST_CASE("errors: the README lists every code") {
    std::ifstream in(std::string(KAIROS_SOURCE_DIR) + "/README.md");
    REQUIRE(in);
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string readme = ss.str();
    for (const auto& info : kairos::code_table()) {
        INFO(kairos::code_str(info.code));
        CHECK(readme.find(kairos::code_str(info.code)) != std::string::npos);
    }
}
#endif

TEST_CASE("log: values are quoted only when needed") {
    using kairos::log::quote;
    CHECK(quote("900") == "900");
    CHECK(quote("NVML_ERROR_NO_PERMISSION") == "NVML_ERROR_NO_PERMISSION");
    CHECK(quote("") == "\"\"");
    CHECK(quote("lock SM clock") == "\"lock SM clock\"");
    CHECK(quote("a=b") == "\"a=b\"");
    CHECK(quote("say \"hi\"") == "\"say \\\"hi\\\"\"");
    CHECK(quote("C:\\kairos") == "\"C:\\\\kairos\"");
    CHECK(quote("two\nlines") == "\"two\\nlines\"");
}

TEST_CASE("log: fields turn numbers into text") {
    using kairos::log::Field;
    CHECK(Field("mhz", 900).value == "900");
    CHECK(Field("ok", true).value == "true");
    CHECK(Field("watts", 44.25).value == "44.25");
    CHECK(Field("name", "gpu").value == "gpu");
}
