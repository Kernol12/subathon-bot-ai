# SPDX-License-Identifier: GPL-3.0-or-later

# API-006 (#288) connector intake owner acceptance: policy and phase suites.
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
add_api_006_suite(phase)

# #1002 tests stage: the D1-D11 disjointness rows stay intentional red until the
# implementation enrols the suite in its CI job (docs/AGENT_WORKFLOW.md).
option(SUBATHON_BUILD_API_006_DISJOINTNESS_STAGE1
       "Build the API-006 #1002 disjointness baseline (intentional red)" OFF)
if(SUBATHON_BUILD_API_006_DISJOINTNESS_STAGE1)
    add_api_006_suite(disjointness)
endif()
