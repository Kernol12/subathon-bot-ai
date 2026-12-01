# SPDX-License-Identifier: GPL-3.0-or-later

# ACCT-012 (#1046) tests stage: real-SQL refund rows and the intake status row
# (intentional red until the implementation enrols them in the qt CI job).
subathon_add_qt_suite(server_acct_012_refund_settlement
    NAME acct-012-refund-settlement SOURCES refund_settlement_tests.cpp
    LIBRARIES subathon_sqlite_financial_refunds
    LABELS "acct-012;acceptance;qt;server" TIMEOUT 180)

subathon_add_qt_suite(server_acct_012_status_settlement
    NAME acct-012-status-settlement SOURCES status_settlement_tests.cpp
    LIBRARIES subathon_contribution_review subathon_reference_intake
        subathon_sqlite_milestone_target_edits subathon_sqlite_modifier_activations
        subathon_refund_entitlement subathon_sqlite_account_sessions
        subathon_sqlite_permission_graph subathon_session_resolution
        subathon_connector_lifecycle
    LABELS "acct-012;acceptance;qt;server" TIMEOUT 300)
