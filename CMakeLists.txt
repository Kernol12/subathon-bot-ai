cmake_minimum_required(VERSION 3.25)
project(SubathonBot VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include(cmake/LocalBuildSpeed.cmake)
include(CTest)
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
option(SUBATHON_BUILD_ACCEPTANCE_TESTS "Build selected component acceptance suites" OFF)
option(SUBATHON_BUILD_SCHEDULE_846_F3 "Build the six reviewed Schedule F3 fixture cases" OFF)
option(SUBATHON_BUILD_SCHEDULE_003_STAGE1 "Build the scheduled-pause forecast baseline" OFF)
option(SUBATHON_BUILD_RATES_003_STAGE1 "Build the reviewed RATES-003 acceptance suite" OFF)
option(SUBATHON_BUILD_RATES_004_STAGE1 "Build the reviewed RATES-004 acceptance suite" OFF)
option(SUBATHON_BUILD_MILESTONE_006_SLICE3 "Build MILESTONE-006 Stage 1 application and recovery fixtures" OFF)
option(SUBATHON_BUILD_MILESTONE_006_SLICE2 "Build the remaining MILESTONE-006 Stage 1 fixtures" OFF)
option(SUBATHON_BUILD_MILESTONE_006_STAGE1 "Build the opt-in MILESTONE-006 Stage 1 fixtures" OFF)
option(SUBATHON_BUILD_STREAMELEMENTS_001_STAGE1 "Build offline StreamElements adapter acceptance tests" OFF)
option(SUBATHON_BUILD_STREAMELEMENTS_002_STAGE1 "Build the StreamElements payment capture and settlement admission tests" OFF)
option(SUBATHON_BUILD_STORAGE_003_STAGE1 "Build the reviewed STORAGE-003 structural baseline" OFF)
option(SUBATHON_BUILD_API_036_STAGE1 "Build the API-036 acceptance suites" OFF)
option(SUBATHON_BUILD_API_040_STAGE1 "Build the API-040 ordered-peer acceptance tests (with the api-host suite)" OFF)
option(SUBATHON_BUILD_API_013_STAGE1 "Build the API-013 auth continuation acceptance tests (with the api-host suite)" OFF)
option(SUBATHON_BUILD_SESSION_012_STAGE1 "Build the SESSION-012 auth-route transport budget tests (with the api-host suite)" OFF)
option(SUBATHON_BUILD_API_014_STAGE1 "Build the API-014 guarded enrollment/recovery tests stage (with the API-013 suite)" OFF)
option(SUBATHON_BUILD_RULES_007_STAGE1 "Build the RULES-007 suites (milestones stays intentional red until RULES-009)" OFF)
option(SUBATHON_BUILD_RATES_009_STAGE1 "Build the RATES-009 T1 and T1b exact valuation suites (needs the rule-simulator suite)" OFF)
option(SUBATHON_BUILD_STORAGE_021_STAGE1 "Build the inert STORAGE-021 private interface link target" OFF)
option(SUBATHON_BUILD_STORAGE_027_STAGE1 "Build the STORAGE-027 reviewed acceptance suites" OFF)
option(SUBATHON_BUILD_RATES_012_STAGE1 "Build the reviewed RATES-012 acceptance suite" OFF)
option(SUBATHON_BUILD_RULES_004_STAGE1 "Build the reviewed RULES-004 acceptance suite" OFF)
option(SUBATHON_BUILD_RULES_005_STAGE1 "Build the reviewed RULES-005 acceptance suite" OFF)
option(SUBATHON_BUILD_STARTUP_CUSTODY_TESTS "Build synthetic startup custody tests" OFF)
option(SUBATHON_BUILD_EVENT_ANNOUNCEMENT_STAGE1 "Build the event announcement intentional-red suite" OFF)
option(SUBATHON_BUILD_ANNOUNCEMENT_MANAGEMENT_STAGE1 "Build the opt-in #832 checked management tests" OFF)
option(SUBATHON_BUILD_ANNOUNCEMENT_MANAGEMENT_T1 "Build the #832 T1 durable management service tests (CI core job)" OFF)
option(SUBATHON_BUILD_API_024_STAGE1 "Build the API-024 listener intentional-red suite" OFF)
option(SUBATHON_BUILD_SESSION_TRANSPORT_STAGE1 "Build the SESSION-010 S1 intentional-red tests" OFF)
option(SUBATHON_BUILD_SESSION_POLICY_S2_TESTS "Build the opt-in SESSION-010 S2 policy tests (requires session-resolution suite)" OFF)
option(SUBATHON_BUILD_SESSION_INGRESS_S3_TESTS "Build the opt-in SESSION-010 S3 ingress binding intentional-red tests (requires account-capture suite)" OFF)
option(SUBATHON_BUILD_SESSION_INGRESS_VIA_TESTS "Build the opt-in DEPLOYMENT-007 I23 Via intentional-red tests (requires account-capture suite)" OFF)
option(SUBATHON_BUILD_SESSION_INGRESS_AUTH_TESTS "Build the opt-in API-013-PWD (#1129) AUTH hook tests on the capture lane (requires account-capture suite)" OFF)
option(SUBATHON_BUILD_API_013_NATIVE_TESTS "Build the opt-in API-013-NATIVE (#1127) erasure and capture-credit tests on the capture lane (requires account-capture suite)" OFF)
option(SUBATHON_BUILD_SESSION_HOST_S4_TESTS "Build the opt-in SESSION-010 S4 host composition tests (requires account-capture suite)" OFF)
option(SUBATHON_BUILD_DEPLOYMENT_001_TESTS "Register native Linux layout tests (needs SUBATHON_SESSION010_CADDY)" OFF)
option(SUBATHON_BUILD_DEPLOYMENT_001_ASSEMBLED_TESTS "Register privileged native deployment tests (disposable CI runner only)" OFF)
option(SUBATHON_BUILD_DEPLOYMENT_007_TESTS "Register the DEPLOYMENTTEST-007 bundled Caddy edge tests (needs SUBATHON_SESSION010_CADDY)" OFF)
option(SUBATHON_BUILD_LIVE_FINANCIAL_REFUND_BASELINE "Build the ACCT-007 Qt acceptance suite explicitly" OFF)
option(SUBATHON_BUILD_MODIFIER_005_STAGE1 "Build the reviewed MODIFIER-005 acceptance suite" OFF)
option(SUBATHON_BUILD_MODIFIER_CLOCK_BASELINE "Build the modifier-clock acceptance suite explicitly" OFF)
# Retain the reviewed baseline selector for ordinary API-011 acceptance.
option(SUBATHON_BUILD_REFERENCE_INTAKE_BASELINE "Build reviewed API-011 Qt acceptance" OFF)
option(SUBATHON_BUILD_KEYED_RECOVERY_WRITER_BASELINE "Build the #1252 keyed recovery writer acceptance suite and its storage_035 rows" OFF)
set(SUBATHON_ACCEPTANCE_SUITES "time-credit" CACHE STRING "Acceptance suite/profile names, or all")
option(SUBATHON_BUILD_SCHEMA_VALIDATION_TESTS "Check repository schemas and examples with the pinned Python validators" OFF)
option(SUBATHON_BUILD_QT_PROBE "Configure Qt 6.12 Core/Test dependency discovery" OFF)
option(SUBATHON_FETCH_GOOGLETEST "Explicitly allow fetching the pinned GoogleTest source" OFF)
include(cmake/AcceptanceSuites.cmake)
subathon_resolve_acceptance_suites(sbt_selected_suites)
foreach(suite IN LISTS subathon_acceptance_suites)
    _subathon_acceptance_flag("${suite}" flag)
    set(${flag} OFF)
endforeach()
foreach(suite IN LISTS sbt_selected_suites)
    _subathon_acceptance_flag("${suite}" flag)
    set(${flag} ON)
endforeach()
if(SUBATHON_BUILD_RATES_003_STAGE1)
    set(SUBATHON_BUILD_EXCHANGE_RATE_API_TESTS ON)
endif()
if(SUBATHON_BUILD_RATES_004_STAGE1)
    set(SUBATHON_BUILD_OPEN_EXCHANGE_RATES_TESTS ON)
endif()
if(SUBATHON_BUILD_RATES_012_STAGE1)
    set(SUBATHON_BUILD_RATE_CREDENTIALS_TESTS ON)
endif()
if(SUBATHON_BUILD_RULES_004_STAGE1)
    set(SUBATHON_BUILD_RULE_CHAIN_TESTS ON)
endif()
if(SUBATHON_BUILD_RULES_005_STAGE1)
    set(SUBATHON_BUILD_RULE_SIMULATOR_TESTS ON)
endif()
if(SUBATHON_BUILD_MODIFIER_005_STAGE1)
    set(SUBATHON_BUILD_MODIFIER_CAPTURE_TESTS ON)
endif()
if(SUBATHON_BUILD_DEV_SERVER_TESTS)
    set(SUBATHON_BUILD_REFERENCE_INTAKE_BASELINE ON)
endif()
if(SUBATHON_BUILD_TRANSLATION_CATALOG_TESTS)
    set(SUBATHON_BUILD_QT_PROBE ON)
endif()
message(STATUS "Selected acceptance suites: ${sbt_selected_suites}")
option(SUBATHON_BUILD_API_030_STAGE1 "Build opt-in API-030 tests" OFF)
set(SUBATHON_GOOGLETEST_SOURCE_DIR "" CACHE PATH "Optional local GoogleTest source checkout")

# Product discovery also works in a build with no test packages.
if(BUILD_TESTING AND (SUBATHON_BUILD_LIVE_FINANCIAL_REFUND_BASELINE
        OR SUBATHON_BUILD_STORAGE_003_STAGE1 OR SUBATHON_BUILD_API_036_STAGE1 OR SUBATHON_BUILD_RULES_007_STAGE1
        OR SUBATHON_BUILD_STORAGE_021_STAGE1
        OR SUBATHON_BUILD_MILESTONE_006_SLICE2 OR SUBATHON_BUILD_MILESTONE_006_SLICE3
        OR SUBATHON_BUILD_MILESTONE_006_STAGE1 OR SUBATHON_BUILD_STORAGE_027_STAGE1
        OR SUBATHON_BUILD_MODIFIER_CAPTURE_TESTS
        OR SUBATHON_BUILD_RATE_CREDENTIALS_TESTS OR SUBATHON_BUILD_API_031_TESTS OR SUBATHON_BUILD_API_029_TESTS
        OR SUBATHON_BUILD_API_030_TESTS OR SUBATHON_BUILD_API_030_STAGE1
        OR SUBATHON_BUILD_API_034_TESTS OR SUBATHON_BUILD_API_006_TESTS
        OR SUBATHON_BUILD_API_004_TESTS))
    find_package(Qt6 6.12 REQUIRED COMPONENTS Core Sql Test)
else()
    find_package(Qt6 6.12 QUIET COMPONENTS Core OPTIONAL_COMPONENTS Sql)
endif()
if(BUILD_TESTING AND (SUBATHON_BUILD_EXACT_NUMERIC_TESTS OR SUBATHON_BUILD_APPLICATION_PLAN_TESTS
        OR SUBATHON_BUILD_SQLITE_PLAN_TESTS OR SUBATHON_BUILD_MODIFIER_STACKING_TESTS
        OR SUBATHON_BUILD_MODIFIER_CLOCK_BASELINE OR SUBATHON_BUILD_LIVE_FINANCIAL_REFUND_BASELINE
        OR SUBATHON_BUILD_EXCHANGE_RATE_API_TESTS OR SUBATHON_BUILD_OPEN_EXCHANGE_RATES_TESTS
        OR SUBATHON_BUILD_STORAGE_003_STAGE1 OR SUBATHON_BUILD_API_036_STAGE1 OR SUBATHON_BUILD_RULES_007_STAGE1
        OR SUBATHON_BUILD_STORAGE_021_STAGE1
        OR SUBATHON_BUILD_MILESTONE_006_SLICE2 OR SUBATHON_BUILD_MILESTONE_006_SLICE3
        OR SUBATHON_BUILD_MILESTONE_006_STAGE1 OR SUBATHON_BUILD_STORAGE_027_STAGE1
        OR SUBATHON_BUILD_RULE_CHAIN_TESTS
        OR SUBATHON_BUILD_RATE_CREDENTIALS_TESTS OR SUBATHON_BUILD_RULE_SIMULATOR_TESTS
        OR SUBATHON_BUILD_MODIFIER_CAPTURE_TESTS OR SUBATHON_BUILD_API_031_TESTS OR SUBATHON_BUILD_API_029_TESTS
        OR SUBATHON_BUILD_API_030_TESTS OR SUBATHON_BUILD_API_030_STAGE1
        OR SUBATHON_BUILD_API_034_TESTS OR SUBATHON_BUILD_API_006_TESTS
        OR SUBATHON_BUILD_STREAMELEMENTS_001_STAGE1 OR SUBATHON_BUILD_STREAMELEMENTS_002_STAGE1))
    find_package(Boost 1.83 CONFIG REQUIRED)
else()
    find_package(Boost 1.83 CONFIG QUIET)
endif()
if(SUBATHON_DROGON_ROOT OR (BUILD_TESTING AND SUBATHON_BUILD_NATIVE_WEBSOCKET_PROFILE_TESTS))
    include(cmake/DrogonDependency.cmake)
endif()
if(SUBATHON_SODIUM_ROOT OR (BUILD_TESTING AND (SUBATHON_BUILD_PASSWORD_HASHING_TESTS
        OR SUBATHON_BUILD_SESSION_RESOLUTION_TESTS OR SUBATHON_BUILD_SQLITE_ACCOUNT_SESSION_TESTS
        OR SUBATHON_BUILD_CREDENTIAL_RECORD_TESTS OR SUBATHON_BUILD_SQLITE_CREDENTIALS_TESTS
        OR SUBATHON_BUILD_SQLITE_CREDENTIAL_CATALOG_TESTS OR SUBATHON_BUILD_LIVE_FINANCIAL_REFUND_BASELINE
        OR SUBATHON_BUILD_STORAGE_003_STAGE1 OR SUBATHON_BUILD_API_036_STAGE1 OR SUBATHON_BUILD_RULES_007_STAGE1
        OR SUBATHON_BUILD_STORAGE_021_STAGE1 OR SUBATHON_BUILD_TWITCH_001_STAGE1 OR SUBATHON_BUILD_TWITCH_001C
        OR SUBATHON_BUILD_MILESTONE_006_SLICE2 OR SUBATHON_BUILD_MILESTONE_006_SLICE3
        OR SUBATHON_BUILD_MILESTONE_006_STAGE1 OR SUBATHON_BUILD_STORAGE_027_STAGE1
        OR SUBATHON_BUILD_MODIFIER_CAPTURE_TESTS
        OR SUBATHON_BUILD_RATE_CREDENTIALS_TESTS OR SUBATHON_BUILD_API_031_TESTS OR SUBATHON_BUILD_API_029_TESTS
        OR SUBATHON_BUILD_API_030_TESTS OR SUBATHON_BUILD_API_030_STAGE1
        OR SUBATHON_BUILD_API_034_TESTS OR SUBATHON_BUILD_API_006_TESTS
        OR (sbt_bounded_http_successor AND SUBATHON_BUILD_BOUNDED_HTTP_FOUNDATION_TESTS))))
    include(cmake/SodiumDependency.cmake)
endif()
# API-024 Stage 1 extends the successor foundation probe; it is never a standalone suite.
if(SUBATHON_BUILD_API_024_STAGE1 AND NOT (BUILD_TESTING AND sbt_bounded_http_successor
        AND SUBATHON_BUILD_BOUNDED_HTTP_FOUNDATION_TESTS))
    message(FATAL_ERROR "SUBATHON_BUILD_API_024_STAGE1 requires the successor bounded HTTP foundation suite")
endif()
include(cmake/ProjectOptions.cmake)
add_subdirectory(core)
# Build server components when requested directly or pulled in by a consumer.
if(BUILD_TESTING AND SUBATHON_BUILD_SESSION_HOST_S4_TESTS)
    find_package(Qt6 6.12 REQUIRED COMPONENTS Core)
endif()
# TWITCH-001c (#1118): Qt Network (qtbase; TLS through the system OpenSSL backend) for the
# production Twitch HttpPort. Required by its suites, optional otherwise.
if(BUILD_TESTING AND SUBATHON_BUILD_TWITCH_001C)
    find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network Test)
