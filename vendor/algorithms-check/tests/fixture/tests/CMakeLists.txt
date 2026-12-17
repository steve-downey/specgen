# tests/fixture/tests/CMakeLists.txt                             -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# A test source with a raw loop, which the default exclusions keep out of
# the gates' scope.
add_executable(fixture_test walk.test.cpp)
target_link_libraries(fixture_test PRIVATE fixture)
