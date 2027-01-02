# SPDX-License-Identifier: GPL-3.0-or-later
# CONFIG (#1305): one method per row of the #1305 examples table. The decode suite needs no
# database (C1-C5, C17-C19, R1-R13, R15); the store suite runs on the disposable store of
# SESSION-018 (C6-C16, R14; #1103 S1-S14).
foreach(part decode store)
    subathon_add_qt_suite(server_config_1305_${part}
        NAME config-1305-${part} SOURCES ${part}_tests.cpp
        LIBRARIES subathon_server_file_configuration subathon_sqlite_v23_rebuild_support
            subathon_sqlite_receipts Qt6::Sql
        LABELS "config-1305;acceptance;qt;server" TIMEOUT 300)
    target_include_directories(server_config_1305_${part} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(server_config_1305_${part} PRIVATE
        CONFIG_1305_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
endforeach()
# #738: the store suite starts from release 1 on the domain list.
subathon_link_domain_catalog(server_config_1305_store)
target_include_directories(server_config_1305_store PRIVATE "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
