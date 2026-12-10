// tests/beman/specgen/split_inline/rewrite.test.cpp      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/split_inline/rewrite.hpp> // Re-inclusion verification

#include <beman/specgen/split_inline/edits.hpp>

#include <catch2/catch_test_macros.hpp>

#include <clang/Basic/Diagnostic.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>

#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

// The planner, one rule a case. Each case parses a snippet and reads the plan
// it gets: the text the plan writes when the rule is about an out-of-line
// definition, the whole converted snippet when it is about what stays or
// where things go. Whole headers, through the executable, are the cases under
// tests/split_inline.

namespace {

// A header's text parsed with the arguments the tool's own parse fixes
// (frontend/parse_header.cpp): comments kept, since the planner reads them.
// A snippet has no `#include`, so it needs no resource directory.
std::unique_ptr<clang::ASTUnit> parsed(std::string_view source) {
    return clang::tooling::buildASTFromCodeWithArgs(
        std::string(source),
        {"-std=c++2c", "-fsyntax-only", "-fparse-all-comments", "-Xclang", "-detailed-preprocessing-record"},
        "snippet.hpp");
}

// The plan for `source`, which has to be a header Clang accepts: a snippet
// that does not parse tests nothing.
split_inline::Rewrite plan(std::string_view source, const split_inline::Options& options = {}) {
    const std::unique_ptr<clang::ASTUnit> ast = parsed(source);
    REQUIRE(ast != nullptr);
    REQUIRE_FALSE(ast->getDiagnostics().hasErrorOccurred());
    return split_inline::plan_rewrite(*ast, options);
}

std::string converted(std::string_view source, const split_inline::Options& options = {}) {
    return split_inline::apply_edits(source, plan(source, options).edits);
}

// What the plan writes: the text of its insertions, in order. A class's
// definitions are one insertion, each block after a blank line.
std::string written(std::string_view source, const split_inline::Options& options = {}) {
    const split_inline::Rewrite rewrite = plan(source, options);
    return rewrite.edits | std::views::filter([](const split_inline::Edit& edit) { return edit.begin == edit.end; }) |
           std::views::transform(&split_inline::Edit::text) | std::views::join | std::ranges::to<std::string>();
}

std::vector<unsigned> refused_lines(const split_inline::Rewrite& rewrite) {
    return rewrite.refusals | std::views::transform(&split_inline::Refusal::line) | std::ranges::to<std::vector>();
}

constexpr split_inline::Options kMoveComments{split_inline::Comments::Move, 3};

} // namespace

// ----- the plan as a whole ------------------------------------------------

TEST_CASE("plan_rewrite - a definition is spliced to `;` in the class and written after it") {
    const std::string           source  = "struct s {\n"
                                          "    int f() { return 1; }\n"
                                          "};\n";
    const split_inline::Rewrite rewrite = plan(source);

    CHECK(rewrite.moved == 1);
    CHECK(rewrite.refusals.empty());
    REQUIRE(rewrite.edits.size() == 2);
    // The splice: from the end of the declarator through the body.
    CHECK(rewrite.edits[0].begin == source.find(" { return 1; }"));
    CHECK(rewrite.edits[0].end == source.find("\n};"));
    CHECK(rewrite.edits[0].text == ";");
    // The definition: an insertion just past the class's `;`.
    CHECK(rewrite.edits[1].begin == source.find("};") + 2);
    CHECK(rewrite.edits[1].end == rewrite.edits[1].begin);
    CHECK(rewrite.edits[1].text == "\n\ninline int s::f() { return 1; }");

    CHECK(split_inline::apply_edits(source, rewrite.edits) == "struct s {\n"
                                                              "    int f();\n"
                                                              "};\n"
                                                              "\n"
                                                              "inline int s::f() { return 1; }\n");
}

