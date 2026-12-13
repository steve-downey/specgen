# tests/fixture/src/fixture/CMakeLists.txt                       -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

add_library(fixture STATIC)
target_sources(
    fixture
    PRIVATE walk.cpp
    PUBLIC
        FILE_SET fixture_headers
            TYPE HEADERS
            BASE_DIRS ${PROJECT_SOURCE_DIR}/src
            FILES walk.hpp
)
if(FIXTURE_DIRTY)
    target_sources(fixture PRIVATE dirty.cpp)
endif()
target_compile_features(fixture PUBLIC cxx_std_23)
