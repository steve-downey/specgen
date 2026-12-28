// tests/beman/specgen/synopsis_check.test.cpp                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/synopsis_check.hpp>
#include <beman/specgen/synopsis_check.hpp> // Re-inclusion verification

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/ir.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using namespace beman::specgen::ir;
namespace check = beman::specgen::synopsis_check;

namespace {

CodeText code(std::string text) { return {std::move(text), {}}; }

constexpr const char* kDraft = R"(namespace std {
  template<class R, class... ArgTypes>
  class function {
  public:
    // \ref{ctor}, constructors
    function() noexcept;
    template<class F> function(F&&);
    template<class T, class... Args>
      explicit function(in_place_type_t<T>, Args&&...);

    function& operator=(function&&);
    explicit operator bool() const noexcept;
    R operator()(ArgTypes... args) const;
    void swap(function& other) noexcept;
    friend void swap(function&, function&) noexcept;
  };
})";

constexpr const char* kConstexpr = R"(namespace std {
  template<class R, class... ArgTypes>
  class function {
  public:
    // \ref{ctor}, constructors
    constexpr function() noexcept;
    template<class F> constexpr function(F&&);
    template<class T, class... Args>
      constexpr explicit function(in_place_type_t<T>, Args&&...);

    constexpr function& operator=(function&&);
    constexpr explicit operator bool() const noexcept;
    constexpr R operator()(ArgTypes... args) const;
    constexpr void swap(function& other) noexcept;
    friend constexpr void swap(function&, function&) noexcept;
  };
})";

} // namespace

TEST_CASE("synopsis_check - a synopsis that agrees with its declarations has no findings") {
    CHECK(check::compare(code(kDraft), code(kDraft)).empty());
    CHECK(check::compare(code(kConstexpr), code(kConstexpr)).empty());
}

TEST_CASE("synopsis_check - a specifier the declarations add is a finding for each declaration") {
    const auto findings = check::compare(code(kDraft), code(kConstexpr));
    REQUIRE(findings.size() == 8);
    for (const auto& finding : findings)
        CHECK(finding.message == "the synopsis does not have `constexpr` and the declaration does");
}

TEST_CASE("synopsis_check - patching writes the declarations' specifiers into the draft's synopsis") {
    const auto patched = check::patch(code(kDraft), code(kConstexpr));
    CHECK(patched.unpatched.empty());
    // Only `constexpr` was added: the draft's layout and comment are the draft's.
    CHECK(patched.code.text == kConstexpr);
}

TEST_CASE("synopsis_check - noexcept and explicit are patched both ways") {
    const auto draft = code("class f {\n  explicit f(int);\n  void g();\n  void h() noexcept;\n};");
    const auto code2 = code("class f {\n  f(int);\n  void g() noexcept;\n  void h();\n};");

    const auto patched = check::patch(draft, code2);
    CHECK(patched.unpatched.empty());
    CHECK(patched.code.text == code2.text);
    CHECK(check::compare(patched.code, code2).empty());
}

TEST_CASE("synopsis_check - the declarations' noexcept operand is written as they have it") {
    const auto draft    = code("class f {\n  void g();\n};");
    const auto declared = code("class f {\n  void g() noexcept(is_nothrow_v<T>);\n};");
    CHECK(check::patch(draft, declared).code.text == declared.text);
}

TEST_CASE("synopsis_check - spans move with the text they sit on") {
    CodeText draft;
    draft.text          = "class f {\n  void g();\n  void h(cv);\n};";
    draft.spans         = {{draft.text.find("cv"), draft.text.find("cv") + 2, SpanKind::Placeholder, "cv"}};
    const auto declared = code("class f {\n  void g();\n  constexpr void h(cv);\n};");

    const auto patched = check::patch(draft, declared);
    REQUIRE(patched.code.spans.size() == 1);
    const Span& span = patched.code.spans.front();
    CHECK(patched.code.text.substr(span.begin, span.end - span.begin) == "cv");
    CHECK(patched.code.text.contains("constexpr void h(cv);"));
}

