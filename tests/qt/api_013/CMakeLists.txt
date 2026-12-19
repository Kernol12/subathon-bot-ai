# SPDX-License-Identifier: GPL-3.0-or-later
# API-013 (#600) acceptance, opt-in (SUBATHON_BUILD_API_013_STAGE1, default OFF), run by the
# native job against the production auth host. stub.cpp: the testing::AuthAccess seam
# definitions for these targets only (Q600-I1); the auth surface is subathon_api_host_auth.
# One process per row: the native profile installs once per process (as api-host).
add_executable(server_api_013_continuation continuation_tests.cpp stub.cpp)
set_target_properties(server_api_013_continuation PROPERTIES AUTOMOC ON)
target_include_directories(server_api_013_continuation PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(server_api_013_continuation PRIVATE
    subathon_api_host_auth Qt6::Test subathon_test_fixtures)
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
        A17_stale_unchanged:refusal A17_stale_unchanged:success A18_ordered_race
        A19_refusal_leaves_peer_markable:no_producer A19_refusal_leaves_peer_markable:busy
        A20_reply_reservation:slots A20_reply_reservation:capacity A20_reply_reservation:excess
        A21_control_charge)
    add_test(NAME "api-013.${api_013_case}" COMMAND server_api_013_continuation "${api_013_case}")
    set_tests_properties("api-013.${api_013_case}" PROPERTIES
        LABELS "api-013;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
# T1b: policy, cancellation, stop, settlement and finish (its own tests stage).
add_executable(server_api_013_settlement settlement_tests.cpp stub.cpp)
set_target_properties(server_api_013_settlement PROPERTIES AUTOMOC ON)
target_include_directories(server_api_013_settlement PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(server_api_013_settlement PRIVATE
    subathon_api_host_auth Qt6::Test subathon_test_fixtures)
subathon_target_options(server_api_013_settlement)
foreach(api_013_case IN ITEMS
        B01_handoff_deadline:12999 B01_handoff_deadline:13000 B02_policy_changed:before_post
        B02_policy_changed:before_entry
        B03_revoked_during_read:disconnect B03_revoked_during_read:stop
        B03_revoked_during_read:policy B04_guard_provenance:foreign
        B04_guard_provenance:superseded B05_installation_rebind:a_save_E
        B05_installation_rebind:b_read_F B05_installation_rebind:c_expected_F
        B06_missing_directory B07_disconnect_before_entry:before_writer
        B07_disconnect_before_entry:writer_accepted B08_stop:before_post B08_stop:queued
        B08_stop:pipeline_live B09_commit_uncertainty:commit_ack
        B09_commit_uncertainty:rollback_ack B09_commit_uncertainty:after_cancel
        B10_abnormal_envelope:absent
        B10_abnormal_envelope:throws B11_teardown_drain B12_early_edge_closure
        B13_no_dispatcher B14_settle_throws
        B15_stage_at_lease B16_record_pool_full_later_stage
        B17_foreign_phase:handle_upgrade_read B17_foreign_phase:handle_upgrade_check_before
        B17_foreign_phase:handle_upgrade_check_after B17_foreign_phase:handle_save_upgrade
        B17_foreign_phase:handle_value_6 B17_foreign_phase:handle_value_255
        B17_foreign_phase:completion_upgrade_read B17_foreign_phase:completion_upgrade_check_before
        B17_foreign_phase:completion_upgrade_check_after B17_foreign_phase:completion_save_upgrade
        B17_foreign_phase:completion_value_6 B17_foreign_phase:completion_value_255
        B18_registered_phase B19_reauthentication_unregistered)
    add_test(NAME "api-013.${api_013_case}" COMMAND server_api_013_settlement "${api_013_case}")
    set_tests_properties("api-013.${api_013_case}" PROPERTIES
        LABELS "api-013;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
# T1c: secrets, elapsed time, limits and copies (its own tests stage, advisor 600.13).
add_executable(server_api_013_resources resources_tests.cpp stub.cpp)
set_target_properties(server_api_013_resources PROPERTIES AUTOMOC ON)
target_include_directories(server_api_013_resources PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(server_api_013_resources PRIVATE
    subathon_api_host_auth Qt6::Test subathon_test_fixtures)
subathon_target_options(server_api_013_resources)
foreach(api_013_case IN ITEMS
        C01_writer_admission_refused:queue_full C01_writer_admission_refused:not_open
        C01_writer_admission_refused:shutting_down C02_password_size:1024
        C02_password_size:1025 C03_job_wipe:nul C03_job_wipe:empty C03_job_wipe:cancelled
        C04_elapsed_rest:overflow C04_elapsed_rest:queued C04_elapsed_rest:cross_thread
        C05_scope_misuse:retained_clock C05_scope_misuse:foreign_thread
        C05_scope_misuse:elapsed_revoked C05_scope_misuse:reentrant C06_cumulative_copies
        C07_invalid_options:zero
        C07_invalid_options:inequality C08_stage_after_cancel C09_control_profile:over
        C09_control_profile:exact C09_control_profile:sum C10_worker_elapsed:holder
        C10_worker_elapsed:foreign C10_worker_elapsed:revoked C10_worker_elapsed:concurrent
        C11_reader_lifetime:returned_same C11_reader_lifetime:holder_exited
        C11_reader_lifetime:second_worker C11_reader_lifetime:second_qt
        C11_reader_lifetime:work_ended C11_reader_lifetime:cancelled
        C11_reader_lifetime:host_revoked C11_reader_lifetime:peer_closed
        C11_reader_lifetime:second_io C11_reader_lifetime:job_freed
        C11_reader_lifetime:second_facade_worker C12_other_borrow:returned_same_qt
        C12_other_borrow:returned_same_worker C12_other_borrow:holder_exited_qt
        C12_other_borrow:holder_exited_worker C12_other_borrow:second_facades_qt
        C12_other_borrow:second_facades_worker C13_same_worker_borrow:returned_a
        C13_same_worker_borrow:later_borrow C14_work_ended_other_borrow:other_qt
        C14_work_ended_other_borrow:other_worker C15_revoked_pending:worker_regression
        C15_revoked_pending:io_regression C15_revoked_pending:source_failed
        C16_floor_pairs:w_x C16_floor_pairs:io_w C16_floor_pairs:qt_w C16_floor_pairs:w_io
        C16_floor_pairs:w_qt C16_floor_pairs:io_qt C17_floor_scope:w_two_borrows
        C17_floor_scope:other_job C18_moved_borrow C30_retired_io:value C30_retired_io:failed
        C30_retired_io:regression C30_retired_io:obtain C31_worker_floors:bound
        C31_worker_floors:job_retired C31_worker_floors:f7 C32_thread_exit_read)
    list(APPEND api_013_resources_cases "${api_013_case}")
endforeach()
list(APPEND api_013_resources_cases C33_worker_prune) # #1225
list(APPEND api_013_resources_cases C34_kept_request:one C34_kept_request:two
     C35_unavailable_floor) # #1225 V1225-1, V1225-2
list(APPEND api_013_resources_cases C36_worker_order) # #1225 V1225R-1
foreach(api_013_case IN ITEMS host_gone job_freed own_returned foreign cancelled revoked_pending
        host_destroyed_live)
    list(APPEND api_013_resources_cases "C19_before_forwarding:${api_013_case}")
endforeach()
foreach(api_013_case IN ITEMS
        io_ret_pal_wend_fail o_copy_fail o_mv_copy o_mv_copy_fail o_mv_fail o_mvo_copy
        o_mvo_copy_fail o_mvo_fail o_ob_copy o_ob_copy_fail o_ob_fail o_pal_copy o_pal_copy_fail
        o_pal_mv o_pal_mv_copy o_pal_mv_copy_fail o_pal_mv_fail o_pal_ob o_pal_ob_copy
        o_pal_ob_copy_fail o_pal_ob_fail o_pbl_copy o_pbl_copy_fail o_pbl_fail o_pbl_mv
        o_pbl_mv_copy o_pbl_mv_copy_fail o_pbl_mv_fail o_pbl_mvo o_pbl_mvo_copy
        o_pbl_mvo_copy_fail o_pbl_mvo_fail o_ret_newo_fail qt_ret_fail x_mv_fail x_mvo_fail x_ob
        x_ob_fail x_pal_fail x_par x_par_fail x_pbl x_pbl_fail x_pbl_ob x_pbl_ob_fail x_pbr
        x_pbr_fail)
    list(APPEND api_013_resources_cases "C21_reader_cells:${api_013_case}")
endforeach()
# C20 rows, as C20_floor_order_data names them: every ordered pair of different readers, and
# each reader with itself through each path, under each obtaining order.
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_first IN ITEMS qt io w x y)
        foreach(api_013_second IN ITEMS qt io w x y)
            if(NOT api_013_first STREQUAL api_013_second)
                set(api_013_paths "")
            elseif(api_013_first MATCHES "^(qt|io)$")
                set(api_013_paths same_ facade_)
            else()
                set(api_013_paths same_ copy_ facade_ borrow_)
            endif()
            foreach(api_013_path IN ITEMS ${api_013_paths} "")
                if(api_013_path STREQUAL "" AND api_013_first STREQUAL api_013_second)
                    continue()
                endif()
                list(APPEND api_013_resources_cases
                     "C20_floor_order:${api_013_first}_${api_013_second}_${api_013_path}${api_013_order}")
            endforeach()
        endforeach()
    endforeach()
endforeach()
# C22 rows (T600I-37), as C22_floor_read_order_data names them: three reads, under each
# obtaining order.
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_reads IN ITEMS w_qt_x w_io_x w_x_y w_x_x w_x_y_dn w_x_w_dn w_qt_w_dn
            qt_x_qt_dn qt_io_qt_dn io_x_io_dn w_io_w_dn io_qt_io_dn)
        list(APPEND api_013_resources_cases "C22_floor_read_order:${api_013_reads}_${api_013_order}")
    endforeach()
endforeach()
# C23 rows (V600I-6, 600.34), as C23_floor_interleave_data names them. Each pair item is
# F_I_others: N is F, I or one of the others; t takes every value of the height.
set(api_013_t_lo 39 40 45 50 51)
set(api_013_t_eq 49 50 51)
set(api_013_t_hi 49 50 99 100 101)
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_pair IN ITEMS w_x_qt_io_y w_qt_io_x w_io_qt_x qt_x_io_w qt_io_w io_x_qt_w
            io_qt_w)
        string(REPLACE "_" ";" api_013_next "${api_013_pair}")
        list(GET api_013_next 0 api_013_f)
        list(GET api_013_next 1 api_013_i)
        foreach(api_013_height IN ITEMS lo eq hi)
            foreach(api_013_n IN LISTS api_013_next)
                foreach(api_013_t IN LISTS api_013_t_${api_013_height})
                    list(APPEND api_013_resources_cases
                         "C23_floor_interleave:${api_013_f}_${api_013_i}_${api_013_n}_${api_013_height}_t${api_013_t}_${api_013_order}")
                endforeach()
            endforeach()
        endforeach()
    endforeach()
endforeach()
# C24 rows (600.34 sweep), as C24_floor_events_data names them.
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_reader IN ITEMS qt io w)
        foreach(api_013_event IN ITEMS wobtain xobtain qtobtain ioobtain take xreturn work_end
                stray copy)
            foreach(api_013_kind IN ITEMS drop kept)
                list(APPEND api_013_resources_cases
                     "C24_floor_events:${api_013_reader}_${api_013_event}_${api_013_kind}_${api_013_order}")
            endforeach()
        endforeach()
    endforeach()
