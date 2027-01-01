# SPDX-License-Identifier: GPL-3.0-or-later
# API-882 (#882): connector intake review holds. One QtTest method per row of
# docs/contracts/connector-intake-holds-v1.md §6 and its order file §D, plus the v28 step rows
# and the refusal sweep; label api-882. The intake suites run api_006's fixture on the production
# fresh head (fresh_head_fixture.hpp); the step suite builds its stopped stores as access_001a does.
set(api_882_intake_libraries subathon_contribution_review subathon_reference_intake
    subathon_sqlite_milestone_target_edits subathon_sqlite_modifier_activations
    subathon_refund_entitlement subathon_sqlite_account_sessions subathon_sqlite_permission_graph
    subathon_session_resolution subathon_connector_lifecycle subathon_sqlite_successor_advance)
foreach(part IN ITEMS repeat overflow order sweep)
    subathon_add_qt_suite(server_api_882_${part}
        NAME api-882-${part} SOURCES ${part}_tests.cpp
        LIBRARIES ${api_882_intake_libraries}
        LABELS "api-882;acceptance;qt;server" TIMEOUT 600)
    target_include_directories(server_api_882_${part} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
endforeach()
foreach(part IN ITEMS repeat overflow) # Each has one row below head 28 (#738).
    subathon_add_old_store_suite(server_api_882_${part} api-882-${part} ${part}_tests.cpp)
endforeach()

# #738: the step rows on four lists. The heads of format 1 run on the temporary old list
# (storage_035/old), the fresh stores on the shipped one, the advances on the domain list and the
# stores below holds and audit on the plain list (storage_035/plain).
foreach(list IN ITEMS "" _release _domain _plain)
    string(REPLACE _ - suffix "${list}")
    subathon_add_qt_suite(server_api_882_step${list}
        NAME api-882-step${suffix} SOURCES step_tests.cpp
            ../storage_021/fake_ops02_update_hold.cpp ../storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_rule_chain_state subathon_sqlite_contributions
            subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_sqlite_v23_rebuild_support Qt6::Sql
            # #1470 tests exercise the retained hold and management audit readers after upgrade.
            subathon_contribution_review subathon_twitch_grant_store
            subathon_sqlite_credential_catalog subathon_sqlite_permission_graph Sodium::Sodium
        LABELS "api-882;acceptance;qt;server" TIMEOUT 300)
    target_include_directories(server_api_882_step${list} PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" ../storage_021 ../storage_035)
endforeach()
subathon_link_domain_catalog(server_api_882_step_domain)