TEST_CASE("synopsis_check - a specifier that cannot be patched is reported, and a lone declaration is a finding") {
    const auto draft    = code("class f {\n  void g();\n  void only_here();\n};");
    const auto declared = code("class f {\n  static void g();\n  void only_there();\n};");

    const auto patched = check::patch(draft, declared);
    CHECK(patched.code.text == draft.text);
    REQUIRE(patched.unpatched.size() == 3);

    const auto findings = check::compare(draft, declared);
    REQUIRE(findings.size() == 3);
    CHECK(findings[0].message == "the synopsis does not have `static` and the declaration does");
    CHECK(findings[1].message == "the synopsis declares this, and the code does not");
    CHECK(findings[1].severity == beman::specgen::Severity::Note);
    CHECK(findings[0].severity == beman::specgen::Severity::Warning);
    CHECK(findings[2].message == "the code declares this, and the synopsis does not");
}

TEST_CASE("synopsis_check - overloads pair with the declaration that reads most like them") {
    const auto draft    = code("class f {\n  f(int);\n  f(const string&);\n};");
    const auto declared = code("class f {\n  constexpr f(const string&);\n  f(int);\n};");

    const auto patched = check::patch(draft, declared);
    CHECK(patched.code.text == "class f {\n  f(int);\n  constexpr f(const string&);\n};");
}

TEST_CASE("synopsis_check - aliases, friend classes and access labels are not declarations") {
    const auto text = code(
        "class f {\npublic:\n  using t = int;\n  friend class g;\n  static_assert(true);\nprivate:\n  void h();\n};");
    CHECK(check::compare(text, text).empty());
    const auto without  = code("class f {\n};");
    const auto findings = check::compare(text, without);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().declaration == "void h()");
}

TEST_CASE("synopsis_check - a placeholder in the noexcept operand agrees with either") {
    CodeText draft;
    draft.text       = "class f {\n  R g() cv noexcept(noex);\n};";
    draft.spans      = {{draft.text.find("noex)"), draft.text.find("noex)") + 4, SpanKind::Placeholder, "noex"}};
    const auto plain = code("class f {\n  R g();\n};");

    CHECK(check::compare(draft, plain).empty());
    CHECK(check::patch(draft, plain).code.text == draft.text);
}

TEST_CASE("synopsis_check - a declaration the class does not make takes its specifiers from its item") {
    // `call` comes from a base class: the class's own declarations lack it,
    // and the item that declares it is where the paper made it constexpr.
    const auto draft    = code("class f {\n  void g();\n  R call(Args...) const;\n  explicit operator bool();\n};");
    const auto declared = code("class f {\n  constexpr void g();\n};");
    const check::Elsewhere items = {
        {code("constexpr R call(Args... args) const noexcept;"), code("operator bool() const;")}};

    const auto patched = check::patch(draft, declared, items);
    CHECK(patched.code.text ==
          "class f {\n  constexpr void g();\n  constexpr R call(Args...) const noexcept;\n  operator bool();\n};");
    CHECK(check::compare_elsewhere(patched.code, declared, items).empty());

    SECTION("with no item, the line stays as the draft has it") {
        CHECK(check::patch(draft, declared).code.text ==
              "class f {\n  constexpr void g();\n  R call(Args...) const;\n  explicit operator bool();\n};");
    }
    SECTION("a declaration the class makes is the class's to say, whatever an item has") {
        const check::Elsewhere other = {{code("void g() noexcept;")}};
        CHECK(check::patch(draft, declared, other).code.text.contains("  constexpr void g();\n"));
        CHECK(check::compare_elsewhere(draft, declared, other).empty());
    }
}

TEST_CASE("synopsis_check - a synopsis line that disagrees with its item is a finding") {
    const auto             synopsis = code("class f {\n  R call(Args...) const;\n  static void make();\n};");
    const auto             declared = code("class f {\n};");
    const check::Elsewhere items    = {{code("constexpr R call(Args... args) const;"), code("void make();")}};

    const auto findings = check::compare_elsewhere(synopsis, declared, items);
    // `static` is not something an itemdecl has to repeat, so only the
    // specifiers a patch writes are compared.
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().declaration == "R call(Args...) const");
    CHECK(findings.front().message == "the synopsis does not have `constexpr` and the item that declares this does");
    CHECK(findings.front().severity == beman::specgen::Severity::Warning);
}