endforeach()
# C25 rows (D8 of the round-10 sweep), as C25_floor_crowd_data names them.
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_reader IN ITEMS qt io w x y)
        foreach(api_013_kind IN ITEMS others repeat)
            foreach(api_013_count IN ITEMS 2 3 4)
                foreach(api_013_height IN ITEMS lo hi)
                    list(APPEND api_013_resources_cases
                         "C25_floor_crowd:${api_013_reader}_${api_013_kind}${api_013_count}_${api_013_height}_${api_013_order}")
                endforeach()
            endforeach()
        endforeach()
    endforeach()
endforeach()
# C26 rows (600.36), as C26_floor_event_runs_data names them: runs of 2-4 events.
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_reader IN ITEMS qt io w)
        foreach(api_013_run IN ITEMS wobtain_wobtain take_take xreturn_yreturn take_xreturn
                wobtain_take_xreturn take_take_take qtobtain_ioobtain_take_work_end
                xobtain_xreturn_take_wobtain wobtain_wobtain_wobtain_wobtain copy_copy
                stray_stray stray_stray_stray stray_take_stray)
            foreach(api_013_kind IN ITEMS drop kept)
                list(APPEND api_013_resources_cases
                     "C26_floor_event_runs:${api_013_reader}_${api_013_run}_${api_013_kind}_${api_013_order}")
            endforeach()
        endforeach()
    endforeach()