TEST_CASE("plan_rewrite - a member that is not an in-class definition is left alone") {
    const split_inline::Rewrite rewrite = plan(R"(
struct s {
    s()         = default;
    s(const s&) = delete;
    int         declared();
    friend bool operator==(const s&, const s&) { return true; }
    template <class U>
    friend bool operator==(const s&, const U&) {
        return false;
    }
    int x = 0;
};
)");
    CHECK(rewrite.edits.empty());
    CHECK(rewrite.refusals.empty());
    CHECK(rewrite.moved == 0);
}

TEST_CASE("plan_rewrite - each class's definitions follow it, in class-body order, inside its namespace") {
    const std::string_view source = R"(
namespace n {
struct a {
    void first() {}
    void second() {}
};

struct b {
    void third() {}
};
} // namespace n
)";
    CHECK(plan(source).moved == 3);
    CHECK(converted(source) == R"(
namespace n {
struct a {
    void first();
    void second();
};

inline void a::first() {}

inline void a::second() {}

struct b {
    void third();
};

inline void b::third() {}
} // namespace n
)");
}

TEST_CASE("plan_rewrite - a nested class's definitions follow the outermost class, in body order with its own") {
    CHECK(converted(R"(
struct outer {
    void before() {}
    struct inner {
        void nested() {}
    };
    void after() {}
};
)") == R"(
struct outer {
    void before();
    struct inner {
        void nested();
    };
    void after();
};

inline void outer::before() {}

inline void outer::inner::nested() {}

inline void outer::after() {}
)");
}

// ----- the out-of-line definition: specifiers -----------------------------

TEST_CASE(
    "plan_rewrite - a definition with no template head is inline unless it says constexpr, consteval or inline") {
    CHECK(written(R"(
struct s {
    int           plain() { return 1; }
    constexpr int folded() { return 2; }
    consteval int immediate() { return 3; }
    inline int    said() { return 4; }
};
)") == "\n\ninline int s::plain() { return 1; }"
       "\n\nconstexpr int s::folded() { return 2; }"
       "\n\nconsteval int s::immediate() { return 3; }"
       "\n\ninline int s::said() { return 4; }");
}

TEST_CASE("plan_rewrite - static, virtual and explicit stay with the in-class declaration") {
    const std::string_view source = R"(
struct s {
    static int  shared() { return 1; }
    virtual int dispatched() { return 2; }
    explicit s(int) {}
    explicit(true) s(long) {}
    explicit operator bool() const { return true; }
};
)";
    CHECK(converted(source) == R"(
struct s {
    static int  shared();
    virtual int dispatched();
    explicit s(int);
    explicit(true) s(long);
    explicit operator bool() const;
};

inline int s::shared() { return 1; }

inline int s::dispatched() { return 2; }

inline s::s(int) {}

inline s::s(long) {}

inline s::operator bool() const { return true; }
)");
}

