# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(tipeeestream_probe LANGUAGES CXX)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core)
find_package(GTest CONFIG REQUIRED)

add_executable(tipeeestream_probe probe.cpp)
target_compile_features(tipeeestream_probe PRIVATE cxx_std_20)
set_target_properties(tipeeestream_probe PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(tipeeestream_probe PRIVATE Qt6::Core GTest::gtest_main)

enable_testing()
include(GoogleTest)
gtest_discover_tests(tipeeestream_probe PROPERTIES LABELS tipeeestream-001 TIMEOUT 10)
