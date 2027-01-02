# SPDX-License-Identifier: GPL-3.0-or-later
# SESSION-018 (#1297): one method per row of the #1297 examples table on a disposable store,
# S1-S16 in the Start suite and E1-E10 in the echo suite. The store is release 1
# on the domain list (#738; subathon_sqlite_v23_rebuild_support holds sqlite_clock_checkpoint).
foreach(part start echo)
    subathon_add_qt_suite(server_session_018_${part}
        NAME session-018-${part} SOURCES ${part}_tests.cpp
        LIBRARIES subathon_timer_command_authority subathon_sqlite_v23_rebuild_support Qt6::Sql
        LABELS "session-018;acceptance;qt;server" TIMEOUT 300)
    target_include_directories(server_session_018_${part} PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
        "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
    subathon_link_domain_catalog(server_session_018_${part})
endforeach()
