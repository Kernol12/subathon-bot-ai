# DEPLOYMENTTEST-007 (#592): the pinned Caddy 2.10.2 with deploy/caddy/caddy.json in
# front of a Python observing backend on loopback. Python only; no test executable.
# Ordinary passing tests since DEPLOYMENT-007 (#593); CI runs them in the native job.
set(SUBATHON_SESSION010_CADDY "" CACHE FILEPATH "Pinned Caddy 2.10.2 binary")
if(NOT SUBATHON_SESSION010_CADDY)
    message(FATAL_ERROR "SUBATHON_BUILD_DEPLOYMENT_007_TESTS needs SUBATHON_SESSION010_CADDY")
endif()
# Work root. CI may set a fresh 0700 dir under the root-owned sticky /tmp when the runner's
# build-tree ancestors fail the launcher's ancestor rule (#593 case table v3, T593F2-1 (c)).
set(SUBATHON_D007_TMPDIR "${CMAKE_CURRENT_BINARY_DIR}/tmp" CACHE PATH "deployment-007 work root")
set(sbt_d007_tmp "${SUBATHON_D007_TMPDIR}")
file(MAKE_DIRECTORY "${sbt_d007_tmp}")
# test_edge_upstream: the #1206 bundled-edge-upstream-v1 behaviour rows (slow, about four minutes).
set(sbt_d007_modules test_edge_forwarding test_edge_refusals test_edge_limits
    test_edge_logs test_edge_reload test_edge_ready test_edge_gate test_edge_admission test_edge_profile
    test_edge_upstream)
foreach(sbt_d007_module IN LISTS sbt_d007_modules)
    add_test(NAME "deployment-007.${sbt_d007_module}"
        COMMAND "${Python3_EXECUTABLE}" -m unittest -v ${sbt_d007_module}
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties("deployment-007.${sbt_d007_module}" PROPERTIES
        LABELS "deployment-007;server;loopback" TIMEOUT 300
        ENVIRONMENT "SUBATHON_SESSION010_CADDY=${SUBATHON_SESSION010_CADDY};TMPDIR=${sbt_d007_tmp};PYTHONDONTWRITEBYTECODE=1")
endforeach()
set_tests_properties(deployment-007.test_edge_upstream PROPERTIES TIMEOUT 900)  # rows of about 8-47 s each
