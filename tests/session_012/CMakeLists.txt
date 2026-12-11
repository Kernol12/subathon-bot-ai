# SESSION-012 (#606) T2: real-foundation rows of correction 20, opt-in intentional red
# (SUBATHON_BUILD_SESSION_012_STAGE1, default OFF; no CI job enables it). Added from the
# foundation's account-capture block, whose private headers and producer it reuses.
add_executable(session_012_foundation foundation_tests.cpp)
target_include_directories(session_012_foundation PRIVATE "${sbt_account_private}"
    "${PROJECT_SOURCE_DIR}/server/src")
target_link_libraries(session_012_foundation PRIVATE ${sbt_bounded_http_producer}
    subathon_session_resolution subathon_native_websocket_profile Sodium::Sodium
    Drogon::Drogon Threads::Threads GTest::gtest_main)
target_link_options(session_012_foundation PRIVATE "LINKER:--wrap=crypto_generichash")
subathon_target_options(session_012_foundation)
set_target_properties(session_012_foundation PROPERTIES BUILD_RPATH "${sbt_drogon_root}/lib")
subathon_discover_gtests(session_012_foundation
    LABELS "session-012;server;loopback" TIMEOUT 40)
