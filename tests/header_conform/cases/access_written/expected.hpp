// tests/header_conform/cases/access_written/input.hpp    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#ifndef BEMAN_SPECGEN_TESTS_HEADER_CONFORM_ACCESS_WRITTEN_INPUT_HPP
#define BEMAN_SPECGEN_TESTS_HEADER_CONFORM_ACCESS_WRITTEN_INPUT_HPP

namespace std {

class pod {
  public:
    pod();
    int  size() const;

  private:
    void check() const;
};

// \rSec2[acc.pod]{Class \tcode{pod}}

} // namespace std

#endif
