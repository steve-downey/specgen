// tests/corpus/spec_census_namespace.hpp                            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A census of namespace-scope declarations (issue #484), the companion of
// spec_census_members.hpp: one of every kind of declaration a namespace can
// hold, in a header synopsis, with each function a program can name from
// another translation unit described. Like its companion it tests no
// feature; it is the kinds no feature has needed yet.
//
// The explicit specialization of a function template and the functions with
// a linkage specification were not specified at all until issue #493; a
// function in a braced `extern "C"` block is written without its linkage.
//
// A macro is in the synopsis when a `//! \specified` docblock marks it, and
// written outside `namespace std`, in source order (issue #494);
// CENSUS_NOTHING is the header's own helper and stays out.
//
// Self-contained (no #includes), so it parses standalone under -std=c++2c.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_NAMESPACE_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_NAMESPACE_HPP

// \rSec2[census.syn]{Header `<census>` synopsis}

//! \specified
#define CENSUS_VERSION 202611L
//! \specified
#define CENSUS_WRAP(x) (x)
#define CENSUS_NOTHING

namespace census {
// \ref{census.types}, types
class forward;
struct empty {};
struct final_class final {};
union storage {
    int   i;
    float f;
};
enum unscoped { zero, one };
enum class opaque : int;
enum class scoped { red, green };
using alias = int;
template <class T>
using alias_template = T*;
typedef int legacy;
template <class T>
class class_template;
template <class T>
concept any = true;
template <class T>
concept pointer_like = requires(T t) { *t; };

// \ref{census.fns}, functions
void function();
void overloaded(int);
void overloaded(double);
template <class T>
void function_template(T);
template <>
void function_template<int>(int);
template <class T>
    requires any<T>
void constrained(T);
template <any T>
void              constrained_parameter(T);
void              abbreviated(any auto);
void              deleted()             = delete;
void              deleted_with_reason() = delete ("a reason");
[[nodiscard]] int attributed();
[[noreturn]] void no_return();
void              variadic(int, ...);
void              defaulted_argument(int n = 3);
auto              deduced();
auto              trailing() -> int;
void              no_throw() noexcept;
static void       internal();
extern "C" void   c_linkage();
extern "C" {
void c_block_function();
}
constexpr int constexpr_function();
consteval int immediate();
bool          operator==(const empty&, const empty&);
bool          operator<(const empty&, const empty&);
int           operator""_census(unsigned long long);
template <class T>
class_template(T) -> class_template<T>;

// \ref{census.vars}, variables
extern int              external_variable;
inline int              inline_variable    = 1;
constexpr int           constant           = 2;
inline constexpr int    inline_constant    = 3;
constinit inline int    constinit_variable = 0;
inline thread_local int thread_variable    = 0;
static int              internal_variable  = 0;
inline int              array_variable[3]  = {1, 2, 3};
inline int*             pointer_variable   = nullptr;
inline const auto       lambda             = [](int x) { return x; };
template <class T>
constexpr bool variable_template = false;
template <class T>
constexpr bool variable_template<T*> = true;
template <>
inline constexpr bool variable_template<int> = true;

// \ref{census.nested}, namespaces
//! \specified
namespace nested {
void in_nested();
//! \specified
namespace deeper {
void in_deeper();
}
} // namespace nested
inline namespace v1 {
void in_inline();
}
namespace {
void in_anonymous();
}
namespace shorthand = nested;
using nested::in_nested;
using namespace nested::deeper;
using enum scoped;

// assertions, an empty declaration, and explicit instantiation
static_assert(sizeof(int) >= 2);
static_assert(sizeof(int) >= 2, "with a message");
;
CENSUS_NOTHING;
} // namespace census

//! \specified
#define CENSUS_ADD(first_operand, second_operand) \
    ((first_operand) + (second_operand) + (first_operand) * (second_operand) - (second_operand) / (first_operand))

/// END [census.syn]

// \rSec2[census.types]{Types}

namespace census {
//! \remarks A class template.
template <class T>
class class_template {
  public:
    class_template(T);
};

//! \remarks Its partial specialization for pointers.
template <class T>
class class_template<T*> {
  public:
    class_template(T*);
};

//! \remarks Its explicit specialization for `int`.
template <>
class class_template<int> {
  public:
    class_template(int);
};

extern template class class_template<long>;
template class class_template<short>;

//! \effects Constructs.
template <class T>
class_template<T>::class_template(T) {}

//! \effects Constructs.
template <class T>
class_template<T*>::class_template(T*) {}

//! \effects Constructs.
inline class_template<int>::class_template(int) {}
} // namespace census

// \rSec2[census.fns]{Functions}

namespace census {
//! \effects None.
inline void function() {}

//! \effects None.
inline void overloaded(int) {}

//! \effects None.
inline void overloaded(double) {}

//! \effects None.
template <class T>
void function_template(T) {}

//! \effects None, for `int`.
template <>
inline void function_template<int>(int) {}

//! \effects None.
template <class T>
    requires any<T>
void constrained(T) {}

//! \effects None.
template <census::any T>
void constrained_parameter(T) {}

//! \effects None.
inline void abbreviated(any auto) {}

//! \returns Zero.
inline int attributed() { return 0; }

//! \effects Does not return.
inline void no_return() {
    while (true) {
    }
}

//! \effects None.
inline void variadic(int, ...) {}

//! \effects None.
inline void defaulted_argument(int) {}

//! \returns Zero.
inline auto deduced() { return 0; }

//! \returns Zero.
inline auto trailing() -> int { return 0; }

//! \effects None.
inline void no_throw() noexcept {}

// Internal linkage: not specified, so not described (issue #494).
static void internal() {}

//! \effects None.
extern "C" inline void c_linkage() {}

//! \effects None.
extern "C" inline void c_block_function() {}

//! \returns Zero.
constexpr int constexpr_function() { return 0; }

//! \returns Zero.
consteval int immediate() { return 0; }

//! \returns `true`.
inline bool operator==(const empty&, const empty&) { return true; }

//! \returns `false`.
inline bool operator<(const empty&, const empty&) { return false; }

//! \returns Zero.
inline int operator""_census(unsigned long long) { return 0; }
} // namespace census

// \rSec2[census.vars]{Variables}

namespace census {
inline int external_variable = 0;
} // namespace census

// \rSec2[census.nested]{Namespaces}

namespace census {
namespace nested {
//! \effects None.
inline void in_nested() {}
namespace deeper {
//! \effects None.
inline void in_deeper() {}
} // namespace deeper
} // namespace nested

inline namespace v1 {
//! \effects None.
inline void in_inline() {}
} // namespace v1

namespace {
// Internal linkage: not specified, so not described (issue #494).
void in_anonymous() {}
} // namespace
} // namespace census

#endif // BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_NAMESPACE_HPP
