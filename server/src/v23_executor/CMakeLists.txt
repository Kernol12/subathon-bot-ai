cmake_minimum_required(VERSION 3.25)
project(subathon_v23_executor LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core)

add_library(subathon_v23_executor STATIC fixture_bounds.cpp step_data.cpp copy_comparison.cpp)
target_compile_features(subathon_v23_executor PRIVATE cxx_std_20)
target_include_directories(subathon_v23_executor PRIVATE "../../include")
target_link_libraries(subathon_v23_executor PRIVATE Qt6::Core)
