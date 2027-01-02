# SPDX-License-Identifier: GPL-3.0-or-later
# SESSION-016 (#730) tests PR1, PR2a and PR2b, default OFF and not enrolled in CI (owner item
# ci.1). One row source, four executables (730.16, 730.19): the production list, and the #730
# fixture list (K18/K20) ending at 26, at 27, and at 26 under another fixture identity. A fifth,
# fixture26host (V730P1-5), adds api_host_start.cpp and exists only where the API host library
# is built (Drogon; the api-host-native configuration). v26_stub.cpp is a test-only placeholder
# for the v26 seam; the implementation defines it in server/src and removes it.
if(NOT TARGET subathon_rule_chain_state)
    message(FATAL_ERROR "SESSION-016 PR1 needs the RULES-007 host library (subathon_rule_chain_state)")
endif()
# Each fixture target compiles the real leaf itself, ahead of the archives, with
# SUBATHON_SUCCESSOR_FIXTURE_CATALOG and fixture/ on its include path, so the production leaf
# member is never linked (B3).
set(variants catalog_host fixture26 fixture27 fixture26other)
if(TARGET subathon_api_host)
    list(APPEND variants fixture26host)
endif()
foreach(variant IN LISTS variants)
    set(target server_session_016_${variant})
    set(sources catalog_host_tests.cpp v26_stub.cpp
        ../storage_021/fake_ops02_update_hold.cpp ../storage_021/v23_inspection_fixture.cpp)
    if(NOT variant STREQUAL "catalog_host")
        list(APPEND sources "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp")
    endif()
    add_executable(${target} ${sources})
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src" ../storage_021)
    target_compile_definitions(${target} PRIVATE
        STORAGE_021_CAPTURE_VECTOR="${PROJECT_SOURCE_DIR}/tests/fixtures/sqlite_reference_capture_vectors.json")
    if(NOT variant STREQUAL "catalog_host")
        target_compile_definitions(${target} PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
        target_include_directories(${target} PRIVATE fixture)
    endif()
    if(NOT variant MATCHES "^(catalog_host|fixture26host)$")
        # Tests PR2b: the readers (STORAGE-036 stores) and R7's sync read, each in its own unit.
        target_sources(${target} PRIVATE reader_rows.cpp sync_read.cpp)
        # Tests PR2d: R18 on STORAGE-003's W2-W4 seed through the shipped application service.
        target_sources(${target} PRIVATE pr2d_rows.cpp)
        # Tests PR3: the fail-closed stub of credential_removal.hpp (test-only, like v26_stub.cpp).
        target_sources(${target} PRIVATE credential_removal_stub.cpp)
        target_link_libraries(${target} PRIVATE subathon_original_application_service)
        # The STORAGE-036 reader suite's libraries (tests/qt/CMakeLists.txt:523-528).
        target_link_libraries(${target} PRIVATE subathon_sqlite_milestone_target_edits
            subathon_sqlite_modifier_activations subathon_refund_entitlement
            subathon_sqlite_account_sessions subathon_reference_intake subathon_credential_storage)
    endif()
    if(variant STREQUAL "fixture26")
        # Tests PR2c: R15 and R16 parity controls, with RATES-012's nonce seam (--wrap).
        target_sources(${target} PRIVATE pr2c_rows.cpp
            "${PROJECT_SOURCE_DIR}/tests/support/credential_native_controls.cpp")
        target_compile_definitions(${target} PRIVATE SESSION_016_PR2C=1)
        target_link_libraries(${target} PRIVATE subathon_rate_credentials
            subathon_sqlite_credential_catalog subathon_open_exchange_rates
            subathon_exchange_rate_api subathon_sqlite_permission_graph Sodium::Sodium)
        foreach(symbol IN ITEMS sodium_init randombytes_buf sodium_malloc sodium_mlock sodium_free)
            target_link_options(${target} PRIVATE "LINKER:--wrap=${symbol}")
        endforeach()
    endif()
    if(variant STREQUAL "fixture27")
        target_compile_definitions(${target} PRIVATE SESSION_016_FIXTURE_V27=1)
    elseif(variant STREQUAL "fixture26other")
        target_compile_definitions(${target} PRIVATE SESSION_016_FIXTURE_OTHER_V26=1)
    elseif(variant STREQUAL "fixture26host")
        target_sources(${target} PRIVATE api_host_start.cpp)
        target_compile_definitions(${target} PRIVATE SESSION_016_API_HOST=1)
        target_link_libraries(${target} PRIVATE subathon_api_host)
    endif()
    target_link_libraries(${target} PRIVATE subathon_rule_chain_state subathon_credential_record
        subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild subathon_contribution_review
        subathon_sqlite_rate_overrides subathon_sqlite_reference_authority subathon_test_fixtures
        Qt6::Sql Qt6::Test)
    subathon_target_options(${target})
    string(REPLACE "_" "-" name "${variant}")
    add_test(NAME session-016.${name} COMMAND ${target} "${storage_021_donors}/v22-1024.sqlite")
    # A plain main() with the donor as its argument, registered like rates-015.controls: not a
    # QtTest runner, so it carries no `qt` label.
    set_tests_properties(session-016.${name} PROPERTIES FIXTURES_REQUIRED storage_021_donor
        LABELS "session-016;acceptance;server" TIMEOUT 600)
endforeach()
