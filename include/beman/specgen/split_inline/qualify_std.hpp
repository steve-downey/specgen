// include/beman/specgen/split_inline/qualify_std.hpp      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header new` -- the pass that writes `std::` on the names of the
// standard library a header uses without it (docs/plans/spectidy-specread.md,
// part 5). The draft writes its synopses inside `namespace std`, and so
// names `nullopt_t` and `initializer_list` bare; a header in another
// namespace must qualify them. Which names those are is Clang's lookup and
// not a list: the header is parsed with a `using namespace std;` that makes
// them resolve, and every name of the main file that resolved into `std`
// and is written without a qualifier gets one. A name written with a
// qualifier that opens with a namespace of `std` (`ranges::range`) gets
// `std::` before that.
//
// It also says which standard headers declare the names the header uses,
// qualified or not, as Clang's table of the library has them.
//
// A header that writes a class of the library's writes it in place of that
// class's standard header, and what else that header declares is not the
// library's to this one: with `std::expected` written here, `unexpected` is
// the author's to declare. A name of a header in `own` is left as it is
// written, its header is not counted, and it is said. A tag of the
// library's is the exception, a class with nothing in it or an object of
// one (`nullopt_t`, `nullopt`, `unexpect`): the header's class is called
// with the library's tags, so they stay the library's.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_QUALIFY_STD_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_QUALIFY_STD_HPP

#include <beman/specgen/split_inline/rewrite.hpp>

#include <clang/Frontend/ASTUnit.h>

#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// A name left as it is written, and the standard header that declares it.
struct Bare {
    std::string name;   // `unexpected`
    std::string header; // `<expected>`

    friend bool operator==(const Bare&, const Bare&)  = default;
    friend auto operator<=>(const Bare&, const Bare&) = default;
};

struct Qualified {
    std::vector<Edit>        edits;   // an insertion of `std::` each, sorted
    std::vector<std::string> headers; // `<optional>`, sorted, each once
    std::vector<std::string> unknown; // names of `std` the table has no header for
    std::vector<Bare>        bare;    // names of a header in `own`, left as written
};

// Over the main file of `ast`.
Qualified qualify_std(clang::ASTUnit& ast, const std::vector<std::string>& own = {});

// The standard headers that declare a name `text` spells, as an identifier
// anywhere in it: more than the text uses, and enough for it to parse.
std::vector<std::string> headers_naming(std::string_view text);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_QUALIFY_STD_HPP
