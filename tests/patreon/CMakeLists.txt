# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(PatreonAcceptance LANGUAGES CXX)
enable_testing()
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Sql Test)
find_package(Boost 1.83 CONFIG REQUIRED)
get_filename_component(repo "../.." ABSOLUTE)
# Use the project's dependency selection and production libraries without enrolling
# unrelated suites in this standalone build.
if(NOT SUBATHON_SODIUM_ROOT)
    message(FATAL_ERROR "Set SUBATHON_SODIUM_ROOT to the selected libsodium SDK")
endif()
set(BUILD_TESTING OFF)
add_subdirectory("${repo}" project EXCLUDE_FROM_ALL)
include("${repo}/cmake/AcceptanceRegistration.cmake")
add_library(patreon_component STATIC
    "${repo}/integrations/patreon/provider.cpp"
    "${repo}/server/src/patreon/link.cpp"
    "${repo}/server/src/patreon/routes.cpp")
target_include_directories(patreon_component PUBLIC "${repo}/integrations")
target_link_libraries(patreon_component PUBLIC subathon_credential_storage
    subathon_sqlite_writer subathon_connector_lifecycle Qt6::Core PRIVATE Sodium::Sodium)
subathon_target_options(patreon_component)

subathon_add_qt_suite(patreon_tests NAME patreon-001 SOURCES tests.cpp
    LIBRARIES patreon_component subathon_sqlite_credential_catalog
    LABELS "patreon-001;acceptance;qt;server;sqlite" TIMEOUT 240)

subathon_add_qt_suite(patreon_lifetime_tests NAME patreon-001.lifetimes SOURCES lifetimes.cpp
    LIBRARIES patreon_component subathon_sqlite_credential_catalog
    LABELS "patreon-001;acceptance;qt;server;sqlite" TIMEOUT 240)
target_link_options(patreon_lifetime_tests PRIVATE "LINKER:--wrap=sodium_memzero")
