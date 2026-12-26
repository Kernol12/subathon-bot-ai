add_executable(twitch_eventsub_session_tests twitch_eventsub_session_tests.cpp)
subathon_target_options(twitch_eventsub_session_tests)
target_link_libraries(twitch_eventsub_session_tests PRIVATE subathon_twitch_eventsub_session)

# One plain run per row of EXAMPLES.md (ADR-0014).
foreach(row IN ITEMS e1-start e2-report-before-start e3-welcome-creates e4-all-four-enabled
        e5-notification-delivers e6-keepalive-expiry e7-keepalive-moves e8-backoff-doubles
        e9-recovery-closes-gap e10-reconnect-handoff e11-failed-handoff-keeps-old
        e12-reconnect-url-prefix e13-revocation e14-token-ended e15-other-generation
        e16-create-unauthorized e17-create-failed e18-create-no-token e19-restart-gap
        e20-utc-unknown e21-stop e22-unknown-type-contact e23-other-connection e24-closed-code
        e25-start-when-active e26-gap-cap e27-near-miss-type-no-deliver
        e28-late-keepalive x1-oversized-frame
        x2-not-strict-object x3-missing-message-type x4-keepalive-out-of-range
        x5-empty-session-id x6-notification-before-welcome x7-second-welcome
        x8-second-reconnect x9-reconnect-before-welcome x10-reconnect-before-enabled
        h1-create-request h2-classify-enabled
        h3-classify-failed-shapes h4-classify-unauthorized h5-classify-other-failures)
    add_test(NAME twitch-eventsub-session.${row} COMMAND twitch_eventsub_session_tests ${row})
    set_tests_properties(twitch-eventsub-session.${row} PROPERTIES LABELS "twitch-005;acceptance")
endforeach()
