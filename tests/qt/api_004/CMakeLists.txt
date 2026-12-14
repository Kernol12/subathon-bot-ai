# SPDX-License-Identifier: GPL-3.0-or-later
# API-004 (#284) pure rows N01-N23 and S01-S03 (EXAMPLES.md): the negotiation processor and
# the overlay page server. They link the pure library only; no SDK, no host. One ctest
# entry per row, so the CI count equals the row count.
if(NOT TARGET subathon_api_negotiation)
    message(FATAL_ERROR "The api-004 suite requires the subathon_api_negotiation library")
endif()
add_executable(server_api_004_negotiation negotiation_tests.cpp)
add_executable(server_api_004_overlay overlay_assets_tests.cpp)
set(server_api_004_negotiation_rows
    N01_empty_registry_selects_api_v1 N02_enabled_capability_advertised N03_registry_order
    N04_unknown_and_other_versions_skipped N05_reference_only_is_incompatible
    N06_version_before_capability N07_disabled_api_v1_is_incompatible
    N08_unregistered_required_capability N09_registered_not_enabled_capability
    N10_enabled_required_capability N11_unregistered_enabled_entry_refused
    N12_duplicate_enabled_entry_refused N13_duplicate_key_is_invalid_json N14_closed_schema
    N15_first_excess_is_resource_limit N16_invalid_utf8_is_invalid_encoding N17_public_marker
    N18_public_origin N19_correlation_echo N20_uppercase_correlation_refused N21_representation
    N22_incidental_credential_ignored N23_body_scan_before_origin)
set(server_api_004_overlay_rows
    S01_timer_page S02_progress_page S03_page_not_built_is_unavailable)
foreach(target IN ITEMS server_api_004_negotiation server_api_004_overlay)
    set_target_properties(${target} PROPERTIES AUTOMOC ON)
    target_link_libraries(${target} PRIVATE subathon_api_negotiation Qt6::Test)
    subathon_target_options(${target})
    foreach(row IN LISTS ${target}_rows)
        string(REGEX MATCH "^[A-Z][0-9]+" id "${row}")
        add_test(NAME "api-004.${id}" COMMAND ${target} "${row}")
        set_tests_properties("api-004.${id}" PROPERTIES
            LABELS "api-004;acceptance;qt;server" TIMEOUT 60)
    endforeach()
endforeach()
