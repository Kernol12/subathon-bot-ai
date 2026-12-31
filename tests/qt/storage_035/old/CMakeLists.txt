# SPDX-License-Identifier: GPL-3.0-or-later
# #738: temporary, until pull request 5 removes the format-1 chain: the programs with rows on stores of
# the versions 22 to 38 compile the leaf with the list of format 1 as it shipped. Its literals are
# in this folder, and the leaf keeps the statements and projections (K18, K22 of
# sqlite-successor-catalog-v1.md). Test sources see the definition and expect head 38 there.
foreach(target IN ITEMS
        server_sqlite_migration_acceptance server_storage_036_readers server_rates_015_controls
        server_storage_003_head_writers server_storage_035_suite_old_store
        server_acct_012_reader_controls server_access_001a_storage server_api_882_step
        server_overlay_484_upgrade server_scene_drafts_1262_upgrade server_rates_009_plan_store
        server_api_006_policy_old_store server_twitch_001_sqlite_store_old_store
        server_rates_016_codec server_rates_016_rules007_control server_api_009a_4a
        server_api_009a_restore_old_store server_api_009a_old_program server_access_001b_old_list)
    if(TARGET ${target})
        target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/server/src/sqlite_successor_entries.cpp")
        target_compile_definitions(${target} PRIVATE SUBATHON_SUCCESSOR_FIXTURE_CATALOG
            SUBATHON_SUCCESSOR_OLD_LIST)
        target_include_directories(${target} BEFORE PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
    endif()
endforeach()
