# SPDX-License-Identifier: GPL-3.0-or-later

# RULES-007 tests stage, default OFF. rule_chain_state_stub.cpp is a test-only placeholder
# for the members RULES-009 (#1027) still owes; it replaces them with server/src definitions.
# The fakes in this directory stand in for #943, #944, #867, MILE-07 reset and the
# restore owner, and each is an implementation-stage gate. The stage-1 store starts from
# the shipped v23 base (built from a blank file with the storage_021 test hold issuer) and
# advances to fixture vN through the fixture list below (776.56).
# R3's rows replay STORAGE-021's owning-port sequence on its pinned v22 donor (776.72 (a)).
if(NOT SUBATHON_BUILD_STORAGE_021_STAGE1)
    message(FATAL_ERROR "RULES-007 stage 1 requires the STORAGE-021 stage option (v22 donor)")
endif()
# 776.86: the stage-1 cases are split by implementation part into executables, each
# enrolled in CI by the part that turns it fully green: upgrade (a, RULES-007), chain and
# recovery (b, RULES-008 sub-PRs b1 and b2, 1026.3 Q6) and milestones (c, RULES-009). They share
# sources, libraries and labels. Recovery compiles chain_tests.cpp with RULES_007_CHAIN_RECOVERY,
# which selects the b2 rows.
set(rules_007_case_sources rule_chain_state_stub.cpp
    reserved_origin_paths.cpp vn_reader_controls.cpp vn_owning_ports.cpp
    "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
    ../storage_021/fake_ops02_update_hold.cpp ../storage_021/v23_inspection_fixture.cpp)
set(rules_007_case_libraries subathon_contribution_review subathon_sqlite_receipts
    subathon_sqlite_retained_context subathon_reference_intake subathon_streamelements_astro
    subathon_sqlite_reference_authority subathon_sqlite_milestone_target_edits
    subathon_sqlite_modifier_activations subathon_sqlite_rate_overrides
    subathon_refund_entitlement subathon_sqlite_account_sessions subathon_credential_storage
    subathon_sqlite_migrations subathon_sqlite_successor_advance
    subathon_sqlite_v23_rebuild subathon_sqlite_v23_rebuild_support Qt6::Sql
    subathon_rule_chain subathon_rule_chain_state)
set(rules_007_case_targets)
foreach(part upgrade chain recovery milestones)
    string(REPLACE "milestones" "milestone" source "${part}")
    string(REPLACE "recovery" "chain" source "${source}")
    # Part (a) turns the upgrade target green (CI-enrolled, I776A-2), and RULES-008 (#1026) the
    # chain (sub-PR b1) and recovery (b2) targets; milestones (RULES-009, #1027) stays
    # intentional red until its part lands.
    set(labels "rules-007;acceptance;qt;server")
    if(part STREQUAL "milestones")
        string(APPEND labels ";intentional-red")
    endif()
    subathon_add_qt_suite(server_rules_007_${part}
        NAME rules-007-${part} SOURCES ${source}_tests.cpp ${rules_007_case_sources}
        LIBRARIES ${rules_007_case_libraries}
        LABELS "${labels}" TIMEOUT 300)
    list(APPEND rules_007_case_targets server_rules_007_${part})
endforeach()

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
        subathon_rule_chain subathon_rule_chain_state
    LABELS "rules-007;acceptance;qt;server" TIMEOUT 120)

foreach(target ${rules_007_case_targets} server_rules_007_successor_fixture)
    target_compile_definitions(${target} PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
    target_include_directories(${target} PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}/successor"
        "${CMAKE_CURRENT_SOURCE_DIR}/../storage_021")
endforeach()
# Tests PR 2b (776.68, 776.72): the shared STORAGE-036 reader stores, STORAGE-021 owning-port
# fixture and STORAGE-035 successor support (the testing friend, via fakes.hpp) reach the
# storage_021 helpers by name; R3 reads the donor that storage-021.donor-setup assembles.
foreach(target ${rules_007_case_targets})
    target_compile_definitions(${target} PRIVATE
        STORAGE_021_CAPTURE_VECTOR="${PROJECT_SOURCE_DIR}/tests/fixtures/sqlite_reference_capture_vectors.json")
