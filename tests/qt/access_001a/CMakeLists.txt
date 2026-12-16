# SPDX-License-Identifier: GPL-3.0-or-later
# ACCESS-001a (#1387): the v27 migration rows A1-A8 of docs/contracts/identity-storage-v1.md §9
# on real SQL, one QtTest method per row. The stores come from the empty-v22 route of
# storage_035/w1_heads.hpp, so the suite needs no donor.
subathon_add_qt_suite(server_access_001a_storage
    NAME access-001a SOURCES storage_tests.cpp
        ../storage_021/fake_ops02_update_hold.cpp ../storage_021/v23_inspection_fixture.cpp
    LIBRARIES subathon_rule_chain_state subathon_sqlite_contributions
        subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
        subathon_sqlite_v23_rebuild_support Qt6::Sql
    LABELS "access-001a;acceptance;qt;server" TIMEOUT 300)
target_include_directories(server_access_001a_storage PRIVATE
    "${PROJECT_SOURCE_DIR}/server/src" ../storage_021 ../storage_035)
