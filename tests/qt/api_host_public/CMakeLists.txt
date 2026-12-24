# SPDX-License-Identifier: GPL-3.0-or-later
# #1338 rows G01-G04 (bounded-http-foundation correction 21, "Host public routes"): the real
# Host, Drogon transport and successor foundation over loopback, ordinary acceptance.
# Row G04 is #1670 (correction 24).
# One process per row: the native profile and the Drogon application install once per process.
if(NOT TARGET subathon_api_host_drogon)
    message(FATAL_ERROR "The public reply host rows require the successor Drogon host transport")
endif()
add_executable(server_api_host_public public_host_tests.cpp)
set_target_properties(server_api_host_public PROPERTIES AUTOMOC ON
    BUILD_RPATH "${sbt_drogon_root}/lib")
target_link_libraries(server_api_host_public PRIVATE subathon_api_host_drogon Qt6::Test
    subathon_test_fixtures)
subathon_target_options(server_api_host_public)
foreach(public_case IN ITEMS G01_public_route_503 G02_reservation_refused_closes
                             G03_internal_route_unchanged G04_last_of_128_routes)
    add_test(NAME "public-reply-host.${public_case}" COMMAND server_api_host_public "${public_case}")
    set_tests_properties("public-reply-host.${public_case}" PROPERTIES
        LABELS "public-reply-host;acceptance;qt;server;loopback" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
