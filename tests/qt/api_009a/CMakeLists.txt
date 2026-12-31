# SPDX-License-Identifier: GPL-3.0-or-later
subathon_add_qt_suite(server_api_009a
    NAME api-009a SOURCES startup_tests.cpp backup_key_tests.cpp backup_public_key_tests.cpp
        backup_check_tests.cpp backup_make_tests.cpp restore_tests.cpp
        ../../support/credential_native_controls.cpp
    LIBRARIES subathon_server_program subathon_clock_start_checkpoint subathon_backup_envelope
        subathon_rate_credentials subathon_session_resolution subathon_sqlite_receipts
        subathon_sqlite_milestone_groups subathon_rule_chain_state Sodium::Sodium Qt6::Sql
    LABELS "api-009a;acceptance;qt;server" TIMEOUT 300)
target_compile_definitions(server_api_009a PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
    API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json"
    SUBATHON_SERVER_PROGRAM="$<TARGET_FILE:subathon_server>")
# #1609, #1831 and #1850: the backup tests run the built program.
add_dependencies(server_api_009a subathon_server)
target_include_directories(server_api_009a PRIVATE ../storage_021)
foreach(symbol IN ITEMS sodium_init randombytes_buf sodium_malloc sodium_mlock sodium_free)
    target_link_options(server_api_009a PRIVATE "LINKER:--wrap=${symbol}")
endforeach()
# #1875, #326: restored copies, on their own because the suite above is near its time limit.
subathon_add_qt_suite(server_api_009a_restore
    NAME api-009a-restore SOURCES restore_operation_main.cpp restore_tests.cpp
        backup_check_tests.cpp backup_make_tests.cpp
    LIBRARIES $<TARGET_PROPERTY:server_api_009a,LINK_LIBRARIES>
    LABELS "api-009a;acceptance;qt;server" TIMEOUT 300)
target_compile_definitions(server_api_009a_restore PRIVATE
    $<TARGET_PROPERTY:server_api_009a,COMPILE_DEFINITIONS>)
target_include_directories(server_api_009a_restore PRIVATE ../storage_021)
add_dependencies(server_api_009a_restore subathon_server)
# #738: U06, U07 and U09 advance stores of the versions 35 to 37. They and the second copy of the
# program, which makes their backups, are linked to the old list and are never shipped.
subathon_add_old_store_suite(server_api_009a_restore api-009a-restore
    "restore_operation_main.cpp;restore_tests.cpp;backup_check_tests.cpp;backup_make_tests.cpp")
target_include_directories(server_api_009a_restore_old_store PRIVATE ../storage_021)
add_executable(server_api_009a_old_program "${PROJECT_SOURCE_DIR}/server/src/program/main.cpp")
target_link_libraries(server_api_009a_old_program PRIVATE subathon_server_program)
subathon_target_options(server_api_009a_old_program)
target_compile_definitions(server_api_009a_restore_old_store PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
    API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json"
    SUBATHON_SERVER_PROGRAM="$<TARGET_FILE:server_api_009a_old_program>")
