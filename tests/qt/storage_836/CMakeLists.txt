# SPDX-License-Identifier: GPL-3.0-or-later
# STORAGE-003 (#836): the live clock store, one method per row of EXAMPLES.md, on a disposable
# store built as storage_041's (release 1 on the domain list and the W1 seed, #738).
subathon_add_qt_suite(server_storage_836_store
    NAME storage-836-store SOURCES store_tests.cpp
    LIBRARIES subathon_live_clock_store subathon_keyed_recovery_store
        subathon_sqlite_v23_rebuild_support subathon_original_application_service Qt6::Sql
    LABELS "storage-836;acceptance;qt;server" TIMEOUT 500)
target_include_directories(server_storage_836_store PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
    "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
subathon_link_domain_catalog(server_storage_836_store)

# #1328 STORAGE-003b: the live clock runtime, one method per RT row of EXAMPLES.md, with a fake
# sampler, fake entropy and a manual scheduler (RT19: the Qt scheduler on the event loop).
subathon_add_qt_suite(server_storage_836_runtime
    NAME storage-836-runtime SOURCES runtime_tests.cpp
    LIBRARIES subathon_live_clock subathon_live_clock_store subathon_keyed_recovery_store
        subathon_sqlite_v23_rebuild_support subathon_original_application_service Qt6::Sql
    LABELS "storage-836;acceptance;qt;server" TIMEOUT 500)
target_include_directories(server_storage_836_runtime PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
    "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
subathon_link_domain_catalog(server_storage_836_runtime)

# #318 STORAGE-003 (G834-1): the Start checkpoint stage, one method per ST row of EXAMPLES.md, on
# a fresh store at the routed head 25 (the production #1304 fresh-store entry) with the runtime
# rows' fakes.
subathon_add_qt_suite(server_storage_836_start
    NAME storage-836-start SOURCES start_tests.cpp
    LIBRARIES subathon_clock_start_checkpoint subathon_live_clock subathon_live_clock_store
        subathon_keyed_recovery_store subathon_sqlite_successor_advance
        subathon_sqlite_v23_rebuild_support subathon_original_application_service Qt6::Sql
    LABELS "storage-836;acceptance;qt;server" TIMEOUT 500)
target_include_directories(server_storage_836_start PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
    "${PROJECT_SOURCE_DIR}/tests/qt/storage_021") # for fixture.hpp; its stores are the shipped ones
