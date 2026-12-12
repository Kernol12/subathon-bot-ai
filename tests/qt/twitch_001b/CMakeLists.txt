# SPDX-License-Identifier: GPL-3.0-or-later
# TWITCH-001b (#965) tests stage T1, opt-in (SUBATHON_BUILD_TWITCH_001B_T1, default OFF). Every
# suite links stub.cpp (test-only slice-2 definitions) until the implementation removes it.
function(twitch_001b_suite target name source)
    cmake_parse_arguments(ARG "" "" "LABELS" ${ARGN})
    subathon_add_qt_suite(${target} NAME ${name} SOURCES ${source} stub.cpp
        LIBRARIES subathon_twitch_grant_store Qt6::Core Qt6::Sql
        LABELS "twitch-001b;acceptance;qt;server;${ARG_LABELS}")
endfunction()
# Fixture controls; they pass before and after the implementation.
twitch_001b_suite(server_twitch_001b_controls twitch-001b.controls controls.cpp)
twitch_001b_suite(server_twitch_001b_lifecycle twitch-001b.lifecycle lifecycle_tests.cpp
    LABELS intentional-red)
twitch_001b_suite(server_twitch_001b_isolation twitch-001b.isolation isolation_tests.cpp
    LABELS intentional-red)
# Tests stage T2, same option and stub.
twitch_001b_suite(server_twitch_001b_renewal twitch-001b.renewal renewal_tests.cpp
    LABELS intentional-red)
twitch_001b_suite(server_twitch_001b_sign_in twitch-001b.sign-in sign_in_tests.cpp
    LABELS intentional-red)
twitch_001b_suite(server_twitch_001b_identity twitch-001b.identity identity_tests.cpp
    LABELS intentional-red)