TEST_CASE("synopsis_check - the nearest level that declares a name is the one that speaks for it") {
    const auto draft    = code("class f {\n  R call(Args...) const;\n  void other();\n};");
    const auto declared = code("class f {\n};");
    // Nearest first: the class's own subclauses say `call` is constexpr; a
    // sibling class further out has a `call` that is not, and an `other`.
    const check::Elsewhere levels = {{code("constexpr R call(Args... args) const;")},
                                     {code("R call(Args... args) const;"), code("void other() noexcept;")}};

    CHECK(check::patch(draft, declared, levels).code.text ==
          "class f {\n  constexpr R call(Args...) const;\n  void other() noexcept;\n};");
    // What paired at the nearer level is not compared with the further one.
    CHECK(
        check::compare_elsewhere(code("class f {\n  constexpr R call(Args...) const;\n};"), declared, levels).empty());
}

TEST_CASE("synopsis_check - an item's specifier typed as an escape is not written into the synopsis") {
    const auto             draft    = code("class f {\n  R call(Args...);\n};");
    const auto             declared = code("class f {\n};");
    const check::Elsewhere items    = {{code("constexpr R call(Args... args) noexcept(@\\exposid{nothrow}@<R>);")}};

    CHECK(check::patch(draft, declared, items).code.text == "class f {\n  constexpr R call(Args...);\n};");
}

TEST_CASE("synopsis_check - a synopsis looks for items as far as its top-level section") {
    const auto item = [](std::string signature) {
        SpecItem it;
        it.decl.signatures.push_back(code(std::move(signature)));
        return Node{std::move(it)};
    };
    const std::vector<Node> inner    = {Node{Synopsis{}}};
    const std::vector<Node> section  = {Node{Section{"s.class", "Class", inner}},
                                        Node{Section{"s.inv", "Invocation", {item("void call();")}}}};
    const std::vector<Node> document = {Node{Section{"s", "S", section}}, item("void elsewhere();")};

    SECTION("in a section: its own list, then each enclosing one, and not the document's") {
        const std::vector<const std::vector<Node>*> enclosing = {&document, &section, &inner};
        const check::Elsewhere                      levels    = check::declared_elsewhere(enclosing);
        REQUIRE(levels.size() == 2);
        CHECK(levels[0].empty());
        REQUIRE(levels[1].size() == 1);
        CHECK(levels[1].front().text == "void call();");
    }
    SECTION("outside every section: the whole document") {
        const std::vector<const std::vector<Node>*> enclosing = {&document};
        const check::Elsewhere                      levels    = check::declared_elsewhere(enclosing);
        REQUIRE(levels.size() == 1);
        CHECK(levels[0].size() == 2);
    }
}

TEST_CASE("synopsis_check - a declaration the class does not make is compared with its base class's") {
    const auto synopsis = code("class f {\n  R call(Args...) const;\n  bool empty() const;\n  void reset();\n};");
    const auto declared = code("class f {\n};");
    // One base, with two specializations it may be, and an ordinary one.
    const std::vector<CodeText> bases = {code("constexpr R call(Args ...args);\n"),
                                         code("constexpr R call(Args ...args) const;\n"),
                                         code("bool empty() const;\nunsigned size() const;\n")};

    const auto findings = check::compare(synopsis, declared, bases);
    // Both specializations say constexpr: one finding, not two.
    REQUIRE(findings.size() == 2);
    CHECK(findings[0].declaration == "R call(Args...) const");
    CHECK(findings[0].message == "the synopsis does not have `constexpr` and the base class's declaration does");
    CHECK(findings[0].severity == beman::specgen::Severity::Warning);
    // Only what no base declares is the note.
    CHECK(findings[1].declaration == "void reset()");
    CHECK(findings[1].severity == beman::specgen::Severity::Note);

    SECTION("with no bases, every such declaration is the note, as before") {
        const auto without = check::compare(synopsis, declared);
        REQUIRE(without.size() == 3);
        CHECK(std::ranges::all_of(
            without, [](const check::Finding& f) { return f.severity == beman::specgen::Severity::Note; }));
    }
    SECTION("a declaration the class makes is the class's, whatever a base has") {
        CHECK(check::compare(code("class f {\n  bool empty() const;\n};"),
                             code("class f {\n  bool empty() const;\n};"),
                             {code("constexpr bool empty() const;\n")})
                  .empty());
    }
}

