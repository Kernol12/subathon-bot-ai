# SPDX-License-Identifier: GPL-3.0-or-later
# API-040 (#1020) tests stage PR1: ordered peers, push leases and budgets. Opt-in
# through SUBATHON_BUILD_API_040_STAGE1 (default OFF) and not enrolled in CI.
# stub.cpp defines the Correction 1 declarations inertly for this target only, so
# every intended-red row fails on its own assertion; it never links into production.
add_executable(server_api_040_ordered tests.cpp stub.cpp)
set_target_properties(server_api_040_ordered PROPERTIES AUTOMOC ON)
target_link_libraries(server_api_040_ordered PRIVATE
    subathon_api_host Qt6::Test subathon_test_fixtures)
subathon_target_options(server_api_040_ordered)
# One process per row: the native profile installs once per process (as api-host).
set(api_040_controls OC01_unordered_unchanged OC72_pushes_occupy_shared_pool:unordered_control)
set(api_040_cases ${api_040_controls}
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
    OC72_pushes_occupy_shared_pool:response)
foreach(api_040_case IN LISTS api_040_cases)
    set(api_040_labels "api-040;acceptance;qt;server")
    if(NOT api_040_case IN_LIST api_040_controls)
        list(APPEND api_040_labels intentional-red)
    endif()
    add_test(NAME "api-040.${api_040_case}" COMMAND server_api_040_ordered "${api_040_case}")
    set_tests_properties("api-040.${api_040_case}" PROPERTIES
        LABELS "${api_040_labels}" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
