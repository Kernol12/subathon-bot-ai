# SPDX-License-Identifier: GPL-3.0-or-later
function(register_assembled_rows)
    if(TARGET subathon_server)
        set(SUBATHON_HOST_OUTPUT "$<TARGET_FILE_DIR:subathon_server>")
    else()
        set(SUBATHON_HOST_OUTPUT "" CACHE PATH "Directory containing the built subathon-server")
        if(NOT SUBATHON_HOST_OUTPUT)
            message(FATAL_ERROR "Assembled deployment needs SUBATHON_HOST_OUTPUT")
        endif()
    endif()
    foreach(row IN ITEMS F01 F02 F03 F05 H1 H2 H3 H4)
        if(row MATCHES "^H")
            set(suite test_handoff.Handoff)
        else()
            set(suite test_assembled.Assembled)
        endif()
        add_test(NAME deployment-001.${row}
            COMMAND /usr/bin/python3 -B -m unittest -v "${suite}.test_${row}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(deployment-001.${row} PROPERTIES
            LABELS deployment-001-assembled RUN_SERIAL TRUE TIMEOUT 240
            ENVIRONMENT "SUBATHON_HOST_OUTPUT=${SUBATHON_HOST_OUTPUT}")
    endforeach()
endfunction()

# CI builds the server in the native tree, which also checks the host targets below.
# Give the installed pair its own CTest tree so discovery needs no other executables.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.25)
    project(SubathonDeploymentAssembled LANGUAGES NONE)
    option(SUBATHON_BUILD_DEPLOYMENT_001_ASSEMBLED_TESTS "Register installed deployment tests" OFF)
    enable_testing()
    if(SUBATHON_BUILD_DEPLOYMENT_001_ASSEMBLED_TESTS)
        register_assembled_rows()
    endif()
    return()
endif()

set(SUBATHON_SESSION010_CADDY "" CACHE FILEPATH "Pinned Caddy 2.10.2 binary")
if(NOT SUBATHON_SESSION010_CADDY)
    message(FATAL_ERROR "DEPLOYMENT-001 needs SUBATHON_SESSION010_CADDY")
endif()

if(SUBATHON_BUILD_DEPLOYMENT_001_ASSEMBLED_TESTS)
    if(NOT TARGET subathon_server_host OR NOT TARGET subathon_server)
        message(FATAL_ERROR "Assembled deployment needs the host-enabled server")
    endif()
    register_assembled_rows()
endif()

if(NOT SUBATHON_BUILD_DEPLOYMENT_001_TESTS)
    return()
endif()

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/tmp")
foreach(row IN ITEMS N01 N02 N03 N04 N05 N06 N07 N08 N09 N10 F04)
    if(row MATCHES "^N0[1-6]$" OR row STREQUAL "F04")
        set(suite test_layout.Layout)
    else()
        set(suite test_edge_start.EdgeStart)
    endif()
    add_test(NAME deployment-001.${row}
        COMMAND "${Python3_EXECUTABLE}" -B -m unittest -v "${suite}.test_${row}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(deployment-001.${row} PROPERTIES LABELS deployment-001 TIMEOUT 45
        ENVIRONMENT "SUBATHON_SESSION010_CADDY=${SUBATHON_SESSION010_CADDY};TMPDIR=${CMAKE_BINARY_DIR}/tmp")
endforeach()
