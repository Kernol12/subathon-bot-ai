# SPDX-License-Identifier: GPL-3.0-or-later
subathon_add_qt_suite(server_api_009a
    NAME api-009a SOURCES startup_tests.cpp
    LIBRARIES subathon_server_program subathon_clock_start_checkpoint Qt6::Sql
    LABELS "api-009a;acceptance;qt;server" TIMEOUT 300)
target_compile_definitions(server_api_009a PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
    API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json")

# #1468 (API-009a-3): the program's first Start, its timer ports under the #280 Dispatcher, the
# pending pair at opening and the provider gate (start_tests.cpp). Opt-in
# (SUBATHON_BUILD_API_009A_3_TESTS, default OFF, with SUBATHON_BUILD_API_009A_TESTS).
if(SUBATHON_BUILD_API_009A_3_TESTS)
    if(NOT TARGET subathon_server_timer_ports OR NOT TARGET subathon_keyed_recovery_store)
        message(FATAL_ERROR "API-009a-3 needs the program's timer ports (sqlite-reference-capture-debug)")
    endif()
    subathon_add_qt_suite(server_api_009a_3
        NAME api-009a-3 SOURCES start_tests.cpp
        LIBRARIES subathon_server_timer_ports subathon_server_program
            subathon_clock_start_checkpoint subathon_keyed_recovery_store subathon_live_clock_store
            subathon_combined_permissions subathon_timer_lifecycle_routes Qt6::Sql
        LABELS "api-009a-3;acceptance;qt;server" TIMEOUT 300)
    target_compile_definitions(server_api_009a_3 PRIVATE
        CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
endif()
