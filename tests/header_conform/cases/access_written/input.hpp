// tests/header_conform/cases/access_written/input.hpp    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#ifndef BEMAN_SPECGEN_TESTS_HEADER_CONFORM_ACCESS_WRITTEN_INPUT_HPP
#define BEMAN_SPECGEN_TESTS_HEADER_CONFORM_ACCESS_WRITTEN_INPUT_HPP

namespace std {

class pod {
    void check() const;
    int  size() const;
    pod();
};

} // namespace std

#endif
