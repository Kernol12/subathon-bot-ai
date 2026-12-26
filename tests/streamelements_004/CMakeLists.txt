# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(streamelements_astro_session_tests astro_session_tests.cpp)
subathon_target_options(streamelements_astro_session_tests)
target_link_libraries(streamelements_astro_session_tests PRIVATE
    subathon_streamelements_astro_session subathon_connector_lifecycle)

# One plain run per core row of EXAMPLES.md (ADR-0014); E32 is the qt suite in
# tests/qt/streamelements_004.
foreach(row IN ITEMS e1-report-no-credential e2-report-before-start e3-empty-room-ignored
        e4-start-opens e5-welcome-subscribes e6-ack-connects e7-wrong-nonce e8-tip-delivers
        e9-tip-before-ack e10-ack-loss-gap e11-recovery-closes-gap e12-backoff-doubles
        e13-draining-502 e14-retry-after-longer e15-welcome-deadline e16-ack-deadline
        e17-rate-limit-retries e18-auth-deadline-retries e19-unauthorized-idle
        e20-binding-failure-idle e21-reconnect-opens e22-handoff e23-retired-delivery
        e24-handoff-rejected e25-handoff-lost e26-unreadable-text e27-binary-ignored e28-stop
        e29-restart-gap e30-utc-unknown e31-gap-cap e33-subscribe-frame
        e34-control-not-delivered e35-unmapped-error-idle e36-connect-url
        e37-retry-after-forms e38-pong-duty e39-our-ping e40-no-secret-in-state
        e41-missing-tip-identity-gap e42-missing-transaction-gap e43-invalid-amount-gap
        e44-invalid-currency-gap e45-interruption-count-gap e46-internal-backoff
        e47-refusal-words e48-ignored-errors e49-refusal-lifetime
        e50-channel-mismatch e51-mismatch-lifetime e52-mismatch-ignored)
    add_test(NAME streamelements-astro-session.${row} COMMAND streamelements_astro_session_tests ${row})
    set_tests_properties(streamelements-astro-session.${row} PROPERTIES
        LABELS "streamelements-004;acceptance")
endforeach()
