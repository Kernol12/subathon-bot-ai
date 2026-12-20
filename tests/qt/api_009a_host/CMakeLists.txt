# SPDX-License-Identifier: GPL-3.0-or-later
# #1467 (API-009a-2): the server program's stock composition (program/host.hpp) on the real
# production Host, the shipping transport over loopback and real SQL; rows of case-table-map.md.
# Opt-in (SUBATHON_BUILD_API_009A_HOST_TESTS, default OFF; native job). One process per row: the
# native profile and the Drogon application install once per process.
if(NOT TARGET subathon_server_host OR NOT TARGET subathon_server)
    message(FATAL_ERROR "The API-009a host rows require the composed server program")
endif()
file(SHA256 "${sbt_drogon_root}/dependency-build.json" sbt_api_009a_host_artifact)
file(SHA256 "${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json"
    sbt_api_009a_host_profile)

foreach(api_009a_host_exe IN ITEMS host wire signal)
    set(api_009a_host_target server_api_009a_host_${api_009a_host_exe})
    add_executable(${api_009a_host_target} ${api_009a_host_exe}_tests.cpp)
    set_target_properties(${api_009a_host_target} PROPERTIES AUTOMOC ON
        BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${api_009a_host_target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${api_009a_host_target} PRIVATE
        SESSION_003_ARTIFACT_SHA256="${sbt_api_009a_host_artifact}"
        SESSION_003_PROFILE_SHA256="${sbt_api_009a_host_profile}"
        API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json"
        API_009A_HOST_PAGES="${PROJECT_SOURCE_DIR}/web/overlay/output"
        API_009A_HOST_SERVER="$<TARGET_FILE:subathon_server>")
    target_link_libraries(${api_009a_host_target} PRIVATE subathon_server_host
        subathon_api_host_drogon subathon_session_host subathon_bounded_http_development
        subathon_session_resolution Qt6::Test Qt6::Sql subathon_test_fixtures Sodium::Sodium)
    subathon_target_options(${api_009a_host_target})
endforeach()
add_dependencies(server_api_009a_host_signal subathon_server)

set(api_009a_host_host_cases A08a_production_activation A08b_reference_host_refuses_head_store
    A08c_stop_order A09_underprovided_limits_refused A10b_console_unavailable
    A10c_network_auth_without_edge D01a_console_issues_code D01b_console_replaces_code
    D01c_owner_exists)
set(api_009a_host_wire_cases A10a_no_edge_auth_not_routes D02a_m1_collision_refused
    D02b_m1_control_enrolls B01a_first_login_grants_once B01b_second_login_silent
    B02a_no_restore_after_t5 B02b_refusal_logged_then_retried D04a_one_elapsed_source
    D04b_missing_timing_fails_closed D06a_required_disabled_family_422
    D06b_no_edge_advertises_none D06c_reference_negotiate_not_a_route D06d_edge_advertises_auth
    D07_overlay_pages_served D13a_internal_paths_inert D13b_ws_no_client_session)
set(api_009a_host_signal_cases S1_sigterm_ordered_exit)
foreach(api_009a_host_exe IN ITEMS host wire signal)
    foreach(api_009a_host_case IN LISTS api_009a_host_${api_009a_host_exe}_cases)
        set(api_009a_host_name "api-009a-host.${api_009a_host_exe}.${api_009a_host_case}")
        add_test(NAME "${api_009a_host_name}"
            COMMAND server_api_009a_host_${api_009a_host_exe} "${api_009a_host_case}")
        set_tests_properties("${api_009a_host_name}" PROPERTIES
            LABELS "api-009a-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endforeach()
