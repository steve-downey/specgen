// tests/corpus/spec_expos_uses.hpp                                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Hand-curated corpus header (design §3.5 / §4.1: exposition-only
// *uses*). `value_` is exposition-only, so besides rendering as `\exposid` in
// the synopsis it must also render that way wherever the class's own fragments
// mention it. Also resolved namespace-scope uses in an extracted body:
// an ordinary variable and a concept lose their `detail::` qualifier and gain
// exposid spans, while a same-named local variable remains ordinary code.
// Type uses resolve the same way: an exposition-only alias and alias template
// render as standalone synopses, the alias template's RHS naming the alias as
// an exposid, and a documented function's parameter written as
// `detail::traverse_context_t<int>` renders as `traverse-context-t<int>`.
// A class template's own head is the position the rewrite used to miss
// (issue #48): its requires-clause, its parameters' type constraints, and
// their default arguments belong to the ClassTemplateDecl rather than to the
// record, so a traversal rooted at the record never reached them -- and the
// same concept renamed correctly in a member's requires-clause kept its
// `detail::` spelling one line above, in the same rendered block.
// `box` names its exposition-only member type through the class (issue #487).
// Self-contained (no #includes) under -std=c++2c.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_EXPOS_USES_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_EXPOS_USES_HPP

namespace demo {

namespace detail {

//! \expos(limit)
inline constexpr int exposed_limit = 1;

// An exposition-only entity's description renders beside its synopsis, the
// way the draft describes one in prose. It used to be parsed and dropped.
//! \expos(enabled)
//! \remarks The exposition-only concept `enabled` is satisfied for every
//! type.
template <class T>
concept enabled_for = true;

//! \expos
using token_ = int;

//! \expos
//! \remarks The type through which a traversal names its context.
template <class T>
using traverse_context_t = token_*;

} // namespace detail

class counter {
  public:
    // \ref{counter.obs}, observers
    int  get() const;
    void bump();

  private:
    //! \expos
    int value_ = 0;
};

// \rSec3[counter.obs]{Observers}

//! \returns-expr
int counter::get() const { return value_; }

//! \effects-equiv
//! \remarks Increments `value_` in place.
void counter::bump() {
    static_assert(detail::enabled_for<int>);
    int exposed_limit = 2;
    if constexpr (detail::enabled_for<int>)
        value_ = value_ + detail::exposed_limit + exposed_limit;
}

//! \returns The result of `f` applied to the dereferenced context.
template <class F>
int apply_in_context(F&& f, detail::traverse_context_t<int> context) {
    return f(*context);
}

// \rSec3[counter.gauge]{Class template `gauge`}

// All three head positions at once: a constrained parameter written in
// shorthand, a default argument, and a requires-clause.
template <detail::enabled_for U, class T = detail::token_>
    requires detail::enabled_for<T>
class gauge {
  public:
    // \ref{counter.gauge}, observers
    int level() const
        requires detail::enabled_for<U>;
};

//! \returns `0`.
template <detail::enabled_for U, class T>
    requires detail::enabled_for<T>
int gauge<U, T>::level() const
    requires detail::enabled_for<U>
{
    return 0;
}

// \rSec3[counter.box]{Class template `box`}

// An out-of-line member template's requires-clause comes before the
// declarator-id, where the class is not in scope, so it names the class's
// exposition-only member type through the class: `typename box<T>::value_kind`
// (issue #487). The derived Constraints write the bare exposid, as the item's
// own class's members are written everywhere else, and an authored Constraints
// that names it unqualified is the derived conjunct's counterpart.
template <class T>
class box {
    //! \expos
    using value_kind = T;

  public:
    // \ref{counter.box}, access
    template <class G>
        requires(sizeof(G) == sizeof(value_kind))
    value_kind get_or(G def) const;
    template <class G>
        requires(sizeof(G) == sizeof(value_kind))
    value_kind get_or_else(G def) const;
};

//! \returns `def`.
template <class T>
template <class G>
    requires(sizeof(G) == sizeof(typename box<T>::value_kind))
typename box<T>::value_kind box<T>::get_or(G def) const {
    return def;
}

//! \constraints `sizeof(G) == sizeof(value_kind)` is `true`.
//!
//! \returns `def`.
template <class T>
template <class G>
    requires(sizeof(G) == sizeof(typename box<T>::value_kind))
typename box<T>::value_kind box<T>::get_or_else(G def) const {
    return def;
}

// The same concept and variable with their qualifier written in full, as a
// declaration outside the namespace has to write it. `demo::detail::` is one
// nested-name-specifier whose head is droppable and whose whole is not:
// stripping only the head leaves `detail::`, a spelling in no source, and that
// nested edit then suppresses the deletion the exposition-only use asked for.
// The rendered name is the exposid alone, exactly as the unqualified uses
// above.
//! \returns `true`.
template <class T>
    requires demo::detail::enabled_for<T>
bool fully_qualified_use() {
    return demo::detail::exposed_limit > 0;
}

} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_EXPOS_USES_HPP
