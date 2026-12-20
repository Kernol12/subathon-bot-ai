# SPDX-License-Identifier: GPL-3.0-or-later
# #1463: desktop logout as a protected POST command route on the composed Drogon transport
# (native host selection only). Default OFF (SUBATHON_BUILD_API_013_LOGOUT_HOST_TESTS); one
# process per row because the native profile installs once per process; label
# api-013-logout-host.
if(NOT SUBATHON_BUILD_API_HOST_NATIVE_TESTS OR NOT TARGET subathon_protected_post OR
   NOT TARGET subathon_reference_http_host OR NOT TARGET subathon_session_host)
    message(FATAL_ERROR "The api-013-logout-host rows require the native host selection and the "
        "protected POST library")
endif()
# The admitted registry's running identities, as the SESSION-003 rig configures them.
file(SHA256 "${sbt_drogon_root}/dependency-build.json" sbt_api_013_logout_artifact)
file(SHA256 "${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json"
    sbt_api_013_logout_profile)
# One executable per source file; one test per row (the slot name).
function(api_013_logout_suite source)
    set(target "server_api_013_logout_${source}")
    add_executable(${target} ${source}.cpp)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${target} PRIVATE
        SESSION_003_ARTIFACT_SHA256="${sbt_api_013_logout_artifact}"
        SESSION_003_PROFILE_SHA256="${sbt_api_013_logout_profile}")
    target_link_libraries(${target} PRIVATE subathon_protected_post subathon_reference_http_host
        subathon_api_host_drogon subathon_session_host subathon_bounded_http_development
        subathon_session_resolution subathon_session_clock Qt6::Test subathon_test_fixtures
        Sodium::Sodium)
    subathon_target_options(${target})
    foreach(row IN LISTS ARGN)
        add_test(NAME "api-013-logout-host.${row}" COMMAND ${target} "${row}")
        set_tests_properties("api-013-logout-host.${row}" PROPERTIES
            LABELS "api-013-logout-host;acceptance;qt;server;loopback" TIMEOUT 180
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endfunction()
api_013_logout_suite(wire_tests lc01_logout_revokes_the_requesting_session
    lc01c_success_echoes_the_correlation lc02a_missing_credential_is_401
    lc02b_malformed_bearer_is_401 lc02c_duplicate_authorization_is_401
    lc02d_mixed_bearer_and_cookie_is_401 lc02e_revoked_session_is_401
    lc02f_expired_session_is_401 lc02g_repeated_logout_is_401 lc03a_origin_is_403
    lc03b_marker_is_403 lc03c_failure_echoes_the_correlation lc04_browser_cookie_logout_is_503
    lc05a_failing_write_is_503 lc05b_unknown_write_outcome_has_no_reply
    lc06_other_sessions_and_subathon_unchanged o11_get_on_logout_is_fixed_400
    p01_post_routes_deliver_index_and_body p03_missing_content_type_is_415
    p04_other_content_type_is_415 p05_conditional_is_400 p06_invalid_correlation_is_400
    p07_unacceptable_accept_is_406 p08_semantic_request_bound_is_431
    p11_post_on_get_route_is_fixed_400)
api_013_logout_suite(body_tests b01_extra_member_is_400 b02_array_body_is_400
    b03_unclosed_object_is_400 b04_empty_body_is_400 b05_invalid_utf8_is_400
    b06_body_over_4096_is_413 b07_body_before_origin_guard b08_body_before_credential)
