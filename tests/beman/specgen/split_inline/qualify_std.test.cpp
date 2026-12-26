// tests/beman/specgen/split_inline/qualify_std.test.cpp  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/qualify_std.hpp>
#include <beman/specgen/split_inline/qualify_std.hpp> // Re-inclusion verification

#include <beman/specgen/frontend/parse_header.hpp>
#include <beman/specgen/split_inline/command.hpp>
#include <beman/specgen/split_inline/edits.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

struct Result {
    std::string             text;
    split_inline::Qualified found;
};

// Parsed as the commands parse a header they have rewritten, which finds
// Clang's own headers.
Result qualified(std::string_view source) {
    const beman::specgen::frontend::ParsedHeader parsed =
        split_inline::parse_rewritten("qualify_std.test", "snippet.hpp", {}, source);
    REQUIRE(parsed.ast != nullptr);
    REQUIRE_FALSE(parsed.had_error);
    split_inline::Qualified found = split_inline::qualify_std(*parsed.ast);
    return {split_inline::apply_edits(source, found.edits), std::move(found)};
}

} // namespace

// A unit test's snippet includes nothing, as it has no resource directory to
// find Clang's own headers in; what it uses of `std` it declares, and the
// table of the library knows the names by where they are declared.
constexpr std::string_view kStd = R"(namespace std {
struct nullopt_t {};
struct in_place_t {};
template <class T> class initializer_list { const T* first; decltype(sizeof 0) size; };
template <class T> using remove_cv_t = T;
template <class T> constexpr bool is_nothrow_move_assignable_v = true;
[[noreturn]] void unreachable();
template <class From, class To> concept convertible_to = true;
namespace ranges {
template <class T> concept range = true;
template <class R> using range_value_t = int;
}
}
)";

TEST_CASE("qualify_std - a name that resolved into std, written bare, is written std::") {
    constexpr std::string_view body = R"(namespace n { using namespace std;
template <class T>
class optional {
  public:
    using value_type = T;
    constexpr optional(nullopt_t) noexcept;
    template <class U>
    constexpr explicit optional(in_place_t, initializer_list<U>, optional<U>&&);
    template <class U = remove_cv_t<T>>
    constexpr optional& operator=(U&&) noexcept(is_nothrow_move_assignable_v<T>);
    constexpr void take(std::nullopt_t, value_type);
};
template <class T>
constexpr void optional<T>::take(std::nullopt_t, value_type) { std::unreachable(); }
}
)";
    const Result               r    = qualified(std::string(kStd) + std::string(body));
    CHECK(r.text == std::string(kStd) + R"(namespace n { using namespace std;
template <class T>
class optional {
  public:
    using value_type = T;
    constexpr optional(std::nullopt_t) noexcept;
    template <class U>
    constexpr explicit optional(std::in_place_t, std::initializer_list<U>, optional<U>&&);
    template <class U = std::remove_cv_t<T>>
    constexpr optional& operator=(U&&) noexcept(std::is_nothrow_move_assignable_v<T>);
    constexpr void take(std::nullopt_t, value_type);
};
template <class T>
constexpr void optional<T>::take(std::nullopt_t, value_type) { std::unreachable(); }
}
)");
    // The class's own name is the class; and a name already qualified counts
    // for its header.
    CHECK(r.found.headers ==
          std::vector<std::string>{"<initializer_list>", "<optional>", "<type_traits>", "<utility>"});
    CHECK(r.found.unknown.empty());
}

TEST_CASE("qualify_std - a qualifier that opens with a namespace of std gets std:: before it, and a concept is a "
          "name") {
    const Result r = qualified(std::string(kStd) + R"(namespace n { using namespace std;
template <class T>
struct c {
    template <convertible_to<T> U>
    void f(U&&);
    template <ranges::range R>
    void g(R&&, ranges::range_value_t<R>);
};
}
)");
    CHECK(r.text.contains("template <std::convertible_to<T> U>"));
    CHECK(r.text.contains("template <std::ranges::range R>"));
    CHECK(r.text.contains("void g(R&&, std::ranges::range_value_t<R>);"));
    CHECK(std::ranges::contains(r.found.headers, std::string("<concepts>")));
    CHECK(std::ranges::contains(r.found.headers, std::string("<ranges>")));
}

TEST_CASE("qualify_std - a name of std the table of the library lacks is qualified, and said") {
    const Result r = qualified(R"(namespace std { struct not_a_library_name {}; }
namespace n { using namespace std;
void f(not_a_library_name);
}
)");
    CHECK(r.text.contains("void f(std::not_a_library_name);"));
    CHECK(r.found.headers.empty());
    CHECK(r.found.unknown == std::vector<std::string>{"std::not_a_library_name"});
}

TEST_CASE("qualify_std - a header with nothing of std's is left as it is") {
    const Result r = qualified(R"(namespace n {
struct c {
    int f(c&);
};
}
)");
    CHECK(r.found.edits.empty());
    CHECK(r.found.headers.empty());
}

TEST_CASE("headers_naming - the headers of every name a text spells, more than it uses") {
    const std::vector<std::string> headers = split_inline::headers_naming(
        "constexpr optional(nullopt_t); void f(initializer_list<U>, ranges::subrange<I>);");
    CHECK(std::ranges::contains(headers, std::string("<optional>")));
    CHECK(std::ranges::contains(headers, std::string("<initializer_list>")));
    CHECK(std::ranges::contains(headers, std::string("<ranges>")));
    CHECK(split_inline::headers_naming("class c { int f(); };").empty());
}

TEST_CASE("qualify_std - a name of a header the classes written stand in place of is left as it is written") {
    constexpr std::string_view                   source = R"(namespace std {
struct in_place_t {};
struct unexpect_t { explicit unexpect_t() = default; };
inline constexpr unexpect_t unexpect{};
template <class E> class unexpected {};
}
namespace n { using namespace std;
template <class T, class E>
struct expected {
    expected(in_place_t, const unexpected<E>&);
    expected(unexpect_t, const unexpect_t& = unexpect);
};
}
)";
    const beman::specgen::frontend::ParsedHeader parsed =
        split_inline::parse_rewritten("qualify_std.test", "snippet.hpp", {}, source);
    REQUIRE(parsed.ast != nullptr);
    REQUIRE_FALSE(parsed.had_error);
    const split_inline::Qualified found = split_inline::qualify_std(*parsed.ast, {"<expected>"});
    CHECK(split_inline::apply_edits(source, found.edits).contains("expected(std::in_place_t, const unexpected<E>&);"));
    // A tag stays the library's, and so does its header.
    CHECK(split_inline::apply_edits(source, found.edits)
              .contains("expected(std::unexpect_t, const std::unexpect_t& = std::unexpect);"));
    CHECK(found.headers == std::vector<std::string>{"<expected>", "<utility>"});
    CHECK(found.bare == std::vector<split_inline::Bare>{{"unexpected", "<expected>"}});
}