endforeach()
set_tests_properties(rules-007-upgrade.suite PROPERTIES FIXTURES_REQUIRED storage_021_donor
    ENVIRONMENT "STORAGE_021_DONOR=${CMAKE_CURRENT_BINARY_DIR}/../storage-021-donors/v22-1024.sqlite")
target_compile_definitions(server_rules_007_recovery PRIVATE RULES_007_CHAIN_RECOVERY)
# G776-2's notice read-back goes through the shipped job owner (contract [63]). Both executables
# compile chain_tests.cpp, so both link it.
# The chain cases also decode a child's MCA1 context through the shipped codec (1026.12).
target_link_libraries(server_rules_007_chain PRIVATE subathon_sqlite_delivery_jobs
    subathon_modifier_capture)
target_link_libraries(server_rules_007_recovery PRIVATE subathon_sqlite_delivery_jobs
    subathon_modifier_capture)
# #1121 B1-B4 run the production rule-delta owner in the host (chain: B1-B2, recovery: B3-B4).
if(NOT TARGET subathon_rule_action_owner)
    message(FATAL_ERROR "RULES-007 chain cases require subathon_rule_action_owner (#1121)")
endif()
target_link_libraries(server_rules_007_chain PRIVATE subathon_rule_action_owner)
target_link_libraries(server_rules_007_recovery PRIVATE subathon_rule_action_owner)
# #1336 H1-H5 write the heartbeat and the Manual pause through #836's live clock store (chain).
# Both executables compile chain_tests.cpp, so both link it.
if(NOT TARGET subathon_live_clock_store)
    message(FATAL_ERROR "RULES-007 chain cases require subathon_live_clock_store (#1336)")
endif()
target_link_libraries(server_rules_007_chain PRIVATE subathon_live_clock_store)
target_link_libraries(server_rules_007_recovery PRIVATE subathon_live_clock_store)

# #738: each of the five programs a second time from its sources on a list of catalog format 2, the
# releases of domain/ (K23 of sqlite-successor-catalog-v1.md), with the same libraries, definitions,
# labels, time limit and fixtures. The
# program of the guard makes their version 1 with the owning ports, and two programs of format 1 make
# the v23 stores to compare with.
foreach(part upgrade chain recovery milestones successor_fixture)
    set(target server_rules_007_${part})
    string(REPLACE _ - name rules-007-${part})
    foreach(property IN ITEMS SOURCES LINK_LIBRARIES INCLUDE_DIRECTORIES COMPILE_DEFINITIONS)
        get_target_property(${property} ${target} ${property})
    endforeach()
    foreach(property IN ITEMS LABELS TIMEOUT FIXTURES_REQUIRED ENVIRONMENT)
        get_test_property(${name}.suite ${property} ${property})
    endforeach()
    subathon_add_qt_suite(${target}_domain NAME ${name}-domain SOURCES ${SOURCES}
        LIBRARIES ${LINK_LIBRARIES} LABELS "${LABELS}" TIMEOUT ${TIMEOUT})
    target_include_directories(${target}_domain PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/domain" ${INCLUDE_DIRECTORIES})
    target_compile_definitions(${target}_domain PRIVATE ${COMPILE_DEFINITIONS}
        SUBATHON_SUCCESSOR_DOMAIN_LIST SUBATHON_RULES_007_RELEASES
        SUBATHON_RULES_V23_PROGRAM="$<TARGET_FILE:server_rules_007_successor_fixture>"
        SUBATHON_GUARD_PROGRAM="$<TARGET_FILE:server_storage_021_guard>"
        SUBATHON_GUARD_PLAIN_PROGRAM="$<TARGET_FILE:server_storage_021_stage1_controls>")
    add_dependencies(${target}_domain server_rules_007_successor_fixture
        server_storage_021_guard server_storage_021_stage1_controls)
    if(FIXTURES_REQUIRED)
        set_tests_properties(${name}-domain.suite PROPERTIES
            FIXTURES_REQUIRED "${FIXTURES_REQUIRED}" ENVIRONMENT "${ENVIRONMENT}")
    endif()
endforeach()
