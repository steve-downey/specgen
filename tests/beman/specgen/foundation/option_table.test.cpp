// tests/beman/specgen/foundation/option_table.test.cpp            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/foundation/option_table.hpp>
#include <beman/specgen/foundation/option_table.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using beman::specgen::foundation::option;
using beman::specgen::foundation::option_rows;
using beman::specgen::foundation::parse_options;

namespace {

struct Settings {
    std::string output = "-";
    bool        fast   = false;
    int         depth  = 3;
};

using Set = std::expected<void, std::string>;

constexpr option<Settings> kTable[]{
    {"-o",
     "",
     "<file>",
     "write to <file>; `-` (the\ndefault) is standard output",
     [](Settings& s, std::string_view v) -> Set {
         s.output = v;
         return {};
     }},
    {"--fast",
     "",
     "",
     "skip the check",
     [](Settings& s, std::string_view) -> Set {
         s.fast = true;
         return {};
     }},
    {"--depth",
     "",
     "<n>",
     "how deep",
     [](Settings& s, std::string_view v) -> Set {
         if (v != "1" && v != "2")
             return std::unexpected("--depth wants 1 or 2, not '" + std::string(v) + "'");
         s.depth = v == "1" ? 1 : 2;
         return {};
     }},
    {"-h", "--help", "", "print this text and exit"},
};

auto scan(const std::vector<std::string>& args) { return parse_options<Settings>(kTable, args, Settings{}); }

} // namespace

TEST_CASE("option_table - flags, values and positional arguments, in any order") {
    const auto r = scan({"a.hpp", "--fast", "-o", "out", "b.hpp", "--depth", "2"});
    REQUIRE(r.has_value());
    CHECK(r->options.output == "out");
    CHECK(r->options.fast);
    CHECK(r->options.depth == 2);
    CHECK(r->positional == std::vector<std::string>{"a.hpp", "b.hpp"});
}

TEST_CASE("option_table - a value is the next argument, whatever it is") {
    const auto r = scan({"-o", "--fast"});
    REQUIRE(r.has_value());
    CHECK(r->options.output == "--fast");
    CHECK_FALSE(r->options.fast);
}

TEST_CASE("option_table - the errors: no value, an unknown option, a value the setter refuses") {
    const auto missing = scan({"a.hpp", "-o"});
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().message == "-o requires an argument");
    CHECK_FALSE(missing.error().show_usage);

    const auto unknown = scan({"--bogus", "-o"});
    REQUIRE_FALSE(unknown.has_value());
    CHECK(unknown.error().message == "unknown option '--bogus'");
    CHECK(unknown.error().show_usage);
    CHECK_FALSE(scan({""}).has_value());

    const auto refused = scan({"--depth", "9"});
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().message == "--depth wants 1 or 2, not '9'");
}

TEST_CASE("option_table - a row with no setter stops the scan for the caller, by either spelling") {
    for (const std::string_view spelling : {"-h", "--help"}) {
        const auto r = scan({"--fast", std::string(spelling), "--bogus"});
        REQUIRE_FALSE(r.has_value());
        CHECK(r.error().handled_by_caller == "-h");
        CHECK(r.error().message.empty());
    }
    // An error before it is still the error.
    CHECK(scan({"--bogus", "--help"}).error().handled_by_caller.empty());
}

TEST_CASE("option_table - the usage rows, with a help text's later lines set in") {
    CHECK(option_rows<Settings>(kTable) == "  -o <file>                 write to <file>; `-` (the\n"
                                           "                             default) is standard output\n"
                                           "  --fast                    skip the check\n"
                                           "  --depth <n>               how deep\n"
                                           "  -h, --help                print this text and exit\n");
}
