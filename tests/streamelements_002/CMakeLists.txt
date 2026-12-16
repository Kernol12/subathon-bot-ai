# STREAMELEMENTS-002 (#371) stage 1. payment_stub.cpp is the test-only inert
# definition for the intended red run; the implementation stage removes it.
add_executable(payment_contract_tests payment_contract_tests.cpp payment_stub.cpp)
subathon_target_options(payment_contract_tests)
target_link_libraries(payment_contract_tests PRIVATE subathon_streamelements_astro subathon_contribution)

foreach(row IN ITEMS authoritative-confirmed redelivery-same-key provider-label-excluded
        room-scoped-key equal-facts-distinct-payments cross-provider-origin
        transaction-conflict-diagnostic moderation-rejected-confirmed moderation-allowed-unknown
        unknown-accept-labelled unknown-evidence-review unknown-record-only mirror-record-only
        unselected-review unselected-evidence-review missing-reference exact-money-lexeme)
    add_test(NAME streamelements_payment.${row} COMMAND payment_contract_tests ${row})
    set_tests_properties(streamelements_payment.${row} PROPERTIES LABELS "streamelements-002;acceptance")
endforeach()

# Revision 2 rows (advisor 371.6): settlement admission and C002SE-1.
foreach(row IN ITEMS settle-completed-accept settle-completed-review settle-completed-record
        settle-unknown-accept settle-absent-status-accept settle-refused settle-empty-ref
        settle-moderation-rejected varied-policy-ref-currency)
    add_test(NAME streamelements_payment.${row} COMMAND payment_contract_tests ${row})
    set_tests_properties(streamelements_payment.${row} PROPERTIES LABELS "streamelements-002;acceptance")
endforeach()