TEST_CASE("synopsis_check - a finding names the declaration as written, escapes and all") {
    const auto synopsis = code("class f {\n  R call(Args...) @\\cv{}@ noexcept(@\\placeholder{noex}@);\n};");
    const auto findings = check::compare(synopsis, code("class f {\n};"));
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().declaration == "R call(Args...) @\\cv{}@ noexcept(@\\placeholder{noex}@)");
}

TEST_CASE("synopsis_check - a conditional explicit is a specifier, and the name is after it") {
    // The parenthesis of `explicit(...)` is not the parameter list's: the
    // constructor is `pair`, and pairs with the class's `pair`.
    const CodeText                    draft = code("struct pair {\n"
                                                   "  constexpr explicit(see-below) pair();\n"
                                                   "  constexpr explicit(see-below) pair(const T1& x, const T2& y);\n"
                                                   "  void swap(pair& p);\n"
                                                   "};");
    const CodeText                    declared = code("struct pair {\n"
                                                      "  constexpr explicit pair();\n"
                                                      "  constexpr pair(const T1& x, const T2& y);\n"
                                                      "  void swap(pair& p);\n"
                                                      "};");
    const std::vector<check::Finding> findings = check::compare(draft, declared);
    REQUIRE(findings.size() == 1);
    CHECK(findings[0].declaration == "constexpr explicit(see-below) pair(const T1& x, const T2& y)");
    CHECK(findings[0].message == "the synopsis has `explicit` and the declaration does not");
}

TEST_CASE("synopsis_check - a deduction guide pairs with a deduction guide, never with a constructor") {
    // The header has a defaulted constructor the draft does not, and no
    // guide: the guide is not that constructor with other specifiers.
    const auto findings = check::compare(code(R"(namespace std {
  template<class T>
  class optional {
  public:
    optional(const optional&);
  };
  template<class T>
    optional(T) -> optional<T>;
})"),
                                         code(R"(namespace std {
  template<class T>
  class optional {
  public:
    optional(const optional&);
    constexpr optional() = default;
  };
})"));
    REQUIRE(findings.size() == 2);
    CHECK(findings[0].declaration == "template<class T> optional(T) -> optional<T>");
    CHECK(findings[0].message == "the synopsis declares this, and the code does not");
    CHECK(findings[1].declaration == "constexpr optional() = default");
    CHECK(findings[1].message == "the code declares this, and the synopsis does not");

    // And a guide on both sides is a pair.
    const char* both = R"(namespace std {
  template<class T> class optional { public: optional(); };
  template<class T> optional(T) -> optional<T>;
})";
    CHECK(check::compare(code(both), code(both)).empty());
}

TEST_CASE("synopsis_check - a private declaration is found among the private members") {
    const CodeText draft  = code(R"(namespace std {
  template<class T>
  class box {
    int hidden() const; // exposition only
  public:
    void shown();
  private:
    void grow();
  };
})");
    const CodeText shown  = code("template<class T>\nclass box {\npublic:\n    void shown();\n};");
    const CodeText whole  = code("template<class T>\nclass box {\n    constexpr int hidden() const;\n"
                                 "public:\n    void shown();\nprivate:\n    void grow();\n    void own();\n};");
    const auto     before = check::compare(draft, shown);
    CHECK(before.size() == 2);
    const auto after = check::compare(draft, shown, {}, &whole);
    REQUIRE(after.size() == 1);
    CHECK(after.front().message == "the synopsis does not have `constexpr` and the declaration does");
}

TEST_CASE("synopsis_check - a public declaration is not looked for among the private members") {
    const CodeText draft = code("struct box {\n    void shown();\n};");
    const CodeText shown = code("struct box {\n};");
    const CodeText whole = code("struct box {\nprivate:\n    void shown();\n};");
    CHECK(check::compare(draft, shown, {}, &whole).size() == 1);
}