endforeach()
# C27 rows (round 11, T600I-43 to -46), as C27_floor_cases_data names them; the cases come from
# the round-11 case table's rows11.py.
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_reader IN ITEMS qt io w)
        foreach(api_013_run IN ITEMS
                srd xret_fl_m3 xret_fl_m3_m3 xrd_xret_fl_m3 fl_wret0_wm3_wnew fl_xfac xrd_fl_xfac
                fl_wfac wrd_fl_wfac xret_fl_srd_m3_xfac xret_fl_xfac_m3_srd fl_oo_wobt fl_wobt_oo
                fl_xrd_wobt fl_wobt_xrd fl_oo_xobt fl_xobt_oo fl_xrd_xobt fl_xobt_xrd fl_oo_qobt
                fl_qobt_oo fl_xrd_qobt fl_qobt_xrd fl_oo_iobt fl_iobt_oo fl_xrd_iobt fl_iobt_xrd
                fl_oo_take fl_take_oo fl_xrd_take fl_take_xrd fl_oo_xret fl_xret_oo fl_xrd_xret
                fl_oo_work fl_work_oo fl_xrd_work fl_work_xrd fl_oo_qcpy0 fl_qcpy0_oo fl_xrd_qcpy0
                fl_qcpy0_xrd fl_oo_qend1 fl_qend1_oo fl_xrd_qend1 fl_qobt fl_iobt fl_wobt fl_xobt
                fl_sobt fl_take fl_itake fl_wtake fl_xtake fl_stake take_fl_qtret take_fl_itret
                take_fl_wtret take_fl_xtret take_fl_stret fl_take_qtret fl_take_itret fl_take_wtret
                fl_take_xtret fl_take_stret fl_wret0_wnew fl_work fl_iwork fl_wwork fl_xwork
                fl_swork fl_qcpy0_cend fl_qcpy1_cend fl_icpy0_cend fl_icpy1_cend fl_wcpy0_cend
                fl_wcpy1_cend fl_xcpy0_cend fl_xcpy1_cend fl_scpy0_cend fl_scpy1_cend fl_qasg
                fl_iasg fl_wasg fl_xasg fl_sasg fl_wobt_qend0 fl_wobt_iend0 fl_wobt_wend0
                fl_wobt_xend0 fl_wobt_send0 fl_qend1 fl_iend1 fl_wend1 fl_xend1 fl_send1 fl_srd_take
                fl_take_srd fl_srd_wobt fl_wobt_srd fl_srd_qcpy0 fl_qcpy0_srd fl_srd_qend1
                fl_qend1_srd xret_fl_m3_take xret_fl_take_m3 xret_fl_m3_wobt xret_fl_wobt_m3
                xret_fl_m3_qcpy0 xret_fl_qcpy0_m3 xret_fl_m3_qend1 fl_xfac_take fl_take_xfac
                fl_xfac_wobt fl_wobt_xfac fl_xfac_qcpy0 fl_qcpy0_xfac fl_xfac_qend1 fl_qend1_xfac
            )
            foreach(api_013_height IN ITEMS hi lo)
                foreach(api_013_kind IN ITEMS drop kept)
                    list(APPEND api_013_resources_cases
                         "C27_floor_cases:${api_013_reader}_${api_013_run}_${api_013_height}_${api_013_kind}_${api_013_order}")
                endforeach()
            endforeach()
        endforeach()
    endforeach()
