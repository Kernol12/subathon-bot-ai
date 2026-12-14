# SPDX-License-Identifier: GPL-3.0-or-later
# TWITCH-001c (#1118), opt-in (SUBATHON_BUILD_TWITCH_001C, default OFF): the production Twitch
# HttpPort adapter against an in-process TLS loopback peer. One CTest run per row of EXAMPLES.md
# (ADR-0014). No request leaves 127.0.0.1.
find_program(TWITCH_001C_OPENSSL openssl REQUIRED)
set(_twitch_001c_certs "${CMAKE_CURRENT_BINARY_DIR}/certs")

# D12: the test certificates are generated at test time under the build tree, never in source.
# The fixture carries no twitch-001c label, so the label selects exactly the rows; CTest still
# runs it first for every row that requires it.
add_test(NAME twitch-001c.certificates
    COMMAND "${CMAKE_COMMAND}" -DOPENSSL=${TWITCH_001C_OPENSSL} -DOUT=${_twitch_001c_certs}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/make_certs.cmake")
set_tests_properties(twitch-001c.certificates PROPERTIES FIXTURES_SETUP twitch_001c_certificates)

function(twitch_001c_suite target)
    cmake_parse_arguments(ARG "" "" "SOURCES;ROWS" ${ARGN})
    add_executable(${target} ${ARG_SOURCES} support.cpp)
    target_link_libraries(${target} PRIVATE subathon_twitch_http subathon_twitch_eventsub_session
        Qt6::Core Qt6::Network)
    target_compile_definitions(${target} PRIVATE TWITCH_001C_CERT_DIR="${_twitch_001c_certs}")
    subathon_target_options(${target})
    foreach(row IN LISTS ARG_ROWS)
        add_test(NAME twitch-001c.${row} COMMAND ${target} ${row})
        set_tests_properties(twitch-001c.${row} PROPERTIES
            LABELS "twitch-001c;acceptance;qt;server" TIMEOUT 120
            FIXTURES_REQUIRED twitch_001c_certificates)
    endforeach()
endfunction()

twitch_001c_suite(server_twitch_001c_adapter SOURCES adapter_tests.cpp ROWS
    b1-token-post b2-validate-get b3-helix-create b4-chunked-trailer b5-interim-dropped
    b6-redirect-returned b7-error-statuses b8-fields-in-order b9-empty-bodies
    b10-consecutive-connections b11-concurrent-exchanges b12-exact-bounds
    n1-closed-port n2-unresolvable-name n3-untrusted-ca n4-wrong-name n5-silent-handshake
    n6-refused-urls n7-refused-headers n8-refused-methods n9-zero-deadline n10-alpn-offer
    u1-silent-after-request u2-reset-after-request u3-close-before-reply u4-header-over-bound
    u5-body-over-bound u6-early-end u7-malformed-replies
    c1-tls-backend)

# The erasure rows replace the global operator new/delete to scan freed and live heap blocks, so
# they are left out of any build whose sanitizer replaces the allocator too (as 333.48 (6) for
# server_twitch_001_erasure; the guard reads only the CMAKE_CXX_FLAGS* variables).
set(_twitch_001c_flags "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_DEBUG} ${CMAKE_CXX_FLAGS_RELEASE}")
string(APPEND _twitch_001c_flags " ${CMAKE_CXX_FLAGS_RELWITHDEBINFO} ${CMAKE_CXX_FLAGS_MINSIZEREL}")
if(_twitch_001c_flags MATCHES "-fsanitize=[^ ]*(address|memory|thread|leak)")
    message(STATUS "TWITCH-001c: erasure rows skipped; a sanitizer replaces the allocator")
else()
    twitch_001c_suite(server_twitch_001c_erasure SOURCES erasure_tests.cpp ROWS
        e1-body-token e2-field-token e3-chunk-split-token e4-over-bound-token e5-stalled-token
        e6-request-secrets e7-refused-request-secret
        p1-freed-copy-found p2-live-copy-found p3-fragment-window)
endif()
