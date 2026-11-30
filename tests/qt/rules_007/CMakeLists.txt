# SPDX-License-Identifier: GPL-3.0-or-later

# RULES-007 tests stage, default OFF. rule_chain_state_stub.cpp is a test-only
# placeholder; the implementation replaces it with server/src definitions.
# The fakes in this directory stand in for #943, #944, #867, MILE-07 reset and the
# restore owner, and each is an implementation-stage gate. The stage-1 store starts from
# the shipped v23 base (built from a blank file with the storage_021 test hold issuer) and
# advances to fixture vN through the fixture list below (776.56).
subathon_add_qt_suite(server_rules_007_stage1
    NAME rules-007 SOURCES chain_state_tests.cpp rule_chain_state_stub.cpp
        reserved_origin_paths.cpp vn_reader_controls.cpp
        "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
        ../storage_021/fake_ops02_update_hold.cpp ../storage_021/v23_inspection_fixture.cpp
    LIBRARIES subathon_contribution_review subathon_sqlite_receipts subathon_sqlite_retained_context
        subathon_reference_intake subathon_streamelements_astro
        subathon_sqlite_reference_authority subathon_sqlite_milestone_target_edits
        subathon_sqlite_modifier_activations subathon_sqlite_rate_overrides
        subathon_refund_entitlement subathon_sqlite_account_sessions subathon_credential_storage
        subathon_sqlite_migrations subathon_sqlite_successor_advance
        subathon_sqlite_v23_rebuild subathon_sqlite_v23_rebuild_support Qt6::Sql
        subathon_rule_chain
    LABELS "rules-007;acceptance;qt;server;intentional-red" TIMEOUT 300)

# The rules_007 fixture successor list (advisor 776.60; contract r5 §8 B2-B3 as corrected by
# K18). Only the rules_007 targets define the macro for this list. Each compiles the real leaf
# itself, ahead of the archives, so the production leaf member is never linked (B3).
subathon_add_qt_suite(server_rules_007_successor_fixture
    NAME rules-007-successor-fixture
    SOURCES successor_fixture_tests.cpp "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
        rule_chain_state_stub.cpp
        ../storage_021/fake_ops02_update_hold.cpp ../storage_021/v23_inspection_fixture.cpp
    LIBRARIES subathon_contribution_review subathon_sqlite_receipts subathon_sqlite_retained_context
        subathon_sqlite_migrations subathon_sqlite_successor_advance
        subathon_sqlite_v23_rebuild subathon_sqlite_v23_rebuild_support Qt6::Sql
        subathon_rule_chain
    LABELS "rules-007;acceptance;qt;server" TIMEOUT 120)

foreach(target server_rules_007_stage1 server_rules_007_successor_fixture)
    target_compile_definitions(${target} PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
    target_include_directories(${target} PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}/successor")
endforeach()
# Tests PR 2b (776.68): vn_reader_controls.cpp includes STORAGE-036's shared reader stores, which
# reach the storage_021 helpers by name.
target_include_directories(server_rules_007_stage1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../storage_021")
