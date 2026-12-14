# SPDX-License-Identifier: GPL-3.0-or-later
# API-004 (#284) host rows H01, H04, S04 and S05 (../EXAMPLES.md): negotiate and the overlay
# pages as composed public routes on the real Host, Drogon transport and successor foundation
# over loopback, ordinary acceptance. One process per row, as the #1338 public reply rows.
if(NOT TARGET subathon_api_host_drogon)
    message(FATAL_ERROR "The api-004 host rows require the successor Drogon host transport")
endif()
add_executable(server_api_004_host host_tests.cpp)
set_target_properties(server_api_004_host PROPERTIES AUTOMOC ON
    BUILD_RPATH "${sbt_drogon_root}/lib")
target_link_libraries(server_api_004_host PRIVATE subathon_api_host_drogon Qt6::Test
    subathon_test_fixtures)
subathon_target_options(server_api_004_host)
foreach(host_case IN ITEMS H01_negotiate_live H04_negotiate_without_storage
                           S04_page_post_refused_by_listener S05_page_query_refused_by_listener)
    string(REGEX MATCH "^[A-Z][0-9]+" id "${host_case}")
    add_test(NAME "api-004-host.${id}" COMMAND server_api_004_host "${host_case}")
    set_tests_properties("api-004-host.${id}" PROPERTIES
        LABELS "api-004-host;acceptance;qt;server;loopback" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
