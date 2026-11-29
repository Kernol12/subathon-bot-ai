# SPDX-License-Identifier: GPL-3.0-or-later

# API-036 tests stage (#944), default OFF. codec_stub.cpp is a test-only
# placeholder for the RCF1 codec; the implementation replaces it with server/src
# definitions and removes it from the test targets.
subathon_add_qt_suite(server_api_036_codec
    NAME api-036-codec SOURCES codec_tests.cpp codec_stub.cpp
    LIBRARIES subathon_sqlite_writer subathon_rule_definition
    LABELS "api-036;acceptance;qt;server;intentional-red" TIMEOUT 120)
