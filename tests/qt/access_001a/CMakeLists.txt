# SPDX-License-Identifier: GPL-3.0-or-later
# ACCESS-001a (#1387): the v27 migration rows A1-A8 of docs/contracts/identity-storage-v1.md §9
# on real SQL, one QtTest method per row. #738: the same source on two lists. A2, A4 and A5 run on
# the shipped one and A3, A7 and A8 on the domain list.
foreach(list IN ITEMS _release _domain)
    string(REPLACE _ - suffix "${list}")
    subathon_add_qt_suite(server_access_001a_storage${list}
        NAME access-001a${suffix} SOURCES storage_tests.cpp
            ../storage_021/fake_ops02_update_hold.cpp ../storage_021/v23_inspection_fixture.cpp
        LIBRARIES subathon_rule_chain_state subathon_sqlite_contributions
            subathon_sqlite_successor_advance subathon_sqlite_v23_rebuild
            subathon_sqlite_v23_rebuild_support Qt6::Sql
        LABELS "access-001a;acceptance;qt;server" TIMEOUT 300)
    target_include_directories(server_access_001a_storage${list} PRIVATE
        "${PROJECT_SOURCE_DIR}/server/src" ../storage_021 ../storage_035)
endforeach()
subathon_link_domain_catalog(server_access_001a_storage_domain)