endforeach()
# C28 rows (round 12, T600I-47 to -50), as C28_floor_ops_data names them; the cases come from
# the round-12 matrix's rows12.py.
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_reader IN ITEMS qt io w)
        foreach(api_013_run IN ITEMS
                fl_qmv0 fl_qmv0_qhret_wnew fl_qmv0_qmfend0 fl_qmv1 fl_qmv1_qhret fl_qmv1_qmfend1
                take_fl_qmvat0 take_fl_qmvat1 take_fl_qmva0t_wnew take_fl_qmva1t fl_qmva01_wnew
                fl_qmva10 fl_imv0 fl_imv0_ihret_wnew fl_imv0_imfend0 fl_imv1 fl_imv1_ihret
                fl_imv1_imfend1 take_fl_imvat0 take_fl_imvat1 take_fl_imva0t_wnew take_fl_imva1t
                fl_imva01_wnew fl_imva10 fl_wmv0 fl_wmv0_whret_wnew fl_wmv0_wmfend0 fl_wmv1
                fl_wmv1_whret fl_wmv1_wmfend1 take_fl_wmvat0 take_fl_wmvat1 take_fl_wmva0t_wnew
                take_fl_wmva1t fl_wmva01_wnew fl_wmva10 fl_xmv0 fl_xmv0_xhret_wnew fl_xmv0_xmfend0
                fl_xmv1 fl_xmv1_xhret fl_xmv1_xmfend1 take_fl_xmvat0 take_fl_xmvat1
                take_fl_xmva0t_wnew take_fl_xmva1t fl_xmva01_wnew fl_xmva10 fl_smv0
                fl_smv0_shret_wnew fl_smv0_smfend0 fl_smv1 fl_smv1_shret fl_smv1_smfend1
                take_fl_smvat0 take_fl_smvat1 take_fl_smva0t_wnew take_fl_smva1t fl_smva01_wnew
                fl_smva10 fl_xmv0_xfac fl_xmv0_xobth_xrd fl_srd_srd fl_srd_srd_srd xret_fl_m3_m3_m3
                xrd_xret_fl_m3_m3 xrd_xret_fl_m3_m3_m3 fl_xfac_xfac fl_xfac_xfac_xfac
                xrd_fl_xfac_xfac xrd_fl_xfac_xfac_xfac fl_wret0_wm3_wm3_wnew
                fl_wret0_wm3_wm3_wm3_wnew wrd_fl_wret0_wm3_wnew wrd_fl_wret0_wm3_wm3_wnew
                wrd_fl_wret0_wm3_wm3_wm3_wnew fl_wfac_wfac fl_wfac_wfac_wfac wrd_fl_wfac_wfac
                wrd_fl_wfac_wfac_wfac fl_wobt_qasgl0 fl_qasgs0 fl_qasgl1 fl_qasgself fl_wobt_iasgl0
                fl_iasgs0 fl_iasgl1 fl_iasgself fl_wobt_wasgl0 fl_wasgs0 fl_wasgl1 fl_wasgself
                fl_wobt_xasgl0 fl_xasgs0 fl_xasgl1 fl_xasgself fl_wobt_sasgl0 fl_sasgs0 fl_sasgl1
                fl_sasgself fl_qcpy0_oo_cend fl_qcpy0_cend_oo fl_qcpy0_xrd_cend fl_qcpy0_cend_xrd
                fl_oo_qasg fl_qasg_oo fl_xrd_qasg fl_qasg_xrd fl_wobt_oo_qasgl0 fl_wobt_qasgl0_oo
                fl_wobt_xrd_qasgl0 fl_wobt_qasgl0_xrd fl_oo_qasgs0 fl_qasgs0_oo fl_xrd_qasgs0
                fl_qasgs0_xrd fl_oo_qasgl1 fl_qasgl1_oo fl_xrd_qasgl1 fl_oo_qasgself fl_qasgself_oo
                fl_xrd_qasgself fl_qasgself_xrd fl_wobt_oo_qend0 fl_wobt_qend0_oo fl_wobt_xrd_qend0
                fl_wobt_qend0_xrd take_fl_oo_qtret take_fl_qtret_oo take_fl_xrd_qtret
                take_fl_qtret_xrd fl_oo_itake fl_itake_oo fl_xrd_itake fl_itake_xrd fl_oo_iwork
                fl_iwork_oo fl_xrd_iwork fl_iwork_xrd fl_oo_istat fl_istat_oo fl_xrd_istat
                fl_istat_xrd fl_oo_wpw0 fl_wpw0_oo fl_xrd_wpw0 fl_wpw0_xrd fl_oo_qmv1 fl_qmv1_oo
                fl_xrd_qmv1 fl_qmv1_xrd fl_qmv1_oo_qhret fl_qmv1_qhret_oo fl_qmv1_xrd_qhret
                fl_qmv1_oo_qmfend1 fl_qmv1_qmfend1_oo fl_qmv1_xrd_qmfend1 fl_qmv1_qmfend1_xrd
                take_fl_oo_qmvat1 take_fl_qmvat1_oo take_fl_xrd_qmvat1 take_fl_qmvat1_xrd fl_oo_hmv
                fl_hmv_oo fl_xrd_hmv fl_hmv_xrd fl_qasg_qasg fl_qasg_qasg_qasg fl_qmv1_qmv0
                fl_qcpy0_cend_qcpy1_cend fl_qasgs0_qmv1_istat fl_qmv1_qasg_qcpy0_cend
                take_fl_qtret_qmv1_qhret fl_wpw0_xpw1
                # Round 13 (T600I-51 to -53), from rows13.py.
                fl_qobt_qobt fl_qobt_qobt_qobt fl_take_take fl_take_take_take
                take_take_fl_qtret_qtret take_take_take_fl_qtret_qtret_qtret fl_qmv0_qmv1_qmv2
                take_fl_qmvat0_qmva1t take_fl_qmvat0_qmva1t_qmvat1 fl_qmv1_qmv2_qmfend1_qmfend2
                fl_qmv0_qmv1_qmv2_qmfend0_qmfend1_qmfend2 fl_qmv1_qmv2_qhret_qhret
                fl_qmv0_qmv1_qmv2_qhret_qhret_qhret_wnew fl_qmv1_qobth_qobth
                fl_qmv1_qobth_qobth_qobth fl_qpw0_qpw0 fl_qpw0_qpw0_qpw0 fl_work_work
                fl_work_work_work fl_qcpy0_qcpy0 fl_qcpy0_qcpy0_qcpy0 fl_qcpy0_qcpy0_qcdrop_qcdrop
                fl_qcpy0_qcpy0_qcpy0_qcdrop_qcdrop_qcdrop fl_qend1_qend2 fl_qobt_qend1_qend2_qgend
                fl_itake_itake fl_itake_itake_itake fl_iwork_iwork fl_iwork_iwork_iwork
                fl_istat_istat fl_istat_istat_istat fl_hmv_hmv fl_hmv_hmv_hmv fl_qpw0 fl_qpw1
                fl_qstat fl_qmv1_qobth fl_qbret0_wnew fl_qbret1 fl_qcpy0_qcdrop fl_qcpy1_qcdrop
                fl_ipw0 fl_ipw1 fl_istat fl_imv1_iobth fl_qmv1_iobth fl_ibret0_wnew fl_ibret1
                fl_qcpy0_icdrop fl_qcpy1_icdrop fl_wpw0 fl_wpw1 fl_wstat fl_wmv1_wobth fl_qmv1_wobth
                fl_wbret0_wnew fl_wbret1 fl_qcpy0_wcdrop fl_qcpy1_wcdrop fl_xpw0 fl_xpw1 fl_xstat
                fl_xmv1_xobth fl_qmv1_xobth fl_xbret0_wnew fl_xbret1 fl_qcpy0_xcdrop fl_qcpy1_xcdrop
                fl_spw0 fl_spw1 fl_sstat fl_smv1_sobth fl_qmv1_sobth fl_sbret0_wnew fl_sbret1
                fl_qcpy0_scdrop fl_qcpy1_scdrop take_fl_qtmv fl_qmv1_qmv1 fl_qmv0_qmv0
                take_fl_qmv0_qmva0t take_fl_qmv1_qmva1t fl_qmv0_qmva01 fl_qmv1_qmva10
                take_fl_qtmv_qmvat0 take_fl_qtmv_qmvat1 fl_qmv1_qmva01_wnew fl_qmv0_qmva10
                take_fl_qmv1_qmvat1 take_fl_qtmv_qmva0t_wnew take_fl_qtmv_qmva1t fl_qmv0_qmv1_qmva01
                fl_qmv0_qmv1_qmva10 fl_qmv1_qmv1_qhret fl_hempty fl_qcpy1_qcpy1 fl_wobt_qcpy1_qasgl0
                fl_qcpy0_qasgl1 fl_qcpy1_qasg fl_qcpy0_qasgs0 fl_qasgc0 fl_qasgc1 fl_qmv1_oo_xobth
                fl_qmv1_xobth_oo fl_qmv1_xrd_xobth fl_qmv1_xobth_xrd
            )
            foreach(api_013_height IN ITEMS hi lo)
                foreach(api_013_kind IN ITEMS drop kept)
                    list(APPEND api_013_resources_cases
                         "C28_floor_ops:${api_013_reader}_${api_013_run}_${api_013_height}_${api_013_kind}_${api_013_order}")
                endforeach()
            endforeach()
        endforeach()
    endforeach()
