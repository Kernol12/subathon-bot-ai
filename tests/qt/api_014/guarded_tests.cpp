// SPDX-License-Identifier: GPL-3.0-or-later
// API-014 (#603) tests stage T1: admission and guarded access (advisor 603.26). One row per
// T1 line of the stage's case table (build/evidence/603/t1-cut-*/case-table-t1.md); the F5,
// settlement and resource rows belong to later stages. Every expected value is derived from
// docs/contracts/guarded-enrollment-recovery-v1.md revision 3 (GE) and the shipped API-013
// contract it imports, never from the host. Admitted paths use the test-only simulated network
// input, console adapter and P15 producer: evidence level "simulated" (GE G2, G3, P15, Z2).
// Where GE names no refusal token (603.26 point 3, residual R603T1-1), a row checks only that
// the call refuses, before any producer or storage access, with no side effect.
#include "fixture.hpp"

using namespace api014;
namespace {
// A port call's refusal, kept apart from NotImplemented (missing behaviour).
struct Outcome {
    bool unimplemented = false;
    std::optional<AuthFailure> refusal;
};
template <class T> Outcome outcome(const auth::AuthResult<T> &r) {
    if (std::holds_alternative<host::NotImplemented>(r))
        return {true, {}};
    if (const auto *f = std::get_if<AuthFailure>(&r))
        return {false, *f};
    return {};
}
template <class T> T value(auth::AuthResult<T> r, const char *where) {
    return ok(std::move(r), where);
}
// A format-valid, plainly fake encoded verifier (storage checks its shape only).
const std::string fake_verifier = "$argon2id$v=19$m=65536,t=2,p=1$AAAAAAAAAAAAAAAAAAAAAA$"
                                  "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
const StoredAccountFacts account_a{{"I", "A", "F", true}, "K"};
const StoredAccountFacts account_b{{"I", "B", "F", true}, "K"};
StoredAccountFacts unkeyed() {
    auto a = unkeyed_account();
    return a;
}
StoredLocalCredential unkeyed_next() { return {"", {"", "L1", fake_verifier}}; }
// Calls port `letter` once with inputs that are valid apart from the allowlist (ER32 rows).
Outcome call_port(auth::EnrollmentExecution &e, char letter) {
    switch (letter) {
    case 'a':
        return outcome(e.read_bound_account());
    case 'c':
        return outcome(e.read_bound_local_credential());
    case 'I':
        return outcome(e.insert_bound_account(unkeyed()));
    case 'A':
        return outcome(e.replace_bound_account(account_a, account_a));
    case 'C':
        return outcome(e.replace_bound_local_credential(std::nullopt, unkeyed_next(), unkeyed()));
    case 'd':
        return outcome(e.read_original_binding());
    case 'D':
        return outcome(e.compare_exchange_original_binding(std::nullopt, {}));
    case 'e':
        return outcome(e.read_enrollment_control());
    case 'E':
        return outcome(e.compare_exchange_enrollment_control({}, {}));
    case 'p':
        return outcome(e.read_bound_access());
    case 'P':
        return outcome(e.install_enrollment_access({}, {}));
    case 'r':
        return outcome(e.read_recovery_control());
    case 'R':
        return outcome(e.compare_exchange_recovery_control({}, {}));
    case 'L':
        return outcome(e.append_security_audit({}));
    }
    throw AssertionFailure("Unknown port letter");
}
// The storage calls of P1-P5 (F5's read_installation is the host's own, not a port call).
unsigned port_storage(const GuardedRig &r) {
    unsigned n = 0;
    for (const auto *op : {"read_account", "read_local_credential", "insert_account",
                           "replace_account", "replace_local_credential"})
        n += r.storage_calls(op);
    return n;
}
void refused_before_access(const Outcome &o, const GuardedRig &r, const char *where) {
    if (o.unimplemented)
        throw AssertionFailure(std::string("UNIMPLEMENTED API-014 guarded host: ") + where);
    require(o.refusal.has_value() && r.producers->total() == 0 && port_storage(r) == 0 &&
                r.directory->calls == 0,
            where);
}
// A row whose first guarded call is not implemented fails at the marker, not on its oracle.
void implemented(const Outcome &o, const char *where) {
    if (o.unimplemented)
        throw AssertionFailure(std::string("UNIMPLEMENTED API-014 guarded host: ") + where);
}
std::optional<host::OwnedReply> envelope() { return reply("env"); }
Body noop() {
    return [](auto &, auto) { return envelope(); };
}
// The original's bound target (G5) under the fixture's distinct role values (R603T1R-5): M3 the
// account P12's fake names (A), M7/M8 the selection target (T), M9 the current account, which
// is the actor (B). The actor is B wherever a purpose has one.
std::string bound_target(const Purpose &p) { return p.m == 3 ? "A" : p.m == 9 ? "B" : "T"; }
// The M1/M2 purposes by data tag.
const Purpose &enrollment(const QString &tag) {
    return purpose(tag == "m1" ? "initial_owner" : "invitation_registration");
}
// Every purpose with a stated admission route (OQ-4 leaves revoke_console_reset out).
std::vector<const Purpose *> admitted_purposes() {
    std::vector<const Purpose *> out;
    for (const auto &p : purposes)
        if (p.id != GuardedPurpose::revoke_console_reset)
            out.push_back(&p);
    return out;
}
bool legal(const Purpose &p, GuardedStage s, char letter) {
    const auto reads = p.reads.find(letter) != std::string_view::npos;
    return s == p.select ? reads : reads || p.writes.find(letter) != std::string_view::npos;
}
} // namespace

