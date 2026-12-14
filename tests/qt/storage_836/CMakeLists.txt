# SPDX-License-Identifier: GPL-3.0-or-later
# STORAGE-003 (#836): the live clock store, one method per row of EXAMPLES.md, on a disposable
# v22 store built as storage_041's (the production guarded advance and the W1 seed).
subathon_add_qt_suite(server_storage_836_store
    NAME storage-836-store SOURCES store_tests.cpp
    LIBRARIES subathon_live_clock_store subathon_keyed_recovery_store
        subathon_sqlite_v23_rebuild_support subathon_original_application_service Qt6::Sql
    LABELS "storage-836;acceptance;qt;server" TIMEOUT 500)
target_include_directories(server_storage_836_store PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
