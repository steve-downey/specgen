// tests/beman/specgen/split_inline/draft_sections.test.cpp        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/draft_sections.hpp>
#include <beman/specgen/split_inline/draft_sections.hpp> // Re-inclusion verification

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

unsigned at(std::string_view source, std::string_view what, std::size_t from = 0) {
    const std::size_t found = source.find(what, from);
    REQUIRE(found != std::string_view::npos);
    return static_cast<unsigned>(found);
}

// Three groups under one subclause; the class below has no modifier.
const split_inline::DraftSynopsis kDraft{"c",
                                         {"class c {\n"
                                          "public:\n"
                                          "  // [c.ctor], constructors\n"
                                          "  c();\n"
                                          "  // [c.mod], modifiers\n"
                                          "  void reset();\n"
                                          "  // [c.observe], observers\n"
                                          "  bool has_value() const;\n"
                                          "  int value() const;\n"
                                          "};",
                                          {}},
                                         {},
                                         {{"c", "Class c", 3, false},
                                          {"c.ctor", "Constructors", 4, true},
                                          {"c.mod", "Modifiers", 4, true},
                                          {"c.observe", "Observers", 4, true}}};

constexpr std::string_view kClass = "class c {\n"
                                    "  public:\n"
                                    "    c();\n"
                                    "    bool has_value() const;\n"
                                    "    int  value() const;\n"
                                    "    void mine();\n"
                                    "};\n";

split_inline::ClassBody body_of(std::string_view source) {
    split_inline::ClassBody body;
    body.name      = "c";
    body.line      = 1;
    body.begin     = at(source, "{") + 1;
    body.end       = at(source, "};");
    body.functions = {
        at(source, "c();"), at(source, "bool has_value"), at(source, "int  value"), at(source, "void mine")};
    return body;
}

split_inline::MemberDefinition definition(std::string_view source, std::string_view first, std::string_view declared) {
    const unsigned begin = at(source, first);
    return {begin, at(source, "}", begin) + 1, at(source, declared)};
}

} // namespace

TEST_CASE("draft_sections - the draft's outline around the class's definitions") {
    const std::string source = std::string(kClass) + "\n"
                                                     "// Makes one.\n"
                                                     "inline c::c() {}\n"
                                                     "\n"
                                                     "inline bool c::has_value() const { return true; }\n"
                                                     "\n"
                                                     "inline int c::value() const { return 0; }\n"
                                                     "\n"
                                                     "inline void c::mine() {}\n";
    const std::vector<split_inline::MemberDefinition> definitions{
        definition(source, "inline c::c()", "c();"),
        definition(source, "inline bool c::has_value", "bool has_value"),
        definition(source, "inline int c::value", "int  value"),
        definition(source, "inline void c::mine", "void mine"),
    };
    const split_inline::Rewrite plan = split_inline::write_sections(source, {body_of(source)}, definitions, {kDraft});
    CHECK(plan.moved == 4);
    CHECK(plan.refusals.empty());
    // The empty section of the modifiers stands where the constructors end.
    const std::string written = split_inline::apply_edits(source, plan.edits);
    CHECK(written == std::string(kClass) + "\n"
                                           "// \\rSec3[c]{Class c}\n"
                                           "\n"
                                           "// \\rSec4[c.ctor]{Constructors}\n"
                                           "\n"
                                           "// Makes one.\n"
                                           "inline c::c() {}\n"
                                           "\n"
                                           "// \\rSec4[c.mod]{Modifiers}\n"
                                           "\n"
                                           "// \\rSec4[c.observe]{Observers}\n"
                                           "\n"
                                           "inline bool c::has_value() const { return true; }\n"
                                           "\n"
                                           "inline int c::value() const { return 0; }\n"
                                           "\n"
                                           "inline void c::mine() {}\n");

    // A fixed point: a class with a header for one of them is the author's.
    CHECK(split_inline::write_sections(written, {body_of(written)}, {}, {kDraft}).moved == 0);
}

TEST_CASE("draft_sections - a class with no definition gets them after its closing brace") {
    const std::string           source = std::string(kClass) + "\nint after;\n";
    const split_inline::Rewrite plan   = split_inline::write_sections(source, {body_of(source)}, {}, {kDraft});
    CHECK(plan.moved == 4);
    CHECK(split_inline::apply_edits(source, plan.edits) == std::string(kClass) + "\n"
                                                                                 "// \\rSec3[c]{Class c}\n"
                                                                                 "\n"
                                                                                 "// \\rSec4[c.ctor]{Constructors}\n"
                                                                                 "\n"
                                                                                 "// \\rSec4[c.mod]{Modifiers}\n"
                                                                                 "\n"
                                                                                 "// \\rSec4[c.observe]{Observers}\n"
                                                                                 "\n"
                                                                                 "int after;\n");
}

TEST_CASE("draft_sections - definitions of a group that are not together are reported") {
    const std::string source = std::string(kClass) + "\n"
                                                     "inline bool c::has_value() const { return true; }\n"
                                                     "\n"
                                                     "inline c::c() {}\n"
                                                     "\n"
                                                     "inline int c::value() const { return 0; }\n";
    const std::vector<split_inline::MemberDefinition> definitions{
        definition(source, "inline bool c::has_value", "bool has_value"),
        definition(source, "inline c::c()", "c();"),
        definition(source, "inline int c::value", "int  value"),
    };
    const split_inline::Rewrite plan = split_inline::write_sections(source, {body_of(source)}, definitions, {kDraft});
    CHECK(plan.edits.empty());
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals[0].reason == "c: its definitions outside the class are not together by the draft's groups, so "
                                     "its sections are not written");
}

TEST_CASE("draft_sections - a subclause that encloses two classes' is headed once") {
    const std::string_view            source = "class c {\n"
                                               "  public:\n"
                                               "    c();\n"
                                               "};\n"
                                               "\n"
                                               "class d {\n"
                                               "  public:\n"
                                               "    d();\n"
                                               "};\n";
    const split_inline::DraftSynopsis c{"c",
                                        {"class c {\npublic:\n  // [c.ctor], constructors\n  c();\n};", {}},
                                        {},
                                        {{"both", "Both", 2, false}, {"c.ctor", "Constructors", 3, true}}};
    const split_inline::DraftSynopsis d{"d",
                                        {"class d {\npublic:\n  // [d.ctor], constructors\n  d();\n};", {}},
                                        {},
                                        {{"both", "Both", 2, false}, {"d.ctor", "Constructors", 3, true}}};
    const auto                        body = [&](std::string_view name, std::string_view member) {
        split_inline::ClassBody out;
        out.name      = std::string(name);
        out.begin     = at(source, "{", at(source, std::string("class ") + std::string(name))) + 1;
        out.end       = at(source, "};", out.begin);
        out.functions = {at(source, member)};
        return out;
    };
    const split_inline::Rewrite plan =
        split_inline::write_sections(source, {body("c", "c();"), body("d", "d();")}, {}, {c, d});
    CHECK(plan.refusals.empty());
    CHECK(split_inline::apply_edits(source, plan.edits) == "class c {\n"
                                                           "  public:\n"
                                                           "    c();\n"
                                                           "};\n"
                                                           "\n"
                                                           "// \\rSec2[both]{Both}\n"
                                                           "\n"
                                                           "// \\rSec3[c.ctor]{Constructors}\n"
                                                           "\n"
                                                           "class d {\n"
                                                           "  public:\n"
                                                           "    d();\n"
                                                           "};\n"
                                                           "\n"
                                                           "// \\rSec3[d.ctor]{Constructors}\n");
}
