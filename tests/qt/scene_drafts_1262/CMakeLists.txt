# SPDX-License-Identifier: GPL-3.0-or-later
# Until the production adapter is linked, compile the closed seam.
if(NOT TARGET subathon_sqlite_scene_drafts)
    add_library(subathon_sqlite_scene_drafts STATIC "${PROJECT_SOURCE_DIR}/server/src/sqlite_scene_drafts.cpp")
    target_link_libraries(subathon_sqlite_scene_drafts PUBLIC subathon_scene subathon_sqlite_writer)
    subathon_target_options(subathon_sqlite_scene_drafts)
endif()
foreach(part drafts bytes upgrade)
    set(target server_scene_drafts_1262_${part})
    subathon_add_qt_suite(${target}
        NAME scene-drafts-1262-${part} SOURCES ${part}_tests.cpp
        LIBRARIES subathon_sqlite_scene_drafts subathon_server_program subathon_sqlite_successor_advance Qt6::Sql
        LABELS "scene-drafts-1262;acceptance;qt;server" TIMEOUT 120)
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src")
endforeach()
# #445: the rows of a publication start from the store of api_009a/start_fixture.hpp.
target_compile_definitions(server_scene_drafts_1262_drafts PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures"
    SCENE_EXAMPLES="${PROJECT_SOURCE_DIR}/schemas/http/api-v1/examples")
target_link_libraries(server_scene_drafts_1262_drafts PRIVATE subathon_server_timer_ports
    subathon_clock_start_checkpoint subathon_keyed_recovery_store subathon_live_clock_store
    $<TARGET_NAME_IF_EXISTS:subathon_server_scenes>)
target_compile_definitions(server_scene_drafts_1262_upgrade PRIVATE
    CONFIG_1305_FIXTURES="${PROJECT_SOURCE_DIR}/tests/qt/config_1305/fixtures")
target_include_directories(server_scene_drafts_1262_upgrade PRIVATE ../storage_021 ../storage_035)
target_sources(server_scene_drafts_1262_upgrade PRIVATE ../storage_021/fake_ops02_update_hold.cpp
    ../storage_021/v23_inspection_fixture.cpp)
target_link_libraries(server_scene_drafts_1262_upgrade PRIVATE subathon_sqlite_v23_rebuild
    subathon_sqlite_v23_rebuild_support subathon_clock_start_checkpoint subathon_rule_chain_state
    subathon_sqlite_contributions)
# #738: every row but freshProgram starts from a version of the domain list.
subathon_add_domain_suite(server_scene_drafts_1262_upgrade scene-drafts-1262-upgrade)
