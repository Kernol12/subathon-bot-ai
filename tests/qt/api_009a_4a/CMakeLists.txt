# SPDX-License-Identifier: GPL-3.0-or-later
subathon_add_qt_suite(server_api_009a_4a
    NAME api-009a-4a SOURCES handover_tests.cpp
    LIBRARIES subathon_rule_intake_handover subathon_clock_start_checkpoint
        subathon_reference_intake subathon_sqlite_milestone_target_edits
        subathon_sqlite_modifier_activations subathon_refund_entitlement
        subathon_sqlite_account_sessions subathon_sqlite_permission_graph
        subathon_session_resolution subathon_connector_lifecycle
        subathon_sqlite_successor_advance Qt6::Sql
    LABELS "api-009a-4a;acceptance;qt;server" TIMEOUT 540)
target_include_directories(server_api_009a_4a PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
    "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
# #738: M05 takes the versions 1 and 2 of the domain list through the real advance.
subathon_add_domain_suite(server_api_009a_4a api-009a-4a)
