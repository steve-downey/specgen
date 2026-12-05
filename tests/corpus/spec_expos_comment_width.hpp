// tests/corpus/spec_expos_comment_width.hpp                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// `// exposition only` is never split (issue #481). A declaration is laid out
// without it, and it goes where the draft puts it: after the `;` when it fits
// there, aligned with the comments of the lines next to it; on the line
// ending in `=` when the definition breaks there, the draft's usual form; else
// on a line of its own after the declaration, right-aligned to the limit.
//
// Self-contained (no #includes), so it parses standalone under -std=c++2c.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_EXPOS_COMMENT_WIDTH_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_EXPOS_COMMENT_WIDTH_HPP

namespace demo {

// \rSec2[width.helpers]{Exposition-only helpers}

template <class... Ts>
using first_of_t = int;

template <class... Ts>
constexpr bool all_of_v = true;

//! \expos
template <class HANDLER, class VALUE, class GRADE, class... HANDLED>
using recover_return_t = first_of_t<VALUE, first_of_t<HANDLER, VALUE, GRADE, HANDLED...>, GRADE, HANDLED...>;

//! \expos
template <class TARGET, class HANDLER, class... ERRORS>
constexpr bool collapse_nothrow_v = all_of_v<first_of_t<TARGET, HANDLER, ERRORS...>, TARGET, HANDLER> && true;

// \rSec2[width.holder]{Class `holder`}

//! \remarks A holder.
class holder {
  public:
    // \ref{width.holder}, observers
    //! \returns `0`.
    int get() const { return 0; }

  private:
    //! \expos
    int value_ = 0;
    //! \expos
    bool engaged_ = false;
    //! \expos
    int a_member_name_long_enough_that_its_exposition_only_comment_cannot_follow_its_semicolon;
};

} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_EXPOS_COMMENT_WIDTH_HPP
