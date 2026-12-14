add_executable(twitch_eventsub_tests twitch_eventsub_tests.cpp)
subathon_target_options(twitch_eventsub_tests)
target_link_libraries(twitch_eventsub_tests PRIVATE subathon_twitch_eventsub)

# One plain run per row of EXAMPLES.md (ADR-0014).
foreach(row IN ITEMS e1-new-subscription e2-gift-recipient e3-gift-bundle e4-anonymous-gift
        e5-resub e6-cheer e7-anonymous-cheer e8-no-gift-double-count e9-duplicate-delivery
        e10-same-id-other-content e11-no-correlation e12-no-cash e13-unknown-tier-kept
        e14-documented-limits e15-same-id-other-months x1-malformed x2-not-notification
        x3-unsupported-type x4-unsupported-version x5-envelope-mismatch x6-missing-identity
        x7-wrong-broadcaster x8-missing-field x9-invalid-count x10-bad-normalized)
    add_test(NAME twitch-eventsub.${row} COMMAND twitch_eventsub_tests ${row})
    set_tests_properties(twitch-eventsub.${row} PROPERTIES LABELS "twitch-002;acceptance")
endforeach()
