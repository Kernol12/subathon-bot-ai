# SPDX-License-Identifier: GPL-3.0-or-later

# ACCT-012 (#1046). The refund, status, storage and codec suites need PR-I2's stored layout,
# capture codec and review wire, so they carry intentional-red until PR-I2 removes the label;
# the qt CI job runs -L '^acct-012$' -LE '^intentional-red$'.
subathon_add_qt_suite(server_acct_012_refund_settlement
    NAME acct-012-refund-settlement SOURCES refund_settlement_tests.cpp
    LIBRARIES subathon_sqlite_financial_refunds
    LABELS "acct-012;acceptance;qt;server;intentional-red" TIMEOUT 180)

subathon_add_qt_suite(server_acct_012_status_settlement
    NAME acct-012-status-settlement SOURCES status_settlement_tests.cpp
    LIBRARIES subathon_contribution_review subathon_reference_intake
        subathon_sqlite_milestone_target_edits subathon_sqlite_modifier_activations
        subathon_refund_entitlement subathon_sqlite_account_sessions
        subathon_sqlite_permission_graph subathon_session_resolution
        subathon_connector_lifecycle
    LABELS "acct-012;acceptance;qt;server;intentional-red" TIMEOUT 300)

# PR2: T1/T2/TB carriers and the I1046-C1 modifier budget.
subathon_add_qt_suite(server_acct_012_storage_settlement
    NAME acct-012-storage-settlement SOURCES storage_settlement_tests.cpp
    LIBRARIES subathon_sqlite_financial_refunds
    LABELS "acct-012;acceptance;qt;server;intentional-red" TIMEOUT 180)

# #1046 (1046.17): the refund, status and storage suites seed the fresh-store head with W1
# (tests/qt/support/fresh_head_fixture.hpp), which needs the private headers and the fresh entry.
foreach(suite IN ITEMS refund status storage)
    target_include_directories(server_acct_012_${suite}_settlement PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src")
    target_link_libraries(server_acct_012_${suite}_settlement PRIVATE
        subathon_sqlite_successor_advance)
endforeach()

subathon_add_qt_suite(server_acct_012_codec_settlement
    NAME acct-012-codec-settlement SOURCES codec_settlement_tests.cpp
    LIBRARIES subathon_contribution_review
    LABELS "acct-012;acceptance;qt;server;intentional-red" TIMEOUT 60)

if(NOT TARGET subathon_modifier_capture)
    message(FATAL_ERROR "SUBATHON_BUILD_ACCT_012_STAGE1 needs the modifier-capture suite's libraries")
endif()
subathon_add_qt_suite(server_acct_012_modifier_budget_settlement
    NAME acct-012-modifier-budget-settlement SOURCES modifier_budget_settlement_tests.cpp
    LIBRARIES subathon_contribution_review subathon_reference_intake
        subathon_modifier_capture subathon_modifier_clock
    LABELS "acct-012;acceptance;qt;server" TIMEOUT 180)
# 1046.19: the reference budget also runs on the fresh-store head with W1, as the suites above.
target_include_directories(server_acct_012_modifier_budget_settlement PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src")
target_link_libraries(server_acct_012_modifier_budget_settlement PRIVATE
    subathon_sqlite_successor_advance)

# PR2b: the reference values carrier and the reference blocker bound.
subathon_add_qt_suite(server_acct_012_reference_settlement
    NAME acct-012-reference-settlement SOURCES reference_settlement_tests.cpp
    LIBRARIES subathon_reference_intake
    LABELS "acct-012;acceptance;qt;server" TIMEOUT 180)

# #1046 upgrade controls (AGENT_WORKFLOW.md, one per existing reader): STORAGE-036's populated
# stores advanced through the production list to v26. Built where the STORAGE-036 stores are.
if(SUBATHON_BUILD_STORAGE_036_STAGE1)
    subathon_add_qt_suite(server_acct_012_reader_controls
        NAME acct-012-reader-controls
        SOURCES reader_controls_tests.cpp ../storage_021/fake_ops02_update_hold.cpp
            ../storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_contribution_review
            subathon_sqlite_reference_authority subathon_sqlite_milestone_target_edits
            subathon_sqlite_modifier_activations subathon_sqlite_rate_overrides
            subathon_refund_entitlement subathon_sqlite_account_sessions
            subathon_reference_intake subathon_credential_storage
        LABELS "acct-012;acceptance;qt;server" TIMEOUT 900)
    target_include_directories(server_acct_012_reader_controls PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" ../storage_021)
endif()
