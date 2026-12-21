# SPDX-License-Identifier: GPL-3.0-or-later
set(SUBATHON_SESSION010_CADDY "" CACHE FILEPATH "Pinned Caddy 2.10.2 binary")
if(NOT SUBATHON_SESSION010_CADDY)
    message(FATAL_ERROR "SUBATHON_BUILD_DEPLOYMENT_001_TESTS needs SUBATHON_SESSION010_CADDY")
endif()

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/tmp")
foreach(row IN ITEMS N01 N02 N03 N04 N05 N06 N07 N08 N09 N10)
    if(row MATCHES "^N0[1-6]$")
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
