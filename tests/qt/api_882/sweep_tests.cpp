// SPDX-License-Identifier: GPL-3.0-or-later
// API-882 (#882) refusal sweep (brief "Refusal sweep"): every ManagedKind x IntakeAdmission cell
// on admit_managed and recovery::admit (§2, K2); HoldReason with both values and the empty case
// (H9, through Inspect); every H4, H6 and H7 refusal on each writer entry point of the order
// file's lists A-C. Each case is one call with one invalid input, followed by a read-back of
// zero change in the five counted tables (fixture.hpp Counts).
#include "fixture.hpp"

using namespace api_882;

namespace {
// The writer entry points of lists A (live Item, AmountOverflow, history page Item,
// run_phase(receipt)), B (admit_managed, recovery::admit) and C (stage and preflight).
enum Route { r_live, r_amount, r_history, r_phase, r_managed, r_recovery, r_stage, r_preflight };
// The refusals: H4 steps 1, 2, 3 and 5; H6 key and identity probes; H7 stream and
// installation caps.
enum Refusal {
    raw_limit,
    grammar,
    no_overflow,
    received,
    key_owned,
    identity_held,
    stream_cap,
    installation_cap
};
enum Out { conflict, invalid_input, limit_exceeded, quarantine_full, admitted, other };

Out out(S s) {
    switch (s) {
    case S::conflict:
        return conflict;
    case S::invalid_input:
        return invalid_input;
    case S::limit_exceeded:
        return limit_exceeded;
    case S::quarantine_full:
        return quarantine_full;
    default:
        return other;
    }
}
Out out(MS s) { return s == MS::conflict ? conflict : s == MS::committed ? admitted : other; }
Out out(QS s) { return s == QS::conflict ? conflict : other; }

// The state each refusal needs: O1's hold at K (in the storage namespace for B's identity
// probe), A's receipt, or seeded reason-1 rows up to a cap.
void given(Holds &f, Refusal refusal, Route route) {
    if (refusal == key_owned || refusal == identity_held) {
        const auto g = refusal == identity_held && (route == r_managed || route == r_recovery)
                           ? storage_overflow("K", "G")
                           : overflow("K", "G", T);
        require(f.send(g).hold == Hold{HR::numeric_overflow}, "Given O1: G is held under K");
    } else if (refusal == received) {
        require(f.send(support("kA", "A")).status == S::committed, "Given: A is received");
    } else if (refusal == stream_cap) {
        seed_overflows(f, source.scope, 256, "Given: 256 rows in the stream");
    } else if (refusal == installation_cap) {
        for (const auto *stream : {"s0", "s1", "s2", "s3"})
            seed_overflows(f, copy_source(f, stream), 256, "Given: 1024 rows in the installation");
    }
}

// The one invalid input of a case: key, identity and amount by refusal.
Out call(Holds &f, Refusal refusal, Route route) {
    const QByteArray key = refusal == key_owned ? "K" : "J";
    const QByteArray id = refusal == identity_held ? "G" : refusal == received ? "A" : "N";
    const QByteArray value = refusal == raw_limit                            ? one_zeros(262144)
                             : refusal == grammar                            ? malformed600()
                             : refusal == no_overflow                        ? QByteArray("4.2")
                             : refusal == key_owned && route != r_amount     ? QByteArray("12.34")
                             : refusal == identity_held && route != r_amount ? QByteArray("4.2")
                                                                             : T;
    const auto input = support(key, id, {}, value);
    switch (route) {
    case r_live:
        return out(f.send(input).status);
    case r_amount:
        return out(f.send(overflow(key, id, value, {})).status);
    case r_history: {
        auto request = f.catch_up_page();
        request.items = {input};
        return out(f.send(request).status);
    }
    case r_phase: {
        const auto done = f.phase(key, P::receipt, input, {}, {}, f.selection());
        return done.result ? out(done.result->status) : other;
    }
    case r_managed:
    case r_recovery: {
        const auto a = managed(f, key, id, Adm::creation_eligible_verified_support, Kind::support);
        return out(admit(f, a, route == r_managed ? Entry::managed : Entry::recovery).first.status);
    }
    case r_stage:
    case r_preflight:
        return out(quarantine(f, unidentified(f, key), route == r_preflight));
    }
    return other;
}
} // namespace

