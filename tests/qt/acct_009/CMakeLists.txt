# SPDX-License-Identifier: GPL-3.0-or-later

# ACCT-009 command-bound award port acceptance (runs in the qt CI job).
subathon_add_qt_suite(server_acct_009_stage1
    NAME acct-009-stage1 SOURCES award_tests.cpp
    LIBRARIES subathon_contribution_review subathon_reference_intake
        subathon_sqlite_milestone_target_edits subathon_sqlite_modifier_activations
        subathon_refund_entitlement subathon_sqlite_account_sessions
    LABELS "acct-009;acceptance;qt;server" TIMEOUT 240)
