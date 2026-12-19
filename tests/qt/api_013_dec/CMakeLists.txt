# SPDX-License-Identifier: GPL-3.0-or-later
# API-013-DEC (#1452): one method per decoder row of the #1280 case table (DA01-DA20, DS01-DS07).
# Pure: byte strings in, causes, lengths and written bytes out; no network, Qt only for Qt Test.
subathon_add_qt_suite(server_api_013_dec
    NAME api-013-dec SOURCES decoder_tests.cpp
    LIBRARIES subathon_auth_body_decoders
    LABELS "api-013-dec;acceptance;qt;server")
target_include_directories(server_api_013_dec PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
