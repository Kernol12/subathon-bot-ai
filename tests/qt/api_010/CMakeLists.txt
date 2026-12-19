# SPDX-License-Identifier: GPL-3.0-or-later
# API-010 (#560): the reference HTTP profile. Two default-OFF selections:
# - SUBATHON_BUILD_API_010_TESTS: the pure rows (negotiate processor, snapshot encoder and reply
#   mapping, in-flight gate), one complete Qt runner each, label api-010.
# - SUBATHON_BUILD_API_010_HOST_TESTS: the Host rows over real SQL and the wire rows on the
#   composed Drogon transport (native host selection only), one process per row because the
#   native profile installs once per process, label api-010-host.
if(SUBATHON_BUILD_API_010_TESTS)
    if(NOT TARGET subathon_reference_http OR NOT TARGET subathon_protected_route)
        message(FATAL_ERROR "The api-010 rows require the reference HTTP libraries")
    endif()
    subathon_add_qt_suite(server_api_010_negotiate
        NAME api-010-negotiate
        SOURCES negotiate_tests.cpp
        LIBRARIES subathon_reference_http
        LABELS "api-010;acceptance;qt;server" TIMEOUT 60)
    subathon_add_qt_suite(server_api_010_snapshot
        NAME api-010-snapshot
        SOURCES snapshot_tests.cpp
        LIBRARIES subathon_reference_http subathon_protected_route
        LABELS "api-010;acceptance;qt;server" TIMEOUT 60)
endif()

if(SUBATHON_BUILD_API_010_HOST_TESTS)
    if(NOT SUBATHON_BUILD_API_HOST_NATIVE_TESTS OR NOT TARGET subathon_reference_http_host OR
       NOT TARGET subathon_api_host_drogon OR NOT TARGET subathon_session_host)
        message(FATAL_ERROR "The api-010 host rows require the reference host libraries and the "
            "successor Drogon host transport")
    endif()
    # The admitted registry's running identities, as the SESSION-003 rig configures them.
    file(SHA256 "${sbt_drogon_root}/dependency-build.json" sbt_api_010_artifact)
    file(SHA256 "${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json"
        sbt_api_010_profile)
    # One executable per source file; one test per row (the slot name).
    function(api_010_host_suite source)
        set(target "server_api_010_${source}")
        add_executable(${target} ${source}.cpp)
        set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
        target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
        target_compile_definitions(${target} PRIVATE
            SESSION_003_ARTIFACT_SHA256="${sbt_api_010_artifact}"
            SESSION_003_PROFILE_SHA256="${sbt_api_010_profile}")
        target_link_libraries(${target} PRIVATE subathon_reference_http_host
            subathon_api_host_drogon subathon_session_host subathon_bounded_http_development
            subathon_session_resolution subathon_session_clock Qt6::Test subathon_test_fixtures
            Sodium::Sodium)
        subathon_target_options(${target})
        foreach(row IN LISTS ARGN)
            add_test(NAME "api-010-host.${row}" COMMAND ${target} "${row}")
            set_tests_properties("api-010-host.${row}" PROPERTIES
                LABELS "api-010-host;acceptance;qt;server;loopback" TIMEOUT 180
                ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
        endforeach()
    endfunction()
    api_010_host_suite(host_tests r01_committed_snapshot_is_200 r02_encoder_refusal_is_503
        r03_missing_grant_is_403 r03b_missing_grant_without_head_is_403
        r04a_revoked_session_is_401 r04b_expired_session_is_401 r05a_no_head_is_503
        r05b_finished_head_is_503 r06_failing_read_is_503 r07_busy_begin_is_503
        r09_unknown_outcome_has_no_reply
        r10_epoch_rotation_refuses_old_session r12_refused_forward_has_no_reply
        p02_old_session_has_no_reauthentication_header p04_clock_unavailable_is_503
        p05_capability_off_is_503_without_state b1_undecodable_input_has_no_reply)
    api_010_host_suite(wire_tests p01_anonymous_is_401 p03_policy_not_current_is_503
        p06_65th_in_flight_is_503 p07_browser_cookie_is_503 w01_success_head w02_401_head
        w03_cookie_without_marker_or_bearer_with_origin_is_403
        w04_duplicate_or_mixed_credentials_are_401 w07_get_with_body_is_400
        w09_negotiate_over_the_wire w10_capability_off_is_503
        c1_conditional_and_range_fields_are_400 c2_content_type_on_get_is_400
        c3_bad_correlation_is_400 c4_content_encoding_is_400
        b2_route_byte_4_is_closed_without_admission)
    api_010_host_suite(wire_limits_tests w05_cookie_pairs w06_semantic_request_bound)
endif()
