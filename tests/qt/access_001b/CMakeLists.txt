# SPDX-License-Identifier: GPL-3.0-or-later
# ACCESS-001b (#1401, Part 1): the rows of the PR case table (advisor 1401.3, 1401.5), built with
# the API-014 suite (SUBATHON_BUILD_API_014_STAGE1) and run by the native job
# (api-host-native-debug). Producer rows use a fresh store of release 1; host rows reuse the
# API-014 rig and its test-only seams (../api_014/stub.cpp, ../api_013/stub.cpp). The storage_021
# and storage_035 helpers build the stores of the upgrade rows.
add_executable(server_access_001b_identity identity_store_tests.cpp ../api_014/stub.cpp
    ../api_013/stub.cpp ../storage_021/fake_ops02_update_hold.cpp
    ../storage_021/v23_inspection_fixture.cpp)
set_target_properties(server_access_001b_identity PROPERTIES AUTOMOC ON)
target_include_directories(server_access_001b_identity PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}/../api_014"
    "${CMAKE_CURRENT_SOURCE_DIR}/../storage_021" "${CMAKE_CURRENT_SOURCE_DIR}/../storage_035")
target_link_libraries(server_access_001b_identity PRIVATE
    subathon_identity_enrollment subathon_rule_chain_state subathon_sqlite_contributions
    subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
    subathon_sqlite_v23_rebuild_support Qt6::Test Qt6::Network Qt6::Sql subathon_test_fixtures
    Sodium::Sodium)
subathon_target_options(server_access_001b_identity)
# ACCESS-001c (#1409, Part 2): rows R13-R33 and R36p join this suite and label (advisor 1409.1);
# their setup reads and seeds the permission head directly.
target_link_libraries(server_access_001b_identity PRIVATE subathon_sqlite_permission_graph)
# #738: the rows below start the host on an old store or use one of version 21. The same sources,
# linked to the plain list by storage_035/plain, run them.
set(access_001b_old_store_cases R04_host_refused_selection R06_below_v27 R12_candidate_collision
    R16_below_v27 R34_bind R35_revoke)
# These take a store of release 1 through the next steps of the domain list.
set(access_001b_domain_cases R14_host_v29)
foreach(upgrade v30 staged direct)
    list(APPEND access_001b_domain_cases R14_host_upgraded_${upgrade} R20_upgraded_${upgrade})
endforeach()
# These build a store of format 1 by its frozen steps. storage_035/old links their program.
set(access_001b_old_list_cases R06_below_v27 R14_host_v29 R16_below_v27)
foreach(version v30 v37 from_v29)
    list(APPEND access_001b_old_list_cases R14_host_upgraded_${version} R20_upgraded_${version})
endforeach()
foreach(property SOURCES INCLUDE_DIRECTORIES LINK_LIBRARIES)
    get_target_property(access_001b_${property} server_access_001b_identity ${property})
endforeach()
foreach(program server_access_001b_old_store server_access_001b_old_list
        server_access_001b_domain)
    add_executable(${program} ${access_001b_SOURCES})
    set_target_properties(${program} PROPERTIES AUTOMOC ON)
    target_include_directories(${program} PRIVATE ${access_001b_INCLUDE_DIRECTORIES})
    target_link_libraries(${program} PRIVATE ${access_001b_LINK_LIBRARIES})
    subathon_target_options(${program})
endforeach()
subathon_link_domain_catalog(server_access_001b_domain)

set(access_001b_cases R01_found R02_fold R03_absent R04_refused_selection R05_installation_scope
    R06_below_v27 R07_unbound R08_insert_on_absence R09_key_bound R10_account_keyed
    R11_candidate_format R12_candidate_collision R34_bind R35_revoke)
list(APPEND access_001b_cases R13_p8_fresh R14_p8_head_present R15_p8_t2_closed
    R16_p8_read_failure R17_p8_current_code R18_p9_issue R19_p9_replace R20_p9_stale_image
    R21_p9_owner_exists R22_consume_and_close R23_replay_after_close R24_consume_replaced_code
    R25_issue_after_closure R26_p10_m1_witness R27_p11_initial_owner R28_p12_initial
    R29_p13_initial_set R30_p13_selector_collision R31_p14_setup_code_issued
    R32_p14_initial_owner_enrolled R33_p14_failure R36p_same_transaction)
list(APPEND access_001b_cases R04_host_refused_selection R06_release R16_below_v27) # #738: second halves
list(APPEND access_001b_cases R14_host_upgraded_v30 R14_host_v29 R20_upgraded_v30) # #1470 (1470.2, 1470.4, 1470.12)
list(APPEND access_001b_cases R14_host_upgraded_staged R20_upgraded_staged
    R14_host_upgraded_direct R20_upgraded_direct)
foreach(access_001b_case IN LISTS access_001b_cases)
    set(program server_access_001b_identity)
    if(access_001b_case IN_LIST access_001b_old_store_cases)
        set(program server_access_001b_old_store)
    elseif(access_001b_case IN_LIST access_001b_domain_cases)
        set(program server_access_001b_domain)
    endif()
    add_test(NAME "access-001b.${access_001b_case}" COMMAND ${program} "${access_001b_case}")
    set_tests_properties("access-001b.${access_001b_case}" PROPERTIES
        LABELS "access-001b;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
foreach(access_001b_case IN LISTS access_001b_old_list_cases)
    add_test(NAME "access-001b-old-list.${access_001b_case}"
        COMMAND server_access_001b_old_list "${access_001b_case}")
    set_tests_properties("access-001b-old-list.${access_001b_case}" PROPERTIES
        LABELS "access-001b-old-list;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