add_dependencies(server_api_009a_restore_old_store server_api_009a_old_program)
# #738: domain_identity, U06, U07 and U09 run on release 1 with two more steps, the domain list of
# storage_035/format2. They and the second copy of the program, which makes their backups, compile
# the leaf with it and are never shipped (K23 of sqlite-successor-catalog-v1.md).
subathon_add_qt_suite(server_api_009a_restore_domain
    NAME api-009a-restore-domain SOURCES restore_operation_main.cpp restore_tests.cpp
        backup_check_tests.cpp backup_make_tests.cpp
    LIBRARIES $<TARGET_PROPERTY:server_api_009a,LINK_LIBRARIES>
    LABELS "api-009a;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_api_009a_restore_domain PRIVATE ../storage_021)
add_executable(server_api_009a_domain_program "${PROJECT_SOURCE_DIR}/server/src/program/main.cpp")
target_link_libraries(server_api_009a_domain_program PRIVATE subathon_server_program)
subathon_target_options(server_api_009a_domain_program)
target_compile_definitions(server_api_009a_restore_domain PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
    API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json"
    SUBATHON_SERVER_PROGRAM="$<TARGET_FILE:server_api_009a_domain_program>")
add_dependencies(server_api_009a_restore_domain server_api_009a_domain_program)
foreach(target IN ITEMS server_api_009a_restore_domain server_api_009a_domain_program)
    target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp")
    target_compile_definitions(${target} PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG
        SUBATHON_SUCCESSOR_DOMAIN_LIST)
    target_include_directories(${target} BEFORE PRIVATE ../storage_035/format2/domain)
endforeach()

# #1815: the automatic exchange rates against TLS loopback peers and scripted answers. One CTest run
# per row; the certificates carry no label, so the label selects exactly the rows.
if(NOT TARGET subathon_server_rates)
    message(FATAL_ERROR "API-009a needs the exchange-rate runner (Boost, Sodium and Qt Network)")
endif()
find_program(RATES_FETCH_OPENSSL openssl REQUIRED)
set(rates_fetch_certs "${CMAKE_CURRENT_BINARY_DIR}/rate-certs")
add_test(NAME rates-fetch.certificates
    COMMAND "${CMAKE_COMMAND}" -DOPENSSL=${RATES_FETCH_OPENSSL} -DOUT=${rates_fetch_certs}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/rate_certs.cmake")
set_tests_properties(rates-fetch.certificates PROPERTIES FIXTURES_SETUP rates_fetch_certificates)
add_executable(server_rates_fetch rate_runner_tests.cpp ../twitch_001c/support.cpp)
target_link_libraries(server_rates_fetch PRIVATE subathon_server_rates
    subathon_clock_start_checkpoint Qt6::Test Qt6::Sql Qt6::Network subathon_test_fixtures)
target_compile_definitions(server_rates_fetch PRIVATE TWITCH_001C_CERT_DIR="${rates_fetch_certs}"
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
subathon_target_options(server_rates_fetch)
foreach(row H01 H02 H03 H04 H05 H06 B01 B02 B03 B07 B08 B09 B13 B14 B15 B16a B16b B17 B18 B19
        B20 B21 B22 B23 B24 B25)
    add_test(NAME rates-fetch.${row} COMMAND server_rates_fetch)
    set_tests_properties(rates-fetch.${row} PROPERTIES ENVIRONMENT "RATES_FETCH_ROW=${row}"
        LABELS "rates-fetch;acceptance;qt;server" TIMEOUT 120
        FIXTURES_REQUIRED rates_fetch_certificates)
endforeach()

if(SUBATHON_BUILD_API_009A_4_TESTS)
    if(NOT TARGET subathon_server_intake OR NOT TARGET subathon_sqlite_financial_refunds
            OR NOT TARGET subathon_keyed_recovery_store)
        message(FATAL_ERROR "API-009a-4 needs the program intake owners (sqlite-reference-capture-debug)")
    endif()
    foreach(part twitch credit accept progress refund recovery)
        set(target server_api_009a_4_${part})
        subathon_add_qt_suite(${target}
            NAME api-009a-4-${part} SOURCES ${part}_tests.cpp
            LIBRARIES subathon_server_intake subathon_clock_start_checkpoint
                subathon_keyed_recovery_store subathon_live_clock_store
                subathon_combined_permissions subathon_timer_lifecycle_routes
                subathon_sqlite_financial_refunds subathon_sqlite_milestone_target_edits
                subathon_sqlite_modifier_activations subathon_refund_entitlement
                subathon_reference_intake subathon_sqlite_successor_advance Qt6::Sql
            LABELS "api-009a-4;acceptance;qt;server" TIMEOUT 300)
        target_compile_definitions(${target} PRIVATE
            CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
        target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
    endforeach()
    # #1622: every restart at the writer limits of the server program.
    target_compile_definitions(server_api_009a_4_recovery PRIVATE WRITER_PROFILE_889)
    if(NOT TARGET subathon_streamelements_intake OR NOT TARGET subathon_streamelements_astro_session
            OR NOT TARGET subathon_twitch_console OR NOT TARGET subathon_streamelements_console
            OR NOT TARGET subathon_twitch_grant_store OR NOT TARGET subathon_twitch_http)
        message(FATAL_ERROR "API-009a-4 needs the provider sessions and console owners")
    endif()
    subathon_add_qt_suite(server_api_009a_4_intake
        NAME api-009a-4-intake SOURCES intake_tests.cpp
        LIBRARIES $<TARGET_PROPERTY:server_api_009a_4_credit,LINK_LIBRARIES>
        LABELS "api-009a-4;acceptance;qt;server" TIMEOUT 300)
    target_compile_definitions(server_api_009a_4_intake PRIVATE
        CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
    target_include_directories(server_api_009a_4_intake PRIVATE "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
endif()

if(SUBATHON_BUILD_REVIEW_1681_TESTS)
    subathon_add_qt_suite(server_review_1681
        NAME review-1681 SOURCES review_service_tests.cpp
        LIBRARIES $<TARGET_PROPERTY:server_api_009a_4_credit,LINK_LIBRARIES>
        LABELS "review-1681;acceptance;qt;server" TIMEOUT 300)
    target_compile_definitions(server_review_1681 PRIVATE
        CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
    target_include_directories(server_review_1681 PRIVATE "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
endif()

if(SUBATHON_BUILD_TWITCH_007_TESTS)
    set(program "${PROJECT_SOURCE_DIR}/server/src/program")
    foreach(part observer twitch intake)
        set(target server_twitch_007_${part})
        set(source ${part}_tests.cpp)
        if(part STREQUAL "observer")
            set(source twitch_observer_tests.cpp)
        endif()
        subathon_add_qt_suite(${target} NAME twitch-007-${part}
            SOURCES ${source} ${program}/intake.cpp ${program}/twitch.cpp ${program}/twitch_observer.cpp
            LIBRARIES $<TARGET_PROPERTY:server_api_009a_4_credit,LINK_LIBRARIES> Sodium::Sodium
            LABELS "twitch-007;acceptance;qt;server" TIMEOUT 300)
        target_compile_definitions(${target} PRIVATE SUBATHON_TWITCH_OBSERVER
            CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
        target_include_directories(${target} PRIVATE ../storage_021)
    endforeach()
    target_compile_definitions(server_twitch_007_observer PRIVATE WRITER_PROFILE_889)
    add_test(NAME twitch-007.scan COMMAND ${CMAKE_COMMAND}
        -Darchive=$<TARGET_FILE:subathon_server_intake> -Dprogram=$<TARGET_FILE:server_twitch_007_intake>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scan_twitch_observer.cmake)
    set_tests_properties(twitch-007.scan PROPERTIES LABELS twitch-007)
endif()

if(SUBATHON_BUILD_STREAMELEMENTS_005_TESTS)
    set(program "${PROJECT_SOURCE_DIR}/server/src/program")
    foreach(part observer intake)
        set(target server_streamelements_005_${part})
        subathon_add_qt_suite(${target} NAME streamelements-005-${part}
            SOURCES ${part}_tests.cpp ${program}/intake.cpp ${program}/streamelements.cpp
                ${program}/streamelements_observer.cpp
            LIBRARIES $<TARGET_PROPERTY:server_api_009a_4_credit,LINK_LIBRARIES> Sodium::Sodium
            LABELS "streamelements-005;acceptance;qt;server" TIMEOUT 300)
        target_compile_definitions(${target} PRIVATE SUBATHON_STREAMELEMENTS_OBSERVER
            CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
        target_include_directories(${target} PRIVATE ../storage_021)
    endforeach()
    target_compile_definitions(server_streamelements_005_observer PRIVATE WRITER_PROFILE_889)
    add_test(NAME streamelements-005.scan COMMAND ${CMAKE_COMMAND}
        -Darchive=$<TARGET_FILE:subathon_server_intake> -Dprogram=$<TARGET_FILE:server_streamelements_005_intake>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scan_observer.cmake)
    set_tests_properties(streamelements-005.scan PROPERTIES LABELS streamelements-005)
endif()

option(SUBATHON_BUILD_WRITER_PROFILE_889_TESTS "Production writer admission" OFF)
if(SUBATHON_BUILD_WRITER_PROFILE_889_TESTS)
    if(NOT TARGET server_api_009a_4_credit)
        message(FATAL_ERROR "Enable SUBATHON_BUILD_API_009A_4_TESTS for #889")
    endif()
    foreach(part writer_profile intake)
        set(target server_writer_profile_889_${part})
        subathon_add_qt_suite(${target}
            NAME writer-profile-889-${part} SOURCES ${part}_tests.cpp
            LIBRARIES $<TARGET_PROPERTY:server_api_009a_4_credit,LINK_LIBRARIES>
            LABELS "writer-profile-889;acceptance;qt;server" TIMEOUT 300)
        target_compile_definitions(${target} PRIVATE WRITER_PROFILE_889
            CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
        target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/tests/qt/storage_021")
    endforeach()
endif()

# #1847: the tip reviews of intake_tests.cpp start from the JSON text of a request.
set(review_routes "${PROJECT_SOURCE_DIR}/server/src/program/review_routes.cpp")
set_source_files_properties(${review_routes} PROPERTIES COMPILE_DEFINITIONS QT_NO_KEYWORDS)
foreach(target IN ITEMS server_api_009a_4_intake server_twitch_007_intake
        server_streamelements_005_intake server_writer_profile_889_intake)
    if(TARGET ${target})
        target_sources(${target} PRIVATE ${review_routes})
        target_link_libraries(${target} PRIVATE subathon_auth_body_decoders Sodium::Sodium)
    endif()
endforeach()

# #1967: each program of intake_tests.cpp runs in two parts, which together are all its rows.
foreach(suite IN ITEMS api-009a-4 twitch-007 streamelements-005)
    string(REPLACE "-" "_" target "server_${suite}_intake")
    if(TARGET ${target})
        get_property(labels TEST ${suite}-intake.suite PROPERTY LABELS)
        add_test(NAME ${suite}-intake-review.suite COMMAND ${target})
        set_tests_properties(${suite}-intake-review.suite PROPERTIES
            LABELS "${labels}" TIMEOUT 300 ENVIRONMENT INTAKE_PART=review)
        set_tests_properties(${suite}-intake.suite PROPERTIES ENVIRONMENT INTAKE_PART=first)
    endif()
endforeach()
# #1877: so does the program of credit_tests.cpp, which only api-009a-4 builds.
if(TARGET server_api_009a_4_credit)
    get_property(labels TEST api-009a-4-credit.suite PROPERTY LABELS)
    add_test(NAME api-009a-4-credit-second.suite COMMAND server_api_009a_4_credit)
    set_tests_properties(api-009a-4-credit-second.suite PROPERTIES
        LABELS "${labels}" TIMEOUT 300 ENVIRONMENT CREDIT_PART=second)
    set_tests_properties(api-009a-4-credit.suite PROPERTIES ENVIRONMENT CREDIT_PART=first)
endif()

# #1468 (API-009a-3): the program's first Start, its timer ports under the #280 Dispatcher, the
# pending pair at opening and the provider gate (start_tests.cpp). Opt-in
# (SUBATHON_BUILD_API_009A_3_TESTS, default OFF, with SUBATHON_BUILD_API_009A_TESTS).
if(SUBATHON_BUILD_API_009A_3_TESTS)
    if(NOT TARGET subathon_server_timer_ports OR NOT TARGET subathon_keyed_recovery_store)
        message(FATAL_ERROR "API-009a-3 needs the program's timer ports (sqlite-reference-capture-debug)")
    endif()
    subathon_add_qt_suite(server_api_009a_3
        NAME api-009a-3 SOURCES start_tests.cpp
        LIBRARIES subathon_server_timer_ports subathon_server_program
            subathon_clock_start_checkpoint subathon_keyed_recovery_store subathon_live_clock_store
            subathon_combined_permissions subathon_timer_lifecycle_routes Qt6::Sql
        LABELS "api-009a-3;acceptance;qt;server" TIMEOUT 300)
    target_compile_definitions(server_api_009a_3 PRIVATE
        CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
        SUBATHON_SERVER_PROGRAM="$<TARGET_FILE:subathon_server>")
    # #1700: S06 runs the built program.
    add_dependencies(server_api_009a_3 subathon_server)
endif()

option(SUBATHON_BUILD_OVERLAY_GRANTS_484_TESTS "Overlay grants and guarded upgrade" OFF)
if(SUBATHON_BUILD_OVERLAY_GRANTS_484_TESTS)
    foreach(part grants upgrade)
        set(target server_overlay_484_${part})
        subathon_add_qt_suite(${target}
            NAME overlay-grants-484-${part} SOURCES overlay_${part}_tests.cpp
            LIBRARIES subathon_server_program subathon_session_resolution
                subathon_sqlite_successor_advance Qt6::Sql Sodium::Sodium
            LABELS "overlay-grants-484;acceptance;qt;server" TIMEOUT 300)
        target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
            ../storage_021 ../storage_035)
    endforeach()
    target_sources(server_overlay_484_upgrade PRIVATE ../storage_021/fake_ops02_update_hold.cpp
        ../storage_021/v23_inspection_fixture.cpp)
    target_link_libraries(server_overlay_484_upgrade PRIVATE subathon_sqlite_v23_rebuild
        subathon_sqlite_v23_rebuild_support subathon_rule_chain_state subathon_sqlite_contributions
        subathon_rate_credentials subathon_sqlite_permission_graph)
endif()
