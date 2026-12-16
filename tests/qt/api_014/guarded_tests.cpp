// SPDX-License-Identifier: GPL-3.0-or-later
// API-014 (#603) tests stage T1: admission and guarded access (advisor 603.26). One row per
// T1 line of the stage's case table (build/evidence/603/t1-cut-*/case-table-t1.md), then the
// K rows of R603I-1 (advisor 603.36: the host part of the F5, settlement, deadline, cap and
// wipe rows of #603; M3/M7-M9 stage work is #1281's). Every expected value is derived from
// docs/contracts/guarded-enrollment-recovery-v1.md revision 3 (GE) and the shipped API-013
// contract it imports, never from the host. Admitted paths use the test-only simulated network
// input, console adapter and P15 producer: evidence level "simulated" (GE G2, G3, P15, Z2).
// Where GE names no refusal token (603.26 point 3, residual R603T1-1), a row checks only that
// the call refuses, before any producer or storage access, with no side effect.
#include "fixture.hpp"

#include <subathon/server/testing/session_clock_host.hpp>

#include <QCoreApplication>
#include <QProcess>
#include <sstream>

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

// Helpers of the K rows of R603I-1 (advisor 603.36): F5, settlement, deadlines and caps.
namespace {
// The original ended with exactly this cause (D1, D4, G7).
void ended_with(const auth::AuthRequestHandle &q, AuthFailure cause, const char *where) {
    const auto s = q.status();
    require(s.state == auth::RequestState::ended && s.cause == cause, where);
}
// The trusted UTC source behind the stage-body clock (G8): a sample or unavailable.
struct UtcSource final : CurrentSessionClock {
    std::atomic<std::int64_t> now{1000};
    std::atomic<bool> available{true};
    SessionClockResolution sample_current() override {
        if (!available.load())
            return SessionSourceUnavailable{};
        return SessionClockSample{now.load()};
    }
};
using HostClockAccess = subathon::server::session_clock::testing::HostClockAccess;
// A whole job release the AuthAccess observer saw: the region of `length` bytes, all zero.
bool one_wiped_region(const GuardedRig &r, std::size_t length) {
    const auto regions = r.released_regions();
    return regions.size() == 1 && regions[0].size == length && regions[0].zero;
}
// The M1 final mutations of O1 in one body (ER01): reads, then I, C, D, E, P, R, L.
void enroll(auth::EnrollmentExecution &e) {
    const auto c = std::get<auth::EnrollmentControl>(value(e.read_enrollment_control(), "P8"));
    const auto f = std::get<auth::AccessFacts>(value(e.read_bound_access(), "P10"));
    const auto rc = std::get<auth::RecoveryControl>(value(e.read_recovery_control(), "P12"));
    (void)value(e.insert_bound_account(unkeyed()), "P3");
    (void)value(e.replace_bound_local_credential(std::nullopt, unkeyed_next(), unkeyed()), "P5");
    (void)value(e.compare_exchange_original_binding(std::nullopt, {}), "P7");
    (void)value(e.compare_exchange_enrollment_control(c, {}), "P9");
    (void)value(e.install_enrollment_access(*f.absence, {}), "P11");
    (void)value(e.compare_exchange_recovery_control(rc, {}), "P13");
    (void)value(e.append_security_audit({}), "P14");
}
const std::string synthetic_password = "synthetic-pw"; // GuardedRig's simulated input (12 bytes)
} // namespace

// #1266 (API-014-CODE, advisor 1266.1): helpers of the setup-code rows on the real path (route
// 1-A, rebase part 2 §R4 "Second secret"). Expected values come from GE §5 "Job input", ER15,
// ER25, rebase §R4/§R5 and #1129's precedent (1129.5, 1129.11), never from the host.
namespace {
const std::string synthetic_token = "synthetic-token"; // GuardedRig's code/token (15 bytes)
std::string bytes_of(std::span<const std::byte> s) {
    return {reinterpret_cast<const char *>(s.data()), s.size()};
}
// A rig on the real path with the job-release observer attached.
void real_start(GuardedRig &r) {
    r.real_input = true;
    r.start_guarded();
    r.watch_releases();
}
auth::AuthResult<auth::AuthRequestHandle>
qt_guarded(GuardedRig &r, GuardedRig::Io &io, GuardedPurpose p = GuardedPurpose::initial_owner) {
    return r.auth_host->try_begin_guarded(std::move(io.token), io.handoff, p);
}
// Publishes differing facts while every pin stays held until the retained-snapshot budget no
// longer fits, which latches the policy (#1129's helper of B4). Returns the last published pin,
// the binding's current pin: a latch does not change what the binding published.
sp::Pin latch(GuardedRig &r, std::vector<sp::Pin> &held) {
    held.push_back(r.policy->acquire());
    for (std::uint64_t k = 2; k < 32; ++k) {
        sp::Facts f = session_policy_candidate::Facts{};
        f.limits.result_bytes = k;
        const auto attempt = r.policy->suspend();
        require(attempt.has_value(), "Suspend for a publish");
        const auto candidate = r.policy->validate(*attempt, f);
        require(candidate.has_value(), "Validate differing facts");
        auto pin = r.policy->publish(
            *attempt, {*candidate, 22 + k, f.profile, f.listener, f.configuration, f.address});
        if (!pin)
            return held.back();
        held.push_back(std::move(pin));
    }
    throw AssertionFailure("The retained budget never latched");
}
template <class T> std::string opt(const std::optional<T> &v) {
    return v ? std::to_string(static_cast<std::uint64_t>(*v)) : "-";
}
std::string text(const std::optional<std::string> &v) { return v ? "s" + *v : "-"; }
// N13: one path (real or simulated) of the same M1 input on its own rig; every leaf listed in
// n13-leaves.md goes to the trace. Each path asserts its own token() fact: the code/token on
// the real path, none on the simulated path (Q3 A: the simulated input is size-checked only).
std::vector<std::string> n13_path(bool real, bool username) {
    GuardedRig r;
    r.real_input = real;
    // M1 has no actor and no target (GE G5: network M5-M9 and M7/M8 only).
    r.input = {username ? std::optional<std::string>("u1") : std::nullopt,
               "c1",
               "synthetic-pw",
               "c0de01",
               "",
               ""};
    r.start_guarded();
    r.watch_releases();
    auto p = r.peer();
    auto q = ok(r.begin_guarded(p, GuardedPurpose::initial_owner), "N13 admission");
    const auto a = r.inspect_auth();
    const auto h = r.instance->inspect();
    std::ostringstream o;
    o << "a:" << a.requests << ',' << a.stage_records << ',' << a.jobs << ','
      << a.permit_acquisitions << ',' << a.permit_releases << ',' << a.stage_copy_bytes << ','
      << a.permit_held << ',' << a.worker_floors << " h:" << int(h.state) << ',' << h.storage_active
      << ',' << h.writer_barrier << ',' << h.network_barrier << ',' << h.owner_cleanup << ','
      << h.associations << ',' << h.association_charge << ',' << h.control_charge << ','
      << h.stop_fences << ',' << h.queued_diagnostics << ',' << h.accepted_units;
    for (const auto &u : {h.input, h.response})
        o << ',' << u.capacity << ',' << u.copies << ',' << u.metadata << ',' << u.peak_charge;
    o << ',' << opt(h.drain_deadline) << ',' << h.fatal_elapsed.has_value() << ','
      << h.diagnostic_reserves;
    const auto all = AuthAccess::requests(*r.auth_host);
    require(all.size() == 1, "N13: one live request");
    const auto &l = all[0];
    const auto cause = [](const std::optional<AuthFailure> &c) {
        return c ? std::to_string(int(*c)) : std::string("-");
    };
    o << " q:" << l.id << ',' << int(l.purpose) << ',' << l.peer_live << ',' << (l.io == l.peer_io)
      << ',' << (l.qt != 0 && l.qt != l.io) << ',' << (l.pin == r.policy->acquire()) << ','
      << l.selection << ',' << int(l.state) << ',' << cause(l.cause) << ',' << l.lease_deadline
      << ',' << l.pipeline_deadline << ',' << l.pipeline_live << ',' << l.first_record << ','
      << l.stage_open << ',' << l.attempts << ',' << l.live_stages << ',' << l.facts.has_value()
      << ',' << (l.entry ? l.entry->account_ref : "-") << ',' << l.success_barred << ',' << l.failed
      << ',' << l.job_allocated << ',' << l.job.size() << ':';
    for (const auto b : l.job)
        o << int(b) << '.';
    o << ',' << l.borrows << ',' << l.work_ended << ',' << l.permit << ',' << l.released << ','
      << cause(l.revoke) << ',' << l.control << ',' << opt(l.last_qt) << ',' << opt(l.last_io)
      << ',' << l.workers.size() << ',' << l.retired;
    const auto g = GuardedAccess::leaves(*r.auth_host);
    require(g.size() == 1, "N13: one guarded record");
    o << " g:" << (g[0].guarded ? int(*g[0].guarded) : -1) << ',' << g[0].console << ','
      << text(g[0].username) << ',' << g[0].actor << ',' << g[0].target << ','
      << text(g[0].candidate) << ',' << text(g[0].recovery_target) << ',' << g[0].guarded_stages
      << ',' << cause(g[0].closing) << " p15:" << r.keys->calls
      << " qtl:" << opt(AuthAccess::qt_last(*r.auth_host)) << " rel:";
    for (const auto &x : r.released_regions())
        o << x.size << (x.zero ? "z." : "n.");
    {
        auto job = ok(q.job(), "N13 borrow");
        require(bytes_of(job.password()) == "synthetic-pw", "N13: the password bytes");
        require(real ? bytes_of(job.token()) == "c0de01" : job.token().empty(),
                "N13: token() holds the code only on the real path");
    }
    return {o.str()};
}
// Runs this row of `slot` in a child process of the same test executable, with `var` set in
// its environment (one host per process, #1129's E20 pattern). Returns the child's lines
// marked N13TRACE; the child's failure fails here.
std::vector<std::string> child_run(const char *slot, const char *var, const char *value) {
    QProcess child;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(var, value);
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(),
                {QString(slot) + ':' + QTest::currentDataTag()});
    const bool finished = child.waitForFinished(80000);
    const auto out = QString::fromUtf8(child.readAll());
    std::vector<std::string> trace;
    for (const auto &line : out.split('\n'))
        if (line.startsWith("N13TRACE "))
            trace.push_back(line.mid(9).toStdString());
    if (!finished || child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0) {
        qInfo().noquote() << out;
        throw AssertionFailure(std::string(slot) + ": the child (" + value +
                               ") failed its own steps");
    }
    return trace;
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

