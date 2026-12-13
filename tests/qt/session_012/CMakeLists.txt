# SPDX-License-Identifier: GPL-3.0-or-later
# SESSION-012 (#606) tests stage T1, opt-in (SUBATHON_BUILD_SESSION_012_STAGE1, default OFF),
# against the production auth host. budget_access.cpp: #606's test-only seam (606.2 item 3).
# One process per row: the native profile installs once per process (as api-host).
set(session_012_targets server_session_012_budget server_session_012_dual server_session_012_gap)
add_executable(server_session_012_budget budget_tests.cpp budget_access.cpp)
# T2 (advisor 606.12 Q8): two T1-gap host rows on the same fixture.
add_executable(server_session_012_gap gap_tests.cpp budget_access.cpp)
# I11d alone also compiles the unchanged API-013 seam, for its simulated budget.
add_executable(server_session_012_dual dual_tests.cpp budget_access.cpp
    "${PROJECT_SOURCE_DIR}/tests/qt/api_013/stub.cpp")
target_include_directories(server_session_012_dual PRIVATE
    "${PROJECT_SOURCE_DIR}/tests/qt/api_013")
# T2 real-edge producer (tests/session_012/edge_host.cpp): built where the foundation's
# account-capture block built the RF suite; its rows run only with the pinned Caddy.
if(TARGET session_012_foundation)
    add_executable(session_012_edge_host "${PROJECT_SOURCE_DIR}/tests/session_012/edge_host.cpp"
        budget_access.cpp)
    set_target_properties(session_012_edge_host PROPERTIES AUTOMOC ON
        BUILD_RPATH "${sbt_drogon_root}/lib")
    target_include_directories(session_012_edge_host PRIVATE "${PROJECT_SOURCE_DIR}/server/src"
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${PROJECT_BINARY_DIR}/tests/bounded_http_foundation/account-capture-private")
    target_link_libraries(session_012_edge_host PRIVATE subathon_api_host_auth Qt6::Test
        subathon_test_fixtures subathon_bounded_http_development subathon_session_resolution
        subathon_native_websocket_profile Sodium::Sodium Drogon::Drogon Threads::Threads)
    subathon_target_options(session_012_edge_host)
    if(SUBATHON_SESSION010_CADDY)
        foreach(row IN ITEMS RE01_admitted RE02_anchor_equality RE03_shipped_request_deadline
                RE03c_shipped_control RE04_no_observation RE05_client_time_input
                RE06_after_callback RE07_off_owner_inside_callback RE09_no_copy_in_output)
            # The Caddy path travels in the command: the directory-wide properties at the end
            # of this file replace each test's ENVIRONMENT and LABELS.
            add_test(NAME "session-012-edge.${row}"
                COMMAND "${CMAKE_COMMAND}" -E env
                    "SUBATHON_SESSION010_CADDY=${SUBATHON_SESSION010_CADDY}"
                    "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/tests/session_012/edge_driver.py"
                    --producer "$<TARGET_FILE:session_012_edge_host>" --row "${row}")
        endforeach()
    endif()
endif()
foreach(target IN LISTS session_012_targets)
    set_target_properties(${target} PROPERTIES AUTOMOC ON)
    target_include_directories(${target} PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(${target} PRIVATE
        subathon_api_host_auth Qt6::Test subathon_test_fixtures)
    subathon_target_options(${target})
endforeach()

set(session_012_cases TB07_missing_producer TB06b_qt_regression TB16_reload:old_request
    TB16_reload:fresh_request TB15_early_close TB17_stop TB18_native_outlives)
foreach(tag IN ITEMS I01_registered_pair I02_base_template I03_foreign_artifact I04_direct_tls
        I05_direct_plain I06_unspecified I07_foreign_grammar I13a_zero_artifact I13b_zero_config
        I13c_zero_grammar)
    list(APPEND session_012_cases "identity:${tag}")
endforeach()
foreach(tag IN ITEMS TB01_lease_13499 TB01_lease_13500 TB01_pipeline_11499 TB01_pipeline_11500
        TB03_handoff_12500 TB06_lease_12998 TB06_lease_12999 TB06_pipeline_10998
        TB06_pipeline_10999 TB12_lease_13999 TB12_lease_14000 TB14_lease_6999 TB14_lease_7000
        TB22_lease_3999 TB22_lease_4000 TB23_lease_6999 TB23_lease_7000 TB23b_lease_6999
        TB23b_lease_7000)
    list(APPEND session_012_cases "deadline:${tag}")
endforeach()
# Each refusal row and, as its own case, its admitting control (advisor 606.6).
foreach(tag IN ITEMS TB02_buffered_successor TB24_no_observation TB08_foreign_listener
        TB08_foreign_connection TB08_foreign_sequence TB05_overflow TB09v_not_current
        TB13a_equality TB14b_short_request TB22b_shipped_4000 TB21_closed_before
        X01_unknown_then_sample X02_sample_then_margin X03_ordered_then_unknown
        X05_unknown_then_busy X06_margin_then_busy X07_unknown_then_limit
        X08_password_then_unknown X08_password_then_sample X08_password_then_margin
        AT1_second_attach AT2_attach_on_qt X09_g4_then_password)
    list(APPEND session_012_cases "refusal:${tag}" "control:${tag}")
endforeach()
foreach(tag IN ITEMS I11a_second I11b_after_start I11e_zero_artifact I11e_zero_config
        I11e_zero_grammar I11f_off_owner)
    list(APPEND session_012_cases "registration:${tag}")
endforeach()
foreach(case IN LISTS session_012_cases)
    add_test(NAME "session-012.${case}" COMMAND server_session_012_budget "${case}")
endforeach()
add_test(NAME "session-012.I11d_simulated_then_real"
    COMMAND server_session_012_dual I11d_simulated_then_real)
foreach(case IN ITEMS HQ1_drain_not_extended HQ1c_admitted_before_stop HQ3_ordinary_route)
    add_test(NAME "session-012.${case}" COMMAND server_session_012_gap "${case}")
endforeach()
get_property(session_012_tests DIRECTORY PROPERTY TESTS)
set_tests_properties(${session_012_tests} PROPERTIES
    LABELS "session-012;acceptance;qt;server" TIMEOUT 180
    ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