TEST_CASE("plan_rewrite - an attribute stays with the in-class declaration") {
    CHECK(converted(R"(
struct s {
    [[nodiscard]] int leading() { return 1; }
    template <class U>
    [[nodiscard]] int after_a_head(U) {
        return 2;
    }
};
)") == R"(
struct s {
    [[nodiscard]] int leading();
    template <class U>
    [[nodiscard]] int after_a_head(U);
};

inline int s::leading() { return 1; }

template <class U>
int s::after_a_head(U) {
    return 2;
}
)");
}

TEST_CASE("plan_rewrite - the padding that aligned a declaration with its neighbours is collapsed") {
    CHECK(written(R"(
struct s {
    constexpr unsigned long wide() { return 1; }
    int                     narrow() { return 2; }
};
)") == "\n\nconstexpr unsigned long s::wide() { return 1; }"
       "\n\ninline int s::narrow() { return 2; }");
}

// ----- the out-of-line definition: signature and body ---------------------

TEST_CASE("plan_rewrite - default arguments stay with the in-class declaration") {
    CHECK(converted(R"(
struct s {
    int f(int a = 1, const char* b = "x", int c = (2 > 1)) noexcept { return a; }
};
)") == R"(
struct s {
    int f(int a = 1, const char* b = "x", int c = (2 > 1)) noexcept;
};

inline int s::f(int a, const char* b, int c) noexcept { return a; }
)");
}

TEST_CASE("plan_rewrite - override and final stay with the in-class declaration") {
    CHECK(written(R"(
struct base {
    virtual int f(int) const;
    virtual int g();
};
struct s : base {
    int f(int x) const override { return x; }
    int g() final { return 0; }
};
)") == "\n\ninline int s::f(int x) const { return x; }"
       "\n\ninline int s::g() { return 0; }");
}

TEST_CASE("plan_rewrite - a trailing requires-clause is part of the signature") {
    CHECK(written(R"(
template <class T>
struct s {
    void f()
        requires true
    {}
};
)") == "\n\ntemplate <class T>\n"
       "void s<T>::f()\n"
       "    requires true {}");
}

TEST_CASE("plan_rewrite - a constructor's mem-initializers move with its body") {
    CHECK(converted(R"(
struct s {
    s(int x) : x_(x) {}
    ~s() {}
    int x_;
};
)") == R"(
struct s {
    s(int x);
    ~s();
    int x_;
};

inline s::s(int x) : x_(x) {}

inline s::~s() {}
)");
}

TEST_CASE("plan_rewrite - a body loses its in-class indentation") {
    CHECK(written(R"(
struct outer {
    struct inner {
        int f() {
            if (true)
                return 1;
            return 0;
        }
    };
};
)") == R"(

inline int outer::inner::f() {
    if (true)
        return 1;
    return 0;
})");
}

// ----- the out-of-line definition: the return type ------------------------

TEST_CASE("plan_rewrite - a return type that names a member of the class is written trailing") {
    CHECK(written(R"(
struct s {
    using value_type = int;
    struct node {};
    value_type alias() { return {}; }
    node       nested() { return {}; }
};
)") == "\n\ninline auto s::alias() -> value_type { return {}; }"
       "\n\ninline auto s::nested() -> node { return {}; }");
}

TEST_CASE("plan_rewrite - a return type that names an enclosing class template is written trailing") {
    CHECK(written(R"(
template <class T>
struct outer {
    struct inner {
        outer make() { return {}; }
    };
};
)") == "\n\ntemplate <class T>\nauto outer<T>::inner::make() -> outer { return {}; }");
}

TEST_CASE("plan_rewrite - a return type that needs no class scope keeps its place") {
    CHECK(written(R"(
struct elsewhere {};
struct s {
    using value_type = int;
    elsewhere outside() { return {}; }
    int       builtin() { return 0; }
    s&        self() { return *this; }
    auto      said() -> value_type { return {}; }
};
)") == "\n\ninline elsewhere s::outside() { return {}; }"
       "\n\ninline int s::builtin() { return 0; }"
       "\n\ninline s& s::self() { return *this; }"
       "\n\ninline auto s::said() -> value_type { return {}; }");
}

TEST_CASE("plan_rewrite - a class template's own name, a dependent name and a decltype are written trailing") {
    CHECK(written(R"(
template <class T>
struct s {
    s&                self() { return *this; }
    typename T::type  dependent() { return {}; }
    decltype(nullptr) computed() { return nullptr; }
};
)") == "\n\ntemplate <class T>\nauto s<T>::self() -> s& { return *this; }"
       "\n\ntemplate <class T>\nauto s<T>::dependent() -> typename T::type { return {}; }"
       "\n\ntemplate <class T>\nauto s<T>::computed() -> decltype(nullptr) { return nullptr; }");
}

TEST_CASE("plan_rewrite - a constructor, a destructor and a conversion function have no return type to move") {
    CHECK(written(R"(
template <class T>
struct s {
    using value_type = T;
    s() {}
    ~s() {}
    operator value_type() const { return {}; }
};
)") == "\n\ntemplate <class T>\ns<T>::s() {}"
       "\n\ntemplate <class T>\ns<T>::~s() {}"
       "\n\ntemplate <class T>\ns<T>::operator value_type() const { return {}; }");
}

// ----- the out-of-line definition: template heads and the qualifier --------

TEST_CASE("plan_rewrite - a class template's head is repeated without its default arguments") {
    CHECK(written(R"(
template <class A, class B>
struct pair {};
template <class T, class U = pair<T, T>, int N = (1 > 0), class... Rest>
    requires true
struct s {
    void f() {}
};
)") == "\n\ntemplate <class T, class U, int N, class... Rest>\n"
       "    requires true\n"
       "void s<T, U, N, Rest...>::f() {}");
}

TEST_CASE("plan_rewrite - a member template's own head follows the class's") {
    CHECK(written(R"(
template <class T>
struct s {
    template <class U = T>
        requires true
    void f(U) {}
};
)") == "\n\ntemplate <class T>\n"
       "template <class U>\n"
       "    requires true\n"
       "void s<T>::f(U) {}");
}

TEST_CASE("plan_rewrite - a member template of an ordinary class is not marked inline") {
    CHECK(written(R"(
struct s {
    template <class U>
    void f(U) {}
};
)") == "\n\ntemplate <class U>\n"
       "void s::f(U) {}");
}

TEST_CASE("plan_rewrite - a nested class is qualified through every enclosing class and takes their heads") {
    CHECK(written(R"(
template <class T>
struct outer {
    struct middle {
        template <class U>
        struct inner {
            void f() {}
        };
    };
};
)") == "\n\ntemplate <class T>\n"
       "template <class U>\n"
       "void outer<T>::middle::inner<U>::f() {}");
}

TEST_CASE("plan_rewrite - a partial specialization takes its own head and its arguments as written") {
    CHECK(written(R"(
template <class T>
struct s {};
template <class T>
struct s<T*> {
    void f() {}
};
)") == "\n\ntemplate <class T>\n"
       "void s<T*>::f() {}");
}

TEST_CASE("plan_rewrite - an explicit specialization takes no head, so its members are inline") {
    CHECK(written(R"(
template <class T>
struct s {};
template <>
struct s<int> {
    void f() {}
};
)") == "\n\ninline void s<int>::f() {}");
}

// ----- refusals -----------------------------------------------------------

TEST_CASE("plan_rewrite - the members of an unnamed class are refused, and the rest of the file is planned") {
    const split_inline::Rewrite rewrite = plan("struct {\n"
                                               "    int f() { return 1; }\n"
                                               "} instance;\n"
                                               "struct s {\n"
                                               "    struct {\n"
                                               "        int g() { return 2; }\n"
                                               "    } member;\n"
                                               "    int h() { return 3; }\n"
                                               "};\n");
    CHECK(refused_lines(rewrite) == std::vector<unsigned>{2, 6});
    REQUIRE(rewrite.refusals.size() == 2);
    CHECK(rewrite.refusals[0].reason == "the class is unnamed, so its members have no qualified name");
    CHECK(rewrite.refusals[1].reason == rewrite.refusals[0].reason);
    CHECK(rewrite.moved == 1);
}

TEST_CASE("plan_rewrite - a definition that touches a macro expansion is refused") {
    const split_inline::Rewrite rewrite = plan("#define BODY { return 1; }\n"
                                               "#define RESULT int\n"
                                               "struct s {\n"
                                               "    int    in_body() BODY\n"
                                               "    RESULT in_head() { return 2; }\n"
                                               "    int    untouched() { return 3; }\n"
                                               "};\n");
    CHECK(refused_lines(rewrite) == std::vector<unsigned>{4, 5});
    REQUIRE(rewrite.refusals.size() == 2);
    CHECK(rewrite.refusals[0].reason == "the definition touches a macro expansion");
    CHECK(rewrite.refusals[1].reason == rewrite.refusals[0].reason);
    CHECK(rewrite.moved == 1);
}

TEST_CASE("plan_rewrite - a definition under a guard that does not enclose its class is refused") {
    const split_inline::Rewrite rewrite = plan("struct s {\n"
                                               "#if 1\n"
                                               "    int guarded() { return 1; }\n"
                                               "#endif\n"
                                               "    int open() { return 2; }\n"
                                               "};\n");
    REQUIRE(rewrite.refusals.size() == 1);
    CHECK(rewrite.refusals[0].line == 3);
    CHECK(rewrite.refusals[0].reason == "the definition is inside a conditional-compilation region (line 2) that "
                                        "does not enclose the whole class");
    CHECK(rewrite.moved == 1);
}

TEST_CASE("plan_rewrite - a guard around the whole class, an include guard say, refuses nothing") {
    const split_inline::Rewrite rewrite = plan("#ifndef SNIPPET_HPP\n"
                                               "#define SNIPPET_HPP\n"
                                               "struct s {\n"
                                               "    int f() { return 1; }\n"
                                               "};\n"
                                               "#endif\n");
    CHECK(rewrite.refusals.empty());
    CHECK(rewrite.moved == 1);
}

// ----- comments -----------------------------------------------------------

TEST_CASE("plan_rewrite - without --move-comments every comment stays where it is") {
    CHECK(converted(R"(
struct s {
    // \ref{s.observers}, observers
    //! \returns 1.
    int f() { return 1; }
};
)") == R"(
struct s {
    // \ref{s.observers}, observers
    //! \returns 1.
    int f();
};

inline int s::f() { return 1; }
)");
}

TEST_CASE("plan_rewrite - a docblock travels with its definition and loses its in-class indentation") {
    CHECK(converted(R"(
struct s {
    //! \returns 1.
    //! \throws Nothing.
    int f() { return 1; }

    /*! \returns 2. */
    int g() { return 2; }
};
)",
                    kMoveComments) == R"(
struct s {
    int f();

    int g();
};

//! \returns 1.
//! \throws Nothing.
inline int s::f() { return 1; }

/*! \returns 2. */
inline int s::g() { return 2; }
)");
}

TEST_CASE("plan_rewrite - an ordinary comment and a Doxygen comment stay with the declaration") {
    CHECK(converted(R"(
struct s {
    // Draft-form.
    int f() { return 1; }
    /// Doxygen.
    int g() { return 2; }
};
)",
                    kMoveComments) == R"(
struct s {
    // Draft-form.
    int f();
    /// Doxygen.
    int g();
};

inline int s::f() { return 1; }

inline int s::g() { return 2; }
)");
}

TEST_CASE("plan_rewrite - a docblock travels from its first markup line, and what is above that stays") {
    CHECK(converted(R"(
struct s {
    /// Doxygen, for the declaration.
    //! \returns 1.
    int f() { return 1; }
};
)",
                    kMoveComments) == R"(
struct s {
    /// Doxygen, for the declaration.
    int f();
};

//! \returns 1.
inline int s::f() { return 1; }
)");
}

TEST_CASE("plan_rewrite - a docblock with anything but blank space before the declaration stays") {
    CHECK(converted(R"(
struct s {
  private:
    //! \returns 1.
  public:
    int f() { return 1; }
};
)",
                    kMoveComments) == R"(
struct s {
  private:
    //! \returns 1.
  public:
    int f();
};

inline int s::f() { return 1; }
)");
}

// ----- sections -----------------------------------------------------------

TEST_CASE("plan_rewrite - a `\\ref` group with no section gets one written, titled from the group") {
    const std::string_view source = R"(
struct s {
    // \ref{s.observers}, observers
    int f() { return 1; }
    int g() { return 2; }
    // \ref{s.modifiers}, modifiers
    void h() {}
};
)";
    CHECK(converted(source, kMoveComments) == R"(
struct s {
    // \ref{s.observers}, observers
    int f();
    int g();
    // \ref{s.modifiers}, modifiers
    void h();
};

// \rSec3[s.observers]{Observers}

inline int s::f() { return 1; }

inline int s::g() { return 2; }

// \rSec3[s.modifiers]{Modifiers}

inline void s::h() {}
)");
    // The depth of a section written where there is none to copy is the option's.
    CHECK(written(source, {split_inline::Comments::Move, 2}).starts_with("\n\n// \\rSec2[s.observers]{Observers}"));
}

TEST_CASE("plan_rewrite - a member above the first `\\ref` group follows the class, before any section") {
    CHECK(written(R"(
struct s {
    int ungrouped() { return 0; }
    // \ref{s.observers}, observers
    int f() { return 1; }
};
)",
                  kMoveComments) == "\n\ninline int s::ungrouped() { return 0; }"
                                    "\n\n// \\rSec3[s.observers]{Observers}"
                                    "\n\ninline int s::f() { return 1; }");
}

TEST_CASE("plan_rewrite - a group is read from the member's own class body") {
    // `inner`'s body holds no `\ref`, so its member has no group: the one
    // above `inner` is `outer`'s.
    CHECK(written(R"(
struct outer {
    // \ref{outer.observers}, observers
    struct inner {
        int nested() { return 1; }
    };
    int own() { return 2; }
};
)",
                  kMoveComments) == "\n\ninline int outer::inner::nested() { return 1; }"
                                    "\n\n// \\rSec3[outer.observers]{Observers}"
                                    "\n\ninline int outer::own() { return 2; }");
}