elseif(TARGET Qt6::Core)
    find_package(Qt6 6.12 QUIET COMPONENTS Network)
endif()
# TWITCH-WS (#1347, owner decision DG = A): Qt WebSockets for the outbound WebSocket client port.
# Required by its suite, optional otherwise.
if(BUILD_TESTING AND SUBATHON_BUILD_TWITCH_WS)
    find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network WebSockets)
elseif(TARGET Qt6::Core)
    find_package(Qt6 6.12 QUIET COMPONENTS WebSockets)
endif()
add_subdirectory(server EXCLUDE_FROM_ALL)
# DESKTOP-001A: the desktop client and its Qt Quick shell build only for their own suite.
if(BUILD_TESTING AND SUBATHON_BUILD_DESKTOP_CLIENT_TESTS)
    find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick QuickTest Test LinguistTools)
    add_subdirectory(desktop EXCLUDE_FROM_ALL)
endif()
add_executable(subathon_scaffold_info scaffold/main.cpp)
subathon_target_options(subathon_scaffold_info)
if(BUILD_TESTING)
    if(SUBATHON_BUILD_SQLITE_WRITER_TESTS)
        find_package(Qt6 6.12 REQUIRED COMPONENTS Core Sql Test)
    elseif(SUBATHON_BUILD_QT_PROBE OR SUBATHON_BUILD_MILESTONE_TIMELINE_TESTS
            OR SUBATHON_BUILD_CONNECTOR_LIFECYCLE_TESTS)
        find_package(Qt6 6.12 REQUIRED COMPONENTS Core Test)
    endif()
    add_subdirectory(tests)
