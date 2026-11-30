// tests/corpus/spec_census_members.hpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A census of class members (issue #484): one of every kind of declaration a
// class can hold, each described where the validator asks for a description.
// It tests no feature. It is here so that a kind of member no feature has
// needed yet is still one the tool has seen: a friend naming a type was not,
// and crashed every release for three days (issue #480).
//
// What is asked of it is small. specgen and split_inline run over it and do
// not die, the wording validates, and the golden pins what each kind renders
// as today. A change to how some kind renders moves this golden as well as the
// feature's own, which is the point.
//
// To add a kind, add the member in its group in the class and, if it is a
// function, its definition with a description in the matching section below.
//
// Known to be wrong today, and pinned as it is:
//   - `befriended` is declared at namespace scope and befriended by the class
//     template; the two are not recognized as one function, so the friend is
//     omitted by hand (issue #489).
//   - the empty declaration is kept as a line holding `;` (issue #494).
//   - split_inline --move-comments writes a second `census.members.fns`
//     section for the two functions defined in the class (issue #495).
//
// Self-contained (no #includes), so it parses standalone under -std=c++2c.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_MEMBERS_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_MEMBERS_HPP

// \rSec2[census.syn]{Header `<census>` synopsis}

namespace census {
class helper;
template <class U>
class cache;
enum class color { red, green };

// \ref{census.base}, a base class
struct base;

// \ref{census.members}, every kind of member
template <class T>
class members;

// \ref{census.guides}, deduction guides
template <class U>
members(U&&) -> members<U>;
members(int) -> members<int>;

// \ref{census.friends}, a befriended function
void befriended(members<int>&);
} // namespace census

/// END [census.syn]

// \rSec2[census.base]{Class `base`}

namespace census {
//! \remarks A base class.
struct base {
    base() = default;
    explicit base(int);
    void inherited();
    int  shared = 0;
};

//! \effects Constructs a base.
inline base::base(int) {}

//! \effects None.
inline void base::inherited() {}
} // namespace census

// \rSec2[census.members]{Class template `members`}

namespace census {
//! \remarks One of every kind of member.
template <class T>
class members : public base {
  public:
    // \ref{census.members.types}, types
    using value_type = T;
    template <class U>
    using rebind = members<U>;
    typedef int legacy_type;
    class nested;
    class defined_nested {
      public:
        int inner;
    };
    struct tag {};
    enum unscoped { first, second };
    enum class scoped : unsigned char { one, two };
    union choice {
        int   i;
        float f;
    };

    // using-declarations
    using base::base;
    using base::inherited;
    using base::shared;
    using enum color;

    // assertions and an empty declaration
    static_assert(sizeof(int) >= 2);
    static_assert(sizeof(T*) >= 2, "pointers have a size");
    ;

    // \ref{census.friends}, friends
    friend class helper;
    friend T;
    template <class U>
    friend class cache;
    // Declared at namespace scope too. In a class template the two are not
    // yet recognized as one function (issue #489), so this one is omitted by
    // hand.
    //! \omit
    friend void befriended(members<int>&);
    //! \omit
    template <class U>
    friend void befriended_template(members&, U);
    friend bool operator==(const members&, const members&) = default;
    //! \effects Does nothing to `m`.
    friend void hidden(members& m) {}
    //! \effects Does nothing to `m` with `u`.
    template <class U>
    friend void hidden_template(members& m, U u) {}

    // \ref{census.members.cons}, construction, assignment and destruction
    members();
    members(const members&)     = default;
    members(members&&) noexcept = delete;
    explicit members(int);
    template <class U>
    explicit(false) members(U&&);
    members& operator=(const members&) = default;
    members& operator=(members&&)      = delete ("no moving");
    members& operator=(int);
    virtual ~members();

    // \ref{census.members.ops}, conversions and operators
    explicit operator bool() const noexcept;
             operator int() const;
    T&       operator[](int);
    T&       operator()(int, int) const;
    auto     operator<=>(const members&) const = default;
    members& operator++();
    members  operator++(int);
    void*    operator new(decltype(sizeof(0)), void* where) noexcept;
    void     operator delete(void*);

    // \ref{census.members.fns}, member functions
    void              plain();
    void              constant() const;
    void              lvalue() &;
    void              rvalue() &&;
    void              no_throw() noexcept;
    void              conditionally_no_throw() noexcept(sizeof(T) > 1);
    void              explicit_object(this members& self);
    auto              trailing() -> int;
    static int        static_function();
    virtual void      virtual_function();
    virtual void      pure() = 0;
    virtual void      final_function() final;
    [[nodiscard]] int attributed() const;
    void              defaulted_argument(int n = 3);
    void              variadic(int, ...);
    constexpr int constexpr_function() const;
    consteval int consteval_function() const;
    template <class U>
    void member_template(U);
    template <class U>
        requires true
    void constrained_template(U);
    void trailing_requires()
        requires true;
    template <class... Us>
    void pack(Us...);
    void abbreviated(auto);

