# SPDX-License-Identifier: GPL-3.0-or-later
# TWITCH-001 (#333), opt-in (SUBATHON_BUILD_TWITCH_001_STAGE1, default OFF). Every suite links the
# production targets; since I3 the service is production code too, and members not yet
# implemented refuse inside it (advisor 333.41). Suites still labelled intentional-red are red
# until their I-PR; the qt CI job runs the others (-LE '^intentional-red$').
function(twitch_001_suite target name source)
    cmake_parse_arguments(ARG "" "" "LABELS" ${ARGN})
    subathon_add_qt_suite(${target} NAME ${name} SOURCES ${source}
        LIBRARIES subathon_twitch_grant_store Qt6::Core Qt6::Sql
        LABELS "twitch-001;acceptance;qt;server;${ARG_LABELS}")
endfunction()
# Fixture controls; they pass before the implementation.
twitch_001_suite(server_twitch_001_controls twitch-001.controls controls.cpp)
# PR1 rows: the writer-outcome table (green since I1), setup and the authorize URL (green since
# I3).
twitch_001_suite(server_twitch_001_store_outcome twitch-001.store-outcome store_outcome_tests.cpp)
twitch_001_suite(server_twitch_001_setup twitch-001.setup setup_tests.cpp)
# PR2a: the TWA1 codec rows (green since I1).
twitch_001_suite(server_twitch_001_records twitch-001.records records_tests.cpp)
# PR2b: grant authorization callbacks (green since I4).
twitch_001_suite(server_twitch_001_callback twitch-001.callback callback_tests.cpp)
# PR2c: management against stored grants (green since I4).
twitch_001_suite(server_twitch_001_management twitch-001.management management_tests.cpp)
# PR3a: leasing and grant refresh (I5).
twitch_001_suite(server_twitch_001_refresh twitch-001.refresh refresh_tests.cpp LABELS intentional-red)
# PR3b: validation, health, disconnect and store failures (I5: leasing and hourly validation).
twitch_001_suite(server_twitch_001_health twitch-001.health health_tests.cpp LABELS intentional-red)
# The 333.43 erasure gate (advisor 333.48; green since I4). It replaces the global operator new/delete to scan freed
# and live heap blocks, so it is left out of any build whose sanitizer replaces the allocator too
# (the two would conflict, and the scan would no longer see every block).
# The guard reads only the CMAKE_CXX_FLAGS* variables (T333I4-5): a sanitizer enabled through
# add_compile_options, a toolchain file or linker flags alone is not detected. No preset does so.
set(_twitch_001_flags "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_DEBUG} ${CMAKE_CXX_FLAGS_RELEASE}")
string(APPEND _twitch_001_flags " ${CMAKE_CXX_FLAGS_RELWITHDEBINFO} ${CMAKE_CXX_FLAGS_MINSIZEREL}")
if(_twitch_001_flags MATCHES "-fsanitize=[^ ]*(address|memory|thread|leak)")
    message(STATUS "TWITCH-001: erasure suite skipped; a sanitizer replaces the allocator")
else()
    twitch_001_suite(server_twitch_001_erasure twitch-001.erasure erasure_tests.cpp)
endif()
# PR4: the #270-backed GrantStore on real SQLite (C333-ADAPTER) over the production credential
# manifest; production SqliteGrantStore since I2. Needs Sodium (root condition).
subathon_add_qt_suite(server_twitch_001_sqlite_store NAME twitch-001.sqlite-store
    SOURCES sqlite_store_tests.cpp
    LIBRARIES subathon_twitch_grant_store subathon_credential_storage
        subathon_sqlite_credential_catalog Sodium::Sodium
        Qt6::Core Qt6::Sql
    LABELS "twitch-001;acceptance;qt;server;sqlite" TIMEOUT 300)
