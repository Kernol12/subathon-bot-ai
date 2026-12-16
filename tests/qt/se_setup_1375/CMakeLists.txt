# SPDX-License-Identifier: GPL-3.0-or-later
# #1375: one method per row K01-K18 of the StreamElements JWT console, on a real disposable
# credential store (provider-credentials manifest) with the synthetic #270 key.
subathon_add_qt_suite(server_se_setup_1375_console
    NAME se-setup-1375-console SOURCES console_tests.cpp
    LIBRARIES subathon_streamelements_console subathon_sqlite_credential_catalog Qt6::Sql
    LABELS "se-setup-1375;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_se_setup_1375_console PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
