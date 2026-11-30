# SPDX-License-Identifier: GPL-3.0-or-later

# RULES-007 tests stage, default OFF. rule_chain_state_stub.cpp is a test-only
# placeholder; the implementation replaces it with server/src definitions.
# The fakes in this directory stand in for #943, #944, #867, MILE-07 reset and the
# restore owner, and each is an implementation-stage gate.
subathon_add_qt_suite(server_rules_007_stage1
    NAME rules-007 SOURCES chain_state_tests.cpp rule_chain_state_stub.cpp
    LIBRARIES subathon_contribution_review subathon_sqlite_receipts subathon_sqlite_retained_context
        subathon_sqlite_migrations
        subathon_rule_chain
    LABELS "rules-007;acceptance;qt;server;intentional-red" TIMEOUT 300)
