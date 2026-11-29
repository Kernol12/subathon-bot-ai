// RULES-007 tests PR 2 draft (776.49). Scratch only: not committed in PR 1.
// Bodies moved out of tests/qt/rules_007/chain_state_tests.cpp at fix round V776T-1..9.
// Needs: #include "../../../server/src/sqlite_receipt_read.hpp" (C21b), and the seam
// Corruption::foreign_digest ("C36: binds the anchor's next child receipt digest to another
// tuple"), removed from rule_chain_state_access.hpp in PR 1 because nothing else uses it.
//
// PR 2 also holds: C21 reference_intake.cpp:280 and streamelements_astro.hpp:44 cases; C15's
// R3-R7 controls and vN placement after #943's contract merges; C36 with V776T-6.
//
// Advisor readings for C36 (V776T-6):
// - 776.50: C36's digest input is each tuple field as u32 big-endian length plus bytes, in the
//   order (namespace, root_ref, event_ref or unit_ref), as contribution_review_wire.hpp
//   Encode::b (776.50).
// - 776.51: C36's 4,096-byte child ref is the caller-supplied unit or occurrence ref; the
//   RULES-007-chosen child event ref is asserted <=4,096 bytes (776.51).
// V776T-6 also asks: assert the reserved namespace and the installation account, derive the
// digest independently, keep the reader round trip and the typed conflict.

    // C21 per §3.3 (a), one case per write path; reference_intake.cpp:280 and
    // streamelements_astro.hpp:44 are proposed for the second tests PR (round 1 report).
    void c21aReceiptIntakeRefusesReservedOrigin() {
        Scenario s;
        CHAIN_OK(s.vn());
        std::optional<SqliteReceiptInputError> refused;
        (void)qt_test_support::run_work(
            *s.writer,
            [&](SqliteWorkContext ctx) {
                SqliteReceiptRepository repository(ctx);
                try {
                    (void)ReceiptIntake(repository)
                        .ingest(Scenario::receipt("X", "subathon.internal"));
                } catch (const SqliteReceiptInputFailure &failure) {
                    refused = failure.error();
                }
                return QVariant(1);
            },
            10000);
        QVERIFY(refused == SqliteReceiptInputError::invalid_identity);
        QCOMPARE(s.scalar("SELECT count(*) FROM subathon_receipts WHERE opaque_id=?",
                          {QByteArray("id-X")}),
                 0);
    }
    void c21bManagedReceiptWriteRefusesReservedOrigin() {
        Scenario s;
        CHAIN_OK(s.vn());
        // 776.48: rejecting the reserved provider here is new behaviour that reuses the shipped
        // throw type. write_managed_receipt reaches owner.find_original
        // (sqlite_receipts.cpp:818-820), whose validate_identity (:215-216) throws invalid_identity
        // (:121-126, :109).
        std::optional<SqliteReceiptInputError> refused;
        (void)qt_test_support::run_work(
            *s.writer,
            [&](SqliteWorkContext ctx) {
                const auto session = ctx.begin();
                try {
                    (void)write_managed_receipt(
                        session, Scenario::receipt("Y", "subathon.internal"),
                        [](const auto &, const auto *) { return true; },
                        [](const auto &, auto, auto, auto) { return true; });
                } catch (const SqliteReceiptInputFailure &failure) {
                    refused = failure.error();
                }
                return QVariant(1);
            },
            10000);
        QVERIFY(refused == SqliteReceiptInputError::invalid_identity);
        QCOMPARE(s.scalar("SELECT count(*) FROM subathon_receipts WHERE opaque_id=?",
                          {QByteArray("id-Y")}),
                 0);
    }

    void c36BoundedInternalReceiptIdentity() {
        Scenario s;
        CHAIN_OK(s.vn());
        const std::string root(4096, 'r');
        s.arrive(root, milestones({add("r", 1), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        const auto child = s.rows(root).events.at(1).receipt;
        const auto id =
            s.scalar("SELECT count(*) FROM subathon_receipts WHERE receipt_id=? AND "
                     "provider=CAST('subathon.internal' AS BLOB) AND length(opaque_id)=64 AND "
                     "CAST(opaque_id AS TEXT) GLOB '[0-9a-f]*' AND "
                     "NOT CAST(opaque_id AS TEXT) GLOB '*[^0-9a-f]*'",
                     {encode_receipt_uint64(child.value)});
        QCOMPARE(id, 1);
        std::optional<core::ReceiptId> found; // round trip through the receipt reader
        (void)qt_test_support::run_work(
            *s.writer,
            [&](SqliteWorkContext ctx) {
                const auto session = ctx.begin();
                const auto row = session.execute(
                    {"SELECT CAST(source_account AS TEXT),CAST(identifier_namespace AS TEXT),"
                     "CAST(opaque_id AS TEXT) FROM subathon_receipts WHERE receipt_id=?",
                     {encode_receipt_uint64(child.value)}});
                if (row.size() == 1) {
                    SqliteReceiptRepository readers(adopt_active_receipt_session, session);
                    const auto record = readers.begin()->find(
                        {{"subathon.internal", row.at(0).at(0).toString().toStdString()},
                         row.at(0).at(1).toString().toStdString(),
                         row.at(0).at(2).toString().toStdString()});
                    if (record)
                        found = record->id;
                }
                return QVariant(1);
            },
            10000);
        QVERIFY(found == child);
        CHAIN_OK(s.corrupt(root, s.rows(root).events.at(1).event.binding.event,
                           Corruption::foreign_digest));
        QVERIFY(s.step().outcome == TurnOutcome::conflict);
    }
