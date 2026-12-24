# SPDX-License-Identifier: GPL-3.0-or-later
# #1573: the owner check of Twitch management commands on real SQLite.
subathon_add_qt_suite(server_management_1573
    NAME management-1573 SOURCES management_tests.cpp
    LIBRARIES subathon_server_intake subathon_twitch_grant_store subathon_credential_storage
        subathon_combined_permissions subathon_sqlite_credential_catalog
        subathon_sqlite_successor_advance subathon_sqlite_rate_overrides
        subathon_server_file_configuration Sodium::Sodium Qt6::Core Qt6::Sql
    LABELS "management-1573;acceptance;qt;server;sqlite" TIMEOUT 300)
target_include_directories(server_management_1573 PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
target_compile_definitions(server_management_1573 PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
# AUTOMOC does not look into the shared suite that management_tests.cpp includes. A target of its
# own makes that moc, because in the suite it would depend on the suite's AUTOMOC and back.
qt_generate_moc("${PROJECT_SOURCE_DIR}/tests/qt/api_009a_2a/permissions_tests.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/shared/permissions_tests.moc")
add_custom_target(server_management_1573_moc
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/shared/permissions_tests.moc")
add_dependencies(server_management_1573 server_management_1573_moc)
target_include_directories(server_management_1573 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/shared")
