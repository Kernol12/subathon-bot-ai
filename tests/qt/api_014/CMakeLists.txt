# SPDX-License-Identifier: GPL-3.0-or-later
# API-014 (#603) tests stage T1 (admission and guarded access, advisor 603.26), opt-in
# (SUBATHON_BUILD_API_014_STAGE1, default OFF), run by the native job (api-host-native-debug,
# as api-013, 603.35) against the production auth host. stub.cpp: the testing::GuardedAccess seams over the host state, for
# this target only; ../api_013/stub.cpp: the shipped AuthAccess seams it reuses.
# One process per row: the native profile installs once per process (as api-013).
add_executable(server_api_014_guarded guarded_tests.cpp stub.cpp ../api_013/stub.cpp)
set_target_properties(server_api_014_guarded PROPERTIES AUTOMOC ON)
target_include_directories(server_api_014_guarded PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(server_api_014_guarded PRIVATE
    subathon_api_host_auth Qt6::Test subathon_test_fixtures)
subathon_target_options(server_api_014_guarded)

# GE §2 allowlist, typed from the M rows: purpose, M, reads, writes. revoke_console_reset has
# no stated admission route: its rows are blocked on owner item BY (603.26 point 4).
set(api_014_purposes
    "initial_owner|1|acdepr|ICDEPRL" "invitation_registration|2|acdepr|ICDEPRL"
    "recovery_code_reset|3|acpr|ACRL" "helper_reset|3|acpr|ACRL"
    "console_owner_reset|3|acpr|ACRL" "issue_setup|4|e|EL" "issue_invitation|5|ep|EL"
    "issue_helper_reset|7|apr|RL" "issue_console_reset|7|apr|RL"
    "replace_recovery_codes|9|apr|RL" "revoke_invitation|6|ep|EL" "revoke_helper_reset|8|apr|RL")
set(api_014_stages select_enrollment commit_enrollment select_recovery commit_reset select_issue
    commit_issue select_recovery_set commit_recovery_set)
set(api_014_letters a c I A C d D e E p P r R L)
set(api_014_cases A02_purpose_value:13 A02_purpose_value:255 A05_p15_fresh_original
    A06_p15_refusal_first:busy A06_p15_refusal_first:resource_limit A08_console_association
    A09_er34_held_associations
    S03_stage_value:8 S03_stage_value:255 S04_third_stage K06_p5_m3_from_p1
    K07_m3_other_account:p4 K07_m3_other_account:p5 K12_m3_m9_equal:issue_invitation_E
    K12_m3_m9_equal:recovery_code_reset_R K12_m3_m9_equal:issue_helper_reset_L
    K12_m3_m9_equal:issue_helper_reset_R K12_m3_m9_equal:revoke_helper_reset_R
    K12_m3_m9_equal:revoke_helper_reset_L
    B02_p2_before_d B03_er35 B04_er38 B08_er06:absent B08_er06:missing B09_p6_changed_entry:account
    B09_p6_changed_entry:binding B09_p6_changed_entry:revision
    O01_fresh_p10_per_stage O02_competitor_busy:er03 O02_competitor_busy:er08
    O02_competitor_busy:er09)
foreach(api_014_entry IN LISTS api_014_purposes)
    string(REPLACE "|" ";" api_014_fields "${api_014_entry}")
    list(GET api_014_fields 0 api_014_name)
    list(GET api_014_fields 1 api_014_m)
    list(GET api_014_fields 2 api_014_reads)
    list(GET api_014_fields 3 api_014_writes)
    list(APPEND api_014_cases "A01_production_admission:${api_014_name}"
         "S02_final_before_select:${api_014_name}")
    # R01: the other route of each purpose (console: issue_setup, issue_console_reset).
    if(api_014_name STREQUAL "issue_setup" OR api_014_name STREQUAL "issue_console_reset")
        list(APPEND api_014_cases "R01_route_purpose:network_${api_014_name}")
    else()
        list(APPEND api_014_cases "R01_route_purpose:console_${api_014_name}")
    endif()
    if(api_014_m GREATER 2)
        list(APPEND api_014_cases "A07_p15_not_called:${api_014_name}")
    endif()
    if(api_014_m EQUAL 1)
        set(api_014_pair select_enrollment commit_enrollment)
    elseif(api_014_m EQUAL 2)
        set(api_014_pair select_enrollment commit_enrollment)
    elseif(api_014_m EQUAL 3)
        set(api_014_pair select_recovery commit_reset)
    elseif(api_014_m EQUAL 9)
        set(api_014_pair select_recovery_set commit_recovery_set)
    else()
        set(api_014_pair select_issue commit_issue)
    endif()
    foreach(api_014_stage IN LISTS api_014_stages)
        if(NOT api_014_stage IN_LIST api_014_pair)
            list(APPEND api_014_cases "S01_stage_outside_pair:${api_014_name}_${api_014_stage}")
        endif()
    endforeach()
    foreach(api_014_letter IN LISTS api_014_letters)
        string(FIND "${api_014_reads}" "${api_014_letter}" api_014_read)
        string(FIND "${api_014_writes}" "${api_014_letter}" api_014_write)
        if(api_014_read EQUAL -1)
            list(APPEND api_014_cases "L01_allowlist:${api_014_name}_select_${api_014_letter}")
            if(api_014_write EQUAL -1)
                list(APPEND api_014_cases "L01_allowlist:${api_014_name}_final_${api_014_letter}")
            endif()
        endif()
    endforeach()
endforeach()
foreach(api_014_mode IN ITEMS m1 m2)
    foreach(api_014_answer IN ITEMS unbound production missing invalid_data read_unavailable
            resource_limit)
        list(APPEND api_014_cases "A03_p15_non_candidate:${api_014_mode}_${api_014_answer}")
    endforeach()
    list(APPEND api_014_cases "A04_p15_bound_once:${api_014_mode}"
         "K03_p3_collision:${api_014_mode}" "K04_p5_host_filled:${api_014_mode}"
         "B05_er37_found:${api_014_mode}")
    foreach(api_014_key IN ITEMS installation account)
        list(APPEND api_014_cases "K02_p3_consumer_key:${api_014_mode}_${api_014_key}")
    endforeach()
    foreach(api_014_key IN ITEMS next_installation next_account account_installation
            account_account)
        list(APPEND api_014_cases "K05_p5_consumer_key:${api_014_mode}_${api_014_key}")
    endforeach()
    foreach(api_014_key IN ITEMS installation target)
        list(APPEND api_014_cases "K08_p9_consumer_key:${api_014_mode}_${api_014_key}")
    endforeach()
endforeach()
foreach(api_014_key IN ITEMS p7_installation p7_key p7_account p11_installation p11_account
        p13_installation p13_target p14_installation p14_target)
    list(APPEND api_014_cases "K09_carried_key_m1:${api_014_key}")
endforeach()
foreach(api_014_port IN ITEMS p7 p9 p11 p13 p14)
    list(APPEND api_014_cases "K10_host_fill_visible:${api_014_port}")
endforeach()
# K11: G9's M3-M9 key comparisons, as K11_m3_m9_compare_data names them.
foreach(api_014_row IN ITEMS
        issue_setup_E_installation issue_invitation_E_installation issue_invitation_E_actor
        revoke_invitation_E_installation revoke_invitation_E_actor
        recovery_code_reset_R_installation recovery_code_reset_R_target
        issue_helper_reset_R_installation issue_helper_reset_R_target issue_helper_reset_R_actor
        revoke_helper_reset_R_installation revoke_helper_reset_R_target revoke_helper_reset_R_actor
        replace_recovery_codes_R_installation replace_recovery_codes_R_target
        replace_recovery_codes_R_actor recovery_code_reset_L_installation
        recovery_code_reset_L_target issue_setup_L_installation issue_invitation_L_installation
        issue_invitation_L_actor revoke_invitation_L_installation revoke_invitation_L_actor
        issue_helper_reset_L_installation issue_helper_reset_L_target issue_helper_reset_L_actor
        revoke_helper_reset_L_installation revoke_helper_reset_L_target
        revoke_helper_reset_L_actor replace_recovery_codes_L_installation
        replace_recovery_codes_L_target replace_recovery_codes_L_actor)
    list(APPEND api_014_cases "K11_m3_m9_compare:${api_014_row}")
endforeach()
foreach(api_014_name IN ITEMS initial_owner recovery_code_reset issue_invitation
        replace_recovery_codes)
    list(APPEND api_014_cases "S05_select_twice:${api_014_name}"
         "S06_final_while_outstanding:${api_014_name}")
endforeach()
foreach(api_014_tag IN ITEMS helper_owner console_helper code_offer)
    list(APPEND api_014_cases "M01_purpose_exact:${api_014_tag}_bound"
         "M01_purpose_exact:${api_014_tag}_unbound")
endforeach()
foreach(api_014_port IN ITEMS a c p)
    list(APPEND api_014_cases "B01_before_bound:${api_014_port}")
endforeach()
foreach(api_014_answer IN ITEMS missing invalid_data unavailable resource_limit no_absence)
    list(APPEND api_014_cases "B06_er37_no_witness:${api_014_answer}")
endforeach()
list(APPEND api_014_cases B07_er36)
foreach(api_014_variant IN ITEMS equal missing differing before_p9)
    list(APPEND api_014_cases "P01_m5_subject:${api_014_variant}")
endforeach()
# K rows of R603I-1 (advisor 603.36; table: #603 comment 7735612951).
list(APPEND api_014_cases G01_registration:no_dispatcher G01_registration:null_dispatcher
     G01_registration:unknown_key G03_console_source:moved_from G03_console_source:reused
     N00_no_release:rolled_back N00_no_release:absent N00_no_release:ended
     C15_caps:password_1024 C15_caps:password_1025 C15_caps:token_256 C15_caps:token_257
     C15_caps:stage_payload_65537 C15_caps:stage_reply_65537 C15_caps:retained_pool
     D17_deadlines:network D17_deadlines:console D19_failure:elapsed D19_failure:utc_final
     D28_lifetime_unchanged E02_utc:899999 E02_utc:900000 E02_utc:unavailable
     E03_fresh_after_drain E04_console_replace:busy E04_console_replace:after_drain
     E04_console_replace:injected_cas E10_fresh_compare:control E10_fresh_compare:recovery
     E10_fresh_compare:access E16_permit_busy:issue_setup E16_permit_busy:recovery_code_reset
     E18_edge_close_during_borrow E24_old_result E26_console_finish_unpublished E27_stop_drains
     W25_job_wipe:cancel W25_job_wipe:stop_during_borrow F01_present_then_differing
     F02_missing_stores_at_f5 F03_stage2_compares:equal F03_stage2_compares:differing
     F04_read_fails:select F04_read_fails:final F05_er40
     F06_one_read_per_stage:recovery_code_reset F06_one_read_per_stage:issue_setup
     F06_one_read_per_stage:issue_invitation T01_er20:queue_full T01_er20:cancel_before_body
     T02_er21 T03_er33 T04_er01 T06_settlement:select_finish T06_settlement:finish_twice
     T06_settlement:absent T06_settlement:complete_throws T06_settlement:outcome_unknown)
# #1266 (API-014-CODE, advisor 1266.1): the setup code (M1) through route 1-A. Twins rerun the
# shipped function unchanged with the original admitted on the real path; RealA03, RealR01,
# RealG01, RealE18, RealE27, RealT02, RealT03 and RealW25 carry the real path's oracle (R2,
# two regions); N01-N13 are new.
foreach(api_014_answer IN ITEMS unbound production missing invalid_data read_unavailable
        resource_limit)
    list(APPEND api_014_cases "RealA03_p15_non_candidate:m1_${api_014_answer}")
endforeach()
list(APPEND api_014_cases RealA04_p15_bound_once:m1 RealA05_p15_fresh_original
     RealA06_p15_refusal_first:busy RealA06_p15_refusal_first:resource_limit
     RealR01_route_purpose:network_issue_setup RealR01_route_purpose:network_issue_console_reset
     RealC15_caps:password_1024 RealC15_caps:password_1025 RealC15_caps:token_256
     RealC15_caps:token_257 RealD17_deadlines:network RealE03_fresh_after_drain
     RealE16_permit_busy:recovery_code_reset RealE18_edge_close_during_borrow RealE24_old_result
     RealE27_stop_drains RealN00_no_release:rolled_back RealN00_no_release:absent
     RealN00_no_release:ended RealO02_competitor_busy:er03 RealT04_er01
     RealD28_lifetime_unchanged RealT06_settlement:outcome_unknown
     RealG01_registration:no_dispatcher RealG01_registration:null_dispatcher
     RealG01_registration:unknown_key RealT02_er21 RealT03_er33 RealW25_job_wipe:cancel
     RealW25_job_wipe:stop_during_borrow N01_guarded_admission N02_code_cap:code_256
     N02_code_cap:code_257 N03_empty_code N04_pass2_failure N05_refused_at_io:null_pin
     N05_refused_at_io:superseded N05_refused_at_io:suspended N05_refused_at_io:body_4097
     N06_wrong_kind:guarded_at_auth N06_wrong_kind:login_at_guarded N07_production_shape
     N09_borrow_then_end:cancel N09_borrow_then_end:stop N11_login_holds_permit N12_latched
     N13_real_equals_simulated:username N13_real_equals_simulated:no_username)
foreach(api_014_case IN LISTS api_014_cases)
    add_test(NAME "api-014.${api_014_case}" COMMAND server_api_014_guarded "${api_014_case}")
    set_tests_properties("api-014.${api_014_case}" PROPERTIES
        LABELS "api-014;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
