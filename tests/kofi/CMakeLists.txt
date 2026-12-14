# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(KofiWebhookTests LANGUAGES CXX)
set(CMAKE_CXX_EXTENSIONS OFF)
enable_testing()
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Sql Test)
find_package(Boost 1.83 CONFIG REQUIRED)

# Import the product targets without registering unrelated test suites.
get_filename_component(root "../.." ABSOLUTE)
set(BUILD_TESTING OFF)
include("${root}/cmake/SodiumDependency.cmake")
add_subdirectory("${root}" product EXCLUDE_FROM_ALL)
include("${root}/cmake/ProjectOptions.cmake")
include("${root}/cmake/AcceptanceRegistration.cmake")

add_library(kofi_webhook STATIC
    "${root}/integrations/kofi/webhook.cpp"
    "${root}/server/src/kofi_webhook.cpp")
target_include_directories(kofi_webhook PUBLIC "${root}/integrations")
target_link_libraries(kofi_webhook PUBLIC subathon_contribution_review Qt6::Core
    PRIVATE subathon_exact_numeric)
subathon_target_options(kofi_webhook)

subathon_add_qt_suite(kofi_webhook_tests
    NAME kofi-webhook SOURCES webhook_tests.cpp
    LIBRARIES kofi_webhook subathon_receipt_intake
    LABELS "kofi;acceptance;qt;server")

# Offline only. Keep the provisional decoder out of the normal route target.
subathon_add_qt_suite(kofi_provisional_tests
    NAME kofi-provisional SOURCES provisional_tests.cpp "${root}/integrations/kofi/provisional.cpp"
    LIBRARIES kofi_webhook subathon_server_file_json Sodium::Sodium
    LABELS "kofi;acceptance;qt;server")
target_include_directories(kofi_provisional_tests PRIVATE "${root}/server/src")
