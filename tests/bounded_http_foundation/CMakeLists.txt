# SPDX-License-Identifier: GPL-3.0-or-later
# The successor producer replaces the preserved candidate4 NI definitions below.
# The NI target must never contain bounded_http_sdk_adapter.cpp or vendor stubs.
add_library(subathon_bounded_http_ni STATIC
    "${PROJECT_SOURCE_DIR}/server/src/bounded_http.cpp")
target_include_directories(subathon_bounded_http_ni PUBLIC
    "${PROJECT_SOURCE_DIR}/server/include")
subathon_target_options(subathon_bounded_http_ni)

add_executable(bounded_http_probe bounded_http_probe.cpp)
set(sbt_bounded_http_producer subathon_bounded_http_ni)
if(sbt_bounded_http_successor)
    set(sbt_bounded_http_producer subathon_bounded_http_development)
endif()
target_link_libraries(bounded_http_probe PRIVATE ${sbt_bounded_http_producer}
    subathon_native_websocket_profile Drogon::Drogon Threads::Threads OpenSSL::Crypto)
subathon_target_options(bounded_http_probe)
set_target_properties(bounded_http_probe PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")

# The external technical gate writes this receipt before any feature execution.
# The reviewed driver consumes it; neither this CMake file nor the test mints it.
set(SUBATHON_BOUNDED_HTTP_ADMISSION "${CMAKE_BINARY_DIR}/bounded-http-admission.json"
    CACHE FILEPATH "Bounded HTTP consumer's technical gate receipt")
add_test(NAME bounded-http-foundation.suite
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_bounded_http.py"
        --probe "$<TARGET_FILE:bounded_http_probe>"
        --admission "${SUBATHON_BOUNDED_HTTP_ADMISSION}")
set_tests_properties(bounded-http-foundation.suite PROPERTIES
    LABELS "bounded-http-foundation;acceptance;server;loopback"
    TIMEOUT 10158)
# Ordinary failures, including NI. No WILL_FAIL, skip, DISABLED or dependency waiver.

# API-024 Stage 1 (R4 correction 19): opt-in intentional red, outside passing CI.
# The same gate receipt admits the probe; the driver adds selectors, not a binary.
if(SUBATHON_BUILD_API_024_STAGE1)
    add_test(NAME api-024.listener
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_api024_listener.py"
            --probe "$<TARGET_FILE:bounded_http_probe>"
            --admission "${SUBATHON_BOUNDED_HTTP_ADMISSION}")
    set_tests_properties(api-024.listener PROPERTIES
        LABELS "api-024;intentional-red;loopback"
        TIMEOUT 900)
endif()

# 297 suite children * (30s lifetime + two 2s reap attempts) + 60s runner margin.

# Select account capture explicitly. Admit the binary before PRE_TEST discovery.
if(SUBATHON_BUILD_ACCOUNT_CAPTURE_TESTS)
    if(NOT sbt_bounded_http_successor OR NOT TARGET subathon_bounded_http_development OR
       NOT sbt_bounded_http_producer STREQUAL "subathon_bounded_http_development")
        message(FATAL_ERROR "Account capture requires the actual successor foundation target")
    endif()
    if(NOT TARGET GTest::gtest_main)
        include("${PROJECT_SOURCE_DIR}/cmake/GoogleTestDependency.cmake")
    endif()
    include(GoogleTest)
    set(sbt_account_seal "${sbt_drogon_root}/dependency-build.json")
    set(sbt_account_profile "${sbt_drogon_root}/share/subathon-bounded-http-foundation/manifest.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${sbt_account_seal}" "${sbt_account_profile}")
    # Configured-data consistency only; actual loaded-DSO attribution is admission.
    file(SHA256 "${sbt_account_seal}" ACCOUNT_CAPTURE_ARTIFACT_SHA256)
    file(READ "${sbt_account_seal}" sbt_account_capture_seal)
    string(JSON sbt_account_capture_profile GET "${sbt_account_capture_seal}" profile_manifest_sha256)
    file(SHA256 "${sbt_account_profile}" ACCOUNT_CAPTURE_PROFILE_SHA256)
    if(NOT sbt_account_capture_profile STREQUAL ACCOUNT_CAPTURE_PROFILE_SHA256)
        message(FATAL_ERROR "Selected account fixture seal/profile disagreement")
    endif()
    set(sbt_account_private "${CMAKE_CURRENT_BINARY_DIR}/account-capture-private")
    set(ACCOUNT_CAPTURE_RUNTIME_PARENT "${CMAKE_CURRENT_BINARY_DIR}/account-capture-runtime")
    configure_file("${PROJECT_SOURCE_DIR}/tests/account_capture/selected_identity.hpp.in"
        "${sbt_account_private}/selected_identity.hpp" @ONLY)
    configure_file("${PROJECT_SOURCE_DIR}/tests/account_capture/runtime_config.hpp.in"
        "${sbt_account_private}/runtime_config.hpp" @ONLY)
    # Expose ONLY this private seam to this test target, never the whole server/src.
    configure_file("${PROJECT_SOURCE_DIR}/server/src/account_capture_observer.hpp"
        "${sbt_account_private}/account_capture_observer.hpp" COPYONLY)
    # Actual account symbols share the one Foundation adapter owner; no NI duplicate.
    add_executable(account_capture_native
        "${PROJECT_SOURCE_DIR}/tests/account_capture/cold_tests.cpp"
        "${PROJECT_SOURCE_DIR}/tests/account_capture/colonless_precedence_tests.cpp"
        "${PROJECT_SOURCE_DIR}/tests/account_capture/connection_header_tests.cpp"
        "${PROJECT_SOURCE_DIR}/tests/account_capture/mailbox_count_tests.cpp"
        "${PROJECT_SOURCE_DIR}/tests/account_capture/native_tests.cpp"
        "${PROJECT_SOURCE_DIR}/tests/account_capture/scanner_tests.cpp"
        "${PROJECT_SOURCE_DIR}/tests/account_capture/observer_tests.cpp"
        "${PROJECT_SOURCE_DIR}/tests/account_capture/scratch_tests.cpp")
    target_include_directories(account_capture_native PRIVATE "${sbt_account_private}")
    target_link_libraries(account_capture_native PRIVATE ${sbt_bounded_http_producer} subathon_native_websocket_profile
        Drogon::Drogon Threads::Threads GTest::gtest_main)
    subathon_target_options(account_capture_native)
    set_target_properties(account_capture_native PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
    subathon_discover_gtests(account_capture_native
        LABELS "account-capture;acceptance;server;loopback" TIMEOUT 40)

    # SESSION-010 (#588): the ordinary edge capture producer, one selector per process,
    # and its committed driver with the pinned stock Caddy edge on host loopback.
    add_executable(session_010_edge_capture
        "${PROJECT_SOURCE_DIR}/tests/session_010/edge_capture_controls.cpp")
    target_include_directories(session_010_edge_capture PRIVATE "${sbt_account_private}")
    target_link_libraries(session_010_edge_capture PRIVATE ${sbt_bounded_http_producer}
        subathon_native_websocket_profile Drogon::Drogon Threads::Threads GTest::gtest_main)
    subathon_target_options(session_010_edge_capture)
    set_target_properties(session_010_edge_capture PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
    set(SUBATHON_SESSION010_CADDY "" CACHE FILEPATH
        "Pinned Caddy 2.10.2 binary for the SESSION-010 edge capture driver")
    if(SUBATHON_SESSION010_CADDY)
        foreach(selector IN ITEMS Desktop252 Browser282)
            add_test(NAME "session-010.edge-capture.${selector}"
                COMMAND "${Python3_EXECUTABLE}"
                    "${PROJECT_SOURCE_DIR}/tests/session_010/edge_capture_driver.py"
                    --producer "$<TARGET_FILE:session_010_edge_capture>"
                    --caddy "${SUBATHON_SESSION010_CADDY}" --selector "${selector}")
            set_tests_properties("session-010.edge-capture.${selector}" PROPERTIES
                LABELS "session-010;acceptance;server;loopback" TIMEOUT 60
                ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
        endforeach()
    endif()

    # SESSION-010 S3 (#893): opt-in intentional red, outside required CI until the
    # implementation enrols it. Direct loopback cases, plus the Caddy positive.
    if(SUBATHON_BUILD_SESSION_INGRESS_S3_TESTS)
        foreach(sbt_s3 IN ITEMS session_010_ingress session_010_ingress_upstream)
            set(sbt_s3_source ingress_tests.cpp)
            if(sbt_s3 STREQUAL "session_010_ingress_upstream")
                set(sbt_s3_source ingress_upstream.cpp)
            endif()
            add_executable(${sbt_s3} "${PROJECT_SOURCE_DIR}/tests/session_010/${sbt_s3_source}")
            target_include_directories(${sbt_s3} PRIVATE "${sbt_account_private}"
                "${PROJECT_SOURCE_DIR}/server/src")
            target_link_libraries(${sbt_s3} PRIVATE ${sbt_bounded_http_producer}
                subathon_session_resolution subathon_native_websocket_profile Sodium::Sodium
                Drogon::Drogon Threads::Threads GTest::gtest_main)
            target_link_options(${sbt_s3} PRIVATE "LINKER:--wrap=crypto_generichash")
            subathon_target_options(${sbt_s3})
            set_target_properties(${sbt_s3} PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
        endforeach()
        subathon_discover_gtests(session_010_ingress
            LABELS "session-010-s3;server;loopback" TIMEOUT 40)
        if(SUBATHON_SESSION010_CADDY)
            foreach(selector IN ITEMS Desktop252 Browser282)
                add_test(NAME "session-010-s3.upstream.${selector}"
                    COMMAND "${Python3_EXECUTABLE}"
                        "${PROJECT_SOURCE_DIR}/tests/session_010/edge_capture_driver.py"
                        --producer "$<TARGET_FILE:session_010_ingress_upstream>"
                        --caddy "${SUBATHON_SESSION010_CADDY}" --selector "${selector}" --suite ingress)
                set_tests_properties("session-010-s3.upstream.${selector}" PROPERTIES
                    LABELS "session-010-s3;server;loopback" TIMEOUT 60
                    ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
            endforeach()
        endif()
    endif()

    # DEPLOYMENT-007 (#593) I23: the Via widening, required in the native CI job under its
    # own label, kept apart from session-010-s3 so that count stays 37.
    if(SUBATHON_BUILD_SESSION_INGRESS_VIA_TESTS)
        add_executable(session_010_ingress_via "${PROJECT_SOURCE_DIR}/tests/session_010/ingress_via_tests.cpp")
        target_include_directories(session_010_ingress_via PRIVATE "${sbt_account_private}"
            "${PROJECT_SOURCE_DIR}/server/src")
        target_link_libraries(session_010_ingress_via PRIVATE ${sbt_bounded_http_producer}
            subathon_session_resolution subathon_native_websocket_profile Sodium::Sodium
            Drogon::Drogon Threads::Threads GTest::gtest_main)
        target_link_options(session_010_ingress_via PRIVATE "LINKER:--wrap=crypto_generichash")
        subathon_target_options(session_010_ingress_via)
        set_target_properties(session_010_ingress_via PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
        subathon_discover_gtests(session_010_ingress_via
            LABELS "session-010-via;server;loopback" TIMEOUT 40)
    endif()

    # API-013-PWD (#1129) route 1-A: the AUTH hook inside the real capture lane (rows A2-A6,
    # B1-B5, C3-C5, C7, G1, G2, G4-G6), under its own label so the S3 count stays 37.
    if(SUBATHON_BUILD_SESSION_INGRESS_AUTH_TESTS)
        add_executable(session_010_auth_hook "${PROJECT_SOURCE_DIR}/tests/session_010/auth_hook_tests.cpp")
        target_include_directories(session_010_auth_hook PRIVATE "${sbt_account_private}"
            "${PROJECT_SOURCE_DIR}/server/src")
        target_link_libraries(session_010_auth_hook PRIVATE ${sbt_bounded_http_producer}
            subathon_session_resolution subathon_native_websocket_profile Sodium::Sodium
            Drogon::Drogon Threads::Threads GTest::gtest_main)
        target_link_options(session_010_auth_hook PRIVATE "LINKER:--wrap=crypto_generichash")
        subathon_target_options(session_010_auth_hook)
        set_target_properties(session_010_auth_hook PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
        subathon_discover_gtests(session_010_auth_hook
            LABELS "session-010-auth;server;loopback" TIMEOUT 40)
    endif()

    # API-013-NATIVE (#1127): erasure and capture-credit rows (HC31, HC33, HC35, HC37, HC40) on
    # the same capture lane with their own fixture. Two programs, one label: the second holds the
    # restricted-material rows (advisor 1127.2 Q5 = A).
    if(SUBATHON_BUILD_API_013_NATIVE_TESTS)
        foreach(sbt_1127 IN ITEMS api_013_native_erasure api_013_native_heads)
            set(sbt_1127_source auth_erasure_tests.cpp)
            if(sbt_1127 STREQUAL "api_013_native_heads")
                set(sbt_1127_source auth_erasure_head_rows.cpp)
            endif()
            add_executable(${sbt_1127} "${PROJECT_SOURCE_DIR}/tests/session_010/${sbt_1127_source}")
            target_include_directories(${sbt_1127} PRIVATE "${sbt_account_private}"
                "${PROJECT_SOURCE_DIR}/server/src")
            target_link_libraries(${sbt_1127} PRIVATE ${sbt_bounded_http_producer}
                subathon_session_resolution subathon_native_websocket_profile Sodium::Sodium
                Drogon::Drogon Threads::Threads GTest::gtest_main)
            target_link_options(${sbt_1127} PRIVATE "LINKER:--wrap=crypto_generichash")
            subathon_target_options(${sbt_1127})
            set_target_properties(${sbt_1127} PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
            subathon_discover_gtests(${sbt_1127} LABELS "api-013-native;server;loopback" TIMEOUT 40)
        endforeach()
    endif()

    if(SUBATHON_BUILD_SESSION_012_STAGE1) # SESSION-012 (#606) T2, default OFF
        add_subdirectory("${PROJECT_SOURCE_DIR}/tests/session_012" session_012)
    endif()

    if(SUBATHON_BUILD_SESSION_HOST_S4_TESTS)
        add_executable(session_010_host_composition
            "${PROJECT_SOURCE_DIR}/tests/session_010/session_010_host_composition.cpp")
        target_include_directories(session_010_host_composition PRIVATE "${sbt_account_private}"
            "${PROJECT_SOURCE_DIR}/server/src")
        target_link_libraries(session_010_host_composition PRIVATE ${sbt_bounded_http_producer}
            subathon_session_host subathon_session_resolution subathon_native_websocket_profile Sodium::Sodium
            Drogon::Drogon Threads::Threads GTest::gtest_main Qt6::Core)
        target_link_options(session_010_host_composition PRIVATE "LINKER:--wrap=crypto_generichash")
        subathon_target_options(session_010_host_composition)
        set_target_properties(session_010_host_composition PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
        subathon_discover_gtests(session_010_host_composition
            LABELS "session-010-s4;acceptance;server;loopback" TIMEOUT 40)
    endif()
endif()

# #1338 (correction 21): public reply profile and route pool rows, one process per case.
if(SUBATHON_BUILD_BOUNDED_HTTP_PUBLIC_PROFILE_TESTS)
    if(NOT sbt_bounded_http_successor OR NOT TARGET subathon_bounded_http_development OR
       NOT sbt_bounded_http_producer STREQUAL "subathon_bounded_http_development")
        message(FATAL_ERROR "The public reply profile requires the actual successor foundation target")
    endif()
    if(NOT TARGET GTest::gtest_main)
        include("${PROJECT_SOURCE_DIR}/cmake/GoogleTestDependency.cmake")
    endif()
    include(GoogleTest)
    add_executable(bounded_http_public_profile public_profile_tests.cpp)
    target_link_libraries(bounded_http_public_profile PRIVATE ${sbt_bounded_http_producer}
        subathon_native_websocket_profile Drogon::Drogon Threads::Threads GTest::gtest_main)
    subathon_target_options(bounded_http_public_profile)
    set_target_properties(bounded_http_public_profile PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
    subathon_discover_gtests(bounded_http_public_profile
        LABELS "bounded-http-public-profile;acceptance;server;loopback" TIMEOUT 40)
endif()