endif()
if(BUILD_TESTING AND SUBATHON_BUILD_TRANSLATION_CATALOG_TESTS)
    find_package(Qt6 6.12 REQUIRED COMPONENTS Core Test LinguistTools)
    if(NOT Qt6LinguistTools_VERSION VERSION_EQUAL "6.12.0")
        message(FATAL_ERROR "Translation catalog baseline requires the selected Qt LinguistTools 6.12.0")
    endif()
    # Keep syntax/import checks separate from artifact generation below.
    add_custom_target(translation_catalog_interface_check ALL
        COMMAND "${CMAKE_COMMAND}" -E env
            "PYTHONPYCACHEPREFIX=${CMAKE_CURRENT_BINARY_DIR}/python-cache"
            "${Python3_EXECUTABLE}" -m py_compile
            "${PROJECT_SOURCE_DIR}/tools/translation_catalog.py"
            "${PROJECT_SOURCE_DIR}/tests/localization/test_translation_catalog.py"
        COMMAND "${CMAKE_COMMAND}" -E env
            "PYTHONPYCACHEPREFIX=${CMAKE_CURRENT_BINARY_DIR}/python-cache"
            "${Python3_EXECUTABLE}" -c
            "import runpy, sys; runpy.run_path(sys.argv[1], run_name='translation_catalog_interface')"
            "${PROJECT_SOURCE_DIR}/tools/translation_catalog.py"
        VERBATIM)
    set(sbt_catalog_source "${PROJECT_SOURCE_DIR}/localization/messages.json")
    set(sbt_catalog_text "${PROJECT_SOURCE_DIR}/localization/generated")
    set(sbt_catalog_build_text "${CMAKE_CURRENT_BINARY_DIR}/catalog-text")
    set(sbt_catalog_binary "${CMAKE_CURRENT_BINARY_DIR}/localization")
    set(sbt_catalog_tool "$<TARGET_FILE:Qt6::lrelease>")
    # Build in disposable outputs, then compare the tracked text without overwriting it.
    add_custom_target(translation_catalog_artifacts ALL
        COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tools/translation_catalog.py"
            generate --source "${sbt_catalog_source}" --text-output "${sbt_catalog_build_text}"
            --binary-output "${sbt_catalog_binary}" --lrelease "${sbt_catalog_tool}"
        COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tools/translation_catalog.py"
            check --source "${sbt_catalog_source}" --text-output "${sbt_catalog_text}"
            --binary-output "${sbt_catalog_binary}" --lrelease "${sbt_catalog_tool}"
        BYPRODUCTS
            "${sbt_catalog_binary}/messages_de.qm" "${sbt_catalog_binary}/messages_en.qm"
            "${sbt_catalog_build_text}/qt/messages_de.ts" "${sbt_catalog_build_text}/qt/messages_en.ts"
            "${sbt_catalog_build_text}/web/de.json" "${sbt_catalog_build_text}/web/en.json"
        COMMENT "Generate real QM catalogs and verify tracked translation text"
        VERBATIM)
    # Explicit contributor action; never list source-tree files as cleanable byproducts.
    add_custom_target(translation_catalog_update
        COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tools/translation_catalog.py"
            generate --source "${sbt_catalog_source}" --text-output "${sbt_catalog_text}"
            --binary-output "${sbt_catalog_binary}" --lrelease "${sbt_catalog_tool}"
        COMMENT "Regenerate tracked catalogs from localization/messages.json"
        VERBATIM)