class Api014Tests : public QObject {
    Q_OBJECT
  private slots:
    // A01 (G2 interim, rebase R4): production network admission answers unavailable and
    // reserves nothing, for every purpose with a stated route; P15 is not called.
    // revoke_console_reset is blocked on owner item BY (603.26 point 4).
    void A01_production_admission_data() {
        QTest::addColumn<QString>("name");
        for (const auto *p : admitted_purposes())
            QTest::newRow(p->name) << QString(p->name);
    }
    void A01_production_admission() {
        QFETCH(QString, name);
        scenario([name] {
            GuardedRig r;
            r.simulated_input = false;
            r.start_guarded();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            refused(r.begin_guarded(p, purpose(name.toStdString()).id), AuthFailure::unavailable,
                    "Production admission is unavailable");
            r.nothing_reserved(before, "Production admission reserves nothing");
            require(r.keys->calls == 0, "No P15 call");
        });
    }
    // A02 (G1): a value outside the compiled purposes refuses before reservation (OQ-3).
    void A02_purpose_value_data() {
        QTest::addColumn<int>("v");
        QTest::newRow("13") << 13;
        QTest::newRow("255") << 255;
    }
    void A02_purpose_value() {
        QFETCH(int, v);
        scenario([v] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            const auto o = outcome(r.begin_guarded(p, static_cast<GuardedPurpose>(v)));
            require(!o.unimplemented && o.refusal.has_value(), "Unknown purpose refuses");
            r.nothing_reserved(before, "Unknown purpose reserves nothing");
            require(r.keys->calls == 0, "No P15 call");
        });
    }
    // A03 (P15, ER41 first case): every non-candidate P15 answer ends admission unavailable;
    // no original, stage, permit or reservation exists.
    void A03_p15_non_candidate_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("answer");
        for (const char *m : {"m1", "m2"})
            for (const char *a : {"unbound", "production", "missing", "invalid_data",
                                  "read_unavailable", "resource_limit"})
                QTest::newRow(qPrintable(QString("%1_%2").arg(m, a))) << QString(m) << QString(a);
    }
    void A03_p15_non_candidate() {
        QFETCH(QString, mode);
        QFETCH(QString, answer);
        scenario([mode, answer] {
            GuardedRig r;
            using Answer = auth::AuthResult<auth::PortRead<auth::CandidateAccountKey>>;
            if (answer == "unbound")
                r.bind_keys = false;
            else if (answer == "production")
                r.keys->answer = Answer{AuthFailure::unavailable};
            else {
                const auto f = answer == "missing"          ? RF::missing
                               : answer == "invalid_data"   ? RF::invalid_data
                               : answer == "resource_limit" ? RF::resource_limit
                                                            : RF::unavailable;
                r.keys->answer = Answer{auth::PortRead<auth::CandidateAccountKey>{f}};
            }
            r.start_guarded();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            refused(r.begin_guarded(p, enrollment(mode).id), AuthFailure::unavailable,
                    "Non-candidate P15 answer: admission unavailable");
            r.nothing_reserved(before, "No original, stage or permit");
            require(r.keys->calls == (answer == "unbound" ? 0u : 1u), "P15 called at most once");
            require(r.accounts() == seeded_accounts, "Nothing reserved in storage");
        });
    }
    // A04 (P15, G5): M1/M2 admission calls P15 once and binds its candidate; neither stage
    // calls it again, and P3's host adapter inserts exactly that key.
    void A04_p15_bound_once_data() {
        QTest::addColumn<QString>("mode");
        QTest::newRow("m1") << "m1";
        QTest::newRow("m2") << "m2";
    }
    void A04_p15_bound_once() {
        QFETCH(QString, mode);
        scenario([mode] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = enrollment(mode);
            auto q = r.admit(p, m);
            require(r.keys->calls == 1, "One P15 call at admission");
            require(GuardedAccess::bound_candidate(q) == std::optional<std::string>("N"),
                    "The original binds N");
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            std::optional<auth::AuthResult<LW>> insert;
            committed(r.run(
                          q, m.final,
                          [&](auth::EnrollmentExecution &e, auto) {
                              insert = e.insert_bound_account(unkeyed());
                              return envelope();
                          },
                          "Final"),
                      "Final commits");
            require(r.keys->calls == 1, "P15 never called again within the original");
            require(insert && std::holds_alternative<LW>(*insert) &&
                        std::get<LW>(*insert) == LW::staged,
                    "P3 staged");
            require(r.accounts() == SqlRows{row("49", "41", "4B"), row("49", "4E", "4B31")},
                    "Account N inserted under installation I");
        });
    }
    // A05 (ER41 second case, F1): an ended original leaves n unreserved; a fresh original calls
    // P15 again and binds only the candidate it yields.
    void A05_p15_fresh_original() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q1 = r.admit(p, m);
            require(GuardedAccess::bound_candidate(q1) == std::optional<std::string>("N"),
                    "First original binds N");
            q1.cancel();
            r.wait([&] { return !r.inspect_auth().permit_held; }, "First original drained");
            auto q2 = r.admit(p, m);
            require(r.keys->calls == 2, "The fresh original calls P15 again");
            require(GuardedAccess::bound_candidate(q2) == std::optional<std::string>("N2"),
                    "It binds only its own candidate");
            require(r.accounts() == seeded_accounts, "N was never reserved in storage");
        });
    }
    // A06 (ER41 third case, P15 "after the other admission checks"): busy or resource-limit
    // refusal comes first and P15 is not called.
    void A06_p15_refusal_first_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("busy") << "busy";
        QTest::newRow("resource_limit") << "resource_limit";
    }
    void A06_p15_refusal_first() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r([kind](host::Options &o) {
                if (kind == "resource_limit")
                    o.auth.requests = 1;
            });
            r.start_guarded();
            auto p = r.peer();
            auto login = r.AuthRig::admit(p, kind != "busy"); // busy: its job holds the permit
            refused(r.begin_guarded(p, GuardedPurpose::initial_owner),
                    kind == "busy" ? AuthFailure::busy : AuthFailure::resource_limit,
                    "Admission refusal comes first");
            require(r.keys->calls == 0, "P15 not called");
        });
    }
    // A07 (P15 "no other purpose calls it"; C603R3C-1): admission of every other admitted
    // purpose makes zero P15 calls.
    void A07_p15_not_called_data() {
        QTest::addColumn<QString>("name");
        for (const auto *p : admitted_purposes())
            if (p->m > 2)
                QTest::newRow(p->name) << QString(p->name);
    }
    void A07_p15_not_called() {
        QFETCH(QString, name);
        scenario([name] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            auto q = r.admit(p, purpose(name.toStdString()));
            require(q.status().state == auth::RequestState::live, "Original admitted");
            require(r.keys->calls == 0, "Zero P15 calls");
        });
    }
    // A08 (ER34, G4): a console issue_setup original takes one request slot, one stage record
    // and the permit, and no association.
    void A08_console_association() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            // ER34 sets 3 ordinary associations; this draft keeps the host's own count and checks
            // it is unchanged (notes.md: reproducing three held ordinary requests is open).
            const auto before = r.instance->inspect();
            require(r.inspect_auth().requests == 0, "No auth request is live");
            const auto requests = 0u;
            auto q = ok(r.begin_console(GuardedPurpose::issue_setup), "Console original");
            require(r.inspect_auth().requests == requests + 1 && r.inspect_auth().permit_held,
                    "One request slot and the permit");
            r.guarded->body = [&](auto &, auto) {
                require(r.inspect_auth().stage_records == 1, "One stage record");
                return envelope();
            };
            (void)ok(q.try_guarded_stage(GuardedStage::select_issue, payload("s")), "Stage");
            r.wait_guarded([&] { return r.guarded->settled.size() == 1; }, "Stage settles");
            require(r.instance->inspect().associations == before.associations,
                    "No association taken");
        });
    }
    // A09 (ER34 setup, R603T1R-7): ordinary requests hold 3 associations and no auth request is
    // live; the console original takes one request slot and the permit and no association.
    void A09_er34_held_associations() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            std::vector<host::PeerLease> peers;
            for (int n = 0; n != 3; ++n) {
                peers.push_back(r.peer());
                success(r.submit(peers.back(), std::string(1, char('a' + n))), "Ordinary request");
            }
            require(r.instance->inspect().associations == 3 && r.inspect_auth().requests == 0,
                    "Ordinary requests hold 3 associations; no auth request is live");
            auto q = ok(r.begin_console(GuardedPurpose::issue_setup), "Console original");
            require(r.inspect_auth().requests == 1 && r.inspect_auth().permit_held,
                    "One request slot and the permit");
            require(r.instance->inspect().associations == 3, "Associations stay 3");
        });
    }
    // R01 (P15 "console admission only issues", G3, G4/ER26, G6 l.149): each route admits only
    // its own purposes. Network admission of a console purpose and console admission of a
    // network purpose refuse (R603T1-1: no value), reserve nothing and call no P15.
    void R01_route_purpose_data() {
        QTest::addColumn<QString>("route");
        QTest::addColumn<QString>("name");
        for (const auto *p : admitted_purposes()) {
            const QString route = p->route == Route::console ? "network" : "console";
            QTest::newRow(qPrintable(route + "_" + p->name)) << route << QString(p->name);
        }
    }
    void R01_route_purpose() {
        QFETCH(QString, route);
        QFETCH(QString, name);
        scenario([route, name] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            const auto id = purpose(name.toStdString()).id;
            const auto o =
                outcome(route == "network" ? r.begin_guarded(p, id) : r.begin_console(id));
            implemented(o, "Wrong-route admission");
            require(o.refusal.has_value(), "The wrong route refuses");
            r.nothing_reserved(before, "Nothing reserved");
            require(r.keys->calls == 0, "No P15 call");
        });
    }

    // S01 (G6, M10): a stage outside the purpose's select/final pair refuses before any
    // reservation or body (OQ-3).
    void S01_stage_outside_pair_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("stage");
        for (const auto *p : admitted_purposes())
            for (const auto &[n, s] : stages)
                if (s != p->select && s != p->final)
                    QTest::newRow(qPrintable(QString("%1_%2").arg(p->name, n)))
                        << QString(p->name) << QString(n);
    }
    void S01_stage_outside_pair() {
        QFETCH(QString, name);
        QFETCH(QString, stage);
        scenario([name, stage] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            auto q = r.admit(p, purpose(name.toStdString()));
            const auto o =
                outcome(q.try_guarded_stage(api014::stage(stage.toStdString()), payload("s")));
            require(!o.unimplemented && o.refusal.has_value(), "Foreign stage refuses");
            require(r.inspect_auth().stage_records == 0 && r.guarded->bodies == 0,
                    "No record or body");
        });
    }
    // S02 (G6 "legal ordered stages"): the final stage before the selection refuses (OQ-3).
    void S02_final_before_select_data() {
        QTest::addColumn<QString>("name");
        for (const auto *p : admitted_purposes())
            QTest::newRow(p->name) << QString(p->name);
    }
    void S02_final_before_select() {
        QFETCH(QString, name);
        scenario([name] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose(name.toStdString());
            auto q = r.admit(p, m);
            const auto o = outcome(q.try_guarded_stage(m.final, payload("s")));
            require(!o.unimplemented && o.refusal.has_value(), "Final first refuses");
            require(r.inspect_auth().stage_records == 0 && r.guarded->bodies == 0,
                    "No record or body");
        });
    }
    // S03 (G6): a value outside the compiled stages refuses (OQ-3).
    void S03_stage_value_data() {
        QTest::addColumn<int>("v");
        QTest::newRow("8") << 8;
        QTest::newRow("255") << 255;
    }
    void S03_stage_value() {
        QFETCH(int, v);
        scenario([v] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            auto q = r.admit(p, purpose("issue_invitation"));
            const auto o = outcome(q.try_guarded_stage(static_cast<GuardedStage>(v), payload("s")));
            require(!o.unimplemented && o.refusal.has_value(), "Unknown stage refuses");
            require(r.guarded->bodies == 0, "No body");
        });
    }
    // S04 (G7): at most TWO accepted stages per original; a third refuses (OQ-3).
    void S04_third_stage() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("issue_invitation");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            committed(r.run(q, m.final, noop(), "Final"), "Final commits");
            const auto o = outcome(q.try_guarded_stage(m.final, payload("s")));
            require(!o.unimplemented && o.refusal.has_value(), "Third stage refuses");
            require(r.guarded->bodies == 2, "No third body");
        });
    }
    // S05/S06 (G6 "legal ordered stages", G7 "Only ONE writer stage is outstanding per
    // original"; R603T1R-3): one tag per G6 pair.
    void S05_select_twice_data() {
        QTest::addColumn<QString>("name");
        for (const char *n :
             {"initial_owner", "recovery_code_reset", "issue_invitation", "replace_recovery_codes"})
            QTest::newRow(n) << QString(n);
    }
    // S05: the selection posted again after it settled refuses; no second body.
    void S05_select_twice() {
        QFETCH(QString, name);
        scenario([name] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose(name.toStdString());
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            r.wait_guarded([&] { return r.inspect_auth().stage_records == 0; },
                           "Selection record released");
            const auto o = outcome(q.try_guarded_stage(m.select, payload("again")));
            require(!o.unimplemented && o.refusal.has_value(), "A second selection refuses");
            require(r.guarded->bodies == 1, "No second body");
        });
    }
    void S06_final_while_outstanding_data() { S05_select_twice_data(); }
    // S06: the final posted while the selection is still outstanding refuses; only the
    // selection's body runs.
    void S06_final_while_outstanding() {
        QFETCH(QString, name);
        scenario([name] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose(name.toStdString());
            auto q = r.admit(p, m);
            r.guarded->body = noop();
            (void)ok(q.try_guarded_stage(m.select, payload("s")), "Selection posted");
            const auto o = outcome(q.try_guarded_stage(m.final, payload("f")));
            require(!o.unimplemented && o.refusal.has_value(),
                    "A final while the selection is outstanding refuses");
            r.wait_guarded([&] { return r.guarded->settled.size() == 1; }, "Selection settles");
            require(r.guarded->bodies == 1, "No final body");
        });
    }

    // L01 (M1-M10, ER32): a port outside the purpose's allowlist for that stage refuses before
    // producer access or SQL (OQ-3); the original then ends (G7).
    void L01_allowlist_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("stage");
        QTest::addColumn<QString>("port");
        for (const auto *p : admitted_purposes())
            for (const char *s : {"select", "final"})
                for (const char l : letters)
                    if (!legal(*p, std::string_view(s) == "select" ? p->select : p->final, l))
                        QTest::newRow(qPrintable(QString("%1_%2_%3").arg(p->name, s).arg(QChar(l))))
                            << QString(p->name) << QString(s) << QString(QChar(l));
    }
    void L01_allowlist() {
        QFETCH(QString, name);
        QFETCH(QString, stage);
        QFETCH(QString, port);
        scenario([name, stage, port] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose(name.toStdString());
            const char l = port.toLatin1().at(0);
            const auto s = stage == "select" ? m.select : m.final;
            require(!legal(m, s, l), "Row names a port outside the allowlist");
            auto q = r.admit(p, m);
            if (stage == "final")
                committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            const auto before = r.producers->total();
            require(before == 0, "Empty selection made no producer call");
            Outcome o;
            not_committed(r.run(
                              q, s,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  o = call_port(e, l);
                                  return envelope();
                              },
                              "Stage with a foreign port"),
                          "Nothing commits");
            refused_before_access(o, r, "Foreign port refuses before access");
            require(q.status().state == auth::RequestState::ended, "The original ends (G7)");
        });
    }

    // K01-K05 (P3, P5, G9; obligations 4 and 5): M1/M2 key filling.
    void K02_p3_consumer_key_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("key");
        for (const char *m : {"m1", "m2"})
            for (const char *k : {"installation", "account"})
                QTest::newRow(qPrintable(QString("%1_%2").arg(m, k))) << QString(m) << QString(k);
    }
    // A non-empty consumer key, even the correct one, ends the original unavailable with no
    // storage call (P3).
    void K02_p3_consumer_key() {
        QFETCH(QString, mode);
        QFETCH(QString, key);
        scenario([mode, key] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = enrollment(mode);
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            std::optional<auth::AuthResult<LW>> insert;
            not_committed(r.run(
                              q, m.final,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  auto a = unkeyed();
                                  (key == "installation" ? a.current.installation_ref
                                                         : a.current.account_ref) =
                                      key == "installation" ? "I" : "N";
                                  insert = e.insert_bound_account(a);
                                  return envelope();
                              },
                              "Final"),
                          "Nothing commits");
            refused(*insert, AuthFailure::unavailable, "Consumer-filled P3 key");
            require(r.storage_calls("insert_account") == 0, "No storage call");
            ended_unavailable(q, "The original ends unavailable");
            require(r.accounts() == seeded_accounts, "No account inserted");
        });
    }
    // P3 collision (ER37, C603R3-3 oracle limit): a candidate naming an existing account ends
    // the original, at the latest under P3's insert, and is never adopted.
    void K03_p3_collision_data() {
        QTest::addColumn<QString>("mode");
        QTest::newRow("m1") << "m1";
        QTest::newRow("m2") << "m2";
    }
    void K03_p3_collision() {
        QFETCH(QString, mode);
        scenario([mode] {
            GuardedRig r;
            r.keys->keys = {"A"};
            r.start_guarded();
            auto p = r.peer();
            const auto &m = enrollment(mode);
            auto q = r.admit(p, m);
            if (q.status().state == auth::RequestState::live) {
                (void)q.try_guarded_stage(m.select, payload("s"));
                r.wait(
                    [&] {
                        return q.status().state != auth::RequestState::live ||
                               r.guarded->settled.size() == 1;
                    },
                    "Selection settles or the original ends");
                if (q.status().state == auth::RequestState::live)
                    r.run(
                        q, m.final,
                        [](auth::EnrollmentExecution &e, auto) {
                            (void)e.insert_bound_account(unkeyed());
                            return envelope();
                        },
                        "Final");
            }
            require(q.status().state == auth::RequestState::ended, "The original ends");
            require(r.accounts() == seeded_accounts && r.credentials() == seeded_credentials,
                    "Existing account A is never adopted or changed");
        });
    }
    void K04_p5_host_filled_data() { K03_p3_collision_data(); }
    // M1/M2 P5 with host-filled keys reaches storage with I/N and succeeds (P5, 603.10).
    void K04_p5_host_filled() {
        QFETCH(QString, mode);
        scenario([mode] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = enrollment(mode);
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            std::optional<auth::AuthResult<LW>> write;
            committed(r.run(
                          q, m.final,
                          [&](auth::EnrollmentExecution &e, auto) {
                              (void)value(e.insert_bound_account(unkeyed()), "P3");
                              write = e.replace_bound_local_credential(std::nullopt, unkeyed_next(),
                                                                       unkeyed());
                              return envelope();
                          },
                          "Final"),
                      "Final commits");
            require(write && std::holds_alternative<LW>(*write) &&
                        std::get<LW>(*write) == LW::staged,
                    "P5 staged");
            const auto calls = r.storage_calls("replace_local_credential");
            const auto c = std::find_if(r.storage.begin(), r.storage.end(), [](const auto &s) {
                return s.operation == "replace_local_credential";
            });
            require(calls == 1 && c != r.storage.end() && c->installation_ref == "I" &&
                        c->account_ref == "N",
                    "One storage call, under I for N");
            require(r.credentials() == SqlRows{row("49", "41", "4C"), row("49", "4E", "4C31")},
                    "Credential of N stored under I");
        });
    }
    void K05_p5_consumer_key_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("key");
        for (const char *m : {"m1", "m2"})
            for (const char *k :
                 {"next_installation", "next_account", "account_installation", "account_account"})
                QTest::newRow(qPrintable(QString("%1_%2").arg(m, k))) << QString(m) << QString(k);
    }
    void K05_p5_consumer_key() {
        QFETCH(QString, mode);
        QFETCH(QString, key);
        scenario([mode, key] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = enrollment(mode);
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            std::optional<auth::AuthResult<LW>> write;
            not_committed(r.run(
                              q, m.final,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  (void)value(e.insert_bound_account(unkeyed()), "P3");
                                  auto next = unkeyed_next();
                                  auto account = unkeyed();
                                  if (key == "next_installation")
                                      next.installation_ref = "I";
                                  if (key == "next_account")
                                      next.credential.account_ref = "N";
                                  if (key == "account_installation")
                                      account.current.installation_ref = "I";
                                  if (key == "account_account")
                                      account.current.account_ref = "N";
                                  write =
                                      e.replace_bound_local_credential(std::nullopt, next, account);
                                  return envelope();
                              },
                              "Final"),
                          "Nothing commits");
            refused(*write, AuthFailure::unavailable, "Consumer-filled P5 key");
            require(r.storage_calls("replace_local_credential") == 0, "No storage call");
            ended_unavailable(q, "The original ends unavailable");
        });
    }
    // M3 P5 with keys copied from P1 reaches storage (obligation 4, G9 M3).
    void K06_p5_m3_from_p1() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("recovery_code_reset");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            std::optional<auth::AuthResult<LW>> write;
            committed(r.run(
                          q, m.final,
                          [&](auth::EnrollmentExecution &e, auto) {
                              (void)value(e.read_recovery_control(), "P12 binds A");
                              const auto a =
                                  std::get<StoredAccountFacts>(value(e.read_bound_account(), "P1"));
                              const auto c = std::get<CompleteLocalCredentialFacts>(
                                  value(e.read_bound_local_credential(), "P2"));
                              StoredLocalCredential next{
                                  a.current.installation_ref,
                                  {a.current.account_ref, "L2", fake_verifier}};
                              write = e.replace_bound_local_credential(c.local, next, a);
                              return envelope();
                          },
                          "Final"),
                      "Final commits");
            require(write && std::holds_alternative<LW>(*write) &&
                        std::get<LW>(*write) == LW::staged,
                    "P5 staged");
            require(r.storage_calls("replace_local_credential") == 1, "Storage reached");
            require(std::any_of(r.storage.begin(), r.storage.end(),
                                [](const auto &s) {
                                    return s.operation == "replace_local_credential" &&
                                           s.account_ref == "A";
                                }),
                    "P5 targets r's account A, not the selection target T or actor B");
            require(r.credentials() == SqlRows{row("49", "41", "4C32")}, "A's credential replaced");
        });
    }
    // M3: another account's exact facts in P4/P5 end the original with no storage call (G9).
    void K07_m3_other_account_data() {
        QTest::addColumn<QString>("port");
        QTest::newRow("p4") << "p4";
        QTest::newRow("p5") << "p5";
    }
    void K07_m3_other_account() {
        QFETCH(QString, port);
        scenario([port] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            r.change(p, {"INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'46',X'4b')"});
            const auto &m = purpose("recovery_code_reset");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            std::optional<auth::AuthResult<LW>> write;
            not_committed(r.run(
                              q, m.final,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  (void)value(e.read_recovery_control(), "P12 binds A");
                                  auto next = account_b;
                                  next.revision_ref = "K2";
                                  write = port == "p4"
                                              ? e.replace_bound_account(account_b, next)
                                              : e.replace_bound_local_credential(
                                                    std::nullopt, {"I", {"B", "L1", fake_verifier}},
                                                    account_b);
                                  return envelope();
                              },
                              "Final"),
                          "Nothing commits");
            refused(*write, AuthFailure::unavailable, "B is not the bound target");
            require(r.storage_calls("replace_account") == 0 &&
                        r.storage_calls("replace_local_credential") == 0,
                    "No storage call");
            ended_unavailable(q, "The original ends unavailable");
        });
    }
    // P9 in M1/M2: a consumer-filled installation or target key ends the original with no
    // producer call (obligation 5).
    void K08_p9_consumer_key_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("key");
        for (const char *m : {"m1", "m2"})
            for (const char *k : {"installation", "target"})
                QTest::newRow(qPrintable(QString("%1_%2").arg(m, k))) << QString(m) << QString(k);
    }
    void K08_p9_consumer_key() {
        QFETCH(QString, mode);
        QFETCH(QString, key);
        scenario([mode, key] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = enrollment(mode);
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            std::optional<auth::AuthResult<auth::PortWrite>> write;
            not_committed(r.run(
                              q, m.final,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  const auto c = std::get<auth::EnrollmentControl>(
                                      value(e.read_enrollment_control(), "P8"));
                                  auth::ControlTransition t;
                                  (key == "installation" ? t.installation_ref
                                                         : t.target_account_ref) =
                                      key == "installation" ? "I" : "N";
                                  write = e.compare_exchange_enrollment_control(c, t);
                                  return envelope();
                              },
                              "Final"),
                          "Nothing commits");
            refused(*write, AuthFailure::unavailable, "Consumer-filled P9 key");
            require(r.producers->calls['E'] == 0, "No producer call");
            ended_unavailable(q, "The original ends unavailable");
        });
    }
    // G9 carried keys of P7, P11, P13, P14 in M1 (M2 alike: G9 names "M1/M2" as one rule).
    void K09_carried_key_m1_data() {
        QTest::addColumn<QString>("key");
        for (const char *k :
             {"p7_installation", "p7_key", "p7_account", "p11_installation", "p11_account",
              "p13_installation", "p13_target", "p14_installation", "p14_target"})
            QTest::newRow(k) << QString(k);
    }
    void K09_carried_key_m1() {
        QFETCH(QString, key);
        scenario([key] {
            GuardedRig r;
            r.input.username = "newuser";
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            Outcome o;
            char letter = key.at(1) == '7'        ? 'D'
                          : key.mid(1, 2) == "11" ? 'P'
                          : key.mid(1, 2) == "13" ? 'R'
                                                  : 'L';
            not_committed(
                r.run(
                    q, m.final,
                    [&](auth::EnrollmentExecution &e, auto) {
                        if (letter == 'D') {
                            auth::BindingFacts b;
                            (key == "p7_installation" ? b.installation_ref
                             : key == "p7_key" ? b.original_key
                                               : b.account_ref) = key == "p7_installation" ? "I"
                                                                  : key == "p7_key" ? "newuser"
                                                                                    : "N";
                            o = outcome(e.compare_exchange_original_binding(std::nullopt, b));
                        } else if (letter == 'P') {
                            const auto f =
                                std::get<auth::AccessFacts>(value(e.read_bound_access(), "P10"));
                            auth::InitialAccess a;
                            (key == "p11_installation" ? a.installation_ref : a.account_ref) =
                                key == "p11_installation" ? "I" : "N";
                            o = outcome(e.install_enrollment_access(*f.absence, a));
                        } else if (letter == 'R') {
                            const auto c = std::get<auth::RecoveryControl>(
                                value(e.read_recovery_control(), "P12"));
                            auth::RecoveryTransition t;
                            (key == "p13_installation" ? t.installation_ref
                                                       : t.target_account_ref) =
                                key == "p13_installation" ? "I" : "N";
                            o = outcome(e.compare_exchange_recovery_control(c, t));
                        } else {
                            auth::AuditEvent a;
                            (key == "p14_installation" ? a.installation_ref
                                                       : a.target_account_ref) =
                                key == "p14_installation" ? "I" : "N";
                            o = outcome(e.append_security_audit(a));
                        }
                        return envelope();
                    },
                    "Final"),
                "Nothing commits");
            require(!o.unimplemented && o.refusal == AuthFailure::unavailable,
                    "Consumer-filled carried key: unavailable");
            require(r.producers->calls[letter] == 0, "No producer call");
            ended_unavailable(q, "The original ends unavailable");
        });
    }
    // G9: in M1 the host adapters fill the installation, account and directory keys the
    // producers receive (positive counterpart of K08/K09).
    void K10_host_fill_visible_data() {
        QTest::addColumn<QString>("port");
        for (const char *k : {"p7", "p9", "p11", "p13", "p14"})
            QTest::newRow(k) << QString(k);
    }
    void K10_host_fill_visible() {
        QFETCH(QString, port);
        scenario([port] {
            GuardedRig r;
            r.input.username = "newuser";
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            committed(r.run(
                          q, m.final,
                          [&](auth::EnrollmentExecution &e, auto) {
                              if (port == "p7")
                                  (void)value(e.compare_exchange_original_binding(std::nullopt, {}),
                                              "P7");
                              if (port == "p9")
                                  (void)value(e.compare_exchange_enrollment_control(
                                                  std::get<auth::EnrollmentControl>(
                                                      value(e.read_enrollment_control(), "P8")),
                                                  {}),
                                              "P9");
                              if (port == "p11")
                                  (void)value(e.install_enrollment_access(
                                                  *std::get<auth::AccessFacts>(
                                                       value(e.read_bound_access(), "P10"))
                                                       .absence,
                                                  {}),
                                              "P11");
                              if (port == "p13")
                                  (void)value(e.compare_exchange_recovery_control(
                                                  std::get<auth::RecoveryControl>(
                                                      value(e.read_recovery_control(), "P12")),
                                                  {}),
                                              "P13");
                              if (port == "p14")
                                  (void)value(e.append_security_audit({}), "P14");
                              return envelope();
                          },
                          "Final"),
                      "Final commits");
            const auto &f = *r.producers;
            if (port == "p7")
                require(f.binding && f.binding->installation_ref == "I" &&
                            f.binding->original_key == "newuser" && f.binding->account_ref == "N",
                        "P7 receives I, the private selection and N");
            if (port == "p9")
                require(f.control && f.control->installation_ref == "I" &&
                            f.control->target_account_ref == "N",
                        "P9 receives I and N");
            if (port == "p11")
                require(f.access && f.access->installation_ref == "I" &&
                            f.access->account_ref == "N",
                        "P11 receives I and N");
            if (port == "p13")
                require(f.recovery && f.recovery->installation_ref == "I" &&
                            f.recovery->target_account_ref == "N",
                        "P13 receives I and N");
            if (port == "p14")
                require(f.audits.size() == 1 && f.audits[0].installation_ref == "I" &&
                            f.audits[0].target_account_ref == "N",
                        "P14 receives I and N");
        });
    }
    // G9 M3-M9: the host adapter compares the installation, target and actor keys a P9
    // transition, P13 transition or P14 event carries with the original's; a difference ends
    // the original unavailable with no producer call.
    void K11_m3_m9_compare_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("port");
        QTest::addColumn<QString>("key");
        const auto add = [](const char *n, const char *p, const char *k) {
            QTest::newRow(qPrintable(QString("%1_%2_%3").arg(n, p, k)))
                << QString(n) << QString(p) << QString(k);
        };
        for (const char *n : {"issue_setup", "issue_invitation", "revoke_invitation"}) {
            add(n, "E", "installation");
            if (std::string_view(n) != "issue_setup")
                add(n, "E", "actor");
        }
        for (const char *n : {"recovery_code_reset", "issue_helper_reset", "revoke_helper_reset",
                              "replace_recovery_codes"}) {
            add(n, "R", "installation");
            add(n, "R", "target");
            if (std::string_view(n) != "recovery_code_reset")
                add(n, "R", "actor");
        }
        for (const char *n :
             {"recovery_code_reset", "issue_setup", "issue_invitation", "revoke_invitation",
              "issue_helper_reset", "revoke_helper_reset", "replace_recovery_codes"}) {
            const auto m = purpose(n).m;
            add(n, "L", "installation");
            if (m == 3 || m >= 7)
                add(n, "L", "target");
            if (m >= 5)
                add(n, "L", "actor");
        }
    }
    void K11_m3_m9_compare() {
        QFETCH(QString, name);
        QFETCH(QString, port);
        QFETCH(QString, key);
        scenario([name, port, key] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose(name.toStdString());
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            const auto pick = [&](const char *k) -> std::string {
                const std::string_view v = k;
                if (key == k)
                    return "X";
                return v == "installation" ? "I" : v == "actor" ? "B" : bound_target(m);
            };
            Outcome o;
            const char letter = port.toLatin1().at(0);
            not_committed(
                r.run(
                    q, m.final,
                    [&](auth::EnrollmentExecution &e, auto) {
                        if (m.m == 3 || m.m >= 7)
                            (void)value(e.read_recovery_control(), "P12 binds the target");
                        if (letter == 'E') {
                            const auto c = std::get<auth::EnrollmentControl>(
                                value(e.read_enrollment_control(), "P8"));
                            o = outcome(e.compare_exchange_enrollment_control(
                                c, {pick("installation"), "", m.m >= 5 ? pick("actor") : "", ""}));
                        } else if (letter == 'R') {
                            const auto c = std::get<auth::RecoveryControl>(
                                value(e.read_recovery_control(), "P12"));
                            o = outcome(e.compare_exchange_recovery_control(
                                c, {pick("installation"), pick("target"),
                                    m.m >= 7 ? pick("actor") : "", ""}));
                        } else {
                            auth::AuditEvent a;
                            a.installation_ref = pick("installation");
                            if (m.m == 3 || m.m >= 7)
                                a.target_account_ref = pick("target");
                            if (m.m >= 5)
                                a.actor_account_ref = pick("actor");
                            o = outcome(e.append_security_audit(a));
                        }
                        return envelope();
                    },
                    "Final"),
                "Nothing commits");
            require(!o.unimplemented && o.refusal == AuthFailure::unavailable,
                    "Differing key: unavailable");
            require(r.producers->calls[letter] == 0, "No producer call");
            ended_unavailable(q, "The original ends unavailable");
        });
    }
    // G9 M3-M9 positive: equal keys reach the producer unchanged.
    void K12_m3_m9_equal_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("port");
        QTest::newRow("issue_invitation_E") << "issue_invitation" << "E";
        QTest::newRow("recovery_code_reset_R") << "recovery_code_reset" << "R";
        QTest::newRow("issue_helper_reset_L") << "issue_helper_reset" << "L";
        // R603T1R-5: M7/M8 carry a target and an actor of their own (T and B).
        QTest::newRow("issue_helper_reset_R") << "issue_helper_reset" << "R";
        QTest::newRow("revoke_helper_reset_R") << "revoke_helper_reset" << "R";
        QTest::newRow("revoke_helper_reset_L") << "revoke_helper_reset" << "L";
    }
    void K12_m3_m9_equal() {
        QFETCH(QString, name);
        QFETCH(QString, port);
        scenario([name, port] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose(name.toStdString());
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            const char letter = port.toLatin1().at(0);
            // Bound roles (R603T1R-5): target per bound_target(), actor B in M5-M9.
            const auto target = bound_target(m);
            const std::string actor = m.m >= 5 ? "B" : "";
            committed(r.run(
                          q, m.final,
                          [&](auth::EnrollmentExecution &e, auto) {
                              if (letter == 'E')
                                  (void)value(e.compare_exchange_enrollment_control(
                                                  std::get<auth::EnrollmentControl>(
                                                      value(e.read_enrollment_control(), "P8")),
                                                  {"I", "", actor, "d"}),
                                              "P9");
                              if (letter == 'R')
                                  (void)value(e.compare_exchange_recovery_control(
                                                  std::get<auth::RecoveryControl>(
                                                      value(e.read_recovery_control(), "P12")),
                                                  {"I", target, actor, "d"}),
                                              "P13");
                              if (letter == 'L') {
                                  (void)value(e.read_recovery_control(), "P12");
                                  (void)value(e.append_security_audit(
                                                  {"I", target, actor, "", "", "", "d"}),
                                              "P14");
                              }
                              return envelope();
                          },
                          "Final"),
                      "Final commits");
            const auto &f = *r.producers;
            if (letter == 'E')
                require(f.control && f.control->installation_ref == "I" &&
                            f.control->actor_account_ref == "B" && f.control->detail == "d",
                        "P9 receives the consumer's transition unchanged");
            if (letter == 'R')
                require(f.recovery && f.recovery->installation_ref == "I" &&
                            f.recovery->target_account_ref == target &&
                            f.recovery->actor_account_ref == actor && f.recovery->detail == "d",
                        "P13 receives the consumer's transition unchanged");
            if (letter == 'L')
                require(f.audits.size() == 1 && f.audits[0].installation_ref == "I" &&
                            f.audits[0].target_account_ref == target &&
                            f.audits[0].actor_account_ref == actor && f.audits[0].detail == "d",
                        "P14 receives the event unchanged");
        });
    }

    // B01 (P1/P2/P10, G9; obligation 5): before the M3 target is bound (before r) each answers
    // unavailable.
    void B01_before_bound_data() {
        QTest::addColumn<QString>("port");
        for (const char *k : {"a", "c", "p"})
            QTest::newRow(k) << QString(k);
    }
    void B01_before_bound() {
        QFETCH(QString, port);
        scenario([port] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("recovery_code_reset");
            auto q = r.admit(p, m);
            Outcome o;
            r.run(
                q, m.select,
                [&](auth::EnrollmentExecution &e, auto) {
                    o = call_port(e, port.toLatin1().at(0));
                    return envelope();
                },
                "Selection");
            require(!o.unimplemented && o.refusal == AuthFailure::unavailable,
                    "Unbound target: unavailable");
            require(port_storage(r) == 0 && r.producers->calls['p'] == 0, "No read");
        });
    }
    // B02 (P2): with a username in the selection, P2 before d answers unavailable.
    void B02_p2_before_d() {
        scenario([] {
            GuardedRig r;
            r.input.username = "alice";
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("recovery_code_reset");
            auto q = r.admit(p, m);
            Outcome o;
            r.run(
                q, m.select,
                [&](auth::EnrollmentExecution &e, auto) {
                    (void)value(e.read_recovery_control(), "P12 names A");
                    o = outcome(e.read_bound_local_credential());
                    return envelope();
                },
                "Selection");
            require(!o.unimplemented && o.refusal == AuthFailure::unavailable,
                    "P2 before d: unavailable");
            require(r.storage_calls("read_local_credential") == 0, "No credential read");
        });
    }
    // B03 (ER35): an M3 selection without username reads only h's credential; d never runs.
    void B03_er35() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("helper_reset");
            auto q = r.admit(p, m);
            committed(r.run(
                          q, m.select,
                          [&](auth::EnrollmentExecution &e, auto) {
                              (void)value(e.read_recovery_control(), "P12 names A");
                              (void)value(e.read_bound_local_credential(), "P2");
                              return envelope();
                          },
                          "Selection"),
                      "Selection commits");
            require(r.storage_calls("read_local_credential") == 1 &&
                        r.storage[0].account_ref == "A",
                    "P2 reads A only");
            require(r.directory->calls == 0, "No directory read");
        });
    }
    // B04 (ER38): username u resolves to b while r names a: unavailable, nothing replaced.
    void B04_er38() {
        scenario([] {
            GuardedRig r;
            r.input.username = "u";
            r.directory->accounts["u"] = "B";
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("recovery_code_reset");
            auto q = r.admit(p, m);
            r.run(
                q, m.select,
                [&](auth::EnrollmentExecution &e, auto) {
                    (void)value(e.read_recovery_control(), "P12 names A");
                    (void)e.read_original_binding();
                    (void)e.read_bound_local_credential();
                    return envelope();
                },
                "Selection");
            ended_unavailable(q, "The original ends unavailable");
            require(r.credentials() == seeded_credentials, "No credential replaced");
        });
    }
    // B05 (P2, ER37): a credential found for the reserved identity is unavailable, not adopted.
    void B05_er37_found_data() { K03_p3_collision_data(); }
    void B05_er37_found() {
        QFETCH(QString, mode);
        scenario([mode] {
            GuardedRig r;
            r.keys->keys = {"A"};
            r.start_guarded();
            auto p = r.peer();
            const auto &m = enrollment(mode);
            auto q = r.admit(p, m);
            Outcome o;
            r.run(
                q, m.select,
                [&](auth::EnrollmentExecution &e, auto) {
                    o = outcome(e.read_bound_local_credential());
                    return envelope();
                },
                "Selection");
            require(!o.unimplemented && o.refusal == AuthFailure::unavailable,
                    "Found credential: unavailable");
            ended_unavailable(q, "The original ends");
            require(r.credentials() == seeded_credentials, "Nothing adopted or changed");
        });
    }
    // B06 (P10, ER37 second case): no AccessAbsence witness: P11 is not called, nothing
    // commits and the original ends.
    void B06_er37_no_witness_data() {
        QTest::addColumn<QString>("answer");
        for (const char *a :
             {"missing", "invalid_data", "unavailable", "resource_limit", "no_absence"})
            QTest::newRow(a) << QString(a);
    }
    void B06_er37_no_witness() {
        QFETCH(QString, answer);
        scenario([answer] {
            GuardedRig r;
            if (answer == "no_absence")
                r.producers->absence = false;
            else
                r.producers->access_answer = auth::PortRead<auth::AccessFacts>{
                    answer == "missing"        ? RF::missing
                    : answer == "invalid_data" ? RF::invalid_data
                    : answer == "unavailable"  ? RF::unavailable
                                               : RF::resource_limit};
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            Outcome o;
            not_committed(r.run(
                              q, m.final,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  (void)e.read_bound_access();
                                  o = outcome(
                                      e.install_enrollment_access({"I", "N", "p-rev-1"}, {}));
                                  return envelope();
                              },
                              "Final"),
                          "Nothing commits");
            require(!o.unimplemented && o.refusal.has_value(), "P11 without a witness refuses");
            require(r.producers->calls['P'] == 0, "P11 is not called");
            require(q.status().state == auth::RequestState::ended, "The original ends");
        });
    }
    // B07 (ER36): M1 P2 `missing` makes no read_installation; the stage's only one is F5's.
    void B07_er36() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            std::optional<auth::AuthResult<auth::BoundRead>> read;
            unsigned during = 99;
            committed(r.run(
                          q, m.select,
                          [&](auth::EnrollmentExecution &e, auto) {
                              read = e.read_bound_local_credential();
                              during = r.storage_calls("read_installation");
                              return envelope();
                          },
                          "Selection"),
                      "Selection commits");
            const auto *b = read ? std::get_if<auth::BoundRead>(&*read) : nullptr;
            require(b && std::holds_alternative<RF>(*b) && std::get<RF>(*b) == RF::missing,
                    "P2 returns missing");
            require(during == 0, "P2 makes no installation read");
            require(r.storage_calls("read_installation") == 1, "Exactly one, F5's");
        });
    }
    // B08 (P6, ER06): absent directory producer is unavailable before lookup; a healthy bound
    // absence is `missing`.
    void B08_er06_data() {
        QTest::addColumn<bool>("absent");
        QTest::newRow("absent") << true;
        QTest::newRow("missing") << false;
    }
    void B08_er06() {
        QFETCH(bool, absent);
        scenario([absent] {
            GuardedRig r;
            r.input.username = "newuser";
            if (absent)
                r.directory = nullptr;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            std::optional<auth::AuthResult<auth::DirectoryAnswer>> d;
            r.run(
                q, m.select,
                [&](auth::EnrollmentExecution &e, auto) {
                    d = e.read_original_binding();
                    return envelope();
                },
                "Selection");
            if (absent)
                return refused(*d, AuthFailure::unavailable, "No producer: unavailable");
            const auto answer = value(std::move(*d), "Healthy lookup");
            require(std::holds_alternative<RF>(answer) && std::get<RF>(answer) == RF::missing,
                    "Known absence is missing");
            require(r.directory->calls == 1, "One indexed lookup");
        });
    }
    // B09 (P6): a found entry must equal the first found entry exactly: account, binding or
    // revision (R603T1R-8).
    void B09_p6_changed_entry_data() {
        QTest::addColumn<QString>("field");
        for (const char *f : {"account", "binding", "revision"})
            QTest::newRow(f) << QString(f);
    }
    void B09_p6_changed_entry() {
        QFETCH(QString, field);
        scenario([field] {
            GuardedRig r;
            r.input.username = "alice";
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("recovery_code_reset");
            auto q = r.admit(p, m);
            const auto reads = [](auth::EnrollmentExecution &e, auto) {
                (void)value(e.read_recovery_control(), "P12");
                (void)value(e.read_original_binding(), "P6");
                return envelope();
            };
            committed(r.run(q, m.select, reads, "Selection"), "Selection commits");
            if (field == "account")
                r.directory->accounts["alice"] = "B";
            else
                r.entries->entry = field == "binding" ? auth::DirectoryEntry{"A", "b2", "r1"}
                                                      : auth::DirectoryEntry{"A", "b1", "r2"};
            // The final stage's P6 read sees the changed entry and refuses it (603.35).
            const auto final_reads = [](auth::EnrollmentExecution &e, auto) {
                (void)value(e.read_recovery_control(), "P12");
                refused(e.read_original_binding(), AuthFailure::unavailable,
                        "P6 refuses a changed entry");
                return envelope();
            };
            not_committed(r.run(q, m.final, final_reads, "Final"), "Nothing commits");
            ended_unavailable(q, "Changed entry: unavailable");
        });
    }

    // P01 (C603R7-1, P9/P14 V603C3-2): the M5 audit subject is checked at the host's P14
    // adapter against P9's staged invitation reference. C603C-1: no assertion on owner or
    // inviter audit fields.
    void P01_m5_subject_data() {
        QTest::addColumn<QString>("variant");
        for (const char *v : {"equal", "missing", "differing", "before_p9"})
            QTest::newRow(v) << QString(v);
    }
    void P01_m5_subject() {
        QFETCH(QString, variant);
        scenario([variant] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("issue_invitation");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            Outcome o;
            const auto &s = r.run(
                q, m.final,
                [&](auth::EnrollmentExecution &e, auto) {
                    const auto subject = variant == "missing"     ? ""
                                         : variant == "differing" ? "inv-2"
                                                                  : "inv-1";
                    const auto audit = [&] {
                        auth::AuditEvent a;
                        a.installation_ref = "I";
                        a.actor_account_ref = "B";
                        a.subject_ref = subject;
                        o = outcome(e.append_security_audit(a));
                    };
                    if (variant == "before_p9") {
                        audit(); // R603T1R-6: no port call after the terminal refusal (G7)
                        return envelope();
                    }
                    const auto c =
                        std::get<auth::EnrollmentControl>(value(e.read_enrollment_control(), "P8"));
                    (void)value(e.read_bound_access(), "P10 actor");
                    const auto w = value(
                        e.compare_exchange_enrollment_control(c, {"I", "", "B", "issue"}), "P9");
                    require(w.staged_ref == "inv-1", "P9 carries the staged invitation");
                    if (variant != "before_p9")
                        audit();
                    return envelope();
                },
                "Final");
            if (variant == "equal") {
                require(!o.unimplemented && !o.refusal, "Matching subject appends");
                committed(s, "Final commits");
                return require(r.producers->audits.size() == 1 &&
                                   r.producers->audits[0].subject_ref == "inv-1",
                               "One event with the staged subject");
            }
            require(!o.unimplemented && o.refusal == AuthFailure::unavailable,
                    "Subject check: unavailable");
            require(r.producers->audits.empty(), "Nothing appended");
            not_committed(s, "Nothing commits (F4)");
        });
    }

    // M01 (M10 l.130, P12/P13 "purpose-bound", G5, G11; R603T1R-1): within a shared row the
    // purpose stays exact. Host part: P12 and P13 reach only the binding of the original's own
    // purpose; with that binding absent they refuse (R603T1-1: no value) and the other
    // purpose's binding is still never called. The consumer part (a helper never targets the
    // owner, a console reset never a helper, a code never consumes a reset offer) is a consumer
    // baseline of ACCESS-005 (#253).
    void M01_purpose_exact_data() {
        QTest::addColumn<QString>("live");
        QTest::addColumn<QString>("other");
        QTest::addColumn<bool>("bound");
        const auto add = [](const char *tag, const char *live, const char *other) {
            QTest::newRow(qPrintable(QString(tag) + "_bound")) << live << other << true;
            QTest::newRow(qPrintable(QString(tag) + "_unbound")) << live << other << false;
        };
        add("helper_owner", "helper_reset", "console_owner_reset");
        add("console_helper", "console_owner_reset", "helper_reset");
        add("code_offer", "recovery_code_reset", "helper_reset");
    }
    void M01_purpose_exact() {
        QFETCH(QString, live);
        QFETCH(QString, other);
        QFETCH(bool, bound);
        scenario([live, other, bound] {
            GuardedRig r;
            const auto &m = purpose(live.toStdString());
            const auto mine = std::make_shared<Producers>();
            const auto theirs = std::make_shared<Producers>();
            r.own[m.id] = bound ? mine : nullptr;
            r.own[purpose(other.toStdString()).id] = theirs;
            r.start_guarded();
            auto p = r.peer();
            auto q = r.admit(p, m);
            Outcome read;
            (void)r.run(
                q, m.select,
                [&](auth::EnrollmentExecution &e, auto) {
                    read = outcome(e.read_recovery_control());
                    return envelope();
                },
                "Selection");
            implemented(read, "P12 of a purpose-bound producer");
            require(theirs->total() == 0 && r.producers->total() == 0,
                    "No other purpose's binding is called");
            if (!bound)
                return require(read.refusal.has_value() && mine->total() == 0,
                               "An unbound purpose refuses P12");
            require(!read.refusal && mine->calls['r'] == 1, "P12 reaches the purpose's binding");
            Outcome write;
            (void)r.run(
                q, m.final,
                [&](auth::EnrollmentExecution &e, auto) {
                    const auto c = std::get<auth::RecoveryControl>(
                        value(e.read_recovery_control(), "P12 final"));
                    write = outcome(e.compare_exchange_recovery_control(c, {"I", "A", "", "d"}));
                    return envelope();
                },
                "Final");
            require(!write.unimplemented && !write.refusal && mine->calls['R'] == 1 &&
                        theirs->total() == 0 && r.producers->total() == 0,
                    "P13 reaches only the purpose's binding");
        });
    }
    // O01 (ER07, ER10 host part; G9 "no cached success", S0 "checks repeat at final"): each
    // stage reads P10 afresh from its producer and forwards that stage's answer unchanged; the
    // selection's answer is not reused. The delegation/permission decision on those facts is
    // a consumer baseline (#245/#253).
    void O01_fresh_p10_per_stage() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("invitation_registration");
            auto q = r.admit(p, m);
            std::optional<auth::AccessFacts> first, second;
            const auto read = [](auto &out, const char *where) -> Body {
                return [&out, where](auth::EnrollmentExecution &e, auto) {
                    out = std::get<auth::AccessFacts>(value(e.read_bound_access(), where));
                    return envelope();
                };
            };
            committed(r.run(q, m.select, read(first, "P10 selection"), "Selection"),
                      "Selection commits");
            const auth::AccessFacts current{"I", "N", "p-rev-2", "delegation-revoked",
                                            auth::AccessAbsence{"I", "N", "p-rev-2"}};
            r.producers->access_answer = auth::PortRead<auth::AccessFacts>{current};
            (void)r.run(q, m.final, read(second, "P10 final"), "Final");
            require(r.producers->calls['p'] == 2, "One producer read per stage");
            require(first && first->revision_ref == "p-rev-1", "Selection gets its own answer");
            require(second && second->installation_ref == "I" &&
                        second->target_account_ref == "N" && second->revision_ref == "p-rev-2" &&
                        second->detail == "delegation-revoked" && second->absence &&
                        second->absence->revision_ref == "p-rev-2",
                    "Final gets the current answer unchanged");
        });
    }
    // O02 (ER03, ER08, ER09 first part; ER34 "the permit, as a network original does"): while
    // an admitted original holds the permit, a competing original's admission answers busy
    // before P15 and creates nothing. Their later parts (fresh original after drain, injected
    // source mismatches) are T2 rows.
    void O02_competitor_busy_data() {
        QTest::addColumn<QString>("live");
        QTest::addColumn<QString>("competitor");
        QTest::newRow("er03") << "initial_owner" << "initial_owner";
        QTest::newRow("er08") << "invitation_registration" << "revoke_invitation";
        QTest::newRow("er09") << "helper_reset" << "helper_reset";
    }
    void O02_competitor_busy() {
        QFETCH(QString, live);
        QFETCH(QString, competitor);
        scenario([live, competitor] {
            GuardedRig r;
            r.start_guarded();
            auto first = r.peer();
            auto second = r.peer();
            auto q = r.admit(first, purpose(live.toStdString()));
            const auto keys = r.keys->calls;
            const auto requests = r.inspect_auth().requests;
            refused(r.begin_guarded(second, purpose(competitor.toStdString()).id),
                    AuthFailure::busy, "Competitor is busy before selection");
            require(r.inspect_auth().requests == requests && r.keys->calls == keys &&
                        r.guarded->bodies == 0 && r.producers->total() == 0 && port_storage(r) == 0,
                    "No second original and no access");
            require(q.status().state == auth::RequestState::live, "The holder stays live");
        });
    }
};
QTEST_GUILESS_MAIN(Api014Tests)
#include "guarded_tests.moc"
