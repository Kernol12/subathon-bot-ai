# SPDX-License-Identifier: GPL-3.0-or-later
subathon_add_qt_suite(server_api_009a
    NAME api-009a SOURCES startup_tests.cpp
    LIBRARIES subathon_server_program subathon_clock_start_checkpoint Qt6::Sql
    LABELS "api-009a;acceptance;qt;server" TIMEOUT 300)
target_compile_definitions(server_api_009a PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
    API_009A_SAMPLE="${PROJECT_SOURCE_DIR}/deploy/server.example.json")

if(SUBATHON_BUILD_API_009A_4_TESTS)
    if(NOT TARGET subathon_server_intake OR NOT TARGET subathon_sqlite_financial_refunds
            OR NOT TARGET subathon_keyed_recovery_store)
        message(FATAL_ERROR "API-009a-4 needs the program intake owners (sqlite-reference-capture-debug)")
    endif()
    foreach(part twitch credit progress refund)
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
        CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
endif()
