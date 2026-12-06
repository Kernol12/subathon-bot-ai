# SPDX-License-Identifier: GPL-3.0-or-later
# API-040 (#1020) ordered-peer acceptance, opt-in (SUBATHON_BUILD_API_040_STAGE1, default OFF),
# against the production Correction 1 in subathon_api_host. Every row is ordinary acceptance.
# `controls`: the rows that already passed before production existed; a record, no label.
# One process per row: the native profile installs once per process (as api-host).
function(api_040_suite target source controls)
    add_executable(${target} ${source})
    set_target_properties(${target} PROPERTIES AUTOMOC ON)
    target_link_libraries(${target} PRIVATE subathon_api_host Qt6::Test subathon_test_fixtures)
    subathon_target_options(${target})
    foreach(api_040_case IN LISTS ARGN)
        add_test(NAME "api-040.${api_040_case}" COMMAND ${target} "${api_040_case}")
        set_tests_properties("api-040.${api_040_case}" PROPERTIES
            LABELS "api-040;acceptance;qt;server" TIMEOUT 180
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endfunction()
# PR1: ordering, push leases and budgets.
api_040_suite(server_api_040_ordered tests.cpp
    "OC01_unordered_unchanged;OC72_pushes_occupy_shared_pool:unordered_control"
    OC01_unordered_unchanged OC72_pushes_occupy_shared_pool:unordered_control
    OC02_repeat_mark_keeps_order OC03_mark_after_submission
    OC04_mark_refusals:thread_closed_stop OC04_mark_refusals:no_ordered_close
    OC05_hello_reply_precedes_subscribe OC06_no_cross_peer_order
    OC07_queue_deadline_latches_missed OC08_per_peer_refusal_latches_missed
    OC09_fifo_order_of_push_and_reply OC10_push_from_writer_body OC11_push_off_owner
    OC12_push_shares_per_peer OC13_push_budget_refusals:bytes
    OC13_push_budget_refusals:capacity OC13_push_budget_refusals:slots
    OC14_push_handoff_deadline:4999 OC14_push_handoff_deadline:5000
    OC15_native_refusal_latches_missed OC54_reserve_fault_refuses_mark
    OC72_pushes_occupy_shared_pool:ordered
    OC72_pushes_occupy_shared_pool:response OC72_pushes_occupy_shared_pool:capacity
    R600_8_auth_admission_then_mark R600_9_mark_then_auth R600_9_concurrent)
# PR2a: fence and latch.
api_040_suite(server_api_040_fence fence_tests.cpp ""
    OC16_fence_against_inflight_head:io_first OC16_fence_against_inflight_head:qt_first
    OC17_first_cause_wins OC18_transport_outranks_missed OC19_cutoff_only_moves_earlier
    OC20_head_at_cutoff:before OC20_head_at_cutoff:at OC20_head_at_cutoff:latched
    OC37_diagnostic_ahead_of_close:before_D
    OC37_diagnostic_ahead_of_close:at_D OC38_refused_diagnostic_dropped OC40_fence_off_owner
    OC41_fence_invalid_options OC42_latch_and_cutoff_in_one_section
    OC43_fence_on_missed_latch OC44_later_fence_keeps_earlier_cutoff
    OC45_diagnostic_reserve_size OC46a_fence_close_without_time
    OC46b_fence_cutoff_without_time OC46d_fence_on_latched_without_time
    OC57_latched_before_close_notice OC64_retiring_reserve_still_counted
    OC68_invalid_close_values:open OC68_invalid_close_values:latched
    OC69_refusal_order_after_cleanup)
# PR2b: wake, stop and close notice, plus the inherited C040P1-1 and C040P1-2.
api_040_suite(server_api_040_stop stop_tests.cpp ""
    OC21_wake_in_elapsed_domain OC22_rearm_and_latch:replace OC22_rearm_and_latch:latch
    OC23_wake_pending_for_association:free OC23_wake_pending_for_association:rearm
    OC23_wake_pending_for_association:elapsed OC24_elapsed_failure_with_armed_wake
    OC25_wake_command_pushes OC26_disconnect_close_notice OC27_stop_with_output_and_wake
    OC28_ref_after_host_cleanup OC35_missed_close_from_queue_deadline
    OC36_stop_close_on_first_turn OC47_refs_after_cleanup:before_stop
    OC47_refs_after_cleanup:after_stop OC48_io_latch_cancels_queued:queued
    OC48_io_latch_cancels_queued:idle
    OC49_transport_failure_then_disconnect OC50_latch_against_entry:latch_first
    OC50_latch_against_entry:entry_first OC51_wake_without_deadline:overflow
    OC51_wake_without_deadline:addition
    OC51_wake_without_deadline:unavailable OC52_arm_wake_refusals
    OC56_stop_keeps_requested_close OC58_reserve_returned_at_cleanup:free
    OC58_reserve_returned_at_cleanup:held OC62_diagnostic_before_stop
    OC63_stop_before_diagnostic OC70_rearm_after_stamp OC71_stop_after_close_notice
    C040P1_1_push_without_time C040P1_2_refusal_order_pairs:mark
    C040P1_2_refusal_order_pairs:push
    STOP_FENCE_ORDER:push STOP_FENCE_ORDER:mark WAKE_STAMP_AFTER_IO_LATCH
    STOP_REQUEST_RACE:submit STOP_REQUEST_RACE:entry)
# PR3: IO cutoff at D, peer Close and native seams, plus I1020-WAKE-4. OC29 is a
# control (a documented limitation, 1020.24).
api_040_suite(server_api_040_cutoff cutoff_tests.cpp "OC29_check_before_cutoff"
    OC29_check_before_cutoff OC30_next_chunk_at_cutoff
    OC31_admitted_output_discarded_at_cutoff OC32_started_close_handed_once
    OC33_partial_frame_aborts OC34_accepted_bytes_at_cutoff:eligible
    OC34_accepted_bytes_at_cutoff:no-eligible OC39_only_the_close_at_cutoff
    OC46c_io_without_time_force_closes OC53_partial_frame_beats_eligible_close
    OC55_peer_close_latches_transport OC59_cutoff_reaches_draining_peer
    OC60_peer_close_with_queued_command OC61_admission_then_write_check
    OC65_67_close_write_at_cutoff:OC65_complete OC65_67_close_write_at_cutoff:OC66_zero
    OC65_67_close_write_at_cutoff:OC67_partial OC73_partial_close_at_cutoff_aborts
    OC74_no_eligible_close_aborts:d_alone OC74_no_eligible_close_aborts:not_permitted
    OC74_no_eligible_close_aborts:transport OC75_close_handed_off_before_cutoff:permitted
    OC75_close_handed_off_before_cutoff:not_permitted OC76_partial_echo_at_cutoff_aborts
    ELIG_close_at_cutoff_by_cause:missed ELIG_close_at_cutoff_by_cause:stop
    ELIG_close_at_cutoff_by_cause:echo WAKE4_wake_queue_deadline WAKE4_wake_forwards_unit
    C040P3_1_requested_not_permitted_aborts:cause C040P3_1_requested_not_permitted_aborts:echo
    C040P3_2_close_after_close_only_tears_down
    GATE_STICKY:abort GATE_STICKY:teardown GATE_AFTER_CLEANUP
    GATE_STICKY_ELAPSED:abort GATE_STICKY_ELAPSED:teardown)
