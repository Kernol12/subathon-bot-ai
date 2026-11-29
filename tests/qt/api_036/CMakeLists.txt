# SPDX-License-Identifier: GPL-3.0-or-later

# API-036 tests stage (#944), default OFF. codec_stub.cpp is a test-only
# placeholder for the RCF1 codec; the implementation replaces it with server/src
# definitions and removes it from the test targets.
subathon_add_qt_suite(server_api_036_codec
    NAME api-036-codec SOURCES codec_tests.cpp codec_stub.cpp
    LIBRARIES subathon_sqlite_writer subathon_rule_definition
    LABELS "api-036;acceptance;qt;server;intentional-red" TIMEOUT 120)

# intake_stub.cpp is the matching placeholder for the resolver and the
# arrival-check helper.
subathon_add_qt_suite(server_api_036_intake
    NAME api-036-intake SOURCES intake_tests.cpp codec_stub.cpp intake_stub.cpp
    LIBRARIES subathon_contribution_review subathon_modifier_capture
        subathon_refund_entitlement subathon_sqlite_account_sessions subathon_rule_definition
    LABELS "api-036;acceptance;qt;server;intentional-red" TIMEOUT 300)
target_include_directories(server_api_036_intake PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
