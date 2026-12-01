# SPDX-License-Identifier: GPL-3.0-or-later
# RATES-016 (#872 codec stage, #1017): docs/contracts/rate-sync-codecs-v1.md r8 rows on v24
# stores built from the STORAGE-021 donor. Default OFF until the implementation enrols it.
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
