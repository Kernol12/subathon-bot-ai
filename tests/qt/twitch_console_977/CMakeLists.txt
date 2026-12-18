# SPDX-License-Identifier: GPL-3.0-or-later
# #977: one method per row W01-W25 of the Twitch console, on the TWITCH-001 fake ports.
subathon_add_qt_suite(server_twitch_console_977
    NAME twitch-console-977 SOURCES console_tests.cpp
    LIBRARIES subathon_twitch_console subathon_twitch_grant_store Qt6::Network Qt6::Sql
    LABELS "twitch-console-977;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_twitch_console_977 PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
