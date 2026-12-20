# SPDX-License-Identifier: GPL-3.0-or-later
subathon_add_qt_suite(server_api_009a
    NAME api-009a SOURCES startup_tests.cpp
    LIBRARIES subathon_server_program subathon_clock_start_checkpoint Qt6::Sql
    LABELS "api-009a;acceptance;qt;server" TIMEOUT 300)
target_compile_definitions(server_api_009a PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
    API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json")
