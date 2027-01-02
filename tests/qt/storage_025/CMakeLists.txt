# SPDX-License-Identifier: GPL-3.0-or-later
# STORAGE-025 (#750) suites, opt-in (SUBATHON_BUILD_STORAGE_025_STAGE1, default OFF); the
# CI qt job sets the option and runs every storage-025 suite. Each suite carried
# intentional-red until its implementation PR landed (advisor 750.47 Q4); since I3 none
# does, and CI selects the label without -LE. The private
# hooks declared in server/src/sqlite_guard_observation.hpp are defined in
# subathon_sqlite_writer (sqlite_writer.cpp).
function(storage_025_suite target name source)
    cmake_parse_arguments(ARG "" "" "LABELS;LIBRARIES" ${ARGN})
    subathon_add_qt_suite(${target} NAME ${name} SOURCES ${source}
        LIBRARIES ${ARG_LIBRARIES} subathon_sqlite_application_holds subathon_sqlite_application_bundle
            subathon_sqlite_receipts subathon_sqlite_retained_context Qt6::Sql
        LABELS "storage-025;acceptance;qt;server;${ARG_LABELS}" TIMEOUT 300)
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
endfunction()
# PR1: writer floor, observation, retained and row-reader rows (W1-W4, W6-W8, W10-W16).
storage_025_suite(server_storage_025_writer storage-025-writer writer_tests.cpp)
# C1: the C9 functional check on the runner's Qt SQLite plugin (passes before the implementation).
storage_025_suite(server_storage_025_large_value storage-025-large-value large_value_tests.cpp)
# M1: the 750.15 memory witness; standalone because hard_heap_limit is process-wide.
storage_025_suite(server_storage_025_heap_witness storage-025-heap-witness heap_witness_tests.cpp)
# V750I2c-3: the playback memory witness (750.15) on the STORAGE-027 populated store;
# standalone for the same reason.
storage_025_suite(server_storage_025_heap_playback storage-025-heap-playback heap_playback_tests.cpp
    LIBRARIES subathon_contribution_review subathon_sqlite_reference_authority
        subathon_sqlite_milestone_target_edits subathon_sqlite_modifier_activations
        subathon_refund_entitlement subathon_sqlite_account_sessions)
# PR2a: milestone presence rows (K1-K4, K9, K11) and the milestone W4 constants (green
# since I2b).
storage_025_suite(server_storage_025_milestone storage-025-milestone milestone_tests.cpp
    LIBRARIES subathon_sqlite_milestone_target_edits)
# PR2a: financial refund rows (F1-F6, F5c) and the financial W4 constants (green since I2a).
storage_025_suite(server_storage_025_financial storage-025-financial financial_tests.cpp
    LIBRARIES subathon_sqlite_financial_refunds subathon_contribution_review
        subathon_reference_intake)
# PR2b: interruption and playback rows (K5-K8, K10, K12-K14), W4i and R3 on the STORAGE-027
# populated store (green since I2c).
storage_025_suite(server_storage_025_interruption storage-025-interruption interruption_tests.cpp
    LIBRARIES subathon_contribution_review subathon_sqlite_reference_authority
        subathon_sqlite_milestone_target_edits subathon_sqlite_modifier_activations
        subathon_refund_entitlement subathon_sqlite_account_sessions)
# PR3a: clock checkpoint rows (L1-L6, L8) and the clock W4 constant, on the #834 W2-W5
# store. Route (a): it links the STORAGE-003 W2-W5 owner, service and writer objects, so
# configure with -DSUBATHON_BUILD_STORAGE_003_STAGE1=ON -DSUBATHON_BUILD_STORAGE_003_W2_W5=ON.
if(NOT TARGET subathon_storage_003_w2_w4_owner)
    message(FATAL_ERROR "STORAGE-025 clock suite needs SUBATHON_BUILD_STORAGE_003_STAGE1=ON "
        "and SUBATHON_BUILD_STORAGE_003_W2_W5=ON")
endif()
storage_025_suite(server_storage_025_clock storage-025-clock clock_tests.cpp
    LIBRARIES subathon_storage_003_w2_w4_owner subathon_storage_003_w2_w4_service
        subathon_storage_003_w2_w4_writer subathon_contribution_review)
target_include_directories(server_storage_025_clock PRIVATE "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
subathon_link_domain_catalog(server_storage_025_clock) # from release 1 (#738)
# PR3a: intake receipt rows (L7, L8 intake) on the STORAGE-026 populated store (controls);
# PR3b adds its W5 row (green since I3, as the clock suite).
storage_025_suite(server_storage_025_intake storage-025-intake intake_tests.cpp
    LIBRARIES subathon_contribution_review subathon_sqlite_milestone_target_edits
        subathon_sqlite_modifier_activations subathon_refund_entitlement
        subathon_sqlite_account_sessions)