endforeach()
# C29 rows (Q4, 600.44), as C29_floor_stage_data names them: F is IO or W; the cases come from
# the round-13 matrix's rows13.py.
foreach(api_013_order IN ITEMS wxy xyw ywx)
    foreach(api_013_reader IN ITEMS io w)
        foreach(api_013_run IN ITEMS
                fl_stg stg_fl fl_stg_stg fl_stg_stg_stg fl_oo_stg fl_stg_oo fl_xrd_stg fl_stg_xrd
                fl_stg_wobt fl_wobt_stg fl_stg_xobt fl_xobt_stg fl_stg_qobt fl_qobt_stg fl_stg_iobt
                fl_iobt_stg fl_stg_take fl_take_stg fl_stg_xret fl_xret_stg fl_stg_work fl_work_stg
                fl_stg_qcpy0 fl_qcpy0_stg fl_stg_qend1 fl_qend1_stg fl_qcpy0_stg_cend
                fl_qcpy0_cend_stg fl_stg_qasg fl_qasg_stg fl_wobt_stg_qasgl0 fl_wobt_qasgl0_stg
                fl_stg_qasgs0 fl_qasgs0_stg fl_stg_qasgl1 fl_qasgl1_stg fl_stg_qasgself
                fl_qasgself_stg fl_wobt_stg_qend0 fl_wobt_qend0_stg take_fl_stg_qtret
                take_fl_qtret_stg fl_stg_itake fl_itake_stg fl_stg_iwork fl_iwork_stg fl_stg_istat
                fl_istat_stg fl_stg_wpw0 fl_wpw0_stg fl_stg_qmv1 fl_qmv1_stg fl_qmv1_stg_qhret
                fl_qmv1_qhret_stg fl_qmv1_stg_qmfend1 fl_qmv1_qmfend1_stg take_fl_stg_qmvat1
                take_fl_qmvat1_stg fl_stg_hmv fl_hmv_stg fl_qmv1_stg_xobth fl_qmv1_xobth_stg
            )
            foreach(api_013_height IN ITEMS hi lo)
                foreach(api_013_kind IN ITEMS drop kept)
                    list(APPEND api_013_resources_cases
                         "C29_floor_stage:${api_013_reader}_${api_013_run}_${api_013_height}_${api_013_kind}_${api_013_order}")
                endforeach()
            endforeach()
        endforeach()
    endforeach()
