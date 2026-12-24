# SPDX-License-Identifier: GPL-3.0-or-later
# SESSION-003 (#264): desktop authorization headers and rejection at execution on the real Host and
# the shipping Drogon transport composed through session_access (advisor 264.5), plus the
# bounded-http-foundation correction 23 public head rows. Opt-in
# (SUBATHON_BUILD_SESSION_003_HOST_TESTS, default OFF). One process per row: the native profile
# and the Drogon application install once per process.
if(NOT TARGET subathon_api_host_drogon OR NOT TARGET subathon_session_host)
    message(FATAL_ERROR "The SESSION-003 host rows require the successor Drogon host transport")
endif()
# The admitted registry's running identities, configured independently from the selected SDK's
# seal and profile manifest (the files the producer identity is configured from).
file(SHA256 "${sbt_drogon_root}/dependency-build.json" sbt_session_003_artifact)
file(SHA256 "${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json"
    sbt_session_003_profile)
add_executable(server_session_003_host host_tests.cpp)
set_target_properties(server_session_003_host PROPERTIES AUTOMOC ON
    BUILD_RPATH "${sbt_drogon_root}/lib")
target_include_directories(server_session_003_host PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
target_compile_definitions(server_session_003_host PRIVATE
    SESSION_003_ARTIFACT_SHA256="${sbt_session_003_artifact}"
    SESSION_003_PROFILE_SHA256="${sbt_session_003_profile}")
target_link_libraries(server_session_003_host PRIVATE subathon_api_host_drogon
    subathon_session_host subathon_bounded_http_development subathon_session_resolution
    Qt6::Test subathon_test_fixtures Sodium::Sodium)
subathon_target_options(server_session_003_host)

set(session_003_host_cases D1_cookie_path_unavailable D2_cookie_origin_unavailable
    D9_cookie_and_authorization D10_desktop_bearer_served D11_two_authorization_fields
    D11_comma_combined D12_htab_separator D12_uppercase_token D13_bearer_with_origin
    D14_no_credentials D15_unrelated_cookie D17_header_bound_first D18_unproven_edge
    D19_revoked_at_execution D19b_expired_at_execution D20_cookie_with_desktop_agent
    E1_reaches_s4_entry E2_policy_not_current E3_preflight_refused E4_unknown_route_options
    E5_token_absent_from_process_output E6_query_token_refused
    E7_last_of_128_routes_served G1_challenge_head
    G2_reauthenticate_head G3_401_without_challenge G4_challenge_on_503
    G5_reauthenticate_on_401 G6_existing_reply_unchanged G7_largest_401_head_at_w)
foreach(session_003_host_case IN LISTS session_003_host_cases)
    add_test(NAME "session-003-host.${session_003_host_case}"
        COMMAND server_session_003_host "${session_003_host_case}")
    set_tests_properties("session-003-host.${session_003_host_case}" PROPERTIES
        LABELS "session-003-host;acceptance;qt;server;loopback" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
