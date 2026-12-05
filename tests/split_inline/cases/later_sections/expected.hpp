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
    int  size() const;
    int& back();

    // \ref{buffer.mod}, modifiers
    void reset();
    void clear();

    // \ref{buffer.swap}, swap
    void swap(buffer& other) noexcept;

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
//! \returns The number of elements.
inline int buffer::size() const { return count_; }

//! \returns A reference to the last element.
int& buffer::back() { return count_; }
} // namespace demo

// \rSec3[buffer.mod]{Modifiers}

namespace demo {
//! \effects Resets the buffer.
void buffer::reset() { count_ = 0; }

//! \effects Sets the size to zero.
inline void buffer::clear() { count_ = 0; }
} // namespace demo

// \rSec3[buffer.swap]{Swap}

namespace demo {
//! \effects Exchanges the sizes.
inline void buffer::swap(buffer& other) noexcept { count_ = other.count_; }
} // namespace demo

#endif // BEMAN_SPECGEN_SPLIT_INLINE_LATER_SECTIONS_INPUT_HPP