endif()

if(BUILD_TESTING AND (SUBATHON_BUILD_LIVE_FINANCIAL_REFUND_BASELINE
        OR SUBATHON_BUILD_STORAGE_003_STAGE1 OR SUBATHON_BUILD_API_036_STAGE1 OR SUBATHON_BUILD_RULES_007_STAGE1
        OR SUBATHON_BUILD_STORAGE_021_STAGE1
        OR SUBATHON_BUILD_MILESTONE_006_SLICE2 OR SUBATHON_BUILD_MILESTONE_006_SLICE3
        OR SUBATHON_BUILD_MILESTONE_006_STAGE1 OR SUBATHON_BUILD_STORAGE_027_STAGE1
        OR SUBATHON_BUILD_MODIFIER_CAPTURE_TESTS
        OR SUBATHON_BUILD_RATE_CREDENTIALS_TESTS
        OR SUBATHON_BUILD_QT_PROBE OR SUBATHON_BUILD_SQLITE_WRITER_TESTS
        OR SUBATHON_BUILD_MILESTONE_TIMELINE_TESTS OR SUBATHON_BUILD_CONNECTOR_LIFECYCLE_TESTS
        OR SUBATHON_BUILD_API_031_TESTS OR SUBATHON_BUILD_API_029_TESTS
        OR SUBATHON_BUILD_API_030_TESTS OR SUBATHON_BUILD_API_030_STAGE1
        OR SUBATHON_BUILD_API_034_TESTS OR SUBATHON_BUILD_API_006_TESTS
        OR SUBATHON_BUILD_API_004_TESTS OR SUBATHON_BUILD_DESKTOP_CLIENT_TESTS))
    add_subdirectory(tests/qt)
endif()
add_custom_target(check-project
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_project.py"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" VERBATIM)
