# SPDX-License-Identifier: GPL-3.0-or-later
# TWITCH-001 (#333), opt-in (SUBATHON_BUILD_TWITCH_001_STAGE1, default OFF). Every suite links the
# production targets; stub.cpp holds fail-closed definitions only for the members not yet
# implemented (see its header) and goes in I5. Suites still labelled intentional-red are red
# until their I-PR; the qt CI job runs the others (-LE '^intentional-red$').
function(twitch_001_suite target name source)
    cmake_parse_arguments(ARG "" "" "LABELS" ${ARGN})
    subathon_add_qt_suite(${target} NAME ${name} SOURCES ${source} stub.cpp
        LIBRARIES subathon_twitch_grant_store Qt6::Core Qt6::Sql
        LABELS "twitch-001;acceptance;qt;server;${ARG_LABELS}")
endfunction()
# Fixture controls; they pass before the implementation.
twitch_001_suite(server_twitch_001_controls twitch-001.controls controls.cpp)
# PR1 rows: the writer-outcome table, setup and the authorize URL.
twitch_001_suite(server_twitch_001_store_outcome twitch-001.store-outcome store_outcome_tests.cpp
    LABELS intentional-red)
twitch_001_suite(server_twitch_001_setup twitch-001.setup setup_tests.cpp LABELS intentional-red)
# PR2a: the TWA1 codec rows.
twitch_001_suite(server_twitch_001_records twitch-001.records records_tests.cpp LABELS intentional-red)
# PR2b: grant authorization callbacks.
twitch_001_suite(server_twitch_001_callback twitch-001.callback callback_tests.cpp LABELS intentional-red)
# PR2c: management against stored grants.
twitch_001_suite(server_twitch_001_management twitch-001.management management_tests.cpp
    LABELS intentional-red)
# PR3a: leasing and grant refresh.
twitch_001_suite(server_twitch_001_refresh twitch-001.refresh refresh_tests.cpp LABELS intentional-red)
# PR3b: validation, health, disconnect and store failures.
twitch_001_suite(server_twitch_001_health twitch-001.health health_tests.cpp LABELS intentional-red)
# PR4: the #270-backed GrantStore on real SQLite (C333-ADAPTER) over the production credential
# manifest; stub_sqlite_store.cpp is its fail-closed definition. Needs Sodium (root condition).
subathon_add_qt_suite(server_twitch_001_sqlite_store NAME twitch-001.sqlite-store
    SOURCES sqlite_store_tests.cpp stub.cpp stub_sqlite_store.cpp
    LIBRARIES subathon_twitch_grant_store subathon_credential_storage
        subathon_sqlite_credential_catalog Sodium::Sodium
        Qt6::Core Qt6::Sql
    LABELS "twitch-001;acceptance;qt;server;sqlite;intentional-red" TIMEOUT 300)
