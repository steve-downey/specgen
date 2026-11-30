// tests/corpus/spec_census_unattached.hpp                           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The two kinds of namespace-scope function the declaration census
// (issue #484) found that specgen does not see (issue #493): an explicit
// specialization of a function template, and a function with a linkage
// specification, alone or in a block. Neither has a line in the header
// synopsis, and a description written on one is reported as detached. The
// diagnose golden pins the three reports, so that the day these are handled
// this case fails and is moved into spec_census_namespace.hpp.
//
// Self-contained (no #includes), so it parses standalone under -std=c++2c.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_UNATTACHED_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_UNATTACHED_HPP

// \rSec2[census.syn]{Header `<census>` synopsis}

namespace census {
// \ref{census.fns}, functions
template <class T>
void function_template(T);
template <>
void            function_template<int>(int);
extern "C" void c_linkage();
extern "C" {
void c_block_function();
}
} // namespace census

/// END [census.syn]

// \rSec2[census.fns]{Functions}

namespace census {
//! \effects None.
template <class T>
void function_template(T) {}

//! \effects None, for `int`.
template <>
inline void function_template<int>(int) {}

//! \effects None.
extern "C" inline void c_linkage() {}

//! \effects None.
extern "C" inline void c_block_function() {}
} // namespace census

#endif // BEMAN_SPECGEN_CORPUS_SPEC_CENSUS_UNATTACHED_HPP
