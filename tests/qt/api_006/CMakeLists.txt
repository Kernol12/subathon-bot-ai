# SPDX-License-Identifier: GPL-3.0-or-later

# API-006 (#288) connector intake owner acceptance: policy, phase and disjointness suites.
function(add_api_006_suite suite)
    subathon_add_qt_suite(server_api_006_${suite}
        NAME api-006-${suite} SOURCES ${suite}_tests.cpp
        LIBRARIES subathon_contribution_review subathon_reference_intake
            subathon_sqlite_milestone_target_edits subathon_sqlite_modifier_activations
            subathon_refund_entitlement subathon_sqlite_account_sessions
            subathon_sqlite_permission_graph subathon_session_resolution
            subathon_connector_lifecycle
        LABELS "api-006;acceptance;qt;server" TIMEOUT 300)
endfunction()

add_api_006_suite(policy)
# Allow the policy suite more time on CI.
set_tests_properties(api-006-policy.suite PROPERTIES TIMEOUT 600)
target_include_directories(server_api_006_policy PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
target_link_libraries(server_api_006_policy PRIVATE subathon_sqlite_successor_advance)
subathon_add_old_store_suite(server_api_006_policy api-006-policy policy_tests.cpp)
set_tests_properties(api-006-policy-old-store.suite PROPERTIES TIMEOUT 900)
add_api_006_suite(phase)
# #1002: the D1-D11 disjointness rows of the PR #1080 contract.
add_api_006_suite(disjointness)
# #1348: the TWITCH-005b rows of TWITCH_INTAKE_EXAMPLES.md (advisor decision 1348.1 Q6).
add_api_006_suite(twitch_intake)
target_link_libraries(server_api_006_twitch_intake PRIVATE subathon_twitch_intake)
set_property(TEST api-006-twitch_intake.suite APPEND PROPERTY LABELS twitch-005b)
# #1078: the StreamElements intake rows of STREAMELEMENTS_INTAKE_EXAMPLES.md (1078.1-1078.3).
add_api_006_suite(streamelements_intake)
target_link_libraries(server_api_006_streamelements_intake PRIVATE subathon_streamelements_intake
    subathon_streamelements_history_refusal subathon_twitch_intake)
set_property(TEST api-006-streamelements_intake.suite APPEND PROPERTY LABELS streamelements-intake)
# #1392: Astro delivery and hold projection on the production SQLite head.
add_api_006_suite(streamelements_hold)
target_include_directories(server_api_006_streamelements_hold PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
target_link_libraries(server_api_006_streamelements_hold PRIVATE subathon_streamelements_intake
    subathon_sqlite_successor_advance)
set_property(TEST api-006-streamelements_hold.suite APPEND PROPERTY LABELS streamelements-hold)
subathon_add_old_store_suite(server_api_006_streamelements_hold api-006-streamelements_hold
    streamelements_hold_tests.cpp)
