# SPDX-License-Identifier: GPL-3.0-or-later

# RULES-007 tests stage, default OFF. rule_chain_state_stub.cpp is a test-only
# placeholder; the implementation replaces it with server/src definitions.
# The fakes in this directory stand in for #943, #944, #867, MILE-07 reset and the
# restore owner, and each is an implementation-stage gate.
subathon_add_qt_suite(server_rules_007_stage1
    NAME rules-007 SOURCES chain_state_tests.cpp rule_chain_state_stub.cpp
        "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
    LIBRARIES subathon_contribution_review subathon_sqlite_receipts subathon_sqlite_retained_context
        subathon_sqlite_migrations subathon_sqlite_successor_advance
        subathon_rule_chain
    LABELS "rules-007;acceptance;qt;server;intentional-red" TIMEOUT 300)

# The rules_007 fixture successor list (advisor 776.60; contract r5 §8 B2-B3 as corrected by
# K18). Only the rules_007 targets define the macro for this list. Each compiles the real leaf
# itself, ahead of the archives, so the production leaf member is never linked (B3).
subathon_add_qt_suite(server_rules_007_successor_fixture
    NAME rules-007-successor-fixture
    SOURCES successor_fixture_tests.cpp "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
    LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild Qt6::Sql
    LABELS "rules-007;acceptance;qt;server" TIMEOUT 120)

foreach(target server_rules_007_stage1 server_rules_007_successor_fixture)
    target_compile_definitions(${target} PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
    target_include_directories(${target} PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}/successor")
endforeach()
