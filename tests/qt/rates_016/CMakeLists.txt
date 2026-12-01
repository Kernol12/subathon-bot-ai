# SPDX-License-Identifier: GPL-3.0-or-later
# RATES-016 (#872, #1017): rate-sync-codecs-v1.md r8 rows on v24 donor stores; default OFF.
subathon_add_qt_suite(server_rates_016_codec
    NAME rates-016
    SOURCES tests.cpp ../storage_021/fake_ops02_update_hold.cpp
        ../storage_021/v23_inspection_fixture.cpp
    LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
        subathon_sqlite_v23_rebuild_support subathon_sqlite_rate_overrides Qt6::Sql
    LABELS "rates-016;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_rates_016_codec PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" ../storage_021)
set_tests_properties(rates-016.suite PROPERTIES FIXTURES_REQUIRED storage_021_donor
    ENVIRONMENT "STORAGE_035_DONOR=${storage_021_donors}/v22-1024.sqlite")
# I016A-1 (K17, 872.18): the sync relation at the RULES-007 head, on the same donor.
subathon_add_qt_suite(server_rates_016_rules007_control
    NAME rates-016-rules007
    SOURCES rules007_control.cpp ../storage_021/fake_ops02_update_hold.cpp
        ../storage_021/v23_inspection_fixture.cpp
    LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
        subathon_sqlite_v23_rebuild_support subathon_sqlite_rate_overrides Qt6::Sql
    LABELS "rates-016;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_rates_016_rules007_control PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" ../storage_021)
set_tests_properties(rates-016-rules007.suite PROPERTIES FIXTURES_REQUIRED storage_021_donor
    ENVIRONMENT "STORAGE_035_DONOR=${storage_021_donors}/v22-1024.sqlite")
# V016I-2/-3: the codec boundary refuses content no store could hold (no store needed).
subathon_add_qt_suite(server_rates_016_boundary_control
    NAME rates-016-boundary
    SOURCES boundary_control.cpp ../storage_021/fake_ops02_update_hold.cpp
        ../storage_021/v23_inspection_fixture.cpp
    LIBRARIES subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
        subathon_sqlite_v23_rebuild_support subathon_sqlite_rate_overrides Qt6::Sql
    LABELS "rates-016;acceptance;qt;server" TIMEOUT 120)
target_include_directories(server_rates_016_boundary_control PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" ../storage_021)