TEST_CASE("plan_rewrite - a definition goes to the end of its group's existing section") {
    CHECK(converted(R"(
namespace n {
struct s {
    // \ref{s.observers}, observers
    int f() { return 1; }
    // \ref{s.modifiers}, modifiers
    void g() {}
};

// \rSec2[s.observers]{Observers}

// \rSec3[s.observers.detail]{A subsection, which does not end its parent}

// \rSec2[s.modifiers]{Modifiers}

} // namespace n
)",
                    kMoveComments) == R"(
namespace n {
struct s {
    // \ref{s.observers}, observers
    int f();
    // \ref{s.modifiers}, modifiers
    void g();
};

// \rSec2[s.observers]{Observers}

// \rSec3[s.observers.detail]{A subsection, which does not end its parent}

inline int s::f() { return 1; }

// \rSec2[s.modifiers]{Modifiers}

inline void s::g() {}

} // namespace n
)");
}

TEST_CASE("plan_rewrite - a section written beside existing ones takes their depth and goes after the last") {
    CHECK(converted(R"(
namespace n {
struct s {
    // \ref{s.observers}, observers
    int f() { return 1; }
    // \ref{s.modifiers}, modifiers
    void g() {}
};

// \rSec2[s.observers]{Observers}

} // namespace n
)",
                    kMoveComments) == R"(
namespace n {
struct s {
    // \ref{s.observers}, observers
    int f();
    // \ref{s.modifiers}, modifiers
    void g();
};

// \rSec2[s.observers]{Observers}

inline int s::f() { return 1; }

// \rSec2[s.modifiers]{Modifiers}

inline void s::g() {}

} // namespace n
)");
}

TEST_CASE("plan_rewrite - in a section a definition takes its place among the ones already there") {
    CHECK(converted(R"(
namespace n {
struct s {
    // \ref{s.observers}, observers
    int first() { return 1; }
    int second();
    int third() { return 3; }
};

// \rSec2[s.observers]{Observers}

//! \returns 2.
inline int s::second() { return 2; }

} // namespace n
)",
                    kMoveComments) == R"(
namespace n {
struct s {
    // \ref{s.observers}, observers
    int first();
    int second();
    int third();
};

// \rSec2[s.observers]{Observers}

inline int s::first() { return 1; }

//! \returns 2.
inline int s::second() { return 2; }

inline int s::third() { return 3; }

} // namespace n
)");
}

// ----- formatting what was written ----------------------------------------

TEST_CASE("format_inserted - nothing inserted, nothing changes") {
    CHECK(split_inline::format_inserted("/nowhere/header.hpp", "int   x ;", {}) == "int   x ;");
}

TEST_CASE("format_inserted - no .clang-format above the header keeps the bytes") {
    CHECK(split_inline::format_inserted("/nowhere/header.hpp", "int   x ;", {{0, 9}}) == "int   x ;");
}
