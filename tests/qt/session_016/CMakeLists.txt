# SPDX-License-Identifier: GPL-3.0-or-later
# SESSION-016 (#730) tests PR1, default OFF and not enrolled in CI (owner item ci.1): the v26
# catalog rows and the RULES-007 host rows on the production list. v26_stub.cpp is a test-only
# placeholder for the v26 seam; the implementation defines it in server/src and removes it.
if(NOT TARGET subathon_rule_chain_state)
    message(FATAL_ERROR "SESSION-016 PR1 needs the RULES-007 host library (subathon_rule_chain_state)")
endif()
add_executable(server_session_016_catalog_host catalog_host_tests.cpp v26_stub.cpp
    ../storage_021/fake_ops02_update_hold.cpp ../storage_021/v23_inspection_fixture.cpp)
target_include_directories(server_session_016_catalog_host PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" ../storage_021)
target_compile_definitions(server_session_016_catalog_host PRIVATE
    STORAGE_021_CAPTURE_VECTOR="${PROJECT_SOURCE_DIR}/tests/fixtures/sqlite_reference_capture_vectors.json")
target_link_libraries(server_session_016_catalog_host PRIVATE subathon_rule_chain_state
    subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild subathon_contribution_review
    subathon_sqlite_rate_overrides subathon_sqlite_reference_authority subathon_test_fixtures
    Qt6::Sql Qt6::Test)
subathon_target_options(server_session_016_catalog_host)
add_test(NAME session-016.catalog-host COMMAND server_session_016_catalog_host
    "${storage_021_donors}/v22-1024.sqlite")
# A plain main() with the donor as its argument, registered like rates-015.controls: not a QtTest
# runner, so it carries no `qt` label.
set_tests_properties(session-016.catalog-host PROPERTIES FIXTURES_REQUIRED storage_021_donor
    LABELS "session-016;acceptance;server" TIMEOUT 600)