endforeach()
foreach(api_013_case IN LISTS api_013_resources_cases)
    add_test(NAME "api-013.${api_013_case}" COMMAND server_api_013_resources "${api_013_case}")
    set_tests_properties("api-013.${api_013_case}" PROPERTIES
        LABELS "api-013;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
# The native job runs these cases with ctest -j4 (#1273). Rows whose checks rest on wall-clock
# windows run alone: A18 and C10 spin with bounded waits, B16, B17 and C32 use a 200 ms drain.
# No case shares a writable file, port or lock (isolation record in #1273's PR).
get_property(api_013_serial DIRECTORY PROPERTY TESTS)
list(FILTER api_013_serial INCLUDE REGEX
     "^api-013\\.(A18_ordered_race|B16_record_pool_full_later_stage|B17_foreign_phase:.+|C10_worker_elapsed:.+|C32_thread_exit_read)$")
list(LENGTH api_013_serial api_013_serial_count)
if(NOT api_013_serial_count EQUAL 19)
    message(FATAL_ERROR "Expected 19 serial API-013 cases, found ${api_013_serial_count}")
endif()
set_tests_properties(${api_013_serial} PROPERTIES RUN_SERIAL TRUE)
# #1129 T2a: route 1-A's Qt-lane rows (Q), admitted through the AUTH hook, the host's
# reservation port and the test grammar on the IO owner, then try_begin_auth on Qt.
add_executable(server_api_013_real real_tests.cpp stub.cpp)
set_target_properties(server_api_013_real PROPERTIES AUTOMOC ON)
target_include_directories(server_api_013_real PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(server_api_013_real PRIVATE
    subathon_api_host_auth Qt6::Test subathon_test_fixtures)
subathon_target_options(server_api_013_real)
foreach(api_013_case IN ITEMS
        GetOnAuthRouteNoJob AuthPostReservesAndAdmits SuspendedAtIoNoJob LatchedDecodesThenQtWipes
        EmptyPasswordOneByteJob PasswordWithinLimitExact:1 PasswordWithinLimitExact:1024
        PasswordOverLimitNoJob PasswordBytesPreserved Pass2FailureWipesJob BusyPermitAtIo
        RequestLimitAtIo StageRecordsFullAtIo StoppingAtIo StorageInactiveWipes QtStepWrongThread
        QtStepAfterWrongThreadAdmits QtStepHostGone QtStepUnknownPeer QtStepOrderedPeer
        RealOrderedRace QtStepClosedPeer QtStepStopping QtStepSuperseded QtStepForeignOwnerPin
        QtStepNoDispatcher QtStepRevokedRegistration QtStepNoBudget QtStepEdgeUnknown
        QtStepElapsedUnavailable QtStepExpired QtStepDeadlineOverflow QtStepAssociationFull
        QtStepAdopts HandleSpentOnce AdmittedPathAcquiresOnce RealControlChargeAtIo
        RealRefusalLeavesPeerMarkable:busy RealRefusalLeavesPeerMarkable:malformed
        RealPermitTwoRequests:live RealPermitTwoRequests:cancelled E30RealJobBytesThenWipe:nul
        E30RealJobBytesThenWipe:empty E28RealCancelledJob PairMalformedWrongThread
        PairMalformedEmptyToken:malformed PairMalformedEmptyToken:simulated_p9
        PairMalformedUnknownPeer PairMalformedOrdered PairMalformedClosed PairMalformedStopping
        PairMalformedPin:malformed PairMalformedPin:simulated_p9
        PairMalformedUnregistered:malformed PairMalformedUnregistered:simulated_p9
        PairBusyNoBudget PairOversizeNoBudget UncleanReleaseWipes
        CancelledReleaseWipes:cancelled CancelledReleaseWipes:stopped DroppedHandoffWipes)
    add_test(NAME "api-013.${api_013_case}" COMMAND server_api_013_real "${api_013_case}")
    set_tests_properties("api-013.${api_013_case}" PROPERTIES
        LABELS "api-013;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
# #1129 T2b and T2c: E20, E24-E26, and the twins I1-I55 (H3 real-admission mode). A twin is a
# slot beside its shipped function X that reruns X unchanged with Q admitted on the real path;
# its rows are X's registered rows (its named variants only) under the twin's name.
foreach(api_013_case IN ITEMS
        RealA05QueueEntryDeadline:5999 RealA05QueueEntryDeadline:6000
        RealA05QueueEntryDeadline:6001 RealA20ReplyReservation:slots
        RealA20ReplyReservation:capacity RealA20ReplyReservation:excess
        RealA04OriginalSurvivesStages RealA06PipelineDeadline:10999 RealA06PipelineDeadline:11000
        RealA06PipelineDeadline:11001 RealA07LeaseDeadline:12999 RealA07LeaseDeadline:13000
        RealA08BudgetClip:2001 RealA11StageAttempts RealA14EntryVersusRunning:6001
        RealA14EntryVersusRunning:11000 RealA15MissingThenChange RealA16MissingStageGate:refusal
        RealA16MissingStageGate:success RealA17StaleUnchanged:refusal
        RealA17StaleUnchanged:success)
    add_test(NAME "api-013.${api_013_case}" COMMAND server_api_013_continuation "${api_013_case}")
    set_tests_properties("api-013.${api_013_case}" PROPERTIES
        LABELS "api-013;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
set(api_013_settlement_twins RealB11TeardownDrain RealB12EarlyEdgeClosure
    RealB14SettleThrows RealB16RecordPoolFullLaterStage RealB06MissingDirectory
    RealB18RegisteredPhase RealB15StageAtLease)
foreach(api_013_row IN ITEMS disconnect stop policy)
    list(APPEND api_013_settlement_twins "RealB03RevokedDuringRead:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS a_save_E b_read_F c_expected_F)
    list(APPEND api_013_settlement_twins "RealB05InstallationRebind:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS before_writer writer_accepted)
    list(APPEND api_013_settlement_twins "RealB07DisconnectBeforeEntry:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS before_post queued pipeline_live)
    list(APPEND api_013_settlement_twins "RealB08Stop:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS commit_ack rollback_ack after_cancel)
    list(APPEND api_013_settlement_twins "RealB09CommitUncertainty:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS absent throws)
    list(APPEND api_013_settlement_twins "RealB10AbnormalEnvelope:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS 12999 13000)
    list(APPEND api_013_settlement_twins "RealB01HandoffDeadline:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS before_post before_entry)
    list(APPEND api_013_settlement_twins "RealB02PolicyChanged:${api_013_row}")
endforeach()
foreach(api_013_where IN ITEMS handle completion)
    foreach(api_013_kind IN ITEMS upgrade_read upgrade_check_before upgrade_check_after
            save_upgrade value_6 value_255)
        list(APPEND api_013_settlement_twins "RealB17ForeignPhase:${api_013_where}_${api_013_kind}")
    endforeach()
endforeach()
foreach(api_013_case IN LISTS api_013_settlement_twins)
    add_test(NAME "api-013.${api_013_case}" COMMAND server_api_013_settlement "${api_013_case}")
    set_tests_properties("api-013.${api_013_case}" PROPERTIES
        LABELS "api-013;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
# Resources twins: named variants listed; C20-C29 take every registered row of their function.
set(api_013_resources_twins RealC04QueuedStage:queued RealC04CrossThread:cross_thread
    RealC32ThreadExitRead RealC18MovedBorrow RealC06CumulativeCopies RealC08StageAfterCancel
    RealJobFreedElapsedUnavailable)
foreach(api_013_row IN ITEMS value failed regression obtain)
    list(APPEND api_013_resources_twins "RealC30RetiredIo:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS holder foreign concurrent)
    list(APPEND api_013_resources_twins "RealC10WorkerElapsed:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS returned_same holder_exited second_worker second_qt work_ended
        second_io second_facade_worker)
    list(APPEND api_013_resources_twins "RealC11ReaderLifetime:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS bound job_retired f7)
    list(APPEND api_013_resources_twins "RealC31WorkerFloors:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS returned_same_qt returned_same_worker holder_exited_qt
        holder_exited_worker second_facades_qt second_facades_worker)
    list(APPEND api_013_resources_twins "RealC12OtherBorrow:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS returned_a later_borrow)
    list(APPEND api_013_resources_twins "RealC13SameWorkerBorrow:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS other_qt other_worker)
    list(APPEND api_013_resources_twins "RealC14WorkEndedOtherBorrow:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS w_x io_w qt_w w_io w_qt io_qt)
    list(APPEND api_013_resources_twins "RealC16FloorPairs:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS w_two_borrows other_job)
    list(APPEND api_013_resources_twins "RealC17FloorScope:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS own_returned foreign)
    list(APPEND api_013_resources_twins "RealC19BeforeForwarding:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS queue_full not_open shutting_down)
    list(APPEND api_013_resources_twins "RealC01WriterAdmissionRefused:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS retained_clock foreign_thread reentrant)
    list(APPEND api_013_resources_twins "RealC05ScopeMisuse:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS empty one max clip s0r)
    list(APPEND api_013_resources_twins "RealAdmissionEqualsSimulated:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS regression io_hi_kept io_hi_drop io_lo_kept io_lo_drop w_hi_kept
        w_hi_drop w_lo_kept w_lo_drop)
    list(APPEND api_013_resources_twins "RealQtReaderFloor:${api_013_row}")
endforeach()
foreach(api_013_row IN ITEMS C05_elapsed_revoked C10_revoked C11_cancelled C11_host_revoked
        C11_peer_closed C15_worker_regression C15_io_regression C15_source_failed C19_host_gone
        C19_cancelled C19_revoked_pending C19_host_destroyed_live)
    list(APPEND api_013_resources_twins "RealElapsedControlLinks:${api_013_row}")
endforeach()
set(api_013_twin_C20_floor_order RealC20FloorOrder)
set(api_013_twin_C21_reader_cells RealC21ReaderCells)
set(api_013_twin_C22_floor_read_order RealC22FloorReadOrder)
set(api_013_twin_C23_floor_interleave RealC23FloorInterleave)
set(api_013_twin_C24_floor_events RealC24FloorEvents)
set(api_013_twin_C25_floor_crowd RealC25FloorCrowd)
set(api_013_twin_C26_floor_event_runs RealC26FloorEventRuns)
set(api_013_twin_C27_floor_cases RealC27FloorCases)
set(api_013_twin_C28_floor_ops RealC28FloorOps)
set(api_013_twin_C29_floor_stage RealC29FloorStage)
foreach(api_013_case IN LISTS api_013_resources_cases)
    if(api_013_case MATCHES "^(C2[0-9]_[a-z_]+):(.+)$")
        list(APPEND api_013_resources_twins "${api_013_twin_${CMAKE_MATCH_1}}:${CMAKE_MATCH_2}")
    endif()
endforeach()
foreach(api_013_case IN LISTS api_013_resources_twins)
    add_test(NAME "api-013.${api_013_case}" COMMAND server_api_013_resources "${api_013_case}")
    set_tests_properties("api-013.${api_013_case}" PROPERTIES
        LABELS "api-013;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
# The #1129 rows that rest on wall-clock windows run alone, as their shipped originals do:
# E4b (A18's race), the twins of B16, B17, C10 and C32, and E26's twin of C10 revoked.
get_property(api_013_real_serial DIRECTORY PROPERTY TESTS)
list(FILTER api_013_real_serial INCLUDE REGEX
     "^api-013\\.(RealOrderedRace|RealB16RecordPoolFullLaterStage|RealB17ForeignPhase:.+|RealC10WorkerElapsed:.+|RealC32ThreadExitRead|RealElapsedControlLinks:C10_revoked)$")
list(LENGTH api_013_real_serial api_013_real_serial_count)
if(NOT api_013_real_serial_count EQUAL 19)
    message(FATAL_ERROR "Expected 19 serial #1129 API-013 cases, found ${api_013_real_serial_count}")
endif()
set_tests_properties(${api_013_real_serial} PROPERTIES RUN_SERIAL TRUE)
