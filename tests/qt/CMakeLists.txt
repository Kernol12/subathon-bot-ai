include("${PROJECT_SOURCE_DIR}/cmake/AcceptanceRegistration.cmake")

# #738: builds the source of a suite a second time, with its libraries, labels and time limit. The
# definition leaves only the functions on old stores in the second program; the first has all others.
# storage_035/plain or storage_035/old links the second one to its list.
function(subathon_add_old_store_suite target name source)
    get_target_property(libraries ${target} LINK_LIBRARIES)
    get_test_property(${name}.suite LABELS labels)
    get_test_property(${name}.suite TIMEOUT timeout)
    subathon_add_qt_suite(${target}_old_store NAME ${name}-old-store SOURCES ${source}
        LIBRARIES ${libraries} LABELS "${labels}" TIMEOUT ${timeout})
    target_include_directories(${target}_old_store PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(${target}_old_store PRIVATE SUBATHON_OLD_STORE_CASES)
endfunction()

# #738: the target compiles the leaf with the domain list of storage_035/format2, ahead of the
# archives (K23 of sqlite-successor-catalog-v1.md). Its stores of format 1 stay on one open writer.
function(subathon_link_domain_catalog target)
    target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp")
    target_compile_definitions(${target} PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG
        SUBATHON_SUCCESSOR_DOMAIN_LIST)
    target_include_directories(${target} BEFORE PRIVATE
        "${PROJECT_SOURCE_DIR}/tests/qt/storage_035/format2/domain")
endfunction()
# A second program from the same sources on the domain list. storage_035/plain links the first one.
function(subathon_add_domain_suite target name)
    foreach(property IN ITEMS SOURCES LINK_LIBRARIES INCLUDE_DIRECTORIES COMPILE_DEFINITIONS)
        get_target_property(${property} ${target} ${property})
    endforeach()
    get_test_property(${name}.suite LABELS labels)
    get_test_property(${name}.suite TIMEOUT timeout)
    subathon_add_qt_suite(${target}_domain NAME ${name}-domain SOURCES ${SOURCES}
        LIBRARIES ${LINK_LIBRARIES} LABELS "${labels}" TIMEOUT ${timeout})
    target_include_directories(${target}_domain PRIVATE ${INCLUDE_DIRECTORIES})
    if(COMPILE_DEFINITIONS)
        target_compile_definitions(${target}_domain PRIVATE ${COMPILE_DEFINITIONS})
    endif()
    subathon_link_domain_catalog(${target}_domain)
endfunction()

if(SUBATHON_BUILD_CONNECTOR_LIFECYCLE_TESTS)
    subathon_add_qt_suite(server_connector_lifecycle_acceptance
        NAME connector-lifecycle SOURCES connector_lifecycle_tests.cpp
        LIBRARIES subathon_connector_lifecycle
        LABELS "connector-lifecycle;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_DESKTOP_CLIENT_TESTS)
    # DESKTOP-001A: client models under Qt Test, the QML shell under Qt Quick Test. Both run
    # headless against fake servers built from the committed api.v1 examples.
    set(sbt_api_v1_examples "${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
    subathon_add_qt_suite(desktop_client_models
        NAME desktop-client.models SOURCES desktop_client_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-client;acceptance;qt;desktop")
    target_compile_definitions(desktop_client_models PRIVATE
        SUBATHON_API_V1_EXAMPLES="${sbt_api_v1_examples}")

    foreach(suite login overlay_links elements twitch_setup transport)
        subathon_add_qt_suite(desktop_${suite}_tests
            NAME desktop-client.${suite} SOURCES desktop_${suite}_tests.cpp
            LIBRARIES subathon_desktop_runtime
            LABELS "desktop-client;acceptance;qt;desktop")
        target_compile_definitions(desktop_${suite}_tests PRIVATE
            SUBATHON_API_V1_EXAMPLES="${sbt_api_v1_examples}")
    endforeach()
    # DESKTOP-001B (#1187): the owner-setup model rows D01-D09.
    subathon_add_qt_suite(desktop_owner_setup_tests
        NAME desktop-client.owner-setup SOURCES desktop_owner_setup_tests.cpp
        LIBRARIES subathon_desktop_runtime
        LABELS "desktop-client;acceptance;qt;desktop")
    target_compile_definitions(desktop_owner_setup_tests PRIVATE
        SUBATHON_API_V1_EXAMPLES="${sbt_api_v1_examples}")

    add_executable(desktop_client_quick desktop_client_quick_tests.cpp)
    set_target_properties(desktop_client_quick PROPERTIES AUTOMOC ON)
    target_compile_definitions(desktop_client_quick PRIVATE
        SUBATHON_QUICK_TEST_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
        SUBATHON_API_V1_EXAMPLES="${sbt_api_v1_examples}")
    target_link_libraries(desktop_client_quick PRIVATE
        subathon_desktop_shell subathon_desktop_shellplugin Qt6::QuickTest subathon_desktop_runtime)
    subathon_target_options(desktop_client_quick)
    # One program, nine entries, none near the time limit: the pages (#1785), the page Rules (#1983), the
    # main screen's cases (#1602), those of the page Timer (#1905), the Twitch card of Connections (#1707),
    # its StreamElements card (#1905), the question for the password (#1723) and the time debt (#2069) have
    # folders of their own, all others stay in desktop_client_qml. The folder of the password question also
    # holds the page for several decisions (#1677) and the page Rules while the event runs (#1944).
    add_test(NAME desktop-client.quick.suite COMMAND desktop_client_quick)
    add_test(NAME desktop-client.quick-pages.suite COMMAND desktop_client_quick)
    add_test(NAME desktop-client.quick-rules.suite COMMAND desktop_client_quick)
    add_test(NAME desktop-client.quick-main.suite COMMAND desktop_client_quick)
    add_test(NAME desktop-client.quick-timer.suite COMMAND desktop_client_quick)
    add_test(NAME desktop-client.quick-connections.suite COMMAND desktop_client_quick)
    add_test(NAME desktop-client.quick-elements.suite COMMAND desktop_client_quick)
    add_test(NAME desktop-client.quick-password.suite COMMAND desktop_client_quick)
    add_test(NAME desktop-client.quick-debt.suite COMMAND desktop_client_quick)
    set_tests_properties(desktop-client.quick.suite desktop-client.quick-main.suite desktop-client.quick-timer.suite
        desktop-client.quick-pages.suite desktop-client.quick-rules.suite desktop-client.quick-elements.suite
        desktop-client.quick-connections.suite desktop-client.quick-password.suite desktop-client.quick-debt.suite PROPERTIES
        LABELS "desktop-client;acceptance;qt;desktop" TIMEOUT 120)
    set_tests_properties(desktop-client.models.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # Named although it is the program's default: a value from outside must not choose another.
    set_tests_properties(desktop-client.quick.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml"
        TIMEOUT 240)
    set_tests_properties(desktop-client.quick-pages.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml_pages"
        TIMEOUT 240)
    set_tests_properties(desktop-client.quick-rules.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml_rules"
        TIMEOUT 240)
    set_tests_properties(desktop-client.quick-main.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml_main"
        TIMEOUT 240)
    set_tests_properties(desktop-client.quick-timer.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml_timer"
        TIMEOUT 240)
    set_tests_properties(desktop-client.quick-connections.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml_connections"
        TIMEOUT 240)
    set_tests_properties(desktop-client.quick-elements.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml_elements"
        TIMEOUT 240)
    set_tests_properties(desktop-client.quick-password.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml_password")
    set_tests_properties(desktop-client.quick-debt.suite PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SUBATHON_QUICK_TEST_FOLDER=desktop_client_qml_debt")

    subathon_add_qt_suite(desktop_timer_tests
        NAME desktop-timer.models SOURCES desktop_timer_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-timer;acceptance;qt;desktop")
    target_compile_definitions(desktop_timer_tests PRIVATE
        SUBATHON_API_V1_EXAMPLES="${sbt_api_v1_examples}"
        SUBATHON_DESKTOP_TIMER_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/desktop/timer")

    subathon_add_qt_suite(desktop_milestone_tests
        NAME desktop-milestone.models SOURCES desktop_milestone_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-milestone;acceptance;qt;desktop")
    target_compile_definitions(desktop_milestone_tests PRIVATE
        SUBATHON_API_V1_EXAMPLES="${sbt_api_v1_examples}"
        SUBATHON_DESKTOP_MILESTONE_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/desktop/milestone")
    subathon_add_qt_suite(desktop_milestone_r1179_3_tests
        NAME desktop-milestone.r1179-3 SOURCES desktop_milestone_r1179_3_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-milestone;acceptance;qt;desktop")

    subathon_add_qt_suite(desktop_contribution_tests
        NAME desktop-contribution.models SOURCES desktop_contribution_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-contribution;acceptance;qt;desktop")
    target_compile_definitions(desktop_contribution_tests PRIVATE
        SUBATHON_API_V1_EXAMPLES="${sbt_api_v1_examples}"
        SUBATHON_DESKTOP_CONTRIBUTION_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/desktop/contribution")

    subathon_add_qt_suite(desktop_modifier_tests
        NAME desktop-modifier.models SOURCES desktop_modifier_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-modifier;acceptance;qt;desktop")
    target_compile_definitions(desktop_modifier_tests PRIVATE
        SUBATHON_DESKTOP_MODIFIER_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/desktop/modifier")

    subathon_add_qt_suite(desktop_rule_tests
        NAME desktop-rule.models SOURCES desktop_rule_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-rule;acceptance;qt;desktop")
    target_compile_definitions(desktop_rule_tests PRIVATE
        SUBATHON_DESKTOP_RULE_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/desktop/rule")

    subathon_add_qt_suite(desktop_integration_tests
        NAME desktop-integration.models SOURCES desktop_integration_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-integration;acceptance;qt;desktop")
    target_compile_definitions(desktop_integration_tests PRIVATE
        SUBATHON_API_V1_EXAMPLES="${sbt_api_v1_examples}")

    subathon_add_qt_suite(desktop_rate_tests
        NAME desktop-rate.models SOURCES desktop_rate_tests.cpp
        LIBRARIES subathon_desktop_client
        LABELS "desktop-rate;acceptance;qt;desktop")
endif()

if(SUBATHON_BUILD_API_HOST_TESTS)
    option(SUBATHON_BUILD_API_023_HOST_CONSUMER_TESTS
        "Assemble the standalone API-023 Host fatal consumer baseline" OFF)
    if(SUBATHON_BUILD_API_023_HOST_CONSUMER_TESTS)
        add_subdirectory(api_023)
    endif()

    # Exception to the usual whole-runner registration: the frozen native
    # profile installs once per process. Preserve every individual data row.
    add_executable(server_api_host_acceptance api_host_tests.cpp)
    set_target_properties(server_api_host_acceptance PROPERTIES AUTOMOC ON)
    target_link_libraries(server_api_host_acceptance PRIVATE
        subathon_api_host Qt6::Test subathon_test_fixtures)
    subathon_target_options(server_api_host_acceptance)
    include(api_host_cases.cmake)
    foreach(host_case IN LISTS subathon_api_host_cases)
        add_test(NAME "api-host.${host_case}" COMMAND server_api_host_acceptance "${host_case}")
        # Each invocation has at most one host. The 180s process watchdog covers
        # bounded fixture waits/cleanup; it never certifies blocked work stopped.
        set_tests_properties("api-host.${host_case}" PROPERTIES
            LABELS "api-host;acceptance;qt;server;intentional-red" TIMEOUT 180
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()

    if(SUBATHON_BUILD_API_040_STAGE1)
        add_subdirectory(api_040)
    endif()
    # #1338: host public routes on the real Drogon transport (native host selection only).
    if(SUBATHON_BUILD_API_HOST_NATIVE_TESTS)
        add_subdirectory(api_host_public)
        # API-004 (#284): negotiate and the overlay pages as composed public routes.
        add_subdirectory(api_004/host)
    endif()
    if(SUBATHON_BUILD_API_013_STAGE1)
        add_subdirectory(api_013)
    endif()
    # ACCESS-008 (#585): the local-login owner on the API-013 rig, default OFF (native job).
    option(SUBATHON_BUILD_ACCESS_008_TESTS "Build the ACCESS-008 local-login tests" OFF)
    if(SUBATHON_BUILD_ACCESS_008_TESTS AND SUBATHON_BUILD_API_013_STAGE1 AND
       TARGET subathon_local_login)
        add_subdirectory(access_008)
    endif()
    # SESSION-002 (#262) T2: the host lifecycle rows on the same rig, default OFF.
    option(SUBATHON_BUILD_SESSION_002_HOST_TESTS "Build the SESSION-002 host lifecycle rows" OFF)
    if(SUBATHON_BUILD_SESSION_002_HOST_TESTS AND SUBATHON_BUILD_API_013_STAGE1 AND
       TARGET subathon_local_login)
        add_subdirectory(session_002/host)
    endif()
    # SESSION-003 (#264): desktop authorization on the composed shipping host, default OFF.
    option(SUBATHON_BUILD_SESSION_003_HOST_TESTS "Build the SESSION-003 host rows" OFF)
    if(SUBATHON_BUILD_SESSION_003_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS)
        add_subdirectory(session_003)
    endif()
    # API-013-REG (#1280) part B: the AUTH routes on the composed shipping host, default OFF.
    option(SUBATHON_BUILD_API_013_REG_HOST_TESTS "Build the API-013-REG host rows" OFF)
    if(SUBATHON_BUILD_API_013_REG_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS AND
       SUBATHON_BUILD_API_013_STAGE1 AND TARGET subathon_local_login)
        add_subdirectory(api_013_reg_host)
    endif()
    # API-009a-2 (#1467): the server program's composition on the production Host, default OFF.
    option(SUBATHON_BUILD_API_009A_HOST_TESTS "Build the API-009a host and wire rows" OFF)
    # #1468 (API-009a-3): the timer family's wire rows in api_009a_host (needs the option above).
    option(SUBATHON_BUILD_API_009A_3_HOST_TESTS "Build the API-009a-3 timer wire rows" OFF)
    option(SUBATHON_BUILD_API_009A_4_HOST_TESTS "Build the API-009a-4 provider console rows" OFF)
    option(SUBATHON_BUILD_DEPLOYMENT_1497_TESTS "Build the server deployment input rows" OFF)
    option(SUBATHON_BUILD_API_009A_FINAL_HOST_TESTS "Build the final API-009a assembly rows" OFF)
    option(SUBATHON_BUILD_API_982_HOST_TESTS "Build the overlay credential read rows" OFF)
    if(SUBATHON_BUILD_API_982_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Overlay reads require the native API-009a host suite")
    endif()
    option(SUBATHON_BUILD_API_1649_HOST_TESTS "Build the owner overlay link rows" OFF)
    if(SUBATHON_BUILD_API_1649_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Overlay links require the native API-009a host suite")
    endif()
    option(SUBATHON_BUILD_API_978_HOST_TESTS "Build the owner provider status rows" OFF)
    if(SUBATHON_BUILD_API_978_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_4_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Provider status requires the native provider console rows")
    endif()
    option(SUBATHON_BUILD_API_1527_HOST_TESTS "Build the owner setup trial rows" OFF)
    if(SUBATHON_BUILD_API_1527_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Setup trials require the native API-009a host suite")
    endif()
    option(SUBATHON_BUILD_API_1573_HOST_TESTS "Build the owner Twitch setup rows" OFF)
    if(SUBATHON_BUILD_API_1573_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_4_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Twitch setup requires the native provider console rows")
    endif()
    option(SUBATHON_BUILD_API_1330_HOST_TESTS "Build the owner contribution review rows" OFF)
    if(SUBATHON_BUILD_API_1330_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_4_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Contribution review requires the native provider console rows")
    endif()
    option(SUBATHON_BUILD_API_290_HOST_TESTS "Build the owner setup status rows" OFF)
    if(SUBATHON_BUILD_API_290_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Setup status requires the native API-009a host suite")
    endif()
    option(SUBATHON_BUILD_API_1678_HOST_TESTS "Build the owner time settings rows" OFF)
    if(SUBATHON_BUILD_API_1678_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Time settings require the native API-009a host suite")
    endif()
    option(SUBATHON_BUILD_API_1729_HOST_TESTS "Build the owner setup rules rows" OFF)
    if(SUBATHON_BUILD_API_1729_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Setup rules require the native API-009a host suite")
    endif()
    option(SUBATHON_BUILD_API_1331_HOST_TESTS "Build the milestone progress read rows" OFF)
    if(SUBATHON_BUILD_API_1331_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Milestone progress requires the native API-009a host suite")
    endif()
    if(SUBATHON_BUILD_API_009A_FINAL_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS
                 AND SUBATHON_BUILD_API_009A_4_HOST_TESTS AND SUBATHON_BUILD_DEPLOYMENT_1497_TESTS))
        message(FATAL_ERROR "API-009a assembly requires the native host, provider and deployment rows")
    endif()
    if(SUBATHON_BUILD_DEPLOYMENT_1497_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "Deployment input requires the native API-009a host suite")
    endif()
    if(SUBATHON_BUILD_API_009A_4_HOST_TESTS AND
            NOT (SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS))
        message(FATAL_ERROR "API-009a-4 host requires the native API-009a host suite")
    endif()
    if(SUBATHON_BUILD_API_009A_HOST_TESTS AND SUBATHON_BUILD_API_HOST_NATIVE_TESTS)
        add_subdirectory(api_009a_host)
    endif()
    if(SUBATHON_BUILD_SESSION_012_STAGE1)
        add_subdirectory(session_012)
    endif()
    if(SUBATHON_BUILD_API_014_STAGE1)
        add_subdirectory(api_014)
        # ACCESS-001 (#245): the identity-enrollment rows on the same rig.
        if(TARGET subathon_identity_enrollment)
            add_subdirectory(access_001)
        endif()
        # ACCESS-001b (#1401): the identity producer and writer-session seam rows.
        if(TARGET subathon_identity_enrollment AND TARGET subathon_sqlite_successor_advance)
            add_subdirectory(access_001b)
        endif()
    endif()

    add_executable(server_session_clock_acceptance session_clock_tests.cpp)
    set_target_properties(server_session_clock_acceptance PROPERTIES AUTOMOC ON)
    target_link_libraries(server_session_clock_acceptance PRIVATE
        subathon_session_clock subathon_session_resolution Qt6::Test subathon_test_fixtures)
    subathon_target_options(server_session_clock_acceptance)
    include(session_clock_cases.cmake)
    foreach(clock_case IN LISTS subathon_session_clock_ni_cases)
        add_test(NAME "session-clock.${clock_case}"
            COMMAND server_session_clock_acceptance "${clock_case}")
        set_tests_properties("session-clock.${clock_case}" PROPERTIES
            LABELS "session-clock;acceptance;qt;server" TIMEOUT 180
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
    foreach(clock_case IN LISTS subathon_session_clock_passing_cases)
        add_test(NAME "session-clock-control.${clock_case}"
            COMMAND server_session_clock_acceptance "${clock_case}")
        set_tests_properties("session-clock-control.${clock_case}" PROPERTIES
            LABELS "session-clock-control;acceptance;qt;server" TIMEOUT 180
            ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
    endforeach()
    subathon_add_qt_suite(server_session_clock_linux_acceptance
        NAME session-clock-linux SOURCES session_clock_linux_tests.cpp
        LIBRARIES subathon_session_clock
        LABELS "session-clock-linux;acceptance;qt;server" TIMEOUT 180)
    set_tests_properties(session-clock-linux.suite PROPERTIES
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endif()

if(SUBATHON_BUILD_SQLITE_REFERENCE_CAPTURE_TESTS)
    subathon_add_qt_suite(server_sqlite_reference_capture_acceptance
        NAME sqlite-reference-capture SOURCES sqlite_reference_capture_tests.cpp
        LIBRARIES subathon_sqlite_reference_capture
        LABELS "sqlite-reference-capture;acceptance;qt;server")
    subathon_add_qt_suite(server_reference_capture_values_acceptance
        NAME reference-capture-values SOURCES reference_capture_values_qt.cpp
        LIBRARIES subathon_reference_capture_values
        LABELS "reference-capture-values;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_APPLICATION_SERVICE_TESTS)
    subathon_add_qt_suite(server_application_service_acceptance
        NAME application-service SOURCES application_service_tests.cpp
        LIBRARIES subathon_original_application_service
        LABELS "application-service;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_MILESTONE_TIMELINE_TESTS)
    subathon_add_qt_suite(server_milestone_timeline_acceptance
        NAME milestone-timeline SOURCES milestone_timeline_tests.cpp
        LIBRARIES subathon_milestone_timeline
        LABELS "milestone-timeline;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_MILESTONE_GROUP_RESTART_TESTS)
    subathon_add_qt_suite(server_milestone_group_restart_acceptance
        NAME milestone-group-restart SOURCES milestone_group_restart_tests.cpp
        LIBRARIES subathon_sqlite_milestone_groups subathon_original_application_service
        LABELS "milestone-group-restart;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_MILESTONE_GROUP_DECISIONS_TESTS)
    subathon_add_qt_suite(server_milestone_group_decisions_acceptance
        NAME milestone-group-decisions SOURCES milestone_group_decisions_tests.cpp
        LIBRARIES subathon_sqlite_milestone_groups subathon_original_application_service
        LABELS "milestone-group-decisions;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_MODIFIER_ACTIVATIONS_TESTS)
    subathon_add_qt_suite(server_sqlite_modifier_activations_acceptance
        NAME sqlite-modifier-activations SOURCES sqlite_modifier_activations_tests.cpp
        LIBRARIES subathon_sqlite_modifier_activations subathon_original_application_service
        LABELS "sqlite-modifier-activations;acceptance;qt;server" TIMEOUT 180)
endif()

if(SUBATHON_BUILD_LIVE_FINANCIAL_REFUND_BASELINE)
    subathon_add_qt_suite(sqlite_live_financial_refunds_tests
        NAME live-financial-refunds
        SOURCES sqlite_live_financial_refunds_tests.cpp
        LIBRARIES subathon_sqlite_financial_refunds subathon_contribution_review
            subathon_reference_intake
        LABELS "live-financial-refunds;acceptance;qt;server" TIMEOUT 240)
endif()

if(SUBATHON_BUILD_SQLITE_FINANCIAL_REFUNDS_TESTS)
    subathon_add_qt_suite(server_sqlite_financial_refunds_acceptance
        NAME sqlite-financial-refunds SOURCES sqlite_financial_refunds_tests.cpp
        LIBRARIES subathon_sqlite_financial_refunds
        LABELS "sqlite-financial-refunds;acceptance;qt;server" TIMEOUT 180)
endif()

if(SUBATHON_BUILD_SQLITE_MILESTONE_TARGET_EDITS_TESTS)
    subathon_add_qt_suite(server_sqlite_milestone_target_edits_acceptance
        NAME sqlite-milestone-target-edits SOURCES sqlite_milestone_target_edits_tests.cpp
        LIBRARIES subathon_sqlite_milestone_target_edits
        LABELS "sqlite-milestone-target-edits;acceptance;qt;server" TIMEOUT 180)

    subathon_add_qt_suite(server_sqlite_milestone_target_edit_catalog_acceptance
        NAME sqlite-milestone-target-edit-catalog SOURCES sqlite_milestone_target_edit_catalog_tests.cpp
        LIBRARIES subathon_sqlite_milestone_target_edits
        LABELS "sqlite-milestone-target-edit-catalog;acceptance;qt;server" TIMEOUT 180)
endif()

if(SUBATHON_BUILD_SQLITE_CREDENTIAL_CATALOG_TESTS)
    subathon_add_qt_suite(server_sqlite_credential_catalog_acceptance
        NAME sqlite-credential-catalog SOURCES sqlite_credential_catalog_tests.cpp
        LIBRARIES subathon_sqlite_credential_catalog subathon_credential_storage
            subathon_sqlite_financial_refunds subathon_sqlite_milestone_groups
            subathon_sqlite_modifier_activations
        LABELS "sqlite-credential-catalog;acceptance;qt;server" TIMEOUT 180)
endif()

if(SUBATHON_BUILD_SQLITE_RATE_OVERRIDE_CATALOG_TESTS)
    subathon_add_qt_suite(server_sqlite_rate_override_catalog_acceptance
        NAME sqlite-rate-override-catalog SOURCES sqlite_rate_override_catalog_tests.cpp
        LIBRARIES subathon_sqlite_rate_overrides subathon_sqlite_modifier_activations
        LABELS "sqlite-rate-override-catalog;acceptance;qt;server" TIMEOUT 180)
endif()

if(SUBATHON_BUILD_SQLITE_RATE_OVERRIDE_WRITER_TESTS)
    subathon_add_qt_suite(server_sqlite_rate_override_writer_acceptance
        NAME sqlite-rate-override-writer SOURCES sqlite_rate_override_writer_tests.cpp
        LIBRARIES subathon_sqlite_rate_overrides subathon_sqlite_modifier_activations
        LABELS "sqlite-rate-override-writer;acceptance;qt;server" TIMEOUT 180)
    option(SUBATHON_BUILD_RATE_CATALOG_ENROLLMENT_STAGE1
        "Build the isolated rate catalog enrollment baseline and controls" OFF)
    if(SUBATHON_BUILD_RATE_CATALOG_ENROLLMENT_STAGE1)
        # Decision 843.2: compile the rate owner with the synthetic enrollment only
        # in the isolated fixture executable. The controls link the production owner.
        subathon_add_qt_suite(server_sqlite_rate_catalog_enrollment_fixture
            NAME sqlite-rate-catalog-enrollment-fixture
            SOURCES sqlite_rate_catalog_enrollment_tests.cpp
                ${PROJECT_SOURCE_DIR}/server/src/sqlite_rate_overrides.cpp
            LIBRARIES subathon_sqlite_credential_catalog subathon_sqlite_permission_graph
                subathon_valuation_snapshot_codec subathon_rate_overrides subathon_session_resolution
            LABELS "sqlite-rate-catalog-enrollment-fixture;acceptance;qt;server" TIMEOUT 180)
        target_compile_definitions(server_sqlite_rate_catalog_enrollment_fixture
            PRIVATE SUBATHON_RATE_CATALOG_ENROLLMENT_FIXTURE)

        subathon_add_qt_suite(server_sqlite_rate_catalog_enrollment_controls
            NAME sqlite-rate-catalog-enrollment-controls
            SOURCES sqlite_rate_catalog_enrollment_tests.cpp
            LIBRARIES subathon_sqlite_rate_overrides subathon_session_resolution
            LABELS "sqlite-rate-catalog-enrollment-controls;acceptance;qt;server" TIMEOUT 180)
    endif()

    option(SUBATHON_BUILD_RATE_OVERRIDE_REMOVAL_STAGE1 "Build the standalone rate override removal baseline" OFF)
    if(SUBATHON_BUILD_RATE_OVERRIDE_REMOVAL_STAGE1)
        add_subdirectory(rate_override_removal)
    endif()
endif()

if(SUBATHON_BUILD_CONTRIBUTION_REVIEW_TESTS)
    subathon_add_qt_suite(server_contribution_review_acceptance
        NAME contribution-review SOURCES contribution_review_tests.cpp
        LIBRARIES subathon_contribution_review subathon_sqlite_milestone_target_edits
            subathon_sqlite_modifier_activations subathon_refund_entitlement
        LABELS "contribution-review;acceptance;qt;server" TIMEOUT 180)
endif()

if(SUBATHON_BUILD_SQLITE_CREDENTIALS_TESTS)
    subathon_add_qt_suite(server_sqlite_credentials_acceptance
        NAME sqlite-credentials
        SOURCES sqlite_credentials_tests.cpp ../support/credential_native_controls.cpp
        LIBRARIES subathon_credential_storage subathon_sqlite_modifier_activations Sodium::Sodium
        LABELS "sqlite-credentials;acceptance;qt;server" TIMEOUT 120)
    # A failed cold readiness probe must never affect the main process.
    subathon_add_qt_suite(server_credential_readiness_acceptance
        NAME credential-readiness
        SOURCES credential_readiness_tests.cpp ../support/credential_native_controls.cpp
        LIBRARIES subathon_credential_storage Sodium::Sodium
        LABELS "sqlite-credentials;acceptance;qt;server" TIMEOUT 30)
    foreach(target IN ITEMS server_sqlite_credentials_acceptance server_credential_readiness_acceptance)
        foreach(symbol IN ITEMS sodium_init randombytes_buf sodium_malloc sodium_mlock sodium_free)
            target_link_options(${target} PRIVATE "LINKER:--wrap=${symbol}")
        endforeach()
    endforeach()
endif()

if(SUBATHON_BUILD_SQLITE_DELIVERY_JOBS_TESTS)
    subathon_add_qt_suite(server_sqlite_delivery_jobs_acceptance
        NAME sqlite-delivery-jobs SOURCES sqlite_delivery_jobs_tests.cpp
        LIBRARIES subathon_sqlite_delivery_jobs subathon_original_application_service
        LABELS "sqlite-delivery-jobs;acceptance;qt;server")
    subathon_add_qt_suite(server_sqlite_delivery_catalog_acceptance
        NAME sqlite-delivery-catalog SOURCES sqlite_delivery_catalog_tests.cpp
        LIBRARIES subathon_delivery_catalog subathon_original_application_service
        LABELS "sqlite-delivery-catalog;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_HOLD_TESTS)
    subathon_add_qt_suite(server_sqlite_application_hold_acceptance
        NAME sqlite-hold SOURCES sqlite_application_hold_tests.cpp
        LIBRARIES subathon_sqlite_application_holds
        LABELS "sqlite-hold;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_ORIGINAL_CLAIM_TESTS)
    subathon_add_qt_suite(server_sqlite_original_claim_acceptance
        NAME sqlite-original-claim SOURCES sqlite_original_claim_tests.cpp
        LIBRARIES subathon_sqlite_application_bundle
        LABELS "sqlite-original-claim;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_BUNDLE_TESTS)
    subathon_add_qt_suite(server_sqlite_application_bundle_acceptance
        NAME sqlite-bundle SOURCES sqlite_application_bundle_tests.cpp
        LIBRARIES subathon_sqlite_application_bundle
        LABELS "sqlite-bundle;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_PLAN_TESTS)
    subathon_add_qt_suite(server_sqlite_application_plans_acceptance
        NAME sqlite-plan SOURCES sqlite_application_plans_tests.cpp
        LIBRARIES subathon_sqlite_application_plans
        LABELS "sqlite-plan;acceptance;qt;server")
endif()

# The v22 manifest builder uses contribution review's dependency closure.
if(SUBATHON_BUILD_SQLITE_MIGRATION_TESTS AND SUBATHON_BUILD_CONTRIBUTION_REVIEW_TESTS)
    if(NOT TARGET subathon_contribution_review)
        message(FATAL_ERROR "The v22 catalog drift check requires the contribution-review dependencies")
    endif()
    add_executable(server_v22_catalog_drift storage_003/catalog_drift.cpp
        "${PROJECT_SOURCE_DIR}/server/src/sqlite_clock_checkpoint.cpp")
    target_link_libraries(server_v22_catalog_drift PRIVATE
        subathon_contribution_review subathon_sqlite_v22_catalog)
    subathon_target_options(server_v22_catalog_drift)
    add_test(NAME v22-catalog-drift COMMAND server_v22_catalog_drift)
    set_tests_properties(v22-catalog-drift PROPERTIES LABELS "sqlite-migrations;acceptance;qt;server" TIMEOUT 30)
endif()

if(SUBATHON_BUILD_SQLITE_MIGRATION_TESTS)
    subathon_add_qt_suite(server_sqlite_migration_acceptance
        NAME sqlite-migrations SOURCES sqlite_migration_tests.cpp
        LIBRARIES subathon_sqlite_migrations
        LABELS "sqlite-migrations;acceptance;qt;server")
    add_executable(sqlite_migration_engine_witness sqlite_migration_engine_witness.cpp)
    set_target_properties(sqlite_migration_engine_witness PROPERTIES AUTOMOC ON)
    target_link_libraries(sqlite_migration_engine_witness PRIVATE Qt6::Sql Qt6::Test)
    subathon_target_options(sqlite_migration_engine_witness)
    add_test(NAME sqlite-migrations-engine-witness.suite COMMAND sqlite_migration_engine_witness)
    set_tests_properties(sqlite-migrations-engine-witness.suite PROPERTIES
        LABELS "sqlite-migrations;acceptance;qt;server" TIMEOUT 120)
endif()

if(SUBATHON_BUILD_SQLITE_RETAINED_TESTS)
    subathon_add_qt_suite(server_sqlite_retained_context_acceptance
        NAME sqlite-retained SOURCES sqlite_retained_context_tests.cpp
        LIBRARIES subathon_sqlite_retained_context
        LABELS "sqlite-retained;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_WORK_TESTS)
    subathon_add_qt_suite(server_sqlite_work_acceptance
        NAME sqlite-work SOURCES sqlite_writer_work_tests.cpp
        LIBRARIES subathon_sqlite_writer subathon_receipt_intake
        LABELS "sqlite-work;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_WRITER_TESTS)
    subathon_add_qt_suite(server_sqlite_writer_acceptance
        NAME sqlite-writer SOURCES sqlite_writer_tests.cpp
        LIBRARIES subathon_sqlite_writer
        LABELS "sqlite-writer;acceptance;qt;server")
    subathon_add_qt_suite(server_sqlite_writer_ownership_regression
        NAME sqlite-writer-regression SOURCES sqlite_writer_ownership_tests.cpp
        LIBRARIES subathon_sqlite_writer
        LABELS "sqlite-writer;regression;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_RECEIPT_TESTS)
    subathon_add_qt_suite(server_sqlite_receipts_acceptance
        NAME sqlite-receipt SOURCES sqlite_receipts_tests.cpp
        LIBRARIES subathon_sqlite_receipts
        LABELS "sqlite-receipt;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_CONTRIBUTION_TESTS)
    subathon_add_qt_suite(server_sqlite_contributions_acceptance
        NAME sqlite-contribution SOURCES sqlite_contributions_tests.cpp
        LIBRARIES subathon_sqlite_contributions
        LABELS "sqlite-contribution;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_TRANSLATION_CATALOG_TESTS)
    add_executable(translation_catalog_probe translation_catalog_probe.cpp)
    target_link_libraries(translation_catalog_probe PRIVATE Qt6::Core)
    subathon_target_options(translation_catalog_probe)
    # Standard unittest discovery runs all methods, including their setUp/tearDown.
    add_test(NAME translation-catalog.suite
        COMMAND "${CMAKE_COMMAND}" -E env
            "SUBATHON_TRANSLATION_LRELEASE=$<TARGET_FILE:Qt6::lrelease>"
            "SUBATHON_TRANSLATION_PROBE=$<TARGET_FILE:translation_catalog_probe>"
            "${Python3_EXECUTABLE}" -m unittest discover
                -s "${PROJECT_SOURCE_DIR}/tests/localization" -p test_translation_catalog.py -v)
    set_tests_properties(translation-catalog.suite PROPERTIES
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/tests/localization"
        LABELS "translation-catalog;acceptance" TIMEOUT 120)
endif()

if(SUBATHON_BUILD_SQLITE_PERMISSION_GRAPH_TESTS)
    subathon_add_qt_suite(server_sqlite_permission_graph_acceptance
        NAME sqlite-permission-graph SOURCES sqlite_permission_graph_tests.cpp
        LIBRARIES subathon_sqlite_permission_graph
        LABELS "sqlite-permission-graph;acceptance;qt;server")
    option(SUBATHON_BUILD_PERM_1083_STAGE1
        "Build the #1083 permission-credentials-v1 catalog baseline" OFF)
    if(SUBATHON_BUILD_PERM_1083_STAGE1)
        subathon_add_qt_suite(server_sqlite_permission_credentials_acceptance
            NAME sqlite-permission-credentials SOURCES sqlite_permission_credentials_tests.cpp
            LIBRARIES subathon_sqlite_permission_graph
            LABELS "sqlite-permission-credentials;acceptance;qt;server")
    endif()
endif()

# RULES (#1113): the permission-graph rule authority adapter on a real SQLite store.
if(SUBATHON_BUILD_RULES_AUTHORITY_TESTS)
    subathon_add_qt_suite(server_rules_authority_acceptance
        NAME rules-authority SOURCES rules_authority_tests.cpp
        LIBRARIES subathon_rule_action_authority
        LABELS "rules-authority;acceptance;qt;server")
endif()

# RULES-008c (#1121): the production rule-chain action owner on a real application bundle store.
# Rows C, A and R of the #1121 examples table and rows O of #1336's; rows B and H are in
# rules_007/chain_tests.cpp.
if(SUBATHON_BUILD_RULES_ACTION_OWNER_TESTS)
    if(NOT TARGET subathon_rule_action_owner)
        message(FATAL_ERROR "rules-action-owner needs the Qt SQL rule-chain and server-file libraries (for example sqlite-reference-capture-debug)")
    endif()
    subathon_add_qt_suite(server_rules_action_owner_acceptance
        NAME rules-action-owner SOURCES rules_action_owner_tests.cpp
        LIBRARIES subathon_rule_action_owner
        LABELS "rules-action-owner;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_SQLITE_REFERENCE_AUTHORITY_TESTS)
    subathon_add_qt_suite(server_sqlite_reference_authority_acceptance
        NAME sqlite-reference-authority SOURCES sqlite_reference_authority_tests.cpp
        LIBRARIES subathon_sqlite_reference_authority
        LABELS "sqlite-reference-authority;acceptance;qt;server")
endif()

if(SUBATHON_BUILD_REFERENCE_RULE_TESTS)
    subathon_add_qt_suite(server_reference_rule_authority_acceptance
        NAME reference-rule-authority SOURCES reference_rule_authority_tests.cpp
        LIBRARIES subathon_reference_application
        LABELS "reference-rule;acceptance;qt;server" TIMEOUT 180)
endif()

if(SUBATHON_BUILD_APP_ACCESS_TESTS)
    # API-037 (#996) access-inability suites; selected by the qt CI job.
    subathon_add_qt_suite(server_application_access_inability_acceptance
        NAME app-access SOURCES application_access_inability_tests.cpp
        LIBRARIES subathon_reference_application
        LABELS "app-access;acceptance;qt;server" TIMEOUT 180)
    subathon_add_qt_suite(server_application_access_disclosure_acceptance
        NAME app-access-disclosure SOURCES application_access_disclosure_tests.cpp
        LIBRARIES subathon_reference_intake
        LABELS "app-access;acceptance;qt;server" TIMEOUT 180)
    # API-038 (#1029) disclosure unknown-permission suite. Its own api-038 label
    # keeps the app-access selection and its pinned counts unchanged.
    subathon_add_qt_suite(server_api_038_disclosure_unknown
        NAME api-038-disclosure-unknown SOURCES application_access_disclosure_unknown_tests.cpp
        LIBRARIES subathon_reference_intake
        LABELS "api-038;acceptance;qt;server" TIMEOUT 180)
    # API-039 (#1034) disclosure parity suite: disclosure maps every cause as execution
    # does (reference-authority-v1 Correction 3). Its own api-039 label keeps the
    # app-access and api-038 selections and their pinned counts unchanged.
    subathon_add_qt_suite(server_api_039_disclosure_parity
        NAME api-039-disclosure-parity SOURCES application_access_disclosure_parity_tests.cpp
        LIBRARIES subathon_reference_intake
        LABELS "api-039;acceptance;qt;server" TIMEOUT 900)
endif()

if(SUBATHON_BUILD_DEV_SERVER_TESTS)
    if(NOT TARGET subathon_dev_server)
        message(FATAL_ERROR "Development-server acceptance requires the subathon_dev_server target")
    endif()
    subathon_add_qt_suite(server_dev_server_acceptance
        NAME dev-server SOURCES dev_server_tests.cpp
        LABELS "dev-server;acceptance;qt;server")
    target_compile_definitions(server_dev_server_acceptance PRIVATE
        SUBATHON_DEV_SERVER_PATH="$<TARGET_FILE:subathon_dev_server>")
    add_dependencies(server_dev_server_acceptance subathon_dev_server)
endif()

# Preserve the original opt-in name for the reviewed STORAGE-026 acceptance suites.
option(SUBATHON_BUILD_STORAGE_026_STAGE1 "Build the STORAGE-026 acceptance suites" OFF)
if(SUBATHON_BUILD_STORAGE_026_STAGE1)
    add_subdirectory(storage_026)
endif()

if(SUBATHON_BUILD_STORAGE_003_STAGE1)
    add_subdirectory(storage_003)
endif()

option(SUBATHON_BUILD_ACCT_009_STAGE1 "Build the ACCT-009 award-port acceptance suite" OFF)
if(SUBATHON_BUILD_ACCT_009_STAGE1)
    add_subdirectory(acct_009)
endif()

# ACCT-012 (#1046): its suites need the modifier-capture suite's libraries.
if(SUBATHON_BUILD_MODIFIER_CAPTURE_TESTS)
    add_subdirectory(acct_012)
endif()

if(SUBATHON_BUILD_RULES_007_STAGE1)
    add_subdirectory(rules_007)
endif()

option(SUBATHON_BUILD_API_031_STAGE1 "Build the API-031 startup acceptance baseline" OFF)
if(SUBATHON_BUILD_API_031_TESTS OR SUBATHON_BUILD_API_031_STAGE1)
    add_subdirectory(api_031)
endif()

if(SUBATHON_BUILD_API_034_TESTS)
    add_subdirectory(api_034)
endif()

if(SUBATHON_BUILD_API_006_TESTS)
    add_subdirectory(api_006)
endif()

# API-004 (#284): the pure negotiation processor and overlay page server rows.
if(SUBATHON_BUILD_API_004_TESTS)
    add_subdirectory(api_004)
endif()

# API-010 (#560): the reference HTTP profile rows, default OFF; the host rows also need the
# native host selection (api_010/CMakeLists.txt).
option(SUBATHON_BUILD_API_010_TESTS "Build the API-010 pure rows" OFF)
option(SUBATHON_BUILD_API_010_HOST_TESTS "Build the API-010 host and wire rows" OFF)
if(SUBATHON_BUILD_API_010_TESTS OR SUBATHON_BUILD_API_010_HOST_TESTS)
    add_subdirectory(api_010)
endif()

# #1463: desktop logout as a protected POST route, default OFF; needs the native host selection
# (api_013_logout/CMakeLists.txt).
option(SUBATHON_BUILD_API_013_LOGOUT_HOST_TESTS "Build the #1463 logout host rows" OFF)
if(SUBATHON_BUILD_API_013_LOGOUT_HOST_TESTS)
    add_subdirectory(api_013_logout)
endif()

# API-002 (#280): the timer lifecycle routes, default OFF until the implementation enrols the
# suite in the qt job (tests/qt/api_002/CMakeLists.txt).
option(SUBATHON_BUILD_API_002_TESTS "Build the API-002 timer lifecycle route rows" OFF)
if(SUBATHON_BUILD_API_002_TESTS)
    if(NOT TARGET subathon_timer_lifecycle_routes OR NOT TARGET subathon_sqlite_v23_rebuild_support)
        message(FATAL_ERROR "API-002 tests need the Qt SQL timer libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(api_002)
endif()

if(SUBATHON_BUILD_STORAGE_027_STAGE1)
    add_subdirectory(storage_027)
endif()

if(SUBATHON_BUILD_RATE_CREDENTIALS_TESTS)
    add_subdirectory(rates_012)
endif()

if(SUBATHON_BUILD_MODIFIER_CAPTURE_TESTS)
    subathon_add_qt_suite(server_modifier_005_stage1
        NAME modifier-capture SOURCES modifier_005/capture_tests.cpp
        LIBRARIES subathon_contribution_review subathon_reference_intake
            subathon_modifier_capture subathon_modifier_clock
        LABELS "modifier-capture;acceptance;qt;server" TIMEOUT 180)
endif()

if(SUBATHON_BUILD_STORAGE_021_STAGE1)
    add_executable(server_storage_021_stage1_link
        storage_021/link_baseline.cpp storage_021/fake_ops02_update_hold.cpp)
    target_include_directories(server_storage_021_stage1_link PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src")
    target_link_libraries(server_storage_021_stage1_link PRIVATE
        subathon_sqlite_v23_rebuild subathon_sqlite_writer)
    subathon_target_options(server_storage_021_stage1_link)

    add_executable(server_storage_021_stage1_bounds
        storage_021/bounds_tests.cpp storage_021/fake_ops02_update_hold.cpp)
    target_include_directories(server_storage_021_stage1_bounds PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src")
    target_link_libraries(server_storage_021_stage1_bounds PRIVATE
        subathon_sqlite_v23_rebuild subathon_contribution_review Qt6::Sql Qt6::Test)
    subathon_target_options(server_storage_021_stage1_bounds)

    add_executable(server_storage_021_stage1_controls
        storage_021/control_tests.cpp storage_021/fake_ops02_update_hold.cpp
        storage_021/v23_inspection_fixture.cpp)
    target_include_directories(server_storage_021_stage1_controls PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src")
    target_compile_definitions(server_storage_021_stage1_controls PRIVATE
        STORAGE_021_CAPTURE_VECTOR="${PROJECT_SOURCE_DIR}/tests/fixtures/sqlite_reference_capture_vectors.json")
    target_link_libraries(server_storage_021_stage1_controls PRIVATE
        subathon_sqlite_v23_rebuild subathon_contribution_review subathon_sqlite_rate_overrides Qt6::Sql Qt6::Test)
    subathon_target_options(server_storage_021_stage1_controls)

    # #738: the guarded advance on the domain list. The stopped v23 stores that the programs of
    # format 1 write are only compared with its own. Each of the three stage options registers its own
    # rows of this program, and --export-h1 writes a version 1 for other programs.
    add_executable(server_storage_021_guard
        storage_021/control_tests.cpp storage_021/fake_ops02_update_hold.cpp
        storage_021/v23_inspection_fixture.cpp)
    target_include_directories(server_storage_021_guard PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    target_compile_definitions(server_storage_021_guard PRIVATE
        STORAGE_021_CAPTURE_VECTOR="${PROJECT_SOURCE_DIR}/tests/fixtures/sqlite_reference_capture_vectors.json"
        SUBATHON_GUARD_PLAIN_PROGRAM="$<TARGET_FILE:server_storage_021_stage1_controls>")
    target_link_libraries(server_storage_021_guard PRIVATE
        subathon_rule_chain_state subathon_sqlite_contributions subathon_sqlite_successor_advance
        subathon_sqlite_v23_rebuild subathon_contribution_review subathon_sqlite_rate_overrides
        subathon_test_fixtures Qt6::Sql Qt6::Test)
    subathon_link_domain_catalog(server_storage_021_guard)
    subathon_target_options(server_storage_021_guard)
    add_dependencies(server_storage_021_guard server_storage_021_stage1_controls)

    add_executable(server_storage_021_stage1_negative
        storage_021/negative_tests.cpp storage_021/v23_negative_fixture.cpp
        storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
        "${PROJECT_SOURCE_DIR}/server/src/sqlite_v23_rebuild.cpp")
    target_compile_definitions(server_storage_021_stage1_negative PRIVATE
        SUBATHON_V23_NEGATIVE_FIXTURE)
    target_include_directories(server_storage_021_stage1_negative PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    target_link_libraries(server_storage_021_stage1_negative PRIVATE
        subathon_sqlite_v23_rebuild_support Qt6::Sql Qt6::Test)
    subathon_target_options(server_storage_021_stage1_negative)
    # Standalone witnesses: the typed copy comparison, and spill evidence that
    # requires the hosted SQLite 3.53.4 engine (label storage-021-hosted).
    add_executable(server_storage_021_typed_copy storage_021/witnesses/typed_copy_witness.cpp
        storage_021/witnesses/typed_copy_witness_access.cpp)
    add_executable(server_storage_021_spill_evidence storage_021/witnesses/spill_evidence.cpp)
    foreach(witness server_storage_021_typed_copy server_storage_021_spill_evidence)
        target_include_directories(${witness} PRIVATE
            "${PROJECT_SOURCE_DIR}/server/src/v23_executor")
        target_link_libraries(${witness} PRIVATE subathon_sqlite_v23_rebuild_support Qt6::Sql)
        subathon_target_options(${witness})
    endforeach()
    add_test(NAME storage-021.typed-copy COMMAND server_storage_021_typed_copy)
    add_test(NAME storage-021.spill-evidence COMMAND server_storage_021_spill_evidence)
    set_tests_properties(storage-021.typed-copy PROPERTIES LABELS "storage-021" TIMEOUT 60)
    set_tests_properties(storage-021.spill-evidence PROPERTIES
        LABELS "storage-021-hosted" TIMEOUT 60)
    set(storage_021_donors "${CMAKE_CURRENT_BINARY_DIR}/storage-021-donors")
    add_test(NAME storage-021.donor-setup COMMAND bash -ec
        "mkdir -- \"\$1\" && exec \"\$2\" --assemble \"\$1\"" --
        "${storage_021_donors}" "$<TARGET_FILE:server_storage_021_stage1_bounds>")
    add_test(NAME storage-021.bounds COMMAND server_storage_021_stage1_bounds
        --donors "${storage_021_donors}")
    add_test(NAME storage-021.controls COMMAND server_storage_021_stage1_controls
        "${storage_021_donors}/v22-1024.sqlite")
    add_test(NAME storage-021.negative COMMAND server_storage_021_stage1_negative
        "${storage_021_donors}/v22-1024.sqlite")
    add_test(NAME storage-021.guard COMMAND server_storage_021_guard --storage-021
        "${storage_021_donors}/v22-1024.sqlite")
    add_test(NAME storage-021.donor-cleanup COMMAND "${CMAKE_COMMAND}" -E rm -rf
        "${storage_021_donors}")
    set_tests_properties(storage-021.donor-setup PROPERTIES FIXTURES_SETUP storage_021_donor)
    set_tests_properties(storage-021.donor-cleanup PROPERTIES FIXTURES_CLEANUP storage_021_donor)
    set_tests_properties(storage-021.bounds storage-021.controls storage-021.negative
        storage-021.guard PROPERTIES FIXTURES_REQUIRED storage_021_donor LABELS "storage-021" TIMEOUT 180)
endif()

# STORAGE-036 (#867), run by the required qt CI job: the routed reader suite
# (E1-E8, E1b, AC1). The §4a revised reader baseline (T1-T6) runs in
# storage-021.controls (867.14).
option(SUBATHON_BUILD_STORAGE_036_STAGE1 "Build the STORAGE-036 reader routing suites" OFF)
if(SUBATHON_BUILD_STORAGE_036_STAGE1)
    if(NOT SUBATHON_BUILD_STORAGE_021_STAGE1 OR NOT SUBATHON_BUILD_STORAGE_027_STAGE1)
        message(FATAL_ERROR "STORAGE-036 requires the STORAGE-021 and STORAGE-027 stage options")
    endif()
    subathon_add_qt_suite(server_storage_036_readers
        NAME storage-036-readers
        SOURCES storage_036/reader_routing_tests.cpp storage_021/fake_ops02_update_hold.cpp
            storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_contribution_review
            subathon_sqlite_reference_authority subathon_sqlite_milestone_target_edits
            subathon_sqlite_modifier_activations subathon_sqlite_rate_overrides
            subathon_refund_entitlement subathon_sqlite_account_sessions
            subathon_reference_intake subathon_credential_storage
        LABELS "storage-036;acceptance;qt;server" TIMEOUT 900)
    target_include_directories(server_storage_036_readers PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    subathon_add_domain_suite(server_storage_036_readers storage-036-readers)
endif()

# STORAGE-035 (#943), run by the required qt CI job: the production-list rows of
# contract r5 §10 (E01 is the L7 shipped-list gate), #1304's fresh-store rows X01-X15 (§8a)
# and the fixture-list rows.
option(SUBATHON_BUILD_STORAGE_035_STAGE1 "Build the STORAGE-035 successor catalog suites" OFF)
if(SUBATHON_BUILD_STORAGE_035_STAGE1)
    if(NOT SUBATHON_BUILD_STORAGE_021_STAGE1)
        message(FATAL_ERROR "STORAGE-035 requires the STORAGE-021 stage option (v22 donor)")
    endif()
    subathon_add_qt_suite(server_storage_035_suite
        NAME storage-035
        SOURCES storage_035/suite_tests.cpp storage_035/fresh_store_tests.cpp
            storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_sqlite_v23_rebuild_support subathon_sqlite_rate_overrides Qt6::Sql
        LABELS "storage-035;acceptance;qt;server" TIMEOUT 300)
    target_include_directories(server_storage_035_suite PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    # #320 uses the production catalog and CONFIG fixtures together in the full qt job.
    if(SUBATHON_BUILD_CONFIG_1305_TESTS)
        if(NOT TARGET subathon_sqlite_snapshot)
            message(FATAL_ERROR "Snapshot cases require the server file and successor catalog")
        endif()
        target_link_libraries(server_storage_035_suite PRIVATE
            subathon_sqlite_snapshot subathon_server_file_configuration)
        target_compile_definitions(server_storage_035_suite PRIVATE
            SUBATHON_SNAPSHOT_CASES
            CONFIG_1305_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/config_1305/fixtures")
    endif()
    # #738: the rows on stores of format 1.
    subathon_add_old_store_suite(server_storage_035_suite storage-035
        "storage_035/suite_tests.cpp;storage_021/fake_ops02_update_hold.cpp;storage_021/v23_inspection_fixture.cpp")
    target_include_directories(server_storage_035_suite_old_store PRIVATE storage_021)
    target_compile_definitions(server_storage_035_suite_old_store PRIVATE
        $<TARGET_PROPERTY:server_storage_035_suite,COMPILE_DEFINITIONS>)
    # #738: the advance, its fence, W1 and the snapshot after an advance on the domain list. The
    # frozen v38 rows run on the shipped list alone.
    subathon_add_domain_suite(server_storage_035_suite storage-035)
    target_link_libraries(server_storage_035_suite_domain PRIVATE subathon_rule_chain_state
        subathon_sqlite_contributions subathon_contribution_review)
    target_sources(server_storage_035_suite PRIVATE storage_035/frozen_v38_tests.cpp)
    set_tests_properties(storage-035-old-store.suite PROPERTIES FIXTURES_REQUIRED storage_021_donor
        ENVIRONMENT "STORAGE_035_DONOR=${storage_021_donors}/v22-1024.sqlite")
    # #738: the rate state, the rate requests and the past days on three lists. The new stores run on
    # the shipped one, the refusals of version 21 on the plain list (storage_035/plain) and the
    # upgrades on the domain list.
    foreach(list IN ITEMS "" _plain _domain)
        string(REPLACE _ - suffix "${list}")
        subathon_add_qt_suite(server_storage_035_rates${list}
            NAME storage-035-rates${suffix}
            SOURCES storage_035/rates_main.cpp storage_035/rate_sync_tests.cpp
                storage_035/rate_request_tests.cpp storage_035/history_day_tests.cpp
                storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
            LIBRARIES subathon_rule_chain_state subathon_sqlite_contributions
                subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
                subathon_sqlite_v23_rebuild_support subathon_sqlite_rate_overrides
                subathon_contribution_review Qt6::Sql
            LABELS "storage-035;acceptance;qt;server" TIMEOUT 300)
        target_include_directories(server_storage_035_rates${list} PRIVATE
            "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    endforeach()
    subathon_link_domain_catalog(server_storage_035_rates_domain)
    # The fixture rows on the populated list of catalog format 2 (#738), and on the list of two
    # entries after v23 the program of the last three rows on the witnesses of format 1, which also
    # makes the v23 store that the first one is compared with. Each defines the macro for its own list (943.2, K18) and
    # compiles the real leaf itself, ahead of the archives, so the production leaf member is never
    # linked (B3, the 943.5 real-leaf link check): no stub, whole-archive or allow-multiple.
    foreach(list IN ITEMS "" _v25)
        string(REPLACE _ - suffix "${list}")
        subathon_add_qt_suite(server_storage_035_fixture${list}
            NAME storage-035-fixture${suffix}
            SOURCES storage_035/fixture_main.cpp storage_035/fixture_lifecycle_tests.cpp
                "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
                storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
            LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
                subathon_sqlite_v23_rebuild_support Qt6::Sql
            LABELS "storage-035;acceptance;qt;server" TIMEOUT 300)
        target_compile_definitions(server_storage_035_fixture${list} PRIVATE
            SUBATHON_SUCCESSOR_FIXTURE_CATALOG
            SUBATHON_GUARD_PROGRAM="$<TARGET_FILE:server_storage_021_guard>"
            SUBATHON_FIXTURE_V25_PROGRAM="$<TARGET_FILE:server_storage_035_fixture_v25>")
        # The writer-lifecycle rows build their populated v23 store from the donor.
        set_tests_properties(storage-035-fixture${suffix}.suite PROPERTIES
            FIXTURES_REQUIRED storage_021_donor
            ENVIRONMENT "STORAGE_035_DONOR=${storage_021_donors}/v22-1024.sqlite")
    endforeach()
    target_sources(server_storage_035_fixture PRIVATE storage_035/fixture_list_tests.cpp)
    target_include_directories(server_storage_035_fixture PRIVATE storage_035/populated
        "${PROJECT_SOURCE_DIR}/server/src" storage_021 storage_035)
    add_dependencies(server_storage_035_fixture server_storage_035_fixture_v25
        server_storage_021_guard)
    target_compile_definitions(server_storage_035_fixture_v25 PRIVATE SUBATHON_FIXTURE_V25_LIST)
    target_include_directories(server_storage_035_fixture_v25 PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021 storage_035)

    # K21: a separate leaf with a sealed projection that disagrees with its DDL.
    subathon_add_qt_suite(server_storage_035_mismatch
        NAME storage-035-mismatch
        SOURCES storage_035/mismatch_tests.cpp
            "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
            storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_sqlite_v23_rebuild_support Qt6::Sql
        LABELS "storage-035;acceptance;qt;server" TIMEOUT 300)
    target_compile_definitions(server_storage_035_mismatch PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
    target_include_directories(server_storage_035_mismatch PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021 storage_035/mismatch)

    # #738: the same with a last step that refers to a clock row which the store may not have.
    subathon_add_qt_suite(server_storage_035_foreign_key
        NAME storage-035-foreign-key
        SOURCES storage_035/foreign_key_tests.cpp
            "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
            storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_sqlite_v23_rebuild_support Qt6::Sql
        LABELS "storage-035;acceptance;qt;server" TIMEOUT 300)
    target_compile_definitions(server_storage_035_foreign_key PRIVATE
        SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
    target_include_directories(server_storage_035_foreign_key PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021 storage_035/foreign_key)

    # #738: catalog format 2. The first executable compiles the leaf with its own list of three
    # steps, the second links the shipped list. Their stores are raw SQL, so no donor is needed.
    subathon_add_qt_suite(server_storage_035_format_2
        NAME storage-035-format-2
        SOURCES storage_035/format2/format2_tests.cpp
            "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp"
            storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_sqlite_v23_rebuild_support Qt6::Sql
        LABELS "storage-035;storage-035-format;acceptance;qt;server" TIMEOUT 300)
    target_compile_definitions(server_storage_035_format_2 PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
    target_include_directories(server_storage_035_format_2 PRIVATE
        storage_035/format2 "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    if(TARGET subathon_server_program) # G09-G11 run the program's step on an unfinished copy.
        target_link_libraries(server_storage_035_format_2 PRIVATE subathon_server_program
            Sodium::Sodium)
        target_compile_definitions(server_storage_035_format_2 PRIVATE SUBATHON_COPY_CASES)
    endif()
    subathon_add_qt_suite(server_storage_035_format_current
        NAME storage-035-format-current
        SOURCES storage_035/format2/current_tests.cpp
            storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_sqlite_v23_rebuild_support Qt6::Sql
        LABELS "storage-035;storage-035-format;acceptance;qt;server" TIMEOUT 300)
    target_include_directories(server_storage_035_format_current PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021)
endif()

# #1252 (default OFF; the CI reviewed SQL suites job turns it on): the keyed recovery writer
# allowance suite. Rows A17/A23a and A24/A26 compile into the storage_035 executables
# (1252.14), so they need SUBATHON_BUILD_STORAGE_035_STAGE1 too.
if(SUBATHON_BUILD_KEYED_RECOVERY_WRITER_BASELINE)
    if(NOT TARGET subathon_sqlite_writer)
        message(FATAL_ERROR "The #1252 tests need the Qt SQL writer (for example sqlite-writer-debug)")
    endif()
    subathon_add_qt_suite(server_keyed_recovery_writer
        NAME keyed-recovery-writer SOURCES keyed_recovery_writer_tests.cpp
        LIBRARIES subathon_sqlite_writer
        LABELS "keyed-recovery-writer" TIMEOUT 500)
    target_include_directories(server_keyed_recovery_writer PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src")
    if(SUBATHON_BUILD_STORAGE_035_STAGE1)
        target_compile_definitions(server_storage_035_suite PRIVATE
            SUBATHON_KEYED_RECOVERY_WRITER_BASELINE)
        target_compile_definitions(server_storage_035_suite_domain PRIVATE
            SUBATHON_KEYED_RECOVERY_WRITER_BASELINE)
        target_compile_definitions(server_storage_035_fixture PRIVATE
            SUBATHON_KEYED_RECOVERY_WRITER_BASELINE)
    endif()
endif()

# STORAGE-047 (#1170): the path-lease latch rows of case table v6 (default OFF). The qt CI job
# runs the latch and v23 rows, and the API host CI job runs the Host rows. Rows 10, 11, 27
# (storage-035-fixture) and 30, 38 (storage-021.negative) are controls in their existing suites.
option(SUBATHON_BUILD_STORAGE_047_STAGE1 "Build the STORAGE-047 latch tests" OFF)
if(SUBATHON_BUILD_STORAGE_047_STAGE1)
    if(NOT SUBATHON_BUILD_STORAGE_021_STAGE1)
        message(FATAL_ERROR "STORAGE-047 requires the STORAGE-021 stage option (v22 donor)")
    endif()
    subathon_add_qt_suite(server_storage_047_latch
        NAME storage-047-latch SOURCES storage_047/latch_tests.cpp
        LIBRARIES subathon_sqlite_writer Qt6::Sql
        LABELS "storage-047;acceptance;qt;server")
    target_include_directories(server_storage_047_latch PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
    # The v23 rows: plain main() runners with the donor argument, as storage-021.controls.
    add_executable(server_storage_047_v23_latch storage_047/v23_latch_tests.cpp
        storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp)
    target_include_directories(server_storage_047_v23_latch PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    target_link_libraries(server_storage_047_v23_latch PRIVATE
        subathon_sqlite_v23_rebuild subathon_sqlite_v23_rebuild_support Qt6::Sql Qt6::Test)
    subathon_target_options(server_storage_047_v23_latch)
    # Row 37 (V1170C-5): built like server_storage_021_stage1_negative, its own executable.
    add_executable(server_storage_047_v23_branch storage_047/v23_branch_tests.cpp
        storage_021/v23_negative_fixture.cpp storage_021/fake_ops02_update_hold.cpp
        storage_021/v23_inspection_fixture.cpp
        "${PROJECT_SOURCE_DIR}/server/src/sqlite_v23_rebuild.cpp")
    target_compile_definitions(server_storage_047_v23_branch PRIVATE SUBATHON_V23_NEGATIVE_FIXTURE)
    target_include_directories(server_storage_047_v23_branch PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    target_link_libraries(server_storage_047_v23_branch PRIVATE
        subathon_sqlite_v23_rebuild_support Qt6::Sql Qt6::Test)
    subathon_target_options(server_storage_047_v23_branch)
    add_test(NAME storage-047.v23-latch COMMAND server_storage_047_v23_latch
        "${storage_021_donors}/v22-1024.sqlite")
    add_test(NAME storage-047.v23-branch COMMAND server_storage_047_v23_branch
        "${storage_021_donors}/v22-1024.sqlite")
    add_test(NAME storage-047.guard COMMAND server_storage_021_guard --storage-047
        "${storage_021_donors}/v22-1024.sqlite")
    set_tests_properties(storage-047.v23-latch storage-047.v23-branch storage-047.guard PROPERTIES
        FIXTURES_REQUIRED storage_021_donor LABELS "storage-047" TIMEOUT 300)
    # The Host rows: one process per function and data row, because the native profile
    # installs once per process (as api_host_cases.cmake).
    if(SUBATHON_BUILD_API_HOST_TESTS)
        add_executable(server_storage_047_host_latch storage_047/host_latch_tests.cpp)
        set_target_properties(server_storage_047_host_latch PROPERTIES AUTOMOC ON)
        target_link_libraries(server_storage_047_host_latch PRIVATE
            subathon_api_host Qt6::Test subathon_test_fixtures)
        subathon_target_options(server_storage_047_host_latch)
        foreach(host_case lease_free_host_starts:fresh lease_free_host_starts:after_writer_shutdown
                lease_free_host_starts:writer_after_host_stop
                s2_open_writer_refuses_host latched_store_refuses_host:L2
                latched_store_refuses_host:batch plain_writer_latch_refuses_host)
            string(REPLACE ":" "." host_name "${host_case}")
            add_test(NAME "storage-047.host.${host_name}"
                COMMAND server_storage_047_host_latch "${host_case}")
            set_tests_properties("storage-047.host.${host_name}" PROPERTIES
                LABELS "storage-047;acceptance;qt;server" TIMEOUT 180
                ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
        endforeach()
    endif()
endif()

# RATES-015 (#872): the STORAGE-021 controls with R4-R6 and R14 at v24 (SUBATHON_RATES_015_V24). The
# controls (1)-(3) and R1-R3 run in rates-015.guard (#738). The S24 reader cells (R7-R13) run in storage-036-readers-domain and the
# 872.18 rows in storage-035, which compile the v24 rows unconditionally.
option(SUBATHON_BUILD_RATES_015_STAGE1 "Build the RATES-015 v24 controls" OFF)
if(SUBATHON_BUILD_RATES_015_STAGE1)
    if(NOT SUBATHON_BUILD_STORAGE_035_STAGE1 OR NOT SUBATHON_BUILD_STORAGE_036_STAGE1)
        message(FATAL_ERROR "RATES-015 requires the STORAGE-035 and STORAGE-036 stage options")
    endif()
    add_executable(server_rates_015_controls storage_021/control_tests.cpp
        storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp)
    target_include_directories(server_rates_015_controls PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    target_compile_definitions(server_rates_015_controls PRIVATE SUBATHON_RATES_015_V24
        STORAGE_021_CAPTURE_VECTOR="${PROJECT_SOURCE_DIR}/tests/fixtures/sqlite_reference_capture_vectors.json")
    target_link_libraries(server_rates_015_controls PRIVATE subathon_sqlite_successor_advance
        subathon_sqlite_v23_rebuild subathon_contribution_review subathon_sqlite_rate_overrides
        subathon_sqlite_reference_authority subathon_test_fixtures Qt6::Sql Qt6::Test)
    subathon_target_options(server_rates_015_controls)
    add_test(NAME rates-015.controls COMMAND server_rates_015_controls
        "${storage_021_donors}/v22-1024.sqlite")
    target_compile_definitions(server_storage_021_guard PRIVATE SUBATHON_RATES_015_V24
        SUBATHON_GUARD_RATES_PROGRAM="$<TARGET_FILE:server_rates_015_controls>")
    target_link_libraries(server_storage_021_guard PRIVATE subathon_sqlite_reference_authority)
    add_dependencies(server_storage_021_guard server_rates_015_controls)
    add_test(NAME rates-015.guard COMMAND server_storage_021_guard --rates-015
        "${storage_021_donors}/v22-1024.sqlite")
    # A plain main() with the donor as its argument, registered like storage-021.controls:
    # not a QtTest runner, so it carries no `qt` label (the qt job's Qt-suite guard).
    set_tests_properties(rates-015.controls rates-015.guard PROPERTIES FIXTURES_REQUIRED storage_021_donor
        LABELS "rates-015;acceptance;server" TIMEOUT 300)
endif()

option(SUBATHON_BUILD_RATES_009_STAGE2 "Build exact plan store acceptance" OFF)
if(SUBATHON_BUILD_RATES_009_STAGE2)
    if(NOT SUBATHON_BUILD_STORAGE_021_STAGE1)
        message(FATAL_ERROR "RATES-009 plan store needs the STORAGE-021 donor fixture")
    endif()
    subathon_add_qt_suite(server_rates_009_plan_store
        NAME rates-009-plan-store SOURCES rates_009/plan_store_tests.cpp
            storage_021/fake_ops02_update_hold.cpp storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_contribution_review subathon_sqlite_rate_overrides subathon_exact_valuation Qt6::Sql
            subathon_original_application_service subathon_refund_entitlement
        LABELS "rates-009-plan-store;acceptance;qt;server" TIMEOUT 180)
    target_include_directories(server_rates_009_plan_store PRIVATE "${PROJECT_SOURCE_DIR}/server/src" storage_021)
    target_compile_definitions(server_rates_009_plan_store PRIVATE
        STORAGE_021_CAPTURE_VECTOR="${PROJECT_SOURCE_DIR}/tests/fixtures/sqlite_reference_capture_vectors.json"
        RATES_009_DONOR="${storage_021_donors}/v22-1024.sqlite")
    # #738: P9 on the plain list, all others on the domain list without the donor. The program of the
    # guard writes their two stopped stores of release 1.
    subathon_add_domain_suite(server_rates_009_plan_store rates-009-plan-store)
    target_link_libraries(server_rates_009_plan_store_domain PRIVATE subathon_rule_chain_state
        subathon_sqlite_contributions)
    target_compile_definitions(server_rates_009_plan_store_domain PRIVATE
        SUBATHON_GUARD_PROGRAM="$<TARGET_FILE:server_storage_021_guard>")
    add_dependencies(server_rates_009_plan_store_domain server_storage_021_guard)
    set_tests_properties(rates-009-plan-store.suite PROPERTIES FIXTURES_REQUIRED storage_021_donor)
endif()

# RATES-016 (#872 codec stage, #1017) tests stage: the codec contract rows (default OFF).
option(SUBATHON_BUILD_RATES_016_STAGE1 "Build the RATES-016 codec rows" OFF)
if(SUBATHON_BUILD_RATES_016_STAGE1)
    if(NOT SUBATHON_BUILD_STORAGE_035_STAGE1)
        message(FATAL_ERROR "RATES-016 requires the STORAGE-035 stage options")
    endif()
    add_subdirectory(rates_016)
endif()

# SESSION-016 (#730) tests stage PR1: v26 catalog and RULES-007 host rows (default OFF, not in CI).
option(SUBATHON_BUILD_SESSION_016_STAGE1 "Build the SESSION-016 v26 tests (intentional red)" OFF)
if(SUBATHON_BUILD_SESSION_016_STAGE1)
    if(NOT SUBATHON_BUILD_STORAGE_035_STAGE1)
        message(FATAL_ERROR "SESSION-016 requires the STORAGE-021 and STORAGE-035 stage options")
    endif()
    add_subdirectory(session_016)
endif()

# ACCESS-001a (#1387, default OFF; the CI qt job turns it on): the v27 migration rows A1-A8.
option(SUBATHON_BUILD_ACCESS_001A_TESTS "Build the ACCESS-001a v27 migration suite" OFF)
if(SUBATHON_BUILD_ACCESS_001A_TESTS)
    if(NOT TARGET subathon_rule_chain_state OR NOT TARGET subathon_sqlite_v23_rebuild_support)
        message(FATAL_ERROR "ACCESS-001a tests need the RULES-007 host and Qt SQL successor libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(access_001a)
endif()

# SESSION-018 (#1297, default OFF; the CI qt job turns it on): the admitted Start producer and
# the keyed review authority echo, rows S1-S16 and E1-E10.
option(SUBATHON_BUILD_SESSION_018_TESTS "Build the SESSION-018 Start and review authority suites" OFF)
if(SUBATHON_BUILD_SESSION_018_TESTS)
    if(NOT TARGET subathon_timer_command_authority OR NOT TARGET subathon_sqlite_v23_rebuild_support)
        message(FATAL_ERROR "SESSION-018 tests need the Qt SQL account-session libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(session_018)
endif()

# CONFIG (#1305, default OFF; the CI qt job turns it on): the MVP server file, decode and store
# suites. The store suite reuses the SESSION-018 store fixture.
option(SUBATHON_BUILD_CONFIG_1305_TESTS "Build the CONFIG server-file suites" OFF)
if(SUBATHON_BUILD_CONFIG_1305_TESTS)
    if(NOT TARGET subathon_server_file_configuration OR NOT TARGET subathon_sqlite_v23_rebuild_support)
        message(FATAL_ERROR "CONFIG-1305 tests need the Qt SQL account-session libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(config_1305)
endif()

option(SUBATHON_BUILD_API_009A_2A_TESTS "Build the combined permissions suite" OFF)
if(SUBATHON_BUILD_API_009A_2A_TESTS)
    if(NOT TARGET subathon_combined_permissions OR NOT TARGET subathon_sqlite_successor_advance)
        message(FATAL_ERROR "API-009a-2a needs the Qt SQL account-session libraries and sodium")
    endif()
    add_subdirectory(api_009a_2a)
endif()

option(SUBATHON_BUILD_MANAGEMENT_1573_TESTS "Build the Twitch management owner check suite" OFF)
if(SUBATHON_BUILD_MANAGEMENT_1573_TESTS)
    if(NOT TARGET subathon_server_intake OR NOT TARGET subathon_twitch_grant_store)
        message(FATAL_ERROR "The Twitch management suite needs the server intake library")
    endif()
    add_subdirectory(management_1573)
endif()

option(SUBATHON_BUILD_API_009A_4A_TESTS "Build the durable rule intake handover suite" OFF)
if(SUBATHON_BUILD_API_009A_4A_TESTS)
    if(NOT TARGET subathon_rule_intake_handover OR NOT TARGET subathon_clock_start_checkpoint)
        message(FATAL_ERROR "API-009a-4a needs sqlite-reference-capture-debug")
    endif()
    add_subdirectory(api_009a_4a)
endif()

# CONFIG server-file revision 2 (#1417, default OFF; the CI qt job turns it on): F01-F15 and
# the operator message rows M01-M03.
option(SUBATHON_BUILD_CONFIG_1417_TESTS "Build the CONFIG server-file revision 2 suite" OFF)
if(SUBATHON_BUILD_CONFIG_1417_TESTS)
    if(NOT TARGET subathon_server_file_configuration OR NOT TARGET subathon_sqlite_v23_rebuild_support)
        message(FATAL_ERROR "CONFIG-1417 tests need the Qt SQL account-session libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(config_1417)
endif()

option(SUBATHON_BUILD_API_009A_TESTS "Build the API-009a server program suite" OFF)
# #1468 (API-009a-3): the first Start and timer port rows in api_009a (needs the option above).
option(SUBATHON_BUILD_API_009A_3_TESTS "Build the API-009a-3 Start and timer port rows" OFF)
option(SUBATHON_BUILD_API_009A_4_TESTS "Build API-009a-4 intake and rule credit rows" OFF)
option(SUBATHON_BUILD_REVIEW_1681_TESTS "Build the owner review service suite" OFF)
if(SUBATHON_BUILD_REVIEW_1681_TESTS AND NOT SUBATHON_BUILD_API_009A_4_TESTS)
    message(FATAL_ERROR "The owner review service suite needs API-009a-4")
endif()
option(SUBATHON_BUILD_TWITCH_007_TESTS "Twitch EventSub observer checks" OFF)
if(SUBATHON_BUILD_TWITCH_007_TESTS AND NOT SUBATHON_BUILD_API_009A_4_TESTS)
    message(FATAL_ERROR "Twitch observer checks need API-009a-4")
endif()
option(SUBATHON_BUILD_STREAMELEMENTS_005_TESTS "StreamElements observer checks" OFF)
if(SUBATHON_BUILD_STREAMELEMENTS_005_TESTS AND NOT SUBATHON_BUILD_API_009A_4_TESTS)
    message(FATAL_ERROR "StreamElements observer checks need API-009a-4")
endif()
if(SUBATHON_BUILD_API_009A_4_TESTS AND NOT SUBATHON_BUILD_API_009A_TESTS)
    message(FATAL_ERROR "API-009a-4 requires SUBATHON_BUILD_API_009A_TESTS")
endif()
if(SUBATHON_BUILD_API_009A_TESTS)
    if(NOT TARGET subathon_server_program OR NOT TARGET subathon_clock_start_checkpoint)
        message(FATAL_ERROR "API-009a needs the Linux Qt SQL server (sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(api_009a)
endif()

# API-013-DEC (#1452, default OFF): the pure login and owner-setup body decoders, rows DA01-DA20
# and DS01-DS07.
option(SUBATHON_BUILD_API_013_DEC_TESTS "Build the API-013-DEC body decoder suite" OFF)
if(SUBATHON_BUILD_API_013_DEC_TESTS)
    if(NOT TARGET subathon_auth_body_decoders)
        message(FATAL_ERROR "API-013-DEC tests need the subathon_auth_body_decoders library")
    endif()
    add_subdirectory(api_013_dec)
endif()

# API-013-REG (#1280, default OFF): the pure part B rows (guard purpose, secret carrier, registry).
option(SUBATHON_BUILD_API_013_REG_TESTS "Build the API-013-REG pure suite" OFF)
if(SUBATHON_BUILD_API_013_REG_TESTS)
    if(NOT TARGET subathon_session_resolution OR NOT TARGET subathon_api_negotiation)
        message(FATAL_ERROR "API-013-REG tests need session resolution and API negotiation")
    endif()
    add_subdirectory(api_013_reg)
endif()

# STREAMELEMENTS-004 (#374, default OFF; the CI qt job turns it on): row E32, the refusal of
# the cut import and catch-up (#1303).
option(SUBATHON_BUILD_STREAMELEMENTS_004_QT_TESTS "Build the STREAMELEMENTS-004 history refusal suite" OFF)
if(SUBATHON_BUILD_STREAMELEMENTS_004_QT_TESTS)
    if(NOT TARGET subathon_streamelements_history_refusal)
        message(FATAL_ERROR "STREAMELEMENTS-004 qt tests need the Qt SQL intake libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(streamelements_004)
endif()

# #1375 (default OFF; the CI qt job turns it on): the StreamElements JWT console, rows K01-K18.
option(SUBATHON_BUILD_SE_SETUP_1375_TESTS "Build the StreamElements JWT console suite" OFF)
if(SUBATHON_BUILD_SE_SETUP_1375_TESTS)
    if(NOT TARGET subathon_streamelements_console OR NOT TARGET subathon_sqlite_credential_catalog)
        message(FATAL_ERROR "SE-SETUP-1375 tests need Qt Network and the Qt SQL credential libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(se_setup_1375)
endif()

# #977 (default OFF; the CI qt job turns it on): the Twitch console, rows W01-W25.
option(SUBATHON_BUILD_TWITCH_CONSOLE_977_TESTS "Build the Twitch console suite" OFF)
if(SUBATHON_BUILD_TWITCH_CONSOLE_977_TESTS)
    if(NOT TARGET subathon_twitch_console OR NOT TARGET subathon_twitch_grant_store)
        message(FATAL_ERROR "TWITCH-CONSOLE-977 tests need Qt Network and the Twitch libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(twitch_console_977)
endif()

# STORAGE-041 (#835, default OFF; the CI qt job turns it on): the keyed recovery store, the
# examples and §16 rows of contract C1 (C1a admission, C1b resolution and restore).
option(SUBATHON_BUILD_STORAGE_041_TESTS "Build the STORAGE-041 keyed recovery store suites" OFF)
if(SUBATHON_BUILD_STORAGE_041_TESTS)
    if(NOT TARGET subathon_keyed_recovery_store)
        message(FATAL_ERROR "STORAGE-041 tests need the Qt SQL application libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(storage_041)
endif()

# STORAGE-003 (#836, default OFF; the CI qt job turns it on): the live clock store, its
# runtime (#1328) and the Start checkpoint stage (#318), the rows of
# tests/qt/storage_836/EXAMPLES.md.
option(SUBATHON_BUILD_STORAGE_836_TESTS "Build the STORAGE-003 live clock store suite" OFF)
if(SUBATHON_BUILD_STORAGE_836_TESTS)
    if(NOT TARGET subathon_live_clock_store OR NOT TARGET subathon_live_clock
       OR NOT TARGET subathon_clock_start_checkpoint)
        message(FATAL_ERROR "STORAGE-836 tests need the Qt SQL application libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(storage_836)
endif()

# STORAGE-025 (#750): guarded shared-reader suites (default OFF; the CI qt job sets it).
option(SUBATHON_BUILD_STORAGE_025_STAGE1 "Build the STORAGE-025 guarded shared-reader suites" OFF)
if(SUBATHON_BUILD_STORAGE_025_STAGE1)
    if(NOT TARGET subathon_sqlite_application_holds)
        message(FATAL_ERROR "STORAGE-025 tests need the Qt SQL storage libraries (for example sqlite-hold-debug)")
    endif()
    add_subdirectory(storage_025)
endif()

if(SUBATHON_BUILD_MILESTONE_006_STAGE1)
    add_subdirectory(milestone_006)
endif()

if(SUBATHON_BUILD_MILESTONE_006_SLICE2)
    add_subdirectory(milestone_006_slice2)
endif()

if(SUBATHON_BUILD_MILESTONE_006_SLICE3)
    add_subdirectory(milestone_006_slice3)
    add_subdirectory(milestone_006_slice4)
    add_subdirectory(milestone_006_slice5)
    add_subdirectory(milestone_006_slice6)
endif()

if(SUBATHON_BUILD_API_029_TESTS)
    add_subdirectory(api_029)
endif()

if(SUBATHON_BUILD_API_030_TESTS OR SUBATHON_BUILD_API_030_STAGE1)
    add_subdirectory(api_030)
endif()

if(SUBATHON_BUILD_API_036_STAGE1)
    add_subdirectory(api_036)
endif()

# TWITCH-001 (#333): fake-port and real-SQLite suites (default OFF). The qt CI job sets it ON and
# runs the suites without the intentional-red label; each implementation PR removes that label
# from the suites it turns green. Configure on a Qt SQL/Test profile such as sqlite-writer-debug.
option(SUBATHON_BUILD_TWITCH_001_STAGE1 "Build the TWITCH-001 suites (some still intentional red)" OFF)
if(SUBATHON_BUILD_TWITCH_001_STAGE1)
    if(NOT TARGET Qt6::Test OR NOT TARGET Qt6::Sql)
        message(FATAL_ERROR "TWITCH-001 tests require Qt Sql and Test (for example sqlite-writer-debug)")
    endif()
    add_subdirectory(twitch_001)
endif()
# TWITCH-001b (#965) tests stage T1 (default OFF): app-token suites, intentional red against a
# test-only stub, kept out of the qt CI job until the implementation stage enrols them.
option(SUBATHON_BUILD_TWITCH_001B_T1 "Build the TWITCH-001b T1 suites (intentional red)" OFF)
if(SUBATHON_BUILD_TWITCH_001B_T1)
    if(NOT SUBATHON_BUILD_TWITCH_001_STAGE1)
        message(FATAL_ERROR "TWITCH-001b T1 requires SUBATHON_BUILD_TWITCH_001_STAGE1")
    endif()
    add_subdirectory(twitch_001b)
endif()
# TWITCH-001c (#1118, default OFF): the production Twitch HttpPort adapter against an in-process
# TLS loopback peer; one CTest run per row of twitch_001c/EXAMPLES.md. No request reaches Twitch.
option(SUBATHON_BUILD_TWITCH_001C "Build the TWITCH-001c HttpPort adapter suites" OFF)
if(SUBATHON_BUILD_TWITCH_001C)
    if(NOT TARGET subathon_twitch_http)
        message(FATAL_ERROR "TWITCH-001c tests require Sodium and Qt Network (subathon_twitch_http)")
    endif()
    add_subdirectory(twitch_001c)
endif()
# TWITCH-WS (#1347, default OFF): the outbound TLS WebSocket client port's Qt WebSockets adapter
# against an in-process TLS loopback peer; one CTest run per row of twitch_ws/EXAMPLES.md.
option(SUBATHON_BUILD_TWITCH_WS "Build the TWITCH-WS WebSocket client suite" OFF)
if(SUBATHON_BUILD_TWITCH_WS)
    if(NOT TARGET subathon_websocket_client)
        message(FATAL_ERROR "TWITCH-WS tests require Qt WebSockets (subathon_websocket_client)")
    endif()
    add_subdirectory(twitch_ws)
endif()

# API-882 (#882, default OFF; the CI qt job turns it on): connector intake review holds, the
# v28 step rows and the refusal sweep. The intake suites need the modifier-capture libraries.
option(SUBATHON_BUILD_API_882_TESTS "Build the API-882 connector intake hold suites" OFF)
if(SUBATHON_BUILD_API_882_TESTS)
    if(NOT TARGET subathon_rule_chain_state OR NOT TARGET subathon_sqlite_v23_rebuild_support
            OR NOT TARGET subathon_connector_lifecycle)
        message(FATAL_ERROR "API-882 tests need the RULES-007 host, the Qt SQL successor and the connector libraries (for example sqlite-reference-capture-debug)")
    endif()
    add_subdirectory(api_882)
endif()

option(SUBATHON_BUILD_SCENE_DRAFTS_1262_TESTS "Durable scene drafts" OFF)
if(SUBATHON_BUILD_SCENE_DRAFTS_1262_TESTS)
    add_subdirectory(scene_drafts_1262)
endif()

# #738: last, because it links programs of the folders above.
add_subdirectory(storage_035/plain)
add_subdirectory(storage_035/old)
