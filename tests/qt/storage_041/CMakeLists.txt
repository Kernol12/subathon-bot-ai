# SPDX-License-Identifier: GPL-3.0-or-later
# STORAGE-041 (#835): one method per row of contract C1 on a disposable v22 store. The admission
# suite holds C1a's examples (X1-X29) and §16 rows; the resolution suite holds C1b's examples
# (X25, X26, X30-X50) and §16 rows. The v22 store comes from the production guarded advance.
foreach(part admission resolution)
    subathon_add_qt_suite(server_storage_041_${part}
        NAME storage-041-${part} SOURCES ${part}_tests.cpp
        LIBRARIES subathon_keyed_recovery_store subathon_sqlite_v23_rebuild_support
            subathon_original_application_service Qt6::Sql
        LABELS "storage-041;acceptance;qt;server" TIMEOUT 500)
    target_include_directories(server_storage_041_${part} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
endforeach()
