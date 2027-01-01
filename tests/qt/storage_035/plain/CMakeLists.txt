# SPDX-License-Identifier: GPL-3.0-or-later
# #738: the programs whose stores have versions 1 to 23 or come from the generic runner. They compile
# the leaf with the plain list of this folder, ahead of the archives, so the leaf with the shipped
# list is never linked (B3 and K18 of sqlite-successor-catalog-v1.md). This folder comes first in
# the include order. A name that no tree builds is no error, because each preset builds only some: a
# program with a wrong name gets the shipped list, which refuses its stores of format 1.
function(subathon_link_plain_catalog)
    foreach(target IN LISTS ARGN)
        if(TARGET ${target})
            target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp")
            target_compile_definitions(${target} PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
            target_include_directories(${target} BEFORE PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
        endif()
    endforeach()
endfunction()

subathon_link_plain_catalog(
    rates_012_stage1 server_acct_009_stage1 server_api_002_routes server_api_006_disjointness
    server_api_006_phase server_api_006_streamelements_intake server_api_006_twitch_intake
    server_api_029_stage1 server_api_030_stage1 server_api_031_stage1 server_api_036_intake
    server_application_service_acceptance server_config_1305_store server_config_1417
    server_contribution_review_acceptance server_keyed_recovery_writer
    server_milestone_006_slice2_commands server_milestone_006_slice2_owner
    server_milestone_006_slice2_settlement server_milestone_006_slice3_application
    server_milestone_006_slice3_composition server_milestone_006_slice3_recovery
    server_milestone_006_slice4_disclosure server_milestone_006_slice5_replace
    server_milestone_006_slice6_hold server_milestone_006_stage1_store
    server_milestone_group_decisions_acceptance server_milestone_group_restart_acceptance
    server_modifier_005_stage1 server_se_setup_1375_console server_session_018_echo
    server_session_018_start server_sqlite_account_sessions_acceptance
    server_sqlite_application_bundle_acceptance server_sqlite_application_hold_acceptance
    server_sqlite_application_plans_acceptance server_sqlite_contributions_acceptance
    server_sqlite_credential_catalog_acceptance server_sqlite_credentials_acceptance
    server_sqlite_delivery_catalog_acceptance server_sqlite_delivery_jobs_acceptance
    server_sqlite_financial_refunds_acceptance
    server_sqlite_milestone_target_edit_catalog_acceptance
    server_sqlite_milestone_target_edits_acceptance
    server_sqlite_modifier_activations_acceptance server_sqlite_original_claim_acceptance
    server_sqlite_permission_graph_acceptance server_sqlite_rate_catalog_enrollment_controls
    server_sqlite_rate_catalog_enrollment_fixture server_sqlite_rate_override_catalog_acceptance
    server_sqlite_rate_override_writer_acceptance server_sqlite_receipts_acceptance
    server_sqlite_reference_authority_acceptance server_sqlite_reference_capture_acceptance
    server_sqlite_retained_context_acceptance server_sqlite_work_acceptance
    server_sqlite_writer_acceptance server_sqlite_writer_ownership_regression
    server_storage_003_stage1_catalog server_storage_003_stage1_writer
    server_storage_003_w1_admission_supplement server_storage_003_w1_open_admission
    server_storage_003_w1_writer server_storage_003_w2_w4 server_storage_003_w2_w4_probes
    server_storage_021_stage1_bounds server_storage_021_stage1_controls
    server_storage_021_stage1_negative server_storage_025_clock server_storage_025_financial
    server_storage_025_heap_playback server_storage_025_heap_witness server_storage_025_intake
    server_storage_025_interruption server_storage_025_large_value server_storage_025_milestone
    server_storage_025_writer server_storage_026_stage1_catalog
    server_storage_026_stage1_receipts server_storage_026_stage1_transitions
    server_storage_027_stage1_catalog server_storage_027_stage1_commands
    server_storage_027_stage1_readers server_storage_033_stage1 server_storage_041_admission
    server_storage_041_resolution server_storage_047_latch server_storage_836_runtime
    server_storage_836_store sqlite_live_financial_refunds_tests
    server_sqlite_migration_acceptance server_twitch_001_sqlite_store_old_store
    server_api_006_streamelements_hold_old_store server_api_882_overflow_old_store
    server_api_882_repeat_old_store server_api_006_policy_old_store
    server_storage_036_readers server_storage_003_head_writers server_api_882_step_plain
    server_storage_035_rates_plain server_rates_009_plan_store server_rates_016_codec_plain)
# Its vector rows read the independent literals of v38_entry.hpp, which needs no library.
if(TARGET server_sqlite_migration_acceptance)
    target_include_directories(server_sqlite_migration_acceptance PRIVATE
        "${PROJECT_SOURCE_DIR}/core/include" "${PROJECT_SOURCE_DIR}/server/src"
        "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
endif()
# These need the native host selection.
subathon_link_plain_catalog(
    server_access_001_enrollment server_access_008_local_login server_api_010_host_tests
    server_api_010_wire_limits_tests server_api_010_wire_tests server_api_013_continuation
    server_api_013_logout_body_tests server_api_013_logout_wire_tests server_api_013_real
    server_api_013_reg_body server_api_013_reg_issue server_api_013_reg_wire
    server_api_013_resources server_api_013_settlement server_api_014_guarded
    server_api_023_host_consumer server_api_040_cutoff server_api_040_fence
    server_api_040_ordered server_api_040_stop server_api_host_acceptance
    server_session_002_host server_session_012_budget server_session_012_dual
    server_session_012_gap server_session_clock_acceptance server_storage_047_host_latch
    server_access_001b_old_store session_012_edge_host api_host_probe)
