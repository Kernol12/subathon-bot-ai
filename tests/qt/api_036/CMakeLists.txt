# SPDX-License-Identifier: GPL-3.0-or-later

# API-036 (#944) acceptance, run in the qt CI job. Both suites link the server/src
# codec and resolver in subathon_contribution_review.
subathon_add_qt_suite(server_api_036_codec
    NAME api-036-codec SOURCES codec_tests.cpp
    LIBRARIES subathon_contribution_review subathon_rule_definition
    LABELS "api-036;acceptance;qt;server" TIMEOUT 120)

subathon_add_qt_suite(server_api_036_intake
    NAME api-036-intake SOURCES intake_tests.cpp
    LIBRARIES subathon_contribution_review subathon_modifier_capture
        subathon_refund_entitlement subathon_sqlite_account_sessions subathon_rule_definition
    LABELS "api-036;acceptance;qt;server" TIMEOUT 300)
