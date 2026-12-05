// include/beman/specgen/foundation/identifier.hpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#ifndef BEMAN_SPECGEN_FOUNDATION_IDENTIFIER_HPP
#define BEMAN_SPECGEN_FOUNDATION_IDENTIFIER_HPP

namespace beman::specgen::foundation {

// What specgen calls an identifier character, for every scan of code text:
// the ASCII letters, the digits and the underscore. Spelled out rather than
// `std::isalnum`, whose answer is the C locale's in effect, so the meaning is
// a property of this function and not of whether anything called
// `setlocale` (issue #457).
constexpr bool is_identifier_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

} // namespace beman::specgen::foundation

#endif
