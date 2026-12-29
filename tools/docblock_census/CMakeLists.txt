# tools/docblock_census/CMakeLists.txt                             -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# docblock_census: how much of the working draft's library wording a docblock
# can say (docs/plans/spectidy-specread.md, part 1). It imports each
# description of the draft source files it is given, writes it as markup, reads
# it back, and counts the ones that come back the same, with the reasons for the
# others. A measuring instrument for the docblock grammar, run by hand against
# a checkout of the draft; it is not installed and no release ships it.

add_executable(docblock_census)
target_sources(docblock_census PRIVATE main.cpp)
target_link_libraries(docblock_census PRIVATE beman::specgen)
target_compile_features(docblock_census PRIVATE cxx_std_26)
