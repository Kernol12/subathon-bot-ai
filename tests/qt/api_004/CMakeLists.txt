# SPDX-License-Identifier: GPL-3.0-or-later
# API-004 (#284) pure rows N01-N23 and S01-S03 (EXAMPLES.md): the negotiation processor and
# the overlay page server. They link the pure library only; no SDK, no host. Each executable
# is one complete Qt runner; CI checks its -functions list against the row count.
if(NOT TARGET subathon_api_negotiation)
    message(FATAL_ERROR "The api-004 suite requires the subathon_api_negotiation library")
endif()
subathon_add_qt_suite(server_api_004_negotiation
    NAME api-004-negotiation
    SOURCES negotiation_tests.cpp
    LIBRARIES subathon_api_negotiation
    LABELS "api-004;acceptance;qt;server" TIMEOUT 60)
subathon_add_qt_suite(server_api_004_overlay
    NAME api-004-overlay
    SOURCES overlay_assets_tests.cpp
    LIBRARIES subathon_api_negotiation
    LABELS "api-004;acceptance;qt;server" TIMEOUT 60)
