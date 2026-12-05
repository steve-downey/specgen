// tests/split_inline/cases/later_sections/input.hpp               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The usual specgen layout (issue #495): each section after the closing brace
// of a namespace block, its definitions in a reopening of the namespace. A
// moved member joins the existing section, wherever in the file it is, never
// a second one after the class. `size()` lands between `front()` and `back()`,
// which are in two blocks of the section; `clear()` goes at the end of the
// last block of its section; `swap()`'s section has no block of the
// namespace, so it gets one of its own.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_LATER_SECTIONS_INPUT_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_LATER_SECTIONS_INPUT_HPP

namespace demo {

//! \remarks A buffer.
class buffer {
  public:
    // \ref{buffer.access}, element access
    int& front();
    //! \returns The number of elements.
    int  size() const { return count_; }
    int& back();

    // \ref{buffer.mod}, modifiers
    void reset();
    //! \effects Sets the size to zero.
    void clear() { count_ = 0; }

    // \ref{buffer.swap}, swap
    //! \effects Exchanges the sizes.
    void swap(buffer& other) noexcept { count_ = other.count_; }

  private:
    int count_ = 0;
};

} // namespace demo

// \rSec3[buffer.access]{Element access}

namespace demo {
//! \returns A reference to the first element.
int& buffer::front() { return count_; }
} // namespace demo

namespace demo {
//! \returns A reference to the last element.
int& buffer::back() { return count_; }
} // namespace demo

// \rSec3[buffer.mod]{Modifiers}

namespace demo {
//! \effects Resets the buffer.
void buffer::reset() { count_ = 0; }
} // namespace demo

// \rSec3[buffer.swap]{Swap}

#endif // BEMAN_SPECGEN_SPLIT_INLINE_LATER_SECTIONS_INPUT_HPP
