# SPDX-License-Identifier: GPL-3.0-or-later
# CONFIG server-file revision 2 (#1417): one method per row of the #1417 case table (F01-F15,
# M01-M03) and the #1793 rows C01-C22. It reuses the #1305 fixture F and, for F14, the SESSION-018 store. The M rows read
# the catalog source, the contract header and the decoder source.
subathon_add_qt_suite(server_config_1417
    NAME config-1417 SOURCES revision_tests.cpp
    LIBRARIES subathon_server_file_configuration subathon_sqlite_v23_rebuild_support Qt6::Sql
    LABELS "config-1417;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_config_1417 PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
    "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
subathon_link_domain_catalog(server_config_1417) # F14 starts from release 1 (#738).
target_compile_definitions(server_config_1417 PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
    CONFIG_1417_MESSAGES="${PROJECT_SOURCE_DIR}/localization/messages.json"
    CONFIG_1417_HEADER="${PROJECT_SOURCE_DIR}/server/include/subathon/server/server_file_configuration.hpp"
    CONFIG_1417_SOURCE="${PROJECT_SOURCE_DIR}/server/src/server_file_configuration.cpp")
