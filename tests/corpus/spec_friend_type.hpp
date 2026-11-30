// tests/corpus/spec_friend_type.hpp                                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A friend declaration that names a type and not a function (issue #480). A
// FriendDecl holds a declaration or a type, never both, and a friend that
// names a type has no declaration to ask about: the test for a redeclared
// friend function (issue #441) asked anyway and crashed on the null it got,
// on any documented class with a `friend class X;` in it.
//
// Every form is here, in a class and in a class template:
//
//   friend class helper;        an elaborated type specifier, the common form
//   friend builder;             a simple type specifier
//   friend T;                   a template parameter
//   template <class U>
//   friend class cache;         a class template, which is a declaration
//
// Each stays in its class's synopsis as written, and `\omit` removes one like
// any other member. `swap`, a hidden friend function, is the control: it is
// specified from its friend declaration as before.
//
// Self-contained (no #includes), so it parses standalone under -std=c++2c.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_FRIEND_TYPE_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_FRIEND_TYPE_HPP

// \rSec2[demo.syn]{Header `<demo>` synopsis}

namespace demo {
class helper;
class builder;
template <class U>
class cache;

// \ref{demo.thing}, thing

//! \at demo.thing
//! \remarks A thing.
class thing {
    friend class helper;
    friend builder;
    template <class U>
    friend class cache;
    //! \omit
    friend class hidden_helper;

  public:
    // \ref{demo.thing}, construction
    thing() noexcept;

    // \ref{demo.thing}, swap
    //! \effects Exchanges nothing.
    friend void swap(thing&, thing&) noexcept {}
};

// \ref{demo.box}, box

//! \at demo.box
//! \remarks A box.
template <class T>
class box {
    template <class U>
    friend class box;
    friend T;
    friend class helper;

  public:
    // \ref{demo.box}, construction
    box() noexcept;
};
} // namespace demo

/// END [demo.syn]

// \rSec2[demo.thing]{Things}

namespace demo {
//! \effects Constructs a default thing.
inline thing::thing() noexcept = default;
} // namespace demo

// \rSec2[demo.box]{Boxes}

namespace demo {
//! \effects Constructs a default box.
template <class T>
box<T>::box() noexcept = default;
} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_FRIEND_TYPE_HPP