    // ---- K rows of R603I-1 (advisor 603.36; table: #603 comment 7735612951). Host part of
    // each row under Z2 and 603.26 point 5; the consumer-policy part stays with #245/#253. ----

    // G01 (G1 l.136, G11 l.160): an incomplete registration (no or a null dispatcher) or a
    // registration under a value outside the compiled purposes admits nothing: it refuses
    // before any reservation, secret ownership or P15 call. A duplicate is not representable
    // (GuardedPorts holds one entry per purpose).
    void G01_registration_data() {
        QTest::addColumn<QString>("kind");
        for (const char *k : {"no_dispatcher", "null_dispatcher", "unknown_key"})
            QTest::newRow(k) << QString(k);
    }
    void G01_registration() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            const auto unknown = static_cast<GuardedPurpose>(13);
            r.compose = [&](auth::GuardedPorts &gp) {
                if (kind == "no_dispatcher")
                    gp.dispatchers.erase(GuardedPurpose::initial_owner);
                else if (kind == "null_dispatcher")
                    gp.dispatchers[GuardedPurpose::initial_owner] = nullptr;
                else
                    gp.dispatchers[unknown] = r.guarded;
            };
            r.start_guarded();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            const auto id = kind == "unknown_key" ? unknown : GuardedPurpose::initial_owner;
            const auto o = outcome(r.begin_guarded(p, id));
            implemented(o, "Admission under an incomplete or unknown registration");
            if (kind == "unknown_key")
                require(o.refusal.has_value(), "An unknown registration admits nothing");
            else
                require(o.refusal == AuthFailure::unavailable,
                        "Missing registration: unavailable before access (G11)");
            r.nothing_reserved(before, "Nothing reserved");
            require(r.keys->calls == 0 && r.producers->total() == 0, "No P15 or producer call");
        });
    }
    // G03 (G3 l.138, ER26 l.274 "console adapter missing"): no actual console source is
    // unavailable and reserves nothing; a scope already borrowed for one admission call is
    // revoked on its return and admits nothing again.
    void G03_console_source_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("moved_from") << "moved_from";
        QTest::newRow("reused") << "reused";
    }
    void G03_console_source() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            r.start_guarded();
            auto scope = GuardedAccess::console_scope(*r.auth_host);
            if (kind == "moved_from") {
                auto taken = std::move(scope);
                const auto before = r.instance->inspect();
                refused(r.auth_host->try_begin_console(scope, GuardedPurpose::issue_setup),
                        AuthFailure::unavailable, "No console source: unavailable");
                return r.nothing_reserved(before, "Nothing reserved");
            }
            auto q = ok(r.auth_host->try_begin_console(scope, GuardedPurpose::issue_setup),
                        "First admission with the scope");
            q.cancel();
            r.wait([&] { return r.inspect_auth().requests == 0 && !r.inspect_auth().permit_held; },
                   "First original drained");
            const auto o =
                outcome(r.auth_host->try_begin_console(scope, GuardedPurpose::issue_setup));
            implemented(o, "Second admission with the same scope");
            require(o.refusal.has_value(), "A returned scope admits nothing again");
            const auto a = r.inspect_auth();
            require(a.requests == 0 && a.jobs == 0 && !a.permit_held && a.permit_acquisitions == 1,
                    "Nothing reserved by the second call");
        });
    }
    // N00 (S0 l.163, F1 l.179, ER29 l.277 second case, T3 l.193): only a normal committed
    // selection with a matching envelope and fresh host guards reaches complete, the point
    // where the consumer may release worker work. A rolled-back selection with a positive
    // envelope, an absent envelope, or an original that expired before completion reach no
    // complete; the rolled-back and expired originals end and lend no job.
    void N00_no_release_data() {
        QTest::addColumn<QString>("kind");
        for (const char *k : {"rolled_back", "absent", "ended"})
            QTest::newRow(k) << QString(k);
    }
    void N00_no_release() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            if (kind == "rolled_back")
                GuardedAccess::inject_installation_read(*r.auth_host, RF::unavailable);
            const auto &s = r.run(
                q, m.select,
                [&](auth::EnrollmentExecution &e, auto) -> std::optional<host::OwnedReply> {
                    (void)value(e.read_enrollment_control(), "P8");
                    if (kind == "ended")
                        r.elapsed->now = 13000 * ms; // the original lease (D1): equality expires
                    if (kind == "absent")
                        return std::nullopt;
                    return envelope();
                },
                "Selection");
            if (kind == "rolled_back")
                not_committed(s, "Selection rolled back");
            if (kind == "absent")
                committed(s, "Selection committed");
            if (kind == "absent")
                require(s.envelope == auth::Envelope::absent, "Absent envelope settles absent");
            require(r.guarded->completions == 0, "No complete: no worker work is released");
            if (kind == "absent")
                return;
            r.wait([&] { return q.status().state == auth::RequestState::ended; },
                   "The original ends");
            if (kind == "ended")
                ended_with(q, AuthFailure::expired, "Expired before completion");
            else
                ended_unavailable(q, "Rolled-back selection ends the original (F5, G7)");
            require(outcome(q.job()).refusal.has_value(), "No job borrow for worker work");
            require(r.producers->calls['E'] == 0, "No workflow consumption");
        });
    }
    // C15 (ER15 l.263, GE §5 "Job input" l.229, imported host-auth C:486 and R7): an input
    // password of 1025 bytes, a code/token of 257 bytes, a stage payload of 65537 bytes or an
    // exhausted retained stage pool refuse before their ownership; a stage reply of 65537
    // bytes is no normal envelope and reaches no complete. 1024 and 256 bytes are admitted.
    void C15_caps_data() {
        QTest::addColumn<QString>("kind");
        for (const char *k : {"password_1024", "password_1025", "token_256", "token_257",
                              "stage_payload_65537", "stage_reply_65537", "retained_pool"})
            QTest::newRow(k) << QString(k);
    }
    void C15_caps() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r([kind](host::Options &o) {
                if (kind == "retained_pool")
                    o.auth.stage_copy_bytes = o.auth.stage_bytes; // no room for one more copy
            });
            if (kind.startsWith("password"))
                r.input.password = std::string(kind.endsWith("1025") ? 1025 : 1024, 'p');
            if (kind.startsWith("token"))
                r.input.token = std::string(kind.endsWith("257") ? 257 : 256, 't');
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            const auto before = r.instance->inspect();
            if (kind == "password_1025") {
                refused(r.begin_guarded(p, m.id), AuthFailure::resource_limit,
                        "1025-byte password refuses");
                return r.nothing_reserved(before, "Before any job copy");
            }
            if (kind == "token_257") {
                const auto o = outcome(r.begin_guarded(p, m.id));
                implemented(o, "257-byte token");
                require(o.refusal.has_value(), "257-byte token refuses");
                return r.nothing_reserved(before, "Before any job copy");
            }
            auto q = r.admit(p, m);
            if (kind == "password_1024" || kind == "token_256")
                return require(q.status().state == auth::RequestState::live,
                               "At the cap: admitted");
            if (kind == "stage_reply_65537") {
                const auto &s = r.run(
                    q, m.select,
                    [](auth::EnrollmentExecution &, auto) {
                        return std::optional{reply(std::string(65537, 'r'))};
                    },
                    "Selection");
                require(s.envelope == auth::Envelope::abnormal, "Oversize reply: abnormal");
                return require(r.guarded->completions == 0, "No complete");
            }
            const auto payload_bytes = std::string(kind == "retained_pool" ? 1 : 65537, 's');
            refused(q.try_guarded_stage(m.select, payload(payload_bytes)),
                    AuthFailure::resource_limit, "Stage refuses before its copy");
            require(r.guarded->bodies == 0 && r.inspect_auth().stage_copy_bytes == 0,
                    "No body and no retained copy");
            require(q.status().state == auth::RequestState::ended, "The original ends (G7)");
        });
    }
    // D17 (ER17 l.265, D1 l.218, D2 l.219): admitted at elapsed 1000 with transport deadline
    // 16000, the original lease is 13000 and the pipeline cutoff 11000; a console original has
    // the same local caps from admission. At 11000 a live pipeline admits no new stage.
    void D17_deadlines_data() {
        QTest::addColumn<QString>("route");
        QTest::newRow("network") << "network";
        QTest::newRow("console") << "console";
    }
    void D17_deadlines() {
        QFETCH(QString, route);
        scenario([route] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose(route == "network" ? "initial_owner" : "issue_setup");
            auto q = r.admit(p, m);
            const auto leaves = AuthAccess::requests(*r.auth_host);
            require(leaves.size() == 1 && leaves[0].lease_deadline == 13000 * ms &&
                        leaves[0].pipeline_deadline == 11000 * ms,
                    "Lease 13000, pipeline 11000");
            r.at(11000);
            refused(q.try_guarded_stage(m.select, payload("s")), AuthFailure::expired,
                    "At the pipeline cutoff no new stage");
            require(r.guarded->bodies == 0, "No body");
            ended_with(q, AuthFailure::expired, "The original ends expired");
        });
    }
    // D19 (ER19 l.267, G8 l.156, D4 l.221): (a) a failed elapsed read refuses the next stage
    // elapsed_unavailable and ends the original; (b) a UTC failure at the final stage reaches
    // the body as unavailable, never as the selection's earlier sample.
    void D19_failure_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("elapsed") << "elapsed";
        QTest::newRow("utc_final") << "utc_final";
    }
    void D19_failure() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            const auto utc = std::make_shared<UtcSource>();
            const auto clock = HostClockAccess::create(*r.instance, utc);
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            std::vector<SessionClockResolution> seen;
            const Body sample = [&](auth::EnrollmentExecution &e, auto) {
                seen.push_back(e.clock()->sample_current());
                return envelope();
            };
            committed(r.run(q, m.select, sample, "Selection"), "Selection commits");
            if (kind == "elapsed") {
                r.elapsed->available = false;
                const auto o = outcome(q.try_guarded_stage(m.final, payload("f")));
                r.elapsed->available = true;
                implemented(o, "Final after an elapsed failure");
                require(o.refusal == AuthFailure::elapsed_unavailable, "elapsed_unavailable");
                require(r.guarded->bodies == 1, "No final body");
                return ended_with(q, AuthFailure::elapsed_unavailable, "The original ends");
            }
            utc->available = false;
            (void)r.run(q, m.final, sample, "Final");
            require(seen.size() == 2 && std::holds_alternative<SessionClockSample>(seen[0]) &&
                        std::get<SessionClockSample>(seen[0]).now_utc_ms == 1000,
                    "The selection sampled 1000");
            require(std::holds_alternative<SessionSourceUnavailable>(seen[1]),
                    "The final stage sees unavailable, not a reused sample");
        });
    }
    // D28 (ER28 l.276, D5 l.222): a network original that expires before its final stage
    // consumes nothing (no P9); a NEW original may use the current control afterwards.
    void D28_lifetime_unchanged() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            r.at(13000); // the original lease (admission 1000 + 12000)
            refused(q.try_guarded_stage(m.final, payload("f")), AuthFailure::expired,
                    "The old continuation is terminal");
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Old original drained");
            require(r.producers->calls['E'] == 0, "Nothing consumed without commit");
            auto p2 = r.peer();
            auto q2 = r.admit(p2, m);
            committed(r.run(
                          q2, m.select,
                          [](auth::EnrollmentExecution &e, auto) {
                              (void)value(e.read_enrollment_control(), "P8 current control");
                              return envelope();
                          },
                          "Fresh selection"),
                      "A NEW original reads the current control");
            require(r.producers->calls['E'] == 0 && r.producers->calls['e'] == 1,
                    "Read, not consumed");
        });
    }
    // E02 (ER02 l.250, G8 l.156, F3 l.181): the stage-body clock gives the selection the
    // trusted UTC exactly (899999, 900000) or unavailable, with no elapsed fallback. Deciding
    // expiry from it (now >= expires) is the consumer's (#245).
    void E02_utc_data() {
        QTest::addColumn<QString>("kind");
        for (const char *k : {"899999", "900000", "unavailable"})
            QTest::newRow(k) << QString(k);
    }
    void E02_utc() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            const auto utc = std::make_shared<UtcSource>();
            if (kind == "unavailable")
                utc->available = false;
            else
                utc->now = kind.toLongLong();
            const auto clock = HostClockAccess::create(*r.instance, utc);
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            std::optional<SessionClockResolution> seen;
            (void)r.run(
                q, m.select,
                [&](auth::EnrollmentExecution &e, auto) {
                    seen = e.clock()->sample_current();
                    return envelope();
                },
                "Selection");
            require(seen.has_value(), "The body sampled its clock");
            if (kind == "unavailable")
                return require(std::holds_alternative<SessionSourceUnavailable>(*seen),
                               "Unavailable UTC stays unavailable");
            require(std::holds_alternative<SessionClockSample>(*seen) &&
                        std::get<SessionClockSample>(*seen).now_utc_ms == kind.toLongLong(),
                    "The trusted UTC, unchanged");
        });
    }
    // E03 (ER03 l.251 rest): after the first initial-owner original committed and drained, a
    // fresh original binds its own candidate and its selection reads the current control
    // (owner installed) afresh; nothing of the first is adopted.
    void E03_fresh_after_drain() {
        scenario([] {
            GuardedRig r;
            r.input.username = "newuser";
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            committed(r.run(
                          q, m.final,
                          [](auth::EnrollmentExecution &e, auto) {
                              enroll(e);
                              return envelope();
                          },
                          "Final"),
                      "First enrollment commits");
            q.end_password_work();
            r.wait([&] { return !r.inspect_auth().permit_held; }, "First original drained");
            r.producers->control_answer = auth::PortRead<auth::EnrollmentControl>{
                auth::EnrollmentControl{"I", "c-rev-2", "owner"}};
            auto p2 = r.peer();
            auto q2 = r.admit(p2, m);
            require(GuardedAccess::bound_candidate(q2) == std::optional<std::string>("N2"),
                    "The fresh original binds its own candidate");
            std::optional<auth::EnrollmentControl> read;
            (void)r.run(
                q2, m.select,
                [&](auth::EnrollmentExecution &e, auto) -> std::optional<host::OwnedReply> {
                    read =
                        std::get<auth::EnrollmentControl>(value(e.read_enrollment_control(), "P8"));
                    return std::nullopt; // the consumer refuses setup (#245)
                },
                "Fresh selection");
            require(read && read->revision_ref == "c-rev-2" && read->detail == "owner",
                    "The fresh selection reads the current control");
            require(r.accounts() == SqlRows{row("49", "41", "4B"), row("49", "4E", "4B31")} &&
                        r.producers->calls['E'] == 1,
                    "No second owner or account");
        });
    }
    // E04 (ER04 l.252): while a setup-code redemption holds the permit, console replacement is
    // busy and changes nothing; after it drained, a fresh console issue_setup reads e only (no
    // P10) and commits its P9 replacement; an injected control CAS loss rolls it back.
    void E04_console_replace_data() {
        QTest::addColumn<QString>("kind");
        for (const char *k : {"busy", "after_drain", "injected_cas"})
            QTest::newRow(k) << QString(k);
    }
    void E04_console_replace() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            if (kind == "injected_cas")
                r.producers->control_result = LW::stale;
            r.start_guarded();
            auto p = r.peer();
            if (kind == "busy") {
                auto q = r.admit(p, purpose("initial_owner")); // c1 redemption holds the permit
                refused(r.begin_console(GuardedPurpose::issue_setup), AuthFailure::busy,
                        "Console replacement is busy");
                const auto a = r.inspect_auth();
                return require(a.requests == 1 && a.jobs == 1 && a.permit_acquisitions == 1 &&
                                   r.producers->total() == 0,
                               "No second original and no producer call");
            }
            // The redemption that held the permit cancels and drains without commit.
            auto q0 = r.admit(p, purpose("initial_owner"));
            q0.cancel();
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Redemption drained");
            const auto &m = purpose("issue_setup");
            auto q = r.admit(p, m);
            const Body read = [](auth::EnrollmentExecution &e, auto) {
                (void)value(e.read_enrollment_control(), "P8");
                return envelope();
            };
            committed(r.run(q, m.select, read, "Selection"), "Selection commits");
            std::optional<auth::AuthResult<auth::PortWrite>> cas;
            const auto &s = r.run(
                q, m.final,
                [&](auth::EnrollmentExecution &e, auto) {
                    const auto c =
                        std::get<auth::EnrollmentControl>(value(e.read_enrollment_control(), "P8"));
                    cas = e.compare_exchange_enrollment_control(c, {"I", "", "", "replace"});
                    if (kind == "after_drain")
                        (void)value(e.append_security_audit({"I", "", "", "", "", "", "replace"}),
                                    "P14");
                    return envelope();
                },
                "Final");
            require(r.producers->calls['p'] == 0 && r.producers->calls['e'] == 2,
                    "M4 reads e only, no P10");
            if (kind == "after_drain")
                return committed(s, "The replacement commits");
            require(cas && std::holds_alternative<auth::PortWrite>(*cas) &&
                        std::get<auth::PortWrite>(*cas).result == LW::stale,
                    "P9 returns the lost CAS unchanged");
            not_committed(s, "Final comparison loses: nothing commits");
            require(q.status().state == auth::RequestState::ended, "The original ends (G7)");
        });
    }
    // E10 (ER10 l.258, ER03 l.251 injected race, F2/F4): a source change injected between the
    // stages makes the final CAS lose (control, recovery set or access); the whole M1 final
    // transaction rolls back, no cached selection authorizes the mutation.
    void E10_fresh_compare_data() {
        QTest::addColumn<QString>("port");
        for (const char *k : {"control", "recovery", "access"})
            QTest::newRow(k) << QString(k);
    }
    void E10_fresh_compare() {
        QFETCH(QString, port);
        scenario([port] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            (port == "control"    ? r.producers->control_result
             : port == "recovery" ? r.producers->recovery_result
                                  : r.producers->access_result) = LW::stale;
            std::optional<auth::AuthResult<auth::PortWrite>> cas;
            not_committed(
                r.run(
                    q, m.final,
                    [&](auth::EnrollmentExecution &e, auto) {
                        (void)value(e.insert_bound_account(unkeyed()), "P3");
                        if (port == "control")
                            cas = e.compare_exchange_enrollment_control(
                                std::get<auth::EnrollmentControl>(
                                    value(e.read_enrollment_control(), "P8")),
                                {});
                        else if (port == "recovery")
                            cas = e.compare_exchange_recovery_control(
                                std::get<auth::RecoveryControl>(
                                    value(e.read_recovery_control(), "P12")),
                                {});
                        else
                            cas = e.install_enrollment_access(
                                *std::get<auth::AccessFacts>(value(e.read_bound_access(), "P10"))
                                     .absence,
                                {});
                        return envelope();
                    },
                    "Final"),
                "Nothing commits");
            require(cas && std::holds_alternative<auth::PortWrite>(*cas) &&
                        std::get<auth::PortWrite>(*cas).result == LW::stale,
                    "The lost CAS is returned unchanged");
            require(r.accounts() == seeded_accounts, "The staged account rolled back");
            require(q.status().state == auth::RequestState::ended, "The original ends (G7)");
        });
    }
    // E16 (ER16 l.264, W1 l.204, W2 l.205): while a login holds the permit, console issuance
    // and a reset admission refuse busy before any new secret copy or post.
    void E16_permit_busy_data() {
        QTest::addColumn<QString>("name");
        QTest::newRow("issue_setup") << "issue_setup";
        QTest::newRow("recovery_code_reset") << "recovery_code_reset";
    }
    void E16_permit_busy() {
        QFETCH(QString, name);
        scenario([name] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            auto login = r.AuthRig::admit(p, false); // its job holds the permit
            auto p2 = r.peer();
            const auto &m = purpose(name.toStdString());
            refused(m.route == Route::console ? r.begin_console(m.id) : r.begin_guarded(p2, m.id),
                    AuthFailure::busy, "Busy before any secret copy");
            const auto a = r.inspect_auth();
            require(a.requests == 1 && a.jobs == 1 && a.permit_acquisitions == 1 &&
                        r.guarded->bodies == 0 && r.producers->total() == 0,
                    "No extra permit, job or stage");
        });
    }
    // E18 (ER18 l.266, X2 l.241): the edge closes while a password primitive still borrows
    // the job: the original ends and admits no new stage, but the permit and the input stay
    // until the borrow returns; then the job is wiped whole. No workflow mutation happened.
    void E18_edge_close_during_borrow() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            r.watch_releases();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Read-only selection commits");
            {
                auto job = ok(q.job(), "Password work borrows the job");
                r.disconnect(p);
                r.wait([&] { return q.status().state == auth::RequestState::ended; },
                       "The original ends");
                ended_with(q, AuthFailure::disconnected, "Disconnected");
                require(outcome(q.try_guarded_stage(m.final, payload("f"))).refusal.has_value(),
                        "No new stage");
                const auto pw = job.password();
                require(r.inspect_auth().permit_held &&
                            std::string(reinterpret_cast<const char *>(pw.data()), pw.size()) ==
                                synthetic_password,
                        "Permit and input kept while the borrow lives");
            }
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Permit released after return");
            r.wait([&] { return !r.released_regions().empty(); }, "Job released");
            require(one_wiped_region(r, synthetic_password.size()), "The whole job wiped once");
            require(r.producers->calls['E'] == 0 && port_storage(r) == 0, "No mutation");
        });
    }
    // E24 (ER24 l.272): an old original cancelled while its job is still borrowed drains once;
    // a new original is admitted only after that; the old handle cannot post or borrow for it,
    // and each original releases the permit exactly once.
    void E24_old_result() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q1 = r.admit(p, m);
            committed(r.run(q1, m.select, noop(), "Old selection"), "Old selection commits");
            auto p2 = r.peer();
            {
                auto old = ok(q1.job(), "Old job borrow");
                q1.cancel();
                refused(r.begin_guarded(p2, m.id), AuthFailure::busy,
                        "The old borrow still holds the permit");
            }
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Old job drained");
            require(r.inspect_auth().permit_releases == 1, "One release for the old original");
            auto q2 = r.admit(p2, m);
            require(outcome(q1.try_guarded_stage(m.final, payload("f"))).refusal.has_value() &&
                        outcome(q1.job()).refusal.has_value(),
                    "The old handle posts and borrows nothing");
            committed(r.run(q2, m.select, noop(), "New selection"), "New selection commits");
            require(r.guarded->settled.size() == 2 && r.guarded->bodies == 2,
                    "Each selection settled once");
            q2.cancel();
            r.wait([&] { return !r.inspect_auth().permit_held; }, "New original drained");
            const auto a = r.inspect_auth();
            require(a.permit_acquisitions == 2 && a.permit_releases == 2, "No double release");
        });
    }
    // E26 (ER26 l.274, T3 l.193, G4 l.139): a console issuance never publishes through
    // finish_auth; its output leaves only through the console sink lease, and none exists here.
    void E26_console_finish_unpublished() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("issue_setup");
            auto q = r.admit(p, m);
            std::optional<auth::AuthResult<host::Admitted>> finished;
            r.guarded->done = [&](auth::GuardedCompletion &c, const auth::GuardedResultView &v) {
                if (v.stage == m.final)
                    finished = c.finish_auth(ReplyKind::success, reply("setup-code"));
            };
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            committed(r.run(q, m.final, noop(), "Final"), "Final commits");
            r.wait_guarded([&] { return finished.has_value(); }, "Completion ran");
            require(!std::holds_alternative<host::Admitted>(*finished) &&
                        !std::holds_alternative<host::NotImplemented>(*finished),
                    "finish_auth publishes nothing for a console original");
            require(r.transport->handoffs == 0, "No response handoff");
        });
    }
    // E27 (ER27 l.275, X3 l.242): a stop with an admitted original leaves nothing of it in
    // memory (no request, job or permit; the job wiped) and the stored epochs unchanged. A new
    // process is outside one test process.
    void E27_stop_drains() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            r.watch_releases();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            const auto facts = r.store.facts();
            r.stop();
            ended_with(q, AuthFailure::stopping, "The original ends stopping");
            const auto a = r.inspect_auth();
            require(a.requests == 0 && a.jobs == 0 && !a.permit_held, "Nothing resurrects");
            require(one_wiped_region(r, synthetic_password.size()), "The job wiped");
            require(r.store.facts() == facts && r.accounts() == seeded_accounts,
                    "Ordinary epochs unchanged");
        });
    }
    // W25 (ER25 l.273, §5 "Job input" l.229, X2 l.241): the guarded job input is wiped whole
    // after its final borrower, on cancellation and on stop during a borrow; until then it
    // keeps its bytes. The token, arena and output owners are not host owners here.
    void W25_job_wipe_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("cancel") << "cancel";
        QTest::newRow("stop_during_borrow") << "stop_during_borrow";
    }
    void W25_job_wipe() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            r.start_guarded();
            r.watch_releases();
            auto p = r.peer();
            auto q = r.admit(p, purpose("initial_owner"));
            if (kind == "cancel") {
                q.cancel();
                r.wait([&] { return !r.released_regions().empty(); }, "Job released");
                return require(one_wiped_region(r, synthetic_password.size()),
                               "The whole job wiped once");
            }
            {
                auto job = ok(q.job(), "Borrow");
                r.instance->request_stop();
                r.wait([&] { return q.status().state == auth::RequestState::ended; },
                       "The original ends");
                const auto pw = job.password();
                require(r.released_regions().empty() &&
                            std::string(reinterpret_cast<const char *>(pw.data()), pw.size()) ==
                                synthetic_password,
                        "Kept until the borrower returns");
            }
            r.wait([&] { return !r.released_regions().empty(); }, "Job released");
            require(one_wiped_region(r, synthetic_password.size()), "The whole job wiped once");
        });
    }

    // F01 (F5 l.183, ER39 l.287 first tests-stage case): stage 1 with a present credential
    // stores its installation facts (I/E/J, first seen in P2); a differing F5 read then rolls
    // back and ends the original unavailable, and nothing is published.
    void F01_present_then_differing() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("recovery_code_reset");
            auto q = r.admit(p, m);
            GuardedAccess::inject_installation_read(*r.auth_host,
                                                    StoredInstallationFacts{{"I", "E2"}, "J2"});
            not_committed(r.run(
                              q, m.select,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  (void)value(e.read_recovery_control(), "P12 names A");
                                  (void)value(e.read_bound_account(), "P1");
                                  (void)value(e.read_bound_local_credential(), "P2 present");
                                  return envelope();
                              },
                              "Selection"),
                          "The stage rolls back");
            ended_unavailable(q, "The original ends unavailable");
            const auto f = AuthAccess::original_facts(q);
            require(f && f->current.installation_ref == "I" &&
                        f->current.session_epoch_ref == "E" && f->revision_ref == "J",
                    "Stored facts are the credential's, first seen in P2");
            require(r.guarded->completions == 0, "Nothing is published");
        });
    }
    // F02 (F5, ER39 second case, ER36): M1 stage 1 with P2 `missing` stores the facts at F5.
    void F02_missing_stores_at_f5() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            bool stored_by_p2 = true;
            committed(r.run(
                          q, m.select,
                          [&](auth::EnrollmentExecution &e, auto) {
                              (void)value(e.read_bound_local_credential(), "P2 missing");
                              stored_by_p2 = AuthAccess::original_facts(q).has_value();
                              return envelope();
                          },
                          "Selection"),
                      "Selection commits");
            require(!stored_by_p2, "Nothing stored by P2");
            const auto f = AuthAccess::original_facts(q);
            require(f && f->current.installation_ref == "I" &&
                        f->current.session_epoch_ref == "E" && f->revision_ref == "J",
                    "F5 stored I/E/J");
        });
    }
    // F03 (F5, ER39 third case): stage 2 compares with the stage-1 facts.
    void F03_stage2_compares_data() {
        QTest::addColumn<bool>("differing");
        QTest::newRow("equal") << false;
        QTest::newRow("differing") << true;
    }
    void F03_stage2_compares() {
        QFETCH(bool, differing);
        scenario([differing] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            if (differing)
                r.change(p, {"UPDATE subathon_account_installation SET session_epoch_ref=X'4532',"
                             "revision_ref=X'4a32'"});
            const auto &s = r.run(
                q, m.final,
                [&](auth::EnrollmentExecution &e, auto) {
                    (void)value(e.insert_bound_account(unkeyed()), "P3");
                    return envelope();
                },
                "Final");
            if (!differing) {
                committed(s, "Equal facts: the final commits");
                return require(r.accounts() ==
                                   SqlRows{row("49", "41", "4B"), row("49", "4E", "4B31")},
                               "N inserted");
            }
            not_committed(s, "Differing facts: rollback");
            ended_unavailable(q, "The original ends unavailable");
            require(r.accounts() == seeded_accounts, "Insert rolled back");
        });
    }
    // F04 (F5, ER39): a failed F5 read, at the selection or at the final stage, rolls back and
    // ends the original unavailable; nothing is published (only the earlier selection's
    // complete ran in the final case).
    void F04_read_fails_data() {
        QTest::addColumn<bool>("final");
        QTest::newRow("select") << false;
        QTest::newRow("final") << true;
    }
    void F04_read_fails() {
        QFETCH(bool, final);
        scenario([final] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("issue_invitation");
            auto q = r.admit(p, m);
            if (final)
                committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            GuardedAccess::inject_installation_read(*r.auth_host, RF::unavailable);
            not_committed(r.run(
                              q, final ? m.final : m.select,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  (void)value(e.read_enrollment_control(), "P8");
                                  return envelope();
                              },
                              "Stage"),
                          "The stage rolls back");
            ended_unavailable(q, "The original ends unavailable");
            require(r.guarded->completions == (final ? 1u : 0u) && r.transport->handoffs == 0,
                    "Nothing published");
        });
    }
    // F05 (ER40 l.288, P5 l.104): the installation facts change after stage 1 stored them; P5
    // passes the stored facts with no new read, storage answers stale, P5 returns it
    // unchanged, every staged change rolls back and the original ends.
    void F05_er40() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(
                          q, m.select,
                          [&](auth::EnrollmentExecution &e, auto) {
                              (void)value(e.read_bound_local_credential(), "P2 missing");
                              return envelope();
                          },
                          "Selection"),
                      "Selection commits");
            r.change(p, {"UPDATE subathon_account_installation SET session_epoch_ref=X'4532',"
                         "revision_ref=X'4a32'"});
            std::optional<auth::AuthResult<LW>> write;
            unsigned reads = 99;
            not_committed(r.run(
                              q, m.final,
                              [&](auth::EnrollmentExecution &e, auto) {
                                  (void)value(e.insert_bound_account(unkeyed()), "P3");
                                  const auto before = r.storage_calls("read_installation");
                                  write = e.replace_bound_local_credential(
                                      std::nullopt, unkeyed_next(), unkeyed());
                                  reads = r.storage_calls("read_installation") - before;
                                  return envelope();
                              },
                              "Final"),
                          "Nothing commits");
            require(write && std::holds_alternative<LW>(*write) &&
                        std::get<LW>(*write) == LW::stale,
                    "P5 returns storage's stale unchanged");
            require(reads == 0, "No new read for P5");
            require(q.status().state == auth::RequestState::ended, "The original ends (G7)");
            require(r.accounts() == seeded_accounts && r.credentials() == seeded_credentials,
                    "Every staged change rolled back");
        });
    }
    // F06 (F5 l.183): every stage, selection and final, makes exactly one host
    // read_installation, after its body. Stage pairs of M3, M4 and M5 (603.36 table B).
    void F06_one_read_per_stage_data() {
        QTest::addColumn<QString>("name");
        for (const char *n : {"recovery_code_reset", "issue_setup", "issue_invitation"})
            QTest::newRow(n) << QString(n);
    }
    void F06_one_read_per_stage() {
        QFETCH(QString, name);
        scenario([name] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose(name.toStdString());
            auto q = r.admit(p, m);
            std::vector<unsigned> during;
            const Body body = [&](auth::EnrollmentExecution &, auto) {
                during.push_back(r.storage_calls("read_installation"));
                return envelope();
            };
            committed(r.run(q, m.select, body, "Selection"), "Selection commits");
            require(r.storage_calls("read_installation") == 1, "One read after stage 1");
            committed(r.run(q, m.final, body, "Final"), "Final commits");
            require(r.storage_calls("read_installation") == 2, "One read after stage 2");
            require(during == std::vector<unsigned>{0, 1}, "Each read follows its body");
        });
    }

    // T01 (ER20 l.268): a stage whose writer enqueue refuses queue_full has no body, completion
    // or settle and ends the original; a stage the writer accepted whose original is cancelled
    // before its body enters settles once not_started with an absent envelope, runs no
    // complete and makes no F5 read.
    void T01_er20_data() {
        QTest::addColumn<bool>("accepted");
        QTest::newRow("queue_full") << false;
        QTest::newRow("cancel_before_body") << true;
    }
    void T01_er20() {
        QFETCH(bool, accepted);
        scenario([accepted] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("issue_invitation");
            auto q = r.admit(p, m);
            if (!accepted) {
                AuthAccess::refuse_next_writer_admission(*r.auth_host, StorageError::queue_full);
                (void)q.try_guarded_stage(m.select, payload("s"));
                r.wait([&] { return q.status().state == auth::RequestState::ended; },
                       "The original ends (G7)");
                return require(r.guarded->bodies == 0 && r.guarded->settled.empty() &&
                                   r.guarded->completions == 0,
                               "No body, completion or settle");
            }
            // As API-013 B07: the disconnect lands at unit_entered, after writer acceptance and
            // before the unit body.
            r.log->set_observer([&](const auto &e) {
                if (e.kind == hooks::EventKind::unit_entered)
                    r.disconnect(p);
            });
            (void)ok(q.try_guarded_stage(m.select, payload("s")), "Stage posted");
            r.wait(
                [&] {
                    return r.guarded->settled.size() == 1 &&
                           q.status().state == auth::RequestState::ended;
                },
                "The accepted stage settles and the original ends");
            const auto &s = r.guarded->settled[0];
            require(s.transaction == TransactionOutcome::not_started &&
                        s.envelope == auth::Envelope::absent,
                    "not_started, envelope absent");
            require(r.guarded->bodies == 0 && r.guarded->completions == 0, "No body or complete");
            require(r.storage_calls("read_installation") == 0, "No F5 read");
        });
    }
    // T02 (ER21 l.269, F4 l.182, through M1): the final transaction writes the account and
    // credential, then the directory CAS loses: a known rollback undoes every staged change,
    // the original ends without a retry and its job is wiped after drain.
    void T02_er21() {
        scenario([] {
            GuardedRig r;
            r.input.username = "newuser";
            r.producers->binding_result = LW::stale;
            r.start_guarded();
            r.watch_releases();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            const auto &s = r.run(
                q, m.final,
                [&](auth::EnrollmentExecution &e, auto) {
                    (void)value(e.insert_bound_account(unkeyed()), "P3");
                    (void)value(
                        e.replace_bound_local_credential(std::nullopt, unkeyed_next(), unkeyed()),
                        "P5");
                    (void)e.compare_exchange_original_binding(std::nullopt, {});
                    return envelope();
                },
                "Final");
            require(s.transaction == TransactionOutcome::rolled_back, "Known rollback");
            require(r.accounts() == seeded_accounts && r.credentials() == seeded_credentials,
                    "ALL staged changes undone");
            require(q.status().state == auth::RequestState::ended && r.guarded->bodies == 2,
                    "The original ends; no automatic retry");
            r.wait([&] { return !r.released_regions().empty(); }, "Job released");
            require(one_wiped_region(r, synthetic_password.size()), "Candidate input wiped");
        });
    }
    // T03 (ER33 l.281, G7 l.155): after a known rollback of the final stage the same original
    // runs no further stage; its job is wiped after drain.
    void T03_er33() {
        scenario([] {
            GuardedRig r;
            r.start_guarded();
            r.watch_releases();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            GuardedAccess::inject_installation_read(*r.auth_host, RF::unavailable);
            not_committed(r.run(q, m.final, noop(), "Final"), "Final rolls back");
            require(
                outcome(q.try_guarded_stage(m.final, payload("again"))).refusal.has_value() &&
                    outcome(q.try_guarded_stage(m.select, payload("again"))).refusal.has_value(),
                "Repeat refuses");
            require(r.guarded->bodies == 2, "No restart and no third stage");
            r.wait([&] { return !r.released_regions().empty(); }, "Job released");
            require(one_wiped_region(r, synthetic_password.size()),
                    "Candidates erased after drain");
        });
    }
    // T04 (ER01 l.249, O1 l.184, T3 l.193): a healthy bootstrap commits account, credential,
    // directory, control, access, recovery set and audit atomically in the final stage and
    // publishes once, after commit. No session is inferred.
    void T04_er01() {
        scenario([] {
            GuardedRig r;
            r.input.username = "newuser";
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            const auto sessions = r.store.sessions();
            const auto reads = [](auth::EnrollmentExecution &e) {
                (void)value(e.read_bound_account(), "P1");
                (void)value(e.read_bound_local_credential(), "P2");
                (void)value(e.read_original_binding(), "P6");
                (void)value(e.read_recovery_control(), "P12");
                (void)value(e.read_enrollment_control(), "P8");
                (void)value(e.read_bound_access(), "P10");
            };
            committed(r.run(
                          q, m.select,
                          [&](auth::EnrollmentExecution &e, auto) {
                              reads(e);
                              return envelope();
                          },
                          "Selection"),
                      "Selection commits");
            std::optional<auth::AuthResult<host::Admitted>> finished;
            r.guarded->done = [&](auth::GuardedCompletion &c, const auth::GuardedResultView &v) {
                if (v.stage == m.final)
                    finished = c.finish_auth(ReplyKind::success, reply("done"));
            };
            committed(r.run(
                          q, m.final,
                          [&](auth::EnrollmentExecution &e, auto) {
                              reads(e);
                              enroll(e);
                              return envelope();
                          },
                          "Final"),
                      "Atomic commit");
            r.wait_guarded([&] { return finished.has_value(); }, "Completion ran");
            (void)ok(std::move(*finished), "One post-commit response");
            r.wait([&] { return r.transport->takes == 1; }, "One handoff");
            require(r.accounts() == SqlRows{row("49", "41", "4B"), row("49", "4E", "4B31")} &&
                        r.credentials() == SqlRows{row("49", "41", "4C"), row("49", "4E", "4C31")},
                    "Account and credential of N committed");
            for (const char l : std::string_view("DEPRL"))
                require(r.producers->calls[l] == 1, "Each final producer mutation once");
            require(r.store.sessions() == sessions, "No session inferred");
        });
    }
    // T06 (T3-T5 l.193-195, T7 l.197; 603.31 Q2: generic, with the M1 final stage): only the
    // final comparing stage publishes, once; a committed final with an absent envelope or a
    // throwing complete keeps its commit and publishes nothing; an unknown outcome settles as
    // such, publishes nothing and makes storage inactive, so a fresh admission refuses.
    void T06_settlement_data() {
        QTest::addColumn<QString>("kind");
        for (const char *k :
             {"select_finish", "finish_twice", "absent", "complete_throws", "outcome_unknown"})
            QTest::newRow(k) << QString(k);
    }
    void T06_settlement() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            r.start_guarded();
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            std::vector<auth::AuthResult<host::Admitted>> finished;
            r.guarded->done = [&](auth::GuardedCompletion &c, const auth::GuardedResultView &v) {
                if (kind == "select_finish" && v.stage == m.select)
                    finished.push_back(c.finish_auth(ReplyKind::success, reply("early")));
                if (kind == "finish_twice" && v.stage == m.final) {
                    finished.push_back(c.finish_auth(ReplyKind::success, reply("done")));
                    finished.push_back(c.finish_auth(ReplyKind::success, reply("again")));
                }
                if (kind == "complete_throws" && v.stage == m.final)
                    throw std::runtime_error("synthetic complete failure");
            };
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            if (kind == "select_finish") {
                require(finished.size() == 1 &&
                            !std::holds_alternative<host::Admitted>(finished[0]) &&
                            !std::holds_alternative<host::NotImplemented>(finished[0]),
                        "A selection's completion publishes nothing");
                return require(r.transport->handoffs == 0, "No handoff");
            }
            if (kind == "outcome_unknown")
                success(hooks::HostAccess::inject_next_control_ack_loss(
                            *r.instance,
                            subathon::server::testing::WorkControlFault::lose_next_commit_ack),
                        "Arm one lost COMMIT acknowledgement");
            const auto &s = r.run(
                q, m.final,
                [&](auth::EnrollmentExecution &e, auto) -> std::optional<host::OwnedReply> {
                    (void)value(e.insert_bound_account(unkeyed()), "P3");
                    if (kind == "absent")
                        return std::nullopt;
                    return envelope();
                },
                "Final");
            const SqlRows with_n{row("49", "41", "4B"), row("49", "4E", "4B31")};
            if (kind == "finish_twice") {
                require(finished.size() == 2 && std::holds_alternative<host::Admitted>(finished[0]),
                        "The final comparing stage publishes");
                require(!std::holds_alternative<host::Admitted>(finished[1]) &&
                            !std::holds_alternative<host::NotImplemented>(finished[1]),
                        "Once only");
                r.wait([&] { return r.transport->takes == 1; }, "One handoff");
                return require(r.transport->handoffs == 1, "Exactly one handoff");
            }
            if (kind == "outcome_unknown") {
                require(s.transaction == TransactionOutcome::outcome_unknown,
                        "Settles outcome_unknown, no guessed rollback");
                require(r.guarded->completions == 1 && r.transport->handoffs == 0 &&
                            !r.instance->inspect().storage_active,
                        "No complete or reply; storage inactive (T7)");
                auto p2 = r.peer();
                return refused(r.begin_guarded(p2, m.id), AuthFailure::unavailable,
                               "A later admission refuses");
            }
            committed(s, "The final committed");
            require(s.envelope ==
                        (kind == "absent" ? auth::Envelope::absent : auth::Envelope::normal),
                    "The actual envelope");
            require(r.guarded->completions == (kind == "absent" ? 1u : 2u),
                    "complete only for a normal envelope");
            require(r.transport->handoffs == 0, "Nothing published");
            require(r.accounts() == with_n, "The commit is kept (T4)");
        });
    }

    // ---- #1266 (API-014-CODE, advisor 1266.1): the setup code (M1) through route 1-A (rebase
    // part 2 §R4 "Second secret", part 3 §R5 items 9 and 11). Twins (1129.11 (a)): X's scenario
    // and every assertion, unchanged, with the network original admitted on the real path
    // (RealInput); their rows are X's M1 rows (kept-rows.md, pr-body-rows.md). ----
    void RealA04_p15_bound_once_data() { A04_p15_bound_once_data(); }
    void RealA04_p15_bound_once() {
        RealInput real;
        A04_p15_bound_once();
    }
    void RealA05_p15_fresh_original() {
        RealInput real;
        A05_p15_fresh_original();
    }
    void RealA06_p15_refusal_first_data() { A06_p15_refusal_first_data(); }
    void RealA06_p15_refusal_first() {
        RealInput real;
        A06_p15_refusal_first();
    }
    void RealC15_caps_data() { C15_caps_data(); }
    void RealC15_caps() {
        RealInput real;
        C15_caps();
    }
    void RealD17_deadlines_data() { D17_deadlines_data(); }
    void RealD17_deadlines() {
        RealInput real;
        D17_deadlines();
    }
    void RealE03_fresh_after_drain() {
        RealInput real;
        E03_fresh_after_drain();
    }
    void RealE16_permit_busy_data() { E16_permit_busy_data(); }
    void RealE16_permit_busy() {
        RealInput real;
        E16_permit_busy();
    }
    void RealE24_old_result() {
        RealInput real;
        E24_old_result();
    }
    void RealN00_no_release_data() { N00_no_release_data(); }
    void RealN00_no_release() {
        RealInput real;
        N00_no_release();
    }
    void RealO02_competitor_busy_data() { O02_competitor_busy_data(); }
    void RealO02_competitor_busy() {
        RealInput real;
        O02_competitor_busy();
    }
    // N14 (ER01 l.249, T3 l.193): the healthy bootstrap admitted through the hook.
    void RealT04_er01() {
        RealInput real;
        T04_er01();
    }

    // Converted rows whose shipped oracle cannot hold on the real path, with the oracle the
    // contract gives there: after a Qt refusal the IO reservation was taken and released (R2,
    // advisor 1129.5 (a)), and an admitted job holds two regions (W25's two-region check, Q3 A).
    // A03 (P15, ER41 first case), M1: every non-candidate P15 answer ends admission unavailable;
    // the IO reservation is released whole; no original, stage or storage reservation remains.
    void RealA03_p15_non_candidate_data() {
        QTest::addColumn<QString>("answer");
        for (const char *a : {"unbound", "production", "missing", "invalid_data",
                              "read_unavailable", "resource_limit"})
            QTest::newRow(qPrintable(QString("m1_") + a)) << QString(a);
    }
    void RealA03_p15_non_candidate() {
        QFETCH(QString, answer);
        scenario([answer] {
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
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            refused(r.begin_guarded(p, GuardedPurpose::initial_owner), AuthFailure::unavailable,
                    "Non-candidate P15 answer: admission unavailable");
            r.guarded_reservation_released(b, synthetic_password.size(), synthetic_token.size(),
                                           "R2: no original, stage or permit remains");
            require(r.keys->calls == (answer == "unbound" ? 0u : 1u), "P15 called at most once");
            require(r.accounts() == seeded_accounts, "Nothing reserved in storage");
        });
    }
    // R01 (G3, G4/ER26, G6 l.149) on the real path: a guarded job reserved by the hook is admitted
    // only for a purpose of the network route; network admission of a console purpose refuses
    // (R603T1-1: no value), releases the reservation whole and calls no P15.
    void RealR01_route_purpose_data() { R01_route_purpose_data(); }
    void RealR01_route_purpose() {
        QFETCH(QString, route);
        QFETCH(QString, name);
        scenario([route, name] {
            require(route == "network", "Only the network rows have a real path");
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            const auto o = outcome(r.begin_guarded(p, purpose(name.toStdString()).id));
            implemented(o, "Wrong-route admission");
            require(o.refusal.has_value(), "The wrong route refuses");
            r.guarded_reservation_released(b, synthetic_password.size(), synthetic_token.size(),
                                           "R2: nothing of the original remains");
            require(r.keys->calls == 0, "No P15 call");
        });
    }
    // E18 (ER18 l.266, X2 l.241) on the real path: the edge closes while a borrow lives; the
    // permit, the password and the code/token stay until the borrow returns; then both whole
    // allocations are wiped once. No workflow mutation happened.
    void RealE18_edge_close_during_borrow() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Read-only selection commits");
            {
                auto job = ok(q.job(), "Password work borrows the job");
                r.disconnect(p);
                r.wait([&] { return q.status().state == auth::RequestState::ended; },
                       "The original ends");
                ended_with(q, AuthFailure::disconnected, "Disconnected");
                require(outcome(q.try_guarded_stage(m.final, payload("f"))).refusal.has_value(),
                        "No new stage");
                require(r.inspect_auth().permit_held &&
                            bytes_of(job.password()) == synthetic_password &&
                            bytes_of(job.token()) == synthetic_token &&
                            r.released_regions().empty(),
                        "Permit, password and code/token kept while the borrow lives");
            }
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Permit released after return");
            r.wait([&] { return r.released_regions().size() >= 2; }, "Job released");
            require(r.two_wiped_regions(synthetic_password.size(), synthetic_token.size()),
                    "Both whole allocations wiped once");
            require(r.producers->calls['E'] == 0 && port_storage(r) == 0, "No mutation");
        });
    }
    // E27 (ER27 l.275, X3 l.242) on the real path: a stop with an admitted original leaves
    // nothing of it in memory; both allocations wiped; the stored epochs unchanged.
    void RealE27_stop_drains() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            const auto facts = r.store.facts();
            r.stop();
            ended_with(q, AuthFailure::stopping, "The original ends stopping");
            const auto a = r.inspect_auth();
            require(a.requests == 0 && a.jobs == 0 && !a.permit_held, "Nothing resurrects");
            require(r.two_wiped_regions(synthetic_password.size(), synthetic_token.size()),
                    "Both allocations wiped");
            require(r.store.facts() == facts && r.accounts() == seeded_accounts,
                    "Ordinary epochs unchanged");
        });
    }
    // W25 (ER25 l.273, §5 "Job input" l.229, X2 l.241) on the real path, two regions (Q3 A): the
    // job input is wiped whole after its final borrower, on cancellation and on stop during a
    // borrow; until then both regions keep their bytes.
    void RealW25_job_wipe_data() { W25_job_wipe_data(); }
    void RealW25_job_wipe() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            auto q = r.admit(p, purpose("initial_owner"));
            if (kind == "cancel") {
                q.cancel();
                r.wait([&] { return r.released_regions().size() >= 2; }, "Job released");
                return require(
                    r.two_wiped_regions(synthetic_password.size(), synthetic_token.size()),
                    "Both whole allocations wiped once");
            }
            {
                auto job = ok(q.job(), "Borrow");
                r.instance->request_stop();
                r.wait([&] { return q.status().state == auth::RequestState::ended; },
                       "The original ends");
                require(r.released_regions().empty() &&
                            bytes_of(job.password()) == synthetic_password &&
                            bytes_of(job.token()) == synthetic_token,
                        "Kept until the borrower returns");
            }
            r.wait([&] { return r.released_regions().size() >= 2; }, "Job released");
            require(r.two_wiped_regions(synthetic_password.size(), synthetic_token.size()),
                    "Both whole allocations wiped once");
        });
    }

    // Kept rows the author's check moved to converted (kept-rows.md): their oracle reads an
    // admission or job fact (1129.6, 1129.8). D28 and T06 (outcome_unknown) rerun unchanged.
    void RealD28_lifetime_unchanged() {
        RealInput real;
        D28_lifetime_unchanged();
    }
    void RealT06_settlement_data() { T06_settlement_data(); }
    void RealT06_settlement() {
        RealInput real;
        T06_settlement();
    }
    // G01 (G1 l.136, G11 l.160) on the real path: an incomplete registration or a value outside
    // the compiled purposes admits nothing; the IO reservation is released whole (R2) and no
    // P15 or producer is called.
    void RealG01_registration_data() { G01_registration_data(); }
    void RealG01_registration() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            const auto unknown = static_cast<GuardedPurpose>(13);
            r.compose = [&](auth::GuardedPorts &gp) {
                if (kind == "no_dispatcher")
                    gp.dispatchers.erase(GuardedPurpose::initial_owner);
                else if (kind == "null_dispatcher")
                    gp.dispatchers[GuardedPurpose::initial_owner] = nullptr;
                else
                    gp.dispatchers[unknown] = r.guarded;
            };
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            const auto id = kind == "unknown_key" ? unknown : GuardedPurpose::initial_owner;
            const auto o = outcome(r.begin_guarded(p, id));
            implemented(o, "Admission under an incomplete or unknown registration");
            if (kind == "unknown_key")
                require(o.refusal.has_value(), "An unknown registration admits nothing");
            else
                require(o.refusal == AuthFailure::unavailable,
                        "Missing registration: unavailable before access (G11)");
            r.guarded_reservation_released(b, synthetic_password.size(), synthetic_token.size(),
                                           "R2: nothing of the original remains");
            require(r.keys->calls == 0 && r.producers->total() == 0, "No P15 or producer call");
        });
    }
    // T02 (ER21) on the real path: a known rollback of the final stage undoes every staged
    // change, ends the original with no retry, and both candidate regions are wiped whole.
    void RealT02_er21() {
        scenario([] {
            GuardedRig r;
            r.input.username = "newuser";
            r.producers->binding_result = LW::stale;
            real_start(r);
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            const auto &s = r.run(
                q, m.final,
                [&](auth::EnrollmentExecution &e, auto) {
                    (void)value(e.insert_bound_account(unkeyed()), "P3");
                    (void)value(
                        e.replace_bound_local_credential(std::nullopt, unkeyed_next(), unkeyed()),
                        "P5");
                    (void)e.compare_exchange_original_binding(std::nullopt, {});
                    return envelope();
                },
                "Final");
            require(s.transaction == TransactionOutcome::rolled_back, "Known rollback");
            require(r.accounts() == seeded_accounts && r.credentials() == seeded_credentials,
                    "ALL staged changes undone");
            require(q.status().state == auth::RequestState::ended && r.guarded->bodies == 2,
                    "The original ends; no automatic retry");
            r.wait([&] { return r.released_regions().size() >= 2; }, "Job released");
            require(r.two_wiped_regions(synthetic_password.size(), synthetic_token.size()),
                    "Both candidate regions wiped");
        });
    }
    // T03 (ER33, G7) on the real path: after a known rollback of the final stage no further
    // stage runs; both regions are wiped after drain.
    void RealT03_er33() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const auto &m = purpose("initial_owner");
            auto q = r.admit(p, m);
            committed(r.run(q, m.select, noop(), "Selection"), "Selection commits");
            GuardedAccess::inject_installation_read(*r.auth_host, RF::unavailable);
            not_committed(r.run(q, m.final, noop(), "Final"), "Final rolls back");
            require(
                outcome(q.try_guarded_stage(m.final, payload("again"))).refusal.has_value() &&
                    outcome(q.try_guarded_stage(m.select, payload("again"))).refusal.has_value(),
                "Repeat refuses");
            require(r.guarded->bodies == 2, "No restart and no third stage");
            r.wait([&] { return r.released_regions().size() >= 2; }, "Job released");
            require(r.two_wiped_regions(synthetic_password.size(), synthetic_token.size()),
                    "Both candidate regions erased after drain");
        });
    }

    // ---- #1266 new rows N1-N13 (design.md §6; N2 as corrected by 1266.1, N3 admission (Q5 A)).
    // The Qt lane drives the hook on the peer's IO owner, as #1129's Qt lane does; the native
    // lane rows are in tests/session_010/auth_hook_tests.cpp. ----
    // N1 (§R4 steps 3-5, §R5, GE l.229, G5): password 61 00 62 and code "c0de01" with selection
    // s and username u: the IO step reserves (one permit acquisition, on IO), Qt admits M1 with
    // no further acquisition, and the worker borrows exactly those bytes.
    void N01_guarded_admission() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const std::string password("a\0b", 3), code = "c0de01";
            const auto pin = r.policy->acquire();
            const auto b = r.before();
            auto io = r.guarded_io_step(p, tg::tk_body("s", "u", password, code), pin, pin);
            require(io.handoff.job.pending() && r.port->calls.load() == b.calls + 1 &&
                        r.guarded_grammar->measured.load() == 1 &&
                        r.guarded_grammar->decoded.load() == 1,
                    "The IO step reserved the job after one pass 1 and one pass 2");
            const auto at_io = r.inspect_auth();
            require(at_io.permit_acquisitions == b.a.permit_acquisitions + 1 && at_io.permit_held,
                    "One permit acquisition, on IO");
            auto q = ok(qt_guarded(r, io), "Qt admits M1");
            const auto a = r.inspect_auth();
            require(a.permit_acquisitions == b.a.permit_acquisitions + 1 &&
                        a.requests == b.a.requests + 1 && a.jobs == b.a.jobs + 1,
                    "No acquisition on Qt; one request and one job");
            const auto l = AuthAccess::requests(*r.auth_host);
            const auto g = GuardedAccess::leaves(*r.auth_host);
            require(l.size() == 1 && l[0].selection == "s" && g.size() == 1 &&
                        g[0].username == std::optional<std::string>("u") &&
                        g[0].guarded == GuardedPurpose::initial_owner,
                    "Selection s and username u are bound to the M1 original");
            {
                auto job = ok(q.job(), "The worker borrows the job");
                require(bytes_of(job.password()) == password, "password() is exactly 61 00 62");
                require(bytes_of(job.token()) == code, "token() is exactly the six code bytes");
            }
            require(r.released_regions().size() == b.regions, "Nothing released while admitted");
        });
    }
    // N2 (GE l.229, ER15 l.263, §R5 item 11; advisor 1266.1 erratum): a 256-byte code is admitted
    // and token() holds all 256 bytes; a 257-byte code is refused by the port before any
    // allocation, try_begin_guarded answers resource_limit and every counter equals its value
    // before (no permit acquisition or release, no request, record or region).
    void N02_code_cap_data() {
        QTest::addColumn<int>("size");
        QTest::newRow("code_256") << 256;
        QTest::newRow("code_257") << 257;
    }
    void N02_code_cap() {
        QFETCH(int, size);
        scenario([size] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const std::string code(static_cast<std::size_t>(size), 'k');
            const auto pin = r.policy->acquire();
            const auto b = r.before();
            auto io = r.guarded_io_step(
                p, tg::tk_body("c1", std::nullopt, synthetic_password, code), pin, pin);
            if (size == 257) {
                r.guarded_port_refused(b, 0, "257 bytes: the port refused before any allocation");
                refused(qt_guarded(r, io), AuthFailure::resource_limit,
                        "try_begin_guarded answers resource_limit");
                require(r.same_leaves(b) && r.port->calls.load() == b.calls + 1 &&
                            r.keys->calls == 0,
                        "Every counter equals its value before");
                return;
            }
            auto q = ok(qt_guarded(r, io), "256 bytes: admitted");
            auto job = ok(q.job(), "Borrow");
            require(bytes_of(job.token()) == code, "token() holds the whole 256 bytes");
        });
    }
    // N3 (GE l.229 by analogy to C:486; advisor 1266.1 Q5 A): an empty code is admitted with a
    // one-byte region of length 0; the host makes no format decision. On cancellation both
    // regions are released whole: 12 bytes and 1 byte, all zero.
    void N03_empty_code() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const auto pin = r.policy->acquire();
            auto io = r.guarded_io_step(p, tg::tk_body("c1", std::nullopt, synthetic_password, ""),
                                        pin, pin);
            auto q = ok(qt_guarded(r, io), "An empty code is admitted");
            {
                auto job = ok(q.job(), "Borrow");
                require(job.token().empty() && bytes_of(job.password()) == synthetic_password,
                        "token() has length 0");
            }
            q.cancel();
            r.wait([&] { return r.released_regions().size() >= 2; }, "Job released");
            require(r.two_wiped_regions(synthetic_password.size(), 0),
                    "A one-byte code region, wiped whole with the password region");
        });
    }
    // N4 (§R4 step 4, C:483) through the host's port: pass 2 writes both regions, then fails;
    // both are released whole and all zero and the reservation is released before the IO step
    // returns; the handoff carries no job, so the Qt step answers unavailable (item 9).
    void N04_pass2_failure() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            r.guarded_grammar->fail_decode = true;
            auto p = r.peer();
            const auto b = r.before();
            auto io = r.guarded_io_step(p);
            require(!io.handoff.job.pending() && r.guarded_grammar->decoded.load() == 1,
                    "Pass 2 ran once and the handoff carries no job");
            r.guarded_reservation_released(b, synthetic_password.size(), synthetic_token.size(),
                                           "Both regions released whole, all zero, at IO");
            refused(qt_guarded(r, io), AuthFailure::unavailable, "No reserved job: item 9");
            require(r.inspect_auth().permit_acquisitions == b.a.permit_acquisitions + 1 &&
                        r.released_regions().size() == b.regions + 2,
                    "The Qt step reserves nothing more");
        });
    }
    // N5 (§R4 step 1, C:299-300): a null, superseded or suspended pin at IO, or a raw body of
    // 4097 bytes: no pass 1, no reservation, no job; the Qt step answers unavailable and
    // reserves nothing. Control: on the same rig a current pin and a valid body reserve.
    void N05_refused_at_io_data() {
        QTest::addColumn<QString>("kind");
        for (const char *k : {"null_pin", "superseded", "suspended", "body_4097"})
            QTest::newRow(k) << QString(k);
    }
    void N05_refused_at_io() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const auto pin = r.policy->acquire();
            sp::Pin scope = pin, current = pin;
            auto body = r.tk_input();
            if (kind == "null_pin")
                scope = current = nullptr;
            else if (kind == "superseded") {
                r.publish_g2();
                current = r.policy->acquire();
            } else if (kind == "suspended")
                current = nullptr;
            else {
                body = tg::tk_body("c1", std::nullopt, std::string(4097 - 16, 'x'), "c0de01");
                require(body.size() == 4097, "A raw body of 4097 bytes");
            }
            const auto b = r.before();
            auto io = r.guarded_io_step(p, body, scope, current);
            require(!io.handoff.job.pending() && r.guarded_grammar->measured.load() == 0 &&
                        r.guarded_grammar->decoded.load() == 0,
                    "No pass 1 and no job");
            r.clean(b, "No reservation");
            refused(qt_guarded(r, io), AuthFailure::unavailable, "The Qt step answers unavailable");
            r.clean(b, "Nothing reserved");
            const auto now = r.policy->acquire();
            auto control = r.guarded_io_step(p, r.tk_input(), now, now);
            require(control.handoff.job.pending() && r.port->calls.load() == b.calls + 1,
                    "Control: a current pin and a valid body reserve on the guarded route");
        });
    }
    // N6 (GE G1 l.136, §R5 item 9, R600C-7): a guarded job at try_begin_auth and a login job at
    // try_begin_guarded are no reservation: unavailable, the job wiped whole and released before
    // the call returns. Control (login row): a guarded job on the same rig is admitted for M1.
    void N06_wrong_kind_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("guarded_at_auth") << "guarded_at_auth";
        QTest::newRow("login_at_guarded") << "login_at_guarded";
    }
    void N06_wrong_kind() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            if (kind == "guarded_at_auth") {
                auto io = r.guarded_io_step(p);
                require(io.handoff.job.pending(), "The guarded IO step reserved a guarded job");
                refused(r.auth_host->try_begin_auth(std::move(io.token), io.handoff,
                                                    auth::AuthPurpose::sign_in),
                        AuthFailure::unavailable, "A guarded job is no login reservation");
                r.guarded_reservation_released(b, synthetic_password.size(), synthetic_token.size(),
                                               "The guarded job released whole before return");
                return require(r.consumer->bodies == 0, "No login stage");
            }
            const auto pin = r.policy->acquire();
            auto io = r.io_step(p, tg::tg_body("c1", synthetic_password), pin, pin);
            require(io.handoff.job.pending(), "The login IO step reserved a login job");
            refused(qt_guarded(r, io), AuthFailure::unavailable,
                    "A login job is no reservation for a guarded original");
            r.reservation_released(b, synthetic_password.size(),
                                   "The login job released whole before return");
            require(r.keys->calls == 0, "No P15 call");
            auto q = ok(r.begin_guarded(p, GuardedPurpose::initial_owner),
                        "Control: a guarded job is admitted for M1");
            require(r.keys->calls == 1, "One P15 call for the control");
        });
    }
    // N7 (GE G2 l.137, §R4 interim, C1266-1/-2): the production shape (no guarded decoder): a
    // guarded POST gets no job and no port call; try_begin_guarded answers unavailable,
    // reserves nothing and calls no P15. Control: with the decoder the same body reserves.
    void N07_production_shape() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            const auto pin = r.policy->acquire();
            const auto b = r.before();
            auto io = r.guarded_io_step(p, r.tk_input(), pin, pin, false);
            require(!io.handoff.job.pending() && r.port->calls.load() == b.calls,
                    "No guarded decoder: no job and no port call");
            const auto before = r.instance->inspect();
            refused(qt_guarded(r, io), AuthFailure::unavailable, "Production shape: unavailable");
            r.nothing_reserved(before, "Reserves nothing");
            require(r.keys->calls == 0, "P15 not called");
            auto control = r.guarded_io_step(p);
            require(control.handoff.job.pending() && r.port->calls.load() == b.calls + 1,
                    "Control: with the guarded decoder the same body reserves");
        });
    }
    // N9 (GE l.229, X2 l.241, ER25 l.273): a worker borrows, then the original is cancelled or
    // the host stops: both regions keep their bytes while borrowed; after the return exactly two
    // regions are released, each whole and all zero.
    void N09_borrow_then_end_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("cancel") << "cancel";
        QTest::newRow("stop") << "stop";
    }
    void N09_borrow_then_end() {
        QFETCH(QString, kind);
        scenario([kind] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            auto q = r.admit(p, purpose("initial_owner"));
            {
                auto job = ok(q.job(), "Borrow");
                if (kind == "cancel")
                    q.cancel();
                else
                    r.instance->request_stop();
                r.wait([&] { return q.status().state == auth::RequestState::ended; },
                       "The original ends");
                require(r.released_regions().empty() &&
                            bytes_of(job.password()) == synthetic_password &&
                            bytes_of(job.token()) == synthetic_token,
                        "Both regions kept, bytes intact, while borrowed");
            }
            r.wait([&] { return r.released_regions().size() >= 2; }, "Job released");
            require(r.two_wiped_regions(synthetic_password.size(), synthetic_token.size()),
                    "Exactly two regions released, each all zero");
        });
    }
    // N11 (C:285, ER16 l.264): a login holds the permit; a guarded M1 POST: the port records
    // busy, no pass 2 and no region; try_begin_guarded answers busy; nothing changed.
    void N11_login_holds_permit() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            auto login = r.AuthRig::admit(p, false); // its job holds the permit
            auto p2 = r.peer();
            const auto b = r.before();
            auto io = r.guarded_io_step(p2);
            r.guarded_port_refused(b, 0, "The port records busy; no pass 2, no region");
            refused(qt_guarded(r, io), AuthFailure::busy, "try_begin_guarded answers busy");
            require(r.same_leaves(b) && r.keys->calls == 0, "Nothing changed");
        });
    }
    // N12 (§R4, latched sentence): the policy latched, not suspended: the decode runs at IO and
    // the job is reserved; the Qt step answers unavailable; both regions are wiped and the
    // permit released before any stage.
    void N12_latched() {
        scenario([] {
            GuardedRig r;
            real_start(r);
            auto p = r.peer();
            std::vector<sp::Pin> held;
            const auto pin = latch(r, held);
            require(r.policy->acquire() == nullptr, "The policy latched");
            const auto b = r.before();
            auto io = r.guarded_io_step(p, r.tk_input(), pin, pin);
            require(io.handoff.job.pending() && r.guarded_grammar->decoded.load() == 1,
                    "Decode at IO and the job is reserved");
            refused(qt_guarded(r, io), AuthFailure::unavailable, "Latched: unavailable");
            r.guarded_reservation_released(b, synthetic_password.size(), synthetic_token.size(),
                                           "Both regions wiped, the permit released");
            require(r.guarded->bodies == 0 && r.keys->calls == 0, "No stage and no P15");
        });
    }
    // N13 (1129.4 Q3 pattern; GE G5, P15): the same M1 input on the real and the simulated path
    // gives equal leaves (n13-leaves.md), leaf by leaf, right after admission; token() holds the
    // code only on the real path. Each path runs in its own process (one host per process).
    void N13_real_equals_simulated_data() {
        QTest::addColumn<bool>("username");
        QTest::newRow("username") << true;
        QTest::newRow("no_username") << false;
    }
    void N13_real_equals_simulated() {
        QFETCH(bool, username);
        const auto path = qEnvironmentVariable("API014_N13_PATH");
        if (!path.isEmpty()) { // a child process: one path
            scenario([&] {
                for (const auto &line : n13_path(path == "real", username))
                    std::printf("N13TRACE %s\n", line.c_str());
                std::fflush(stdout);
            });
            return;
        }
        scenario([&] {
            const auto simulated =
                child_run("N13_real_equals_simulated", "API014_N13_PATH", "simulated");
            const auto real = child_run("N13_real_equals_simulated", "API014_N13_PATH", "real");
            require(simulated.size() == 1 && real.size() == 1, "N13: both paths traced");
            if (simulated[0] != real[0])
                throw AssertionFailure("N13 differs: simulated [" + simulated[0] + "] real [" +
                                       real[0] + "]");
        });
    }
};
QTEST_GUILESS_MAIN(Api014Tests)
#include "guarded_tests.moc"
