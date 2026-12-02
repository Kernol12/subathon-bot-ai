# SPDX-License-Identifier: GPL-3.0-or-later
# API-013 (#600) tests stage T1a, opt-in (SUBATHON_BUILD_API_013_STAGE1, default OFF), not
# in CI until the implementation PR enrols it. stub.cpp: inert definitions of the proposed
# auth surface for this target only. ../api_040/stub.cpp supplies the inert
# Ingress::mark_ordered of #1020 until production mark_ordered exists (A03).
# One process per row: the native profile installs once per process (as api-host).
add_executable(server_api_013_continuation continuation_tests.cpp stub.cpp ../api_040/stub.cpp)
set_target_properties(server_api_013_continuation PROPERTIES AUTOMOC ON)
target_include_directories(server_api_013_continuation PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(server_api_013_continuation PRIVATE
    subathon_api_host subathon_session_resolution Qt6::Test subathon_test_fixtures)
subathon_target_options(server_api_013_continuation)
foreach(api_013_case IN ITEMS
        A01_no_producer A02_no_budget:unregistered A02_no_budget:unknown
        A03_ordered_peer A04_original_survives_stages
        A05_queue_entry_deadline:5999 A05_queue_entry_deadline:6000
        A05_queue_entry_deadline:6001 A06_pipeline_deadline:10999
        A06_pipeline_deadline:11000 A06_pipeline_deadline:11001
        A07_lease_deadline:12999 A07_lease_deadline:13000
        A08_budget_clip:2000 A08_budget_clip:2001
        A09_elapsed_failure:unavailable A09_elapsed_failure:regression
        A10_stage_cap:records A10_stage_cap:payload A11_stage_attempts A12_request_cap
        A13_permit_exclusion:live A13_permit_exclusion:cancelled
        A14_entry_versus_running:6001 A14_entry_versus_running:11000
        A15_missing_then_change A16_missing_stage_gate:refusal A16_missing_stage_gate:success
        A17_stale_unchanged:refusal A17_stale_unchanged:success)
    add_test(NAME "api-013.${api_013_case}" COMMAND server_api_013_continuation "${api_013_case}")
    set_tests_properties("api-013.${api_013_case}" PROPERTIES
        LABELS "api-013;acceptance;qt;server;intentional-red" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
