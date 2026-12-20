# SPDX-License-Identifier: GPL-3.0-or-later
subathon_add_qt_suite(server_api_009a_2a
    NAME api-009a-2a SOURCES permissions_tests.cpp
    LIBRARIES subathon_combined_permissions subathon_sqlite_successor_advance
        subathon_sqlite_rate_overrides subathon_server_file_configuration Qt6::Sql
    LABELS "api-009a-2a;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_api_009a_2a PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
target_compile_definitions(server_api_009a_2a PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
