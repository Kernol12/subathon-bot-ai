# SPDX-License-Identifier: GPL-3.0-or-later
# SESSION-002 (#262) T2: the host-dispatch and handoff rows on the ACCESS-008 rig, opt-in
# (SUBATHON_BUILD_SESSION_002_HOST_TESTS, default OFF), reusing access_008's support.hpp and the
# API-013 fixture and seams (../../api_013/stub.cpp) unchanged. One process per row: the native
# profile installs once per process. Not enrolled in CI by this stage.
add_executable(server_session_002_host host_tests.cpp ../../api_013/stub.cpp)
set_target_properties(server_session_002_host PROPERTIES AUTOMOC ON)
target_include_directories(server_session_002_host PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" "${CMAKE_CURRENT_SOURCE_DIR}/../../api_013")
target_link_libraries(server_session_002_host PRIVATE
    subathon_local_login subathon_api_host_auth subathon_session_lifecycle Qt6::Test Qt6::Sql
    subathon_test_fixtures Sodium::Sodium)
subathon_target_options(server_session_002_host)

set(session_002_host_cases R65_foreign_q:copied-ref R65_foreign_q:foreign-login
    R66_full_domain_age:mint R66_full_domain_age:rehash R67_lineage:before-sample
    R67_lineage:at-mutation R68_exclusive:twice R68_exclusive:other-work
    R68_exclusive:stale-completion R69_after_rollback:300000 R69_after_rollback:300001
    R69_after_rollback:ended R39_compared:epoch R39_compared:revision R38_upgraded
    R71_unknown R72_committed:handed R72_committed:unknown R72_committed:throw
    R76_no_member:ended R76_no_member:restart R76_no_member:slot-reused R77_retention:before
    R77_retention:at R77_retention:after R78_no_entry:lease R78_no_entry:cancelled
    R78_no_entry:admission R78_no_entry:stop R79_dispatch:drained R79_dispatch:borrow
    R79_dispatch:exhausted R80_unknown_kind:6-handle R80_unknown_kind:6-completion
    R80_unknown_kind:255-handle R80_unknown_kind:255-completion R81_withheld)
foreach(session_002_host_case IN LISTS session_002_host_cases)
    add_test(NAME "session-002-host.${session_002_host_case}"
        COMMAND server_session_002_host "${session_002_host_case}")
    set_tests_properties("session-002-host.${session_002_host_case}" PROPERTIES
        LABELS "session-002-host;acceptance;qt;server" TIMEOUT 180
        ENVIRONMENT "LD_LIBRARY_PATH=${sbt_drogon_root}/lib")
endforeach()