    // \ref{census.members.data}, data members
    int         field;
    int         initialized = 1;
    mutable int mutable_field;
    const int   const_field = 0;
    int         bits : 3;
    int : 2;
    T*  pointer;
    int array[4];
    int members::*       pointer_to_member;
    static int           static_field;
    static const int     static_const     = 3;
    inline static int    inline_static    = 4;
    static constexpr int constexpr_static = 5;
    template <class U>
    static constexpr bool     variable_template = true;
    [[no_unique_address]] tag empty;
    union {
        int   anonymous_int;
        float anonymous_float;
    };
    struct {
        int anonymous_struct_field;
    } named_anonymous;

  protected:
    void protected_function();
    int  protected_field;

  private:
    void private_function();
    int  private_field;

  public:
    void public_again();
};

// \rSec3[census.members.fns]{Member functions}

//! \returns Zero.
template <class T>
constexpr int members<T>::constexpr_function() const {
    return 0;
}

//! \returns Zero.
template <class T>
consteval int members<T>::consteval_function() const {
    return 0;
}
} // namespace census

// \rSec3[census.members.types]{Types}

namespace census {
//! \remarks A nested class defined outside its class.
template <class T>
class members<T>::nested {
  public:
    void member_of_nested();
};

//! \effects None.
template <class T>
void members<T>::nested::member_of_nested() {}
} // namespace census

// \rSec3[census.members.cons]{Construction, assignment and destruction}

namespace census {
//! \effects Constructs.
template <class T>
members<T>::members() {}

//! \effects Constructs from an `int`.
template <class T>
members<T>::members(int) {}

//! \effects Constructs from anything.
template <class T>
template <class U>
members<T>::members(U&&) {}

//! \effects Assigns nothing.
//! \returns `*this`.
template <class T>
members<T>& members<T>::operator=(int) {
    return *this;
}

//! \effects Destroys.
template <class T>
members<T>::~members() {}
} // namespace census

// \rSec3[census.members.ops]{Conversions and operators}

namespace census {
//! \returns `true`.
template <class T>
members<T>::operator bool() const noexcept {
    return true;
}

//! \returns Zero.
template <class T>
members<T>::operator int() const {
    return 0;
}

//! \returns `*pointer`.
template <class T>
T& members<T>::operator[](int) {
    return *pointer;
}

//! \returns `*pointer`.
template <class T>
T& members<T>::operator()(int, int) const {
    return *pointer;
}

//! \effects None.
//! \returns `*this`.
template <class T>
members<T>& members<T>::operator++() {
    return *this;
}

//! \returns A copy of `*this`.
template <class T>
members<T> members<T>::operator++(int) {
    return *this;
}

//! \returns `where`.
template <class T>
void* members<T>::operator new(decltype(sizeof(0)), void* where) noexcept {
    return where;
}

//! \effects None.
template <class T>
void members<T>::operator delete(void*) {}
} // namespace census

// \rSec3[census.members.fns]{Member functions}

namespace census {
//! \effects None.
template <class T>
void members<T>::plain() {}

//! \effects None.
template <class T>
void members<T>::constant() const {}

//! \effects None.
template <class T>
void members<T>::lvalue() & {}

//! \effects None.
template <class T>
void members<T>::rvalue() && {}

//! \effects None.
template <class T>
void members<T>::no_throw() noexcept {}

//! \effects None.
template <class T>
void members<T>::conditionally_no_throw() noexcept(sizeof(T) > 1) {}

//! \effects None.
template <class T>
void members<T>::explicit_object(this members& self) {}

//! \returns Zero.
template <class T>
auto members<T>::trailing() -> int {
    return 0;
}

//! \returns Zero.
template <class T>
int members<T>::static_function() {
    return 0;
}

//! \effects None.
template <class T>
void members<T>::virtual_function() {}

//! \effects None.
template <class T>
void members<T>::pure() {}

//! \effects None.
template <class T>
void members<T>::final_function() {}

//! \returns Zero.
template <class T>
int members<T>::attributed() const {
    return 0;
}

//! \effects None.
template <class T>
void members<T>::defaulted_argument(int) {}

//! \effects None.
template <class T>
void members<T>::variadic(int, ...) {}

//! \effects None.
template <class T>
template <class U>
void members<T>::member_template(U) {}

//! \effects None.
template <class T>
template <class U>
    requires true
void members<T>::constrained_template(U) {}

//! \effects None.
template <class T>
void members<T>::trailing_requires()
    requires true
{}

//! \effects None.
template <class T>
template <class... Us>
void members<T>::pack(Us...) {}

//! \effects None.
template <class T>
void members<T>::abbreviated(auto) {}

//! \effects None.
template <class T>
void members<T>::protected_function() {}

//! \effects None.
template <class T>
void members<T>::private_function() {}

//! \effects None.
template <class T>
void members<T>::public_again() {}
} // namespace census

// \rSec3[census.members.data]{Data members}

namespace census {
template <class T>
int members<T>::static_field = 0;
} // namespace census

// \rSec2[census.guides]{Deduction guides}

// \rSec2[census.friends]{Friends}

namespace census {
//! \effects None.
inline void befriended(members<int>&) {}
} // namespace census

#endif // BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_MEMBERS_HPP
