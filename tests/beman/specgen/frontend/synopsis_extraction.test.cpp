// tests/beman/specgen/frontend/synopsis_extraction.test.cpp      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/synopsis_extraction.hpp>
#include <beman/specgen/frontend/synopsis_extraction.hpp> // Re-inclusion verification

#include <beman/specgen/ir.hpp>
#include <beman/specgen/span_sentinels.hpp>
#include <beman/specgen/synopsis_edits.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace frontend = beman::specgen::frontend;
namespace ir       = beman::specgen::ir;
using beman::specgen::span_sentinels::span_sentinel;
using beman::specgen::span_sentinels::SpanInfo;
using beman::specgen::synopsis_edits::SynopsisEdit;

// Extraction itself is covered end to end by the build_document scenario
// tests in this directory; this file holds the header's own checks.

TEST_CASE("synopsis_extraction - each sentinel is fresh and stands for its span") {
    frontend::ExtractionEdits out;
    const std::string         first  = out.sentinel(SpanInfo{ir::SpanKind::ExposId, "a", "a"});
    const std::string         second = out.sentinel(SpanInfo{ir::SpanKind::SeeBelow, "SEEBELOW", ""});

    CHECK(first == span_sentinel(0));
    CHECK(second == span_sentinel(1));
    CHECK(out.span_n == 2);
    CHECK(out.sentinels.at(first).display == "a");
    CHECK(out.sentinels.at(second).kind == ir::SpanKind::SeeBelow);
}

TEST_CASE("synopsis_extraction - edits apply back to front, and one reaching into an applied edit is skipped") {
    // The text is the source from offset 10 on: `int` at 10, `detail::` at
    // 14, `f` at 22, `;` at 25.
    std::string               text = "int detail::f(); // tail";
    frontend::ExtractionEdits out;
    out.edits.push_back(SynopsisEdit{10, 13, "void"});
    out.edits.push_back(SynopsisEdit{25, 25, " noexcept"});
    out.edits.push_back(SynopsisEdit{14, 22, ""});
    out.edits.push_back(SynopsisEdit{12, 15, "X"}); // reaches into `detail::`'s removal

    out.apply(text, 10, 34);

    CHECK(text == "void f() noexcept; // tail");
}