class Api882SweepTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // K2 (§2): readback_only, confirmation_only with support and creation_eligible with
    // confirmation are conflict with no write; the other four cells admit and, without a
    // reference, register nothing (H3).
    void k2_kind_admission_cells_data() {
        QTest::addColumn<int>("entry");
        QTest::addColumn<int>("kind");
        QTest::addColumn<int>("admission");
        QTest::addColumn<bool>("refused");
        const char *entries[] = {"admit_managed", "recovery_admit"};
        const char *kinds[] = {"support", "confirmation", "readback_only"};
        const char *admissions[] = {"creation_eligible", "audit_only", "confirmation_only"};
        for (int e = 0; e < 2; ++e)
            for (int k = 0; k < 3; ++k)
                for (int a = 0; a < 3; ++a) {
                    const bool refused = k == Kind::readback_only ||
                                         (k == Kind::support && a == int(Adm::confirmation_only)) ||
                                         (k == Kind::confirmation &&
                                          a == int(Adm::creation_eligible_verified_support));
                    QTest::addRow("%s/%s/%s", entries[e], kinds[k], admissions[a])
                        << e << k << a << refused;
                }
    }
    void k2_kind_admission_cells() {
        QFETCH(int, entry);
        QFETCH(int, kind);
        QFETCH(int, admission);
        QFETCH(bool, refused);
        check([&] {
            Holds f;
            const auto a = managed(f, "kK", "K2", static_cast<Adm>(admission),
                                   Kind{static_cast<Kind::Value>(kind)});
            const auto before = f.counts();
            const auto result = admit(f, a, entry == 0 ? Entry::managed : Entry::recovery).first;
            if (refused) {
                require(result.status == MS::conflict, "K2: the cell is refused as conflict");
                require(f.counts() == before, "K2: no write");
            } else {
                require(result.status == MS::committed, "K2: the cell admits");
                require(f.keys() == SqlRows{} && f.holds() == SqlRows{},
                        "K2: no reference, no registry or hold row");
            }
        });
    }

    // H9: Inspect reports hold o at a reason-1 key, hold r for a reason-0 receipt, and no hold
    // otherwise; Inspect writes nothing.
    void hold_reason_values_data() {
        QTest::addColumn<QByteArray>("key");
        QTest::addColumn<int>("reason"); // -1: no hold
        QTest::newRow("numeric_overflow") << QByteArray("K") << int(HR::numeric_overflow);
        QTest::newRow("repeated_payment_reference")
            << QByteArray("kB") << int(HR::repeated_payment_reference);
        QTest::newRow("empty") << QByteArray("kA") << -1;
    }
    void hold_reason_values() {
        QFETCH(QByteArray, key);
        QFETCH(int, reason);
        check([&] {
            Holds f;
            require(!f.send(support("kA", "A", pay("tx-1"))).hold, "Given R1: A is not held");
            require(f.send(support("kB", "B", pay("tx-1"))).hold ==
                        Hold{HR::repeated_payment_reference},
                    "Given R2: B is held");
            require(f.send(overflow("K", "G", T)).hold == Hold{HR::numeric_overflow},
                    "Given O1: G is held");
            const auto before = f.counts();
            const auto expected = reason < 0 ? Hold{} : Hold{static_cast<HR>(reason)};
            require(f.inspect(key).hold == expected, "H9: Inspect reports the key's hold");
            require(f.counts() == before, "H9: Inspect writes nothing");
        });
    }

    // H4, H6 and H7 on every entry point they reach (order lists A-C).
    void refusals_data() {
        QTest::addColumn<int>("route");
        QTest::addColumn<int>("refusal");
        QTest::addColumn<int>("expected");
        const auto row = [](const char *name, Route route, Refusal refusal, Out expected) {
            QTest::newRow(name) << int(route) << int(refusal) << int(expected);
        };
        row("H4.1/live", r_live, raw_limit, limit_exceeded);
        row("H4.1/amount", r_amount, raw_limit, limit_exceeded);
        row("H4.1/history", r_history, raw_limit, limit_exceeded);
        row("H4.1/phase", r_phase, raw_limit, limit_exceeded);
        row("H4.2/live", r_live, grammar, invalid_input);
        row("H4.2/amount", r_amount, grammar, invalid_input);
        row("H4.2/history", r_history, grammar, invalid_input);
        row("H4.2/phase", r_phase, grammar, invalid_input);
        row("H4.3/amount", r_amount, no_overflow, invalid_input);
        row("H4.5/amount", r_amount, received, conflict);
        row("H6.key/live", r_live, key_owned, conflict);
        row("H6.key/amount", r_amount, key_owned, conflict);
        row("H6.key/history", r_history, key_owned, conflict);
        row("H6.key/phase", r_phase, key_owned, conflict);
        row("H6.key/admit_managed", r_managed, key_owned, conflict);
        row("H6.key/recovery_admit", r_recovery, key_owned, conflict);
        row("H6.key/stage_quarantine", r_stage, key_owned, conflict);
        row("H6.key/preflight_quarantine", r_preflight, key_owned, conflict);
        row("H6.identity/live", r_live, identity_held, conflict);
        row("H6.identity/amount", r_amount, identity_held, conflict);
        row("H6.identity/history", r_history, identity_held, conflict);
        row("H6.identity/phase", r_phase, identity_held, conflict);
        row("H6.identity/admit_managed", r_managed, identity_held, conflict);
        row("H6.identity/recovery_admit", r_recovery, identity_held, conflict);
        row("H7.stream/live", r_live, stream_cap, quarantine_full);
        row("H7.stream/amount", r_amount, stream_cap, quarantine_full);
        row("H7.stream/history", r_history, stream_cap, quarantine_full);
        row("H7.stream/phase", r_phase, stream_cap, quarantine_full);
        row("H7.installation/live", r_live, installation_cap, quarantine_full);
        row("H7.installation/amount", r_amount, installation_cap, quarantine_full);
        row("H7.installation/history", r_history, installation_cap, quarantine_full);
        row("H7.installation/phase", r_phase, installation_cap, quarantine_full);
    }
    void refusals() {
        QFETCH(int, route);
        QFETCH(int, refusal);
        QFETCH(int, expected);
        check([&] {
            const auto r = static_cast<Route>(route);
            const auto c = static_cast<Refusal>(refusal);
            Holds f(M::review, r != r_history);
            if (r == r_history)
                (void)open_catch_up(f);
            given(f, c, r);
            const auto before = f.counts();
            require(call(f, c, r) == static_cast<Out>(expected), "The refusal's own status");
            require(f.counts() == before, "The refusal writes nothing");
        });
    }
};

QTEST_GUILESS_MAIN(Api882SweepTests)
#include "sweep_tests.moc"
