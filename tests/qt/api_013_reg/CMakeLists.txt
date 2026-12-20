# SPDX-License-Identifier: GPL-3.0-or-later
# API-013-REG (#1280) part B, pure rows: the desktop_sign_in guard purpose (HE1, HB09, HB10),
# the EG A1 secret carrier (HB07, HB13) and the negotiation registry entries (HE3). No network.
subathon_add_qt_suite(server_api_013_reg
    NAME api-013-reg SOURCES pure_tests.cpp
    LIBRARIES subathon_session_resolution subathon_api_negotiation subathon_auth_secret_reply
        Sodium::Sodium
    LABELS "api-013-reg;acceptance;qt;server")
target_include_directories(server_api_013_reg PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
