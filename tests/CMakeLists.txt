# Standalone unit tests for the pure-logic core. They compile only STL-based
# sources, so no OBS/Qt/Windows dependencies are pulled in. Configure with:
#   cmake -S tests -B build/tests
#   cmake --build build/tests
#   ctest --test-dir build/tests
cmake_minimum_required(VERSION 3.22)
project(vdoninja-studio-tests LANGUAGES CXX)

enable_testing()

add_executable(vdoninja-studio-tests
    vdo-url-builder-test.cpp
)

set_target_properties(vdoninja-studio-tests PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)

# The headers under test live in the sibling src/ tree.
target_include_directories(vdoninja-studio-tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../src"
)

if(MSVC)
    target_compile_options(vdoninja-studio-tests PRIVATE /W4 /permissive-)
else()
    target_compile_options(vdoninja-studio-tests PRIVATE -Wall -Wextra)
endif()

add_test(NAME UrlBuilder COMMAND vdoninja-studio-tests)
