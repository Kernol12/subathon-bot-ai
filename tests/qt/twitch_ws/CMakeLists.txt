# SPDX-License-Identifier: GPL-3.0-or-later
# TWITCH-WS (#1347), opt-in (SUBATHON_BUILD_TWITCH_WS, default OFF): the outbound TLS WebSocket
# client port's Qt WebSockets adapter against an in-process TLS loopback peer. One CTest run per
# row of EXAMPLES.md (ADR-0014). No connection leaves 127.0.0.1.
find_program(TWITCH_WS_OPENSSL openssl REQUIRED)
set(_twitch_ws_certs "${CMAKE_CURRENT_BINARY_DIR}/certs")

# 1347.1: the test certificates are generated at test time under the build tree, never in source.
# The fixture carries no twitch-ws label, so the label selects exactly the rows; CTest still runs
# it first for every row that requires it.
add_test(NAME twitch-ws.certificates
    COMMAND "${CMAKE_COMMAND}" -DOPENSSL=${TWITCH_WS_OPENSSL} -DOUT=${_twitch_ws_certs}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/make_certs.cmake")
set_tests_properties(twitch-ws.certificates PROPERTIES FIXTURES_SETUP twitch_ws_certificates)

add_executable(server_twitch_ws_client client_tests.cpp support.cpp)
target_link_libraries(server_twitch_ws_client PRIVATE subathon_websocket_client
    Qt6::Core Qt6::Network)
target_compile_definitions(server_twitch_ws_client PRIVATE TWITCH_WS_CERT_DIR="${_twitch_ws_certs}")
subathon_target_options(server_twitch_ws_client)

# No qt label: each test has a two-element command (ci.yml qt guard).
foreach(row IN ITEMS
        b1-open b2-text-in b3-fragmented b4-send b5-binary-in b6-server-ping b7-our-ping
        b8-peer-close-code b9-tcp-drop b10-local-close b11-two-connections b12-size-bound
        f1-refused f2-untrusted-ca f3-wrong-name f4-production-trust
        r1-upgrade-429 r2-upgrade-502 r3-silent-handshake
        n1-refused-urls n2-unknown-ids l1-url-secret c1-tls-backend)
    add_test(NAME twitch-ws.${row} COMMAND server_twitch_ws_client ${row})
    set_tests_properties(twitch-ws.${row} PROPERTIES
        LABELS "twitch-ws;acceptance;server" TIMEOUT 120
        FIXTURES_REQUIRED twitch_ws_certificates)
endforeach()
