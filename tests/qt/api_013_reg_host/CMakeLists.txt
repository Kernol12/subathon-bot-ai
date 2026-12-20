# SPDX-License-Identifier: GPL-3.0-or-later
# API-013-REG (#1280) part B, host rows: the AUTH routes on the real Host and the shipping Drogon
# transport over loopback (wire and body executables, on the SESSION-003 rig) and the production
# login issue parts on the ACCESS-008 rig (issue executable). Opt-in
# (SUBATHON_BUILD_API_013_REG_HOST_TESTS, default OFF). One process per row: the native profile
# and the Drogon application install once per process.
if(NOT TARGET subathon_auth_routes OR NOT TARGET subathon_session_host)
    message(FATAL_ERROR "The API-013-REG host rows require the AUTH routes and the Drogon host")
endif()
file(SHA256 "${sbt_drogon_root}/dependency-build.json" sbt_api_013_reg_artifact)
file(SHA256 "${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json"
    sbt_api_013_reg_profile)

foreach(api_013_reg_exe IN ITEMS wire body)
    set(api_013_reg_target server_api_013_reg_${api_013_reg_exe})
    add_executable(${api_013_reg_target} ${api_013_reg_exe}_tests.cpp ../api_013/stub.cpp)
    set_target_properties(${api_013_reg_target} PROPERTIES AUTOMOC ON
        BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${api_013_reg_target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/../api_013")
    target_compile_definitions(${api_013_reg_target} PRIVATE
        SESSION_003_ARTIFACT_SHA256="${sbt_api_013_reg_artifact}"
        SESSION_003_PROFILE_SHA256="${sbt_api_013_reg_profile}")
    target_link_libraries(${api_013_reg_target} PRIVATE subathon_auth_routes
        subathon_session_host subathon_bounded_http_development subathon_session_resolution
        Qt6::Test Qt6::Sql subathon_test_fixtures Sodium::Sodium)
    subathon_target_options(${api_013_reg_target})
endforeach()

add_executable(server_api_013_reg_issue issue_tests.cpp ../api_013/stub.cpp)
set_target_properties(server_api_013_reg_issue PROPERTIES AUTOMOC ON)
target_include_directories(server_api_013_reg_issue PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../api_013")
target_link_libraries(server_api_013_reg_issue PRIVATE subathon_auth_routes subathon_local_login
    subathon_api_host_auth subathon_session_lifecycle Qt6::Test Qt6::Sql subathon_test_fixtures
    Sodium::Sodium)
subathon_target_options(server_api_013_reg_issue)

set(api_013_reg_wire_cases HB02_login_reaches_dispatcher HB03_owner_setup_reaches_m1
    HB04_no_budget_fixed_503 HB07_login_token_reply HB07_login_token_correlation_echo
    HB12_emitter_without_original_unknown HB08_refusal_403 HB08_refusal_403_correlation_echo
    Q5_invalid_correlation_fixed_503 HB09_origin_only_403 HB09_marker_only_403
    HB09_browser_pair_503 HB10_stray_authorization_ignored HB11_busy_permit_503
    HB13_owner_setup_codes_reply HB14_owner_setup_end_without_reply_503 HB15_remember_true_503
    HB15_reauthenticate_503 HB16_get_fixed_400 HB17_shared_elapsed_source
    HE2_setup_configured_origin_admitted HE2_setup_no_marker_admitted
    HE2_setup_foreign_origin_403 HE2_setup_bad_marker_403 AD1_login_adapter_measure_decode
    AD2_login_adapter_refuses_remember_true HB06_login_adapter_wrong_span_writes_nothing
    AD3_owner_setup_adapter HB07_emitter_bound_to_own_original)
set(api_013_reg_body_cases HB05_login_body_fixed_503:invalid-utf8 HB05_login_body_fixed_503:bom
    HB05_login_body_fixed_503:lone-surrogate HB05_login_body_fixed_503:syntax
    HB05_login_body_fixed_503:duplicate-key HB05_login_body_fixed_503:trailing-value
    HB05_login_body_fixed_503:extra-member HB05_login_body_fixed_503:missing-member
    HB05_login_body_fixed_503:wrong-type HB05_login_body_fixed_503:password-1025
    HB05_setup_body_fixed_503:duplicate-key HB05_setup_body_fixed_503:missing-code
    HB05_body_over_ceiling_413)
set(api_013_reg_issue_cases HB07_accepted_login_issues_and_publishes
    HB12_delivery_unknown_not_repeated HB07_start_original_keeps_its_emitter)
foreach(api_013_reg_exe IN ITEMS wire body issue)
    foreach(api_013_reg_case IN LISTS api_013_reg_${api_013_reg_exe}_cases)
        set(api_013_reg_name "api-013-reg-host.${api_013_reg_exe}.${api_013_reg_case}")
        add_test(NAME "${api_013_reg_name}"
            COMMAND server_api_013_reg_${api_013_reg_exe} "${api_013_reg_case}")
        set_tests_properties("${api_013_reg_name}" PROPERTIES
            LABELS "api-013-reg-host;acceptance;qt;server;loopback" TIMEOUT 180
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endforeach()
