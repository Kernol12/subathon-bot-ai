# SPDX-License-Identifier: GPL-3.0-or-later
# ACCESS-001 (#245): the identity-enrollment rows (docs/contracts/identity-enrollment-v1.md §9),
# built with the API-014 suite (SUBATHON_BUILD_API_014_STAGE1) and run by the native job
# (api-host-native-debug) against the production auth host. It reuses the API-014 rig and its
# test-only seams (../api_014/stub.cpp, ../api_013/stub.cpp). One process per row.
add_executable(server_access_001_enrollment enrollment_tests.cpp ../api_014/stub.cpp
    ../api_013/stub.cpp)
set_target_properties(server_access_001_enrollment PROPERTIES AUTOMOC ON)
target_include_directories(server_access_001_enrollment PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}/../api_014")
target_link_libraries(server_access_001_enrollment PRIVATE
    subathon_identity_enrollment Qt6::Test Qt6::Network subathon_test_fixtures Sodium::Sodium)
subathon_target_options(server_access_001_enrollment)

set(access_001_cases F01_fold_and_digest F02_refused:len25 F02_refused:len27 F02_refused:I
    F02_refused:L F02_refused:O F02_refused:U F02_refused:hyphen F02_refused:space
    F03_recovery_split E07a_username_length E07b_username_first_byte E07c_username_other_bytes
    E11a_password_length E11b_password_multibyte D02_username_folding C01_issue
    C02_owner_exists C03_replace C04_other_uid
    C05_request:extra_field C05_request:password C05_request:trusted C06_lost_output C07_busy
    C08_two_codes C09_rollback C10_finish_auth_unpublished C11_second_busy C12_cli:code
    C12_cli:refusal E01_enroll E02_expired E03_wrong_digest E04_replaced E05_owner_exists
    E06_replay E08_key_bound E09_native_failure E10_stored_forms E11c_policy:7 E11c_policy:8
    E11c_policy:1025 E12_console_after E13_output_unavailable)
foreach(access_001_case IN LISTS access_001_cases)
    add_test(NAME "access-001.${access_001_case}"
        COMMAND server_access_001_enrollment "${access_001_case}")
    set_tests_properties("access-001.${access_001_case}" PROPERTIES
        LABELS "access-001;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
