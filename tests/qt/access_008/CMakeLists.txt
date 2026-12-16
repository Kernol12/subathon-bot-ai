# SPDX-License-Identifier: GPL-3.0-or-later
# ACCESS-008 (#585): the local-login owner rows of the PR case table, opt-in
# (SUBATHON_BUILD_ACCESS_008_TESTS, default OFF) with the API-013 suite, run by the native job
# (api-host-native-debug). The rig reuses the API-013 fixture and its test-only seams
# (../api_013/stub.cpp). One process per row: the native profile installs once per process.
add_executable(server_access_008_local_login local_login_tests.cpp ../api_013/stub.cpp)
set_target_properties(server_access_008_local_login PROPERTIES AUTOMOC ON)
target_include_directories(server_access_008_local_login PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}/../api_013")
target_link_libraries(server_access_008_local_login PRIVATE
    subathon_local_login subathon_api_host_auth Qt6::Test Qt6::Sql subathon_test_fixtures
    Sodium::Sodium)
subathon_target_options(server_access_008_local_login)

set(access_008_cases L01_accept_empty L02_accept_hashcat L03_wrong_password L04_nul_password
    L05_no_local_credential L06_access_disabled L07_unknown_username L07_installation_changed
    L09_L12_directory_failure:invalid_username L09_L12_directory_failure:unavailable
    L09_L12_directory_failure:resource_limit L10_stored_record:malformed
    L10_stored_record:unsupported L11_cost_above_admitted
    L13_L16_stale_before_accept:L13_reset
    L13_L16_stale_before_accept:L14_same_revision_new_bytes
    L13_L16_stale_before_accept:L15_disabled L13_L16_stale_before_accept:L16_account_epoch
    L13_L16_stale_before_accept:L16_account_revision
    L17_L18_comparison_fails:L17_installation_epoch
    L17_L18_comparison_fails:L17_installation_revision
    L17_L18_comparison_fails:L18_directory_rebound L19_L21_L23_no_acceptance:L19_disconnected
    L19_L21_L23_no_acceptance:L21_clock_unavailable L19_L21_L23_no_acceptance:L23_policy_changed
    L22_freshness:301000 L22_freshness:301001 L22_freshness:999 L24_upgrade_not_needed
    L25_upgrade_saved L27_reset_between_checks
    L28_L42_reset_before_save:L28_reset_wins L28_L42_reset_before_save:L42_no_success_after_stale
    L29_installation_changed_before_save L30_save_ack_lost L33_lineage_isolated L34_busy_permit
    L35_registry_full L36_password_size:1024 L36_password_size:1025 L37_cancel_while_waiting
    L38_disconnect_during_native L39_worker_own_deadline L40_stop_during_source
    L41_refusal_sweep:wrong L41_refusal_sweep:nul L41_refusal_sweep:no_credential
    L41_refusal_sweep:disabled L41_refusal_sweep:unknown_username
    L41_refusal_sweep:stale_accept L41_refusal_sweep:stale_check
    L41_refusal_sweep:stale_save L43_stage_kinds L44_recovery_epoch L45_reservation:committed
    L45_reservation:rolled_back L45_reservation:not_started L45_reservation:outcome_unknown
    L46_after_request_end:request_ended L46_after_request_end:other_owner L47_retention_299999
    L48_retention_300000 L49_reserved_not_retired L50_retired_handle)
foreach(access_008_case IN LISTS access_008_cases)
    add_test(NAME "access-008.${access_008_case}"
        COMMAND server_access_008_local_login "${access_008_case}")
    set_tests_properties("access-008.${access_008_case}" PROPERTIES
        LABELS "access-008;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
