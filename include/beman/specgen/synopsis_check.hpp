// include/beman/specgen/synopsis_check.hpp                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — a synopsis that agrees with the code (docs/plans/draft-import.md,
// part 4).
//
// A `\verbatim-synopsis`, or a synopsis inherited from the draft, is text, and
// nothing ties it to the declarations it stands for. The front end keeps the
// synopsis the code itself generates (`Synopsis::declared`) beside it, and this
// pairs the two member declarations by name and then by how alike they read,
// and compares what a paper changes without touching a word of wording:
// `constexpr`, `explicit`, `noexcept`, `static`, `friend`, `= default` and
// `= delete`. Clang-free, like `diff`: it reads text, as the differ does.
#ifndef BEMAN_SPECGEN_SYNOPSIS_CHECK_HPP
#define BEMAN_SPECGEN_SYNOPSIS_CHECK_HPP

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/ir.hpp>

#include <span>
#include <string>
#include <vector>

namespace beman::specgen::synopsis_check {

struct Finding {
    std::string
        declaration; // the synopsis's declaration as written, on one line; the code's when the synopsis lacks it
    std::string message;
    // A Note when the synopsis declares what neither the class nor, when they
    // are given, its bases declare. A Warning for every other disagreement,
    // including a class member the synopsis leaves out.
    Severity severity = Severity::Warning;
};

// Where the synopsis and the declarations disagree: a paired declaration whose
// specifiers differ, and a declaration only one side has. Empty when they agree.
//
// `bases` are the member functions the class has from its base classes, one
// entry per class they may come from (`Synopsis::declared_bases`). A synopsis
// declaration the class does not make is compared with the declaration of the
// same name in each of them that has one, and is a note only when none does.
//
// `with_private`, when given, is `declared` with the class's private members
// in it too: a declaration the synopsis has in a private part is compared with
// the one there. A private member the synopsis does not declare stays unsaid.
std::vector<Finding> compare(const ir::CodeText&              synopsis,
                             const ir::CodeText&              declared,
                             const std::vector<ir::CodeText>& bases        = {},
                             const ir::CodeText*              with_private = nullptr);

// One member function declaration of a synopsis: its name as the check reads
// it (`pair`, `~pair`, `operator=`), the declaration on one line as a finding
// names it, and where its statement starts and ends in the synopsis's text.
struct Member {
    std::string name;
    std::string shown;
    std::size_t begin = 0;
    std::size_t end   = 0;

    friend bool operator==(const Member&, const Member&) = default;
};

// The member function declarations of two synopses, and which of the first is
// which of the second: by name, and among declarations of one name the pairs
// that read most alike first, as `compare` pairs them. The pairs are indices
// into the two lists, in the first one's order.
struct MemberPairs {
    std::vector<Member>                              synopsis;
    std::vector<Member>                              declared;
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
};
MemberPairs pair_members(const ir::CodeText& synopsis, const ir::CodeText& declared);

struct Patched {
    ir::CodeText         code;
    std::vector<Finding> unpatched; // what remains, which `compare` of the result reports too
};

// The declarations a class does not make are made elsewhere: a member it has
// from a base class is declared by its item, or by nothing. These are the
// signatures of the items around a synopsis, a level per enclosing section,
// nearest first, each level holding every item under that section.
using Elsewhere = std::vector<std::vector<ir::CodeText>>;

// The levels for a synopsis, given the node lists that enclose it: the
// document's own first, the one that holds the synopsis last. A synopsis in a
// section looks as far as its top-level section; one outside every section has
// the whole document.
Elsewhere declared_elsewhere(std::span<const std::vector<ir::Node>* const> enclosing);

// `synopsis` with the specifiers of each paired declaration written as
// `declared` has them, so the draft's layout, placeholders and comments stay
// and only what the paper changed is different. `constexpr`, `explicit` and
// `noexcept` are written; the rest are reported in `unpatched`, as is a
// declaration only one side has.
//
// A declaration of the synopsis that `declared` has no pair for takes the
// three from the item of `elsewhere` that declares the same name, at the
// nearest level that has one.
Patched patch(const ir::CodeText& synopsis, const ir::CodeText& declared, const Elsewhere& elsewhere = {});

// Where a declaration the synopsis has and `declared` does not disagrees with
// the item that declares it, on the specifiers a patch writes. A synopsis line
// and the item for the same member are two declarations of it in one document.
std::vector<Finding>
compare_elsewhere(const ir::CodeText& synopsis, const ir::CodeText& declared, const Elsewhere& elsewhere);

} // namespace beman::specgen::synopsis_check

#endif // BEMAN_SPECGEN_SYNOPSIS_CHECK_HPP
