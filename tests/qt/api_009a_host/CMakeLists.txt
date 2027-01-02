# SPDX-License-Identifier: GPL-3.0-or-later
# #1467 (API-009a-2): the server program's stock composition (program/host.hpp) on the real
# production Host, the shipping transport over loopback and real SQL; rows of case-table-map.md.
# Opt-in (SUBATHON_BUILD_API_009A_HOST_TESTS, default OFF; native job). One process per row: the
# native profile and the Drogon application install once per process.
if(NOT TARGET subathon_server_host OR NOT TARGET subathon_server)
    message(FATAL_ERROR "The API-009a host rows require the composed server program")
endif()
file(SHA256 "${sbt_drogon_root}/dependency-build.json" sbt_api_009a_host_artifact)
file(SHA256 "${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json"
    sbt_api_009a_host_profile)

foreach(api_009a_host_exe IN ITEMS host wire signal)
    set(api_009a_host_target server_api_009a_host_${api_009a_host_exe})
    add_executable(${api_009a_host_target} ${api_009a_host_exe}_tests.cpp)
    set_target_properties(${api_009a_host_target} PROPERTIES AUTOMOC ON
        BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${api_009a_host_target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${api_009a_host_target} PRIVATE
        SESSION_003_ARTIFACT_SHA256="${sbt_api_009a_host_artifact}"
        SESSION_003_PROFILE_SHA256="${sbt_api_009a_host_profile}"
        API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json"
        API_009A_HOST_PAGES="${PROJECT_SOURCE_DIR}/web/overlay/output"
        API_009A_HOST_SERVER="$<TARGET_FILE:subathon_server>")
    target_link_libraries(${api_009a_host_target} PRIVATE subathon_server_host
        subathon_api_host_drogon subathon_session_host subathon_bounded_http_development
        subathon_session_resolution Qt6::Test Qt6::Sql subathon_test_fixtures Sodium::Sodium)
    subathon_target_options(${api_009a_host_target})
endforeach()
add_dependencies(server_api_009a_host_signal subathon_server)

if(SUBATHON_BUILD_API_009A_4_HOST_TESTS)
    if(NOT TARGET subathon_server_intake OR NOT TARGET subathon_twitch_console
            OR NOT TARGET subathon_streamelements_console)
        message(FATAL_ERROR "API-009a-4 requires the program intake and provider consoles")
    endif()
    set(console server_api_009a_host_console)
    add_executable(${console} console_tests.cpp)
    set_target_properties(${console} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${console} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${console} PRIVATE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
        API_009A_KEY_PARENT="${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(${console} PRIVATE subathon_server_intake
        subathon_clock_start_checkpoint subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${console})
    foreach(row D05a_twitch D05b_missing_key D05c_rotate D05d_failed_rotation D05e_no_ordinal
            D05f_damaged_record)
        add_test(NAME api-009a-4-host.console.${row} COMMAND ${console} ${row})
        set_tests_properties(api-009a-4-host.console.${row} PROPERTIES
            LABELS "api-009a-4-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

option(SUBATHON_BUILD_WRITER_PROFILE_889_HOST_TESTS "Production writer and console admission" OFF)
if(SUBATHON_BUILD_WRITER_PROFILE_889_HOST_TESTS)
    if(NOT TARGET server_api_009a_host_console)
        message(FATAL_ERROR "Enable SUBATHON_BUILD_API_009A_4_HOST_TESTS for #889")
    endif()
    add_dependencies(${console} subathon_server)
    target_compile_definitions(${console} PRIVATE WRITER_PROFILE_889_HOST)
    foreach(row C1_twitch C1_astro C1_both C2_settings C2_key C2_missing
            C3_qualified C3_statements C3_width C3_binds C3_rows C3_bytes)
        add_test(NAME writer-profile-889-host.${row} COMMAND ${console} ${row})
        set_tests_properties(writer-profile-889-host.${row} PROPERTIES
            LABELS "writer-profile-889-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

set(api_009a_host_host_cases A08a_production_activation A08b_reference_host_refuses_head_store
    A08c_stop_order A09_underprovided_limits_refused A10b_console_unavailable
    A10c_network_auth_without_edge D01a_console_issues_code D01b_console_replaces_code
    D01c_owner_exists)
set(api_009a_host_wire_cases A10a_no_edge_auth_not_routes D02a_m1_collision_refused
    D02b_m1_control_enrolls B01a_first_login_grants_once B01b_second_login_silent
    B02a_no_restore_after_t5 B02b_refusal_logged_then_retried D04a_one_elapsed_source
    D04b_missing_timing_fails_closed D06a_required_disabled_family_422
    D06b_no_edge_advertises_none D06c_reference_negotiate_not_a_route D06d_edge_advertises_auth
    D07_overlay_pages_served D13a_internal_paths_inert D13b_ws_no_client_session)
set(api_009a_host_signal_cases S1_sigterm_ordered_exit)
foreach(api_009a_host_exe IN ITEMS host wire signal)
    foreach(api_009a_host_case IN LISTS api_009a_host_${api_009a_host_exe}_cases)
        set(api_009a_host_name "api-009a-host.${api_009a_host_exe}.${api_009a_host_case}")
        add_test(NAME "${api_009a_host_name}"
            COMMAND server_api_009a_host_${api_009a_host_exe} "${api_009a_host_case}")
        set_tests_properties("${api_009a_host_name}" PROPERTIES
            LABELS "api-009a-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endforeach()

# #1468 (API-009a-3): the timer family over HTTP on the composed program (timer_tests.cpp) and
# the body bound row in a file of its own (timer_body_tests.cpp, hosted CI only, 1468.1).
# Opt-in (SUBATHON_BUILD_API_009A_3_HOST_TESTS, default OFF, with the option above). One
# process per row, as above.
if(SUBATHON_BUILD_API_009A_3_HOST_TESTS)
    if(NOT TARGET subathon_server_timer_ports)
        message(FATAL_ERROR "The API-009a-3 host rows require the program's timer ports")
    endif()
    foreach(api_009a_3_exe IN ITEMS timer timer_body)
        set(api_009a_3_target server_api_009a_host_${api_009a_3_exe})
        add_executable(${api_009a_3_target} ${api_009a_3_exe}_tests.cpp)
        set_target_properties(${api_009a_3_target} PROPERTIES AUTOMOC ON
            BUILD_RPATH "${sbt_drogon_root}/lib")
        target_include_directories(${api_009a_3_target} PRIVATE
            "${PROJECT_SOURCE_DIR}/server/src")
        target_compile_definitions(${api_009a_3_target} PRIVATE
            SESSION_003_ARTIFACT_SHA256="${sbt_api_009a_host_artifact}"
            SESSION_003_PROFILE_SHA256="${sbt_api_009a_host_profile}"
            API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json"
            API_009A_HOST_PAGES="${PROJECT_SOURCE_DIR}/web/overlay/output"
            API_009A_HOST_SERVER="$<TARGET_FILE:subathon_server>")
        target_link_libraries(${api_009a_3_target} PRIVATE subathon_server_timer_ports
            subathon_server_host subathon_api_host_drogon subathon_session_host
            subathon_bounded_http_development subathon_session_resolution
            subathon_clock_start_checkpoint subathon_keyed_recovery_store
            subathon_combined_permissions Qt6::Test Qt6::Sql subathon_test_fixtures
            Sodium::Sodium)
        subathon_target_options(${api_009a_3_target})
    endforeach()
    set(api_009a_3_timer_cases D06e_edge_advertises_timer_family D06f_required_timer_family_200
        D08a_get_ready_l01 D08b_start_then_l02 D08c_pause_then_l04 D09a_extra_member_400
        D09c_unacceptable_accept_406 D10a_missing_credential_401 D10b_mixed_credentials_401
        D10c_expired_session_401 D10d_revoked_session_401 D10e_queued_revocation_401
        D11a_bearer_with_origin_403 D11b_cookie_without_marker_403 D11c_marked_cookie_503
        D11d_old_authentication_no_freshness D12a_grant_removed_403
        D12b_catalog_unsynchronized_503 D12c_pending_pair_routes_503)
    foreach(api_009a_3_case IN LISTS api_009a_3_timer_cases)
        add_test(NAME "api-009a-3-host.timer.${api_009a_3_case}"
            COMMAND server_api_009a_host_timer "${api_009a_3_case}")
        set_tests_properties("api-009a-3-host.timer.${api_009a_3_case}" PROPERTIES
            LABELS "api-009a-3-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
    # Hosted CI only (1468.1): its own label, run where the hosted foundation preset runs.
    add_test(NAME "api-009a-3-host-body.D09b_body_over_4096_is_413"
        COMMAND server_api_009a_host_timer_body D09b_body_over_4096_is_413)
    set_tests_properties("api-009a-3-host-body.D09b_body_over_4096_is_413" PROPERTIES
        LABELS "api-009a-3-host-body;acceptance;qt;server;loopback" TIMEOUT 240
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endif()

# #1497 uses the existing request head, but derives both deployment digests at run time.
if(SUBATHON_BUILD_DEPLOYMENT_1497_TESTS)
    set(deployment server_api_009a_host_deployment)
    add_executable(${deployment} deployment_tests.cpp)
    add_dependencies(${deployment} subathon_server)
    set_target_properties(${deployment} PROPERTIES AUTOMOC ON)
    target_include_directories(${deployment} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${deployment} PRIVATE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        DEPLOYMENT_ARTIFACT_INPUT="${sbt_drogon_root}/dependency-build.json"
        DEPLOYMENT_PROFILE_INPUT="${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json")
    target_link_libraries(${deployment} PRIVATE Qt6::Network
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${deployment})
    foreach(row P01 P02 P03 P04 P05 P06 P07 P08 P09 P10 P11 P12)
        add_test(NAME deployment-input-1497.${row} COMMAND ${deployment} ${row})
        set_tests_properties(deployment-input-1497.${row} PROPERTIES
            LABELS "deployment-input-1497;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

# #1306. One native lifetime per selector. Only F07 links the simulated F5 answer.
if(SUBATHON_BUILD_API_009A_FINAL_HOST_TESTS)
    set(assembly_rows F01_restart F03_logout F04_missing_bearer F05_owner_exists
        F06_unavailable F08_unqualified F09_public F16_list F17_other F18_current F19_pages
        F20_scope F21_guard)
    set(assembly_credit_rows F02_simulated_providers F10_drain F11_overlay_links
        F12_saved_maximum F13_saved_rule F14_saved_points F15_saved_milestone)
    set(assembly_rollback_rows F07_simulated_fault_real_host_and_transaction)
    foreach(part assembly assembly_credit assembly_rollback)
        set(target server_api_009a_host_${part})
        add_executable(${target} ${part}_tests.cpp)
        add_dependencies(${target} subathon_server)
        set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
        target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
        target_compile_definitions(${target} PRIVATE
            $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
            API_009A_KEY_PARENT="${CMAKE_CURRENT_BINARY_DIR}")
        target_link_libraries(${target} PRIVATE Qt6::Network
            subathon_server_intake subathon_clock_start_checkpoint
            subathon_keyed_recovery_store subathon_combined_permissions
            $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
        subathon_target_options(${target})
        foreach(row IN LISTS ${part}_rows)
            add_test(NAME api-009a-final-host.${row} COMMAND ${target} ${row})
            set_tests_properties(api-009a-final-host.${row} PROPERTIES
                LABELS "api-009a-final-host;acceptance;qt;server;loopback" TIMEOUT 240
                ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
        endforeach()
    endforeach()
    target_sources(server_api_009a_host_assembly_rollback PRIVATE ../api_014/stub.cpp)
endif()

if(SUBATHON_BUILD_API_978_HOST_TESTS)
    set(target server_api_009a_host_provider_status)
    add_executable(${target} provider_status_tests.cpp provider_host_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${target} PRIVATE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        API_009A_KEY_PARENT="${CMAKE_CURRENT_BINARY_DIR}"
        SETUP_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE Qt6::Network subathon_server_intake
        subathon_clock_start_checkpoint subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row plain C01 C02 C03 C04 C05 C06 C07 C08 C09 C10:internal C10:channel_mismatch
            C10:unauthorized H01 H02 H03 H04 H05 H06 H07)
        if(row STREQUAL "plain")
            add_test(NAME api-978-host.plain COMMAND ${target} P01 P02 P03 P04 P05 P06 P07 P08 P09 P10)
        else()
            add_test(NAME api-978-host.${row} COMMAND ${target} ${row})
        endif()
        set_tests_properties(api-978-host.${row} PROPERTIES
            LABELS "api-978-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

if(SUBATHON_BUILD_API_1573_HOST_TESTS)
    set(target server_api_009a_host_twitch_setup)
    add_executable(${target} twitch_setup_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    # AUTOMOC does not look into the shared rig that twitch_setup_tests.cpp includes. A target of
    # its own makes that moc, because in ${target} it would depend on its AUTOMOC and back.
    qt_generate_moc("${CMAKE_CURRENT_SOURCE_DIR}/provider_status_tests.cpp"
        "${CMAKE_CURRENT_BINARY_DIR}/shared_1573/provider_status_tests.moc")
    # That call turns AUTOMOC off for the file in this directory; the api-978-host target needs it.
    set_source_files_properties(provider_status_tests.cpp PROPERTIES SKIP_AUTOMOC OFF)
    add_custom_target(${target}_moc
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/shared_1573/provider_status_tests.moc")
    add_dependencies(${target} ${target}_moc)
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
        "${CMAKE_CURRENT_BINARY_DIR}/shared_1573")
    target_compile_definitions(${target} PRIVATE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        API_009A_KEY_PARENT="${CMAKE_CURRENT_BINARY_DIR}"
        SETUP_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE Qt6::Network subathon_server_intake
        subathon_clock_start_checkpoint subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row H11 H14 H15 H16 H17 H18 H19 H20 H21 H22 H23 H24 H25 H26 H27 H28 H29 H30 H31 H32
            H33 H34 H35 H36 H37 H38 H39 H40 H41 H42 H43 H44 H45 H46 H47 H48 H49 H50 H51 H52 H53 H54
            H55 H56 H57 H58 H59 H60 H61 H62 H63 H64 H65 H66 H67 H68 H69 H70 H71 H72 H73 H74 H75 H76 H78
            H80 H82 H84 H86 H87 H88 H89 H90 H91 H92 H93 H94 H95 H96 H97 H98 H99 H100 H101 H102 H103
            H104 H105 H106 H107 H108 H109 H110 H111 H112 H113 H114 H115 H116 H117 H118
            H119 H120 H121 H122 H123 H124 H125 H126 H127 H128 H129 H130 H131 H132 H133 H134 H135 H136
            H137 H138 H139 H140 H141 H142 H143)
        add_test(NAME api-1573-host.${row} COMMAND ${target} ${row})
        set_tests_properties(api-1573-host.${row} PROPERTIES
            LABELS "api-1573-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

if(SUBATHON_BUILD_API_1330_HOST_TESTS)
    set(target server_api_009a_host_review)
    add_executable(${target} review_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    # The moc of the shared rig, as for the Twitch setup rows above.
    qt_generate_moc("${CMAKE_CURRENT_SOURCE_DIR}/provider_status_tests.cpp"
        "${CMAKE_CURRENT_BINARY_DIR}/shared_1330/provider_status_tests.moc")
    set_source_files_properties(provider_status_tests.cpp PROPERTIES SKIP_AUTOMOC OFF)
    add_custom_target(${target}_moc
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/shared_1330/provider_status_tests.moc")
    add_dependencies(${target} ${target}_moc)
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
        "${CMAKE_CURRENT_BINARY_DIR}/shared_1330")
    target_compile_definitions(${target} PRIVATE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        API_009A_KEY_PARENT="${CMAKE_CURRENT_BINARY_DIR}"
        SETUP_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE Qt6::Network subathon_server_intake
        subathon_clock_start_checkpoint subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row HR01 HR02 HR03 HR04 HR05 HR06 HR07 HR08 HR09 HR10 HR11 HR12 HR13 HR14 HR15 HR16 HR17
            HR18 HR19 HR20 HR21 HR22 HR23 HR24 HR25 HR26)
        add_test(NAME api-1330-host.${row} COMMAND ${target} ${row})
        set_tests_properties(api-1330-host.${row} PROPERTIES
            LABELS "api-1330-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

if(SUBATHON_BUILD_API_290_HOST_TESTS)
    set(target server_api_009a_host_setup_status)
    add_executable(${target} setup_status_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${target} PRIVATE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        SETUP_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE Qt6::Network subathon_clock_start_checkpoint
        subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row plain H01 H02 H03 H04 H05 H06 H07 H08 H09 H10 H11 H12)
        if(row STREQUAL "plain")
            add_test(NAME api-290-host.plain COMMAND ${target} P01 P02 P03 P04 P05 P06 P07 P08 P09 P10)
        else()
            add_test(NAME api-290-host.${row} COMMAND ${target} ${row})
        endif()
        set_tests_properties(api-290-host.${row} PROPERTIES
            LABELS "api-290-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

# #1716 reads the time settings; the save (#1678), the backup status (#1874), the backup settings (#1959),
# the manual backup (#1960), the review of a restored copy (#1877), the correction of the
# remaining time (#1588) and the exchange rates (#1927) add their rows.
if(SUBATHON_BUILD_API_1678_HOST_TESTS)
    set(target server_api_009a_host_setup_time)
    add_executable(${target} setup_time_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${target} PRIVATE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        SETUP_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE Qt6::Network subathon_clock_start_checkpoint
        subathon_keyed_recovery_store subathon_combined_permissions subathon_server_rates
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row V01 V02 V03 V04 V05 V06 V07 V08 V09 V10 V11 V12 V13 V14 V15 V16 V17 V18 V19 V20
            W01 W02 W03 W04 E01 E02 E03 E04 E05 E06 E07 E08 N01 N02 N03 N04 N05 N06
            B01 B02 B03 B04 D01 D02 D03 D04 D05 D06 D07 D08 D09
            TD01 TD02 TD03 TD04 TD05 TD06 R01 R02 R03 R04 R05 R06 R07 R08 R09 R10)
        add_test(NAME api-1678-host.${row} COMMAND ${target} ${row})
        set_tests_properties(api-1678-host.${row} PROPERTIES
            LABELS "api-1678-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

# #1729 reads the rules in force (Y rows), #1730 is their dry run (Z rows) and #1760 tries one change (RD rows).
# #1774 does all three with saved rules (RS01, RS02) and #1761 saves one change (the other RS rows).
# #1837 leaves out the target of an action (RA rows). #1834 saves one milestone (MS rows).
if(SUBATHON_BUILD_API_1729_HOST_TESTS)
    set(target server_api_009a_host_setup_rules)
    add_executable(${target} setup_rules_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${target} PRIVATE QT_NO_KEYWORDS
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        SETUP_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE subathon_rule_simulator Qt6::Network subathon_clock_start_checkpoint
        subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row Y01 Y02 Y03 Y04 Y05 Y06 Y07 Y08 Y09 Y10 Y11 Y12 Y13 Y14
            Z01 Z02 Z03 Z04 Z05 Z06 Z07 Z08 Z09 Z10 Z11 Z12 Z13 Z14 Z15 Z16 Z17 Z18 Z19
            RD01 RD02 RD03 RD04 RD05 RD06 RD07 RD08 RD09 RD10 RD11 RD12 RD13 RD14 RD15 RD16 RD17 RD18
            RS01 RS02 RS03 RS04 RS05 RS06 RS07 RS08 RS09 RS10 RS11 RS12 RS13 RS14 RS15 RS16 S1
            RA01 RA02 RA03
            LR01 LR02 LR03 LR04 LR05 LR06 LR07 LR08 LR09 LR10 LR11 LR12 LR13
            MS01 MS02 MS02P MS03 MS04 MS05 MS06 MS08 MS09 MS10 MS11 MS12 MS13 MS14 MS15 MS16)
        add_test(NAME api-1729-host.${row} COMMAND ${target} ${row})
        set_tests_properties(api-1729-host.${row} PROPERTIES
            LABELS "api-1729-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

if(SUBATHON_BUILD_API_1527_HOST_TESTS)
    set(target server_api_009a_host_setup_trial)
    add_executable(${target} setup_trial_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${target} PRIVATE QT_NO_KEYWORDS
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        SETUP_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE subathon_rule_simulator Qt6::Network subathon_clock_start_checkpoint
        subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row plain W01 W02 W03 W04 W05 W06 W07 W08 W09 W10 W11 W12 W13 W16 W17 W18)
        if(row STREQUAL "plain")
            add_test(NAME api-1527-host.plain COMMAND ${target} T01 T02 T03 T04 T05 T06 T07 T08 T09 T10 T11 T12)
        else()
            add_test(NAME api-1527-host.${row} COMMAND ${target} ${row})
        endif()
        set_tests_properties(api-1527-host.${row} PROPERTIES
            LABELS "api-1527-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

# #1331. One native lifetime per selector, with the same host dependencies as assembly.
if(SUBATHON_BUILD_API_1331_HOST_TESTS)
    set(milestone_rows CAP_negotiation M02_assembled_paused M06_missing M07_bearer_origin M07_cookie_marker
        Browser_shipped_refusal_until_1455_1339 M08_revoke_track M11_G3_first_start
        A1_details_capability A2_details_missing A3_details_revoked_track A4_details_first_start
        M16_query_shipped_refusal_until_1455_1339 M16_body M16_type M16_conditional
        M17_post_shipped_refusal_until_1455_1339)
    set(milestone_read_rows M01_before M02_between M03_complete M04_deficit M05_empty
        M08_unknown_facts M09_old_session M10_disabled M10_denied M12_changed M12_unresolved
        M13_missing M14_limit M14_over_limit M15_crossing M19_changed_pin M19_outage
        G1_missing_operation G2_no_source OBS_rollback OBS_unknown OBS_abnormal)
    foreach(part milestone milestone_read)
        set(target server_api_009a_host_${part})
        add_executable(${target} ${part}_tests.cpp)
        add_dependencies(${target} subathon_server)
        set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
        target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
        target_compile_definitions(${target} PRIVATE
            $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
            MILESTONE_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
        target_link_libraries(${target} PRIVATE Qt6::Network
            subathon_server_intake subathon_clock_start_checkpoint
            subathon_keyed_recovery_store subathon_combined_permissions
            $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
        subathon_target_options(${target})
        foreach(row IN LISTS ${part}_rows)
            add_test(NAME api-1331-host.${row} COMMAND ${target} ${row})
            set_tests_properties(api-1331-host.${row} PROPERTIES
                LABELS "api-1331-host;acceptance;qt;server;loopback" TIMEOUT 240
                ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
        endforeach()
    endforeach()
endif()

option(SUBATHON_BUILD_OVERLAY_CONSOLE_484_HOST_TESTS "Overlay link console" OFF)
if(SUBATHON_BUILD_OVERLAY_CONSOLE_484_HOST_TESTS)
    set(target server_api_009a_host_overlay_console)
    add_executable(${target} overlay_console_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${target} PRIVATE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>)
    target_link_libraries(${target} PRIVATE Qt6::Network
        subathon_server_intake subathon_clock_start_checkpoint
        subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row H01 H02 H03 H04 H05 H06 H07 H08 H09)
        add_test(NAME overlay-console-484-host.${row} COMMAND ${target} ${row})
        set_tests_properties(overlay-console-484-host.${row} PROPERTIES
            LABELS "overlay-console-484-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

# #1649. Owner overlay links over HTTP, one native lifetime per example.
if(SUBATHON_BUILD_API_1649_HOST_TESTS)
    set(target server_api_009a_host_overlay_links)
    add_executable(${target} overlay_links_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(subathon_server_host PRIVATE SUBATHON_OVERLAY_READ_PROBE)
    target_compile_definitions(${target} PRIVATE SUBATHON_OVERLAY_READ_PROBE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        MILESTONE_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE Qt6::Network subathon_clock_start_checkpoint
        subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row X01 X02 X03 X04 X05 X06 X07 X08 X09 X10 X11 X12 X16 X17 C10)
        add_test(NAME api-1649-host.${row} COMMAND ${target} ${row})
        set_tests_properties(api-1649-host.${row} PROPERTIES
            LABELS "api-1649-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()

# #982. E01 runs in the web job. Each remaining example owns one native lifetime.
if(SUBATHON_BUILD_API_982_HOST_TESTS)
    set(target server_api_009a_host_overlay_read)
    add_executable(${target} overlay_read_tests.cpp)
    add_dependencies(${target} subathon_server)
    set_target_properties(${target} PROPERTIES AUTOMOC ON BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(subathon_server_host PRIVATE SUBATHON_OVERLAY_READ_PROBE)
    target_compile_definitions(${target} PRIVATE SUBATHON_OVERLAY_READ_PROBE
        $<TARGET_PROPERTY:server_api_009a_host_host,COMPILE_DEFINITIONS>
        MILESTONE_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    target_link_libraries(${target} PRIVATE Qt6::Network subathon_clock_start_checkpoint
        subathon_keyed_recovery_store subathon_combined_permissions
        $<TARGET_PROPERTY:server_api_009a_host_host,LINK_LIBRARIES>)
    subathon_target_options(${target})
    foreach(row E02 E03 E04 E05 E06 E07 E08 E09 E10 E11 E12 E13 E14 E15 E16 E17
            E18 E19 E20 E21 E22 E23 E24 E25 O1 O2 O3 O4 O5 O6 O7 O8 O9)
        add_test(NAME api-982-host.${row} COMMAND ${target} ${row})
        set_tests_properties(api-982-host.${row} PROPERTIES
            LABELS "api-982-host;acceptance;qt;server;loopback" TIMEOUT 240
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
endif()
