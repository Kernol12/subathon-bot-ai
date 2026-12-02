# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(native_websocket_probe native_ws_probe.cpp)
target_link_libraries(native_websocket_probe PRIVATE
    subathon_native_websocket_profile Drogon::Drogon Threads::Threads
    OpenSSL::Crypto ${CMAKE_DL_LIBS})
subathon_target_options(native_websocket_probe)
set_target_properties(native_websocket_probe PROPERTIES
    BUILD_RPATH "${sbt_drogon_root}/lib")

# Drogon's own library has no RUNPATH. Bind transitive loading for this selected
# fixture as well; a probe RUNPATH alone does not bind its dependencies' lookup.
add_test(NAME native-websocket-profile.suite
    COMMAND "${CMAKE_COMMAND}" -E env
        "LD_LIBRARY_PATH=${sbt_drogon_root}/lib"
        "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_native_ws_profile.py"
        --probe "$<TARGET_FILE:native_websocket_probe>" -v)
# Authored maximum: 108 child scenarios, each 10s plus two bounded 10s cleanup
# attempts, then 60s runner margin. This is a failure watchdog, not OS preemption.
set_tests_properties(native-websocket-profile.suite PROPERTIES
    LABELS "native-websocket-profile;acceptance;server;loopback"
    TIMEOUT 3300)

# #1023 host cutoff (boundary corrections §C0–§C9): a second probe compiled from the same
# source with insertion-only blocks, plus the --wrap=send shim. native_websocket_probe
# above links neither. The lane comes from the configured SDK, never from behaviour:
# the bounded successor retires through boundedRemove, candidate4 inside forceClose (§C2).
if(sbt_bounded_http_successor)
    set(sbt_native_ws_lane bounded)
    set(sbt_native_ws_lane_bounded 1)
else()
    set(sbt_native_ws_lane native-only)
    set(sbt_native_ws_lane_bounded 0)
endif()
add_executable(native_websocket_cutoff_probe native_ws_probe.cpp cutoff_send_shim.cpp)
target_compile_definitions(native_websocket_cutoff_probe PRIVATE
    SUBATHON_NATIVE_WS_CUTOFF SUBATHON_NATIVE_WS_LANE_BOUNDED=${sbt_native_ws_lane_bounded})
target_link_libraries(native_websocket_cutoff_probe PRIVATE
    subathon_native_websocket_profile Drogon::Drogon Threads::Threads
    OpenSSL::Crypto ${CMAKE_DL_LIBS})
target_link_options(native_websocket_cutoff_probe PRIVATE "LINKER:--wrap=send")
subathon_target_options(native_websocket_cutoff_probe)
set_target_properties(native_websocket_cutoff_probe PROPERTIES
    BUILD_RPATH "${sbt_drogon_root}/lib")

# Ordinary passing acceptance since #1023's implementation. The native CI job selects
# only '^native-websocket-profile$', so this suite is built there but not run; its CI
# enrolment waits for the owner's cutoff-gate decision (advisor 1023.12 B).
add_test(NAME native-websocket-cutoff.suite
    COMMAND "${CMAKE_COMMAND}" -E env
        "LD_LIBRARY_PATH=${sbt_drogon_root}/lib"
        "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_native_ws_cutoff.py"
        --probe "$<TARGET_FILE:native_websocket_cutoff_probe>" --lane ${sbt_native_ws_lane} -v)
# 22 methods (several with subtests), each probe at most 10s plus cleanup, with margin.
set_tests_properties(native-websocket-cutoff.suite PROPERTIES
    LABELS "native-websocket-cutoff;acceptance;server;loopback"
    TIMEOUT 900)
