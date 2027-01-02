# SPDX-License-Identifier: GPL-3.0-or-later
# API-002 (#280): the timer lifecycle routes (docs/contracts/http-api-timer-lifecycle-v1.md). One
# Qt runner: the dispatcher rows against fake ports, the registry rows and the G5 Start admission
# on the SESSION-018 store (release 1 on the domain list, #738).
subathon_add_qt_suite(server_api_002_routes
    NAME api-002-routes SOURCES route_tests.cpp
    LIBRARIES subathon_timer_lifecycle_routes subathon_sqlite_v23_rebuild_support Qt6::Sql
    LABELS "api-002;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_api_002_routes PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
    "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
subathon_link_domain_catalog(server_api_002_routes)
# The G5 rows reuse CONFIG's synthetic server file (tests/qt/config_1305/fixtures/f.json).
target_compile_definitions(server_api_002_routes PRIVATE
    API_002_SERVER_FILE="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures/f.json")
