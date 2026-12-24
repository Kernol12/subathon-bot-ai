// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "reviewed_decision_cases.hpp"

// #1611, reviewed_credit.hpp revision 3. Refs, units and closure kinds are written here from that
// header and rule-chain-state-v1 §3 to §6, never with the server's helpers.
namespace api009a4::attempt {
using namespace decision;
using RS = rc::ResumeStatus;
using Attempted = ReviewFixture::Attempted;
using Stage = ReviewFixture::Stage;
using At = std::function<void(const SqliteWorkSession *)>;
struct Crash {}; // The simulated process ends here.

inline const Stage idle{}, done{Tx::committed, WorkError::none},
    undone{Tx::rolled_back, WorkError::not_committed},
    thrown{Tx::rolled_back, WorkError::work_exception},
    late{Tx::committed, WorkError::work_exception},
    unknown{Tx::outcome_unknown, WorkError::uncertain_outcome};
inline const QString attempts = "subathon_rule_chain_attempts",
                     closures = "subathon_rule_chain_closures";
inline const Checks twice = [] {
    auto out = all;
    out.insert(out.end(), all.begin(), all.end());
    return out;
}();

inline qint64 changes(const SqliteWorkSession &s) {
    return s.execute({"SELECT total_changes()", {}}).front().front().toLongLong();
}
// One attempt of the chain. kind is -1 while it is open.
struct Unit {
    int number, kind = -1;
    QByteArray decision{};
};

struct Try : Rig {
    std::map<Step, At> on; // What the next call meets at a step. Dropped after the call.
    std::vector<Step> seen;
    std::optional<qint64> wrote; // Rows changed since crash(), read where the process ended.

    explicit Try(const QByteArray &file = goals(), int bits = 250) : Rig(file, bits) {
        r.q.intent = I::accept;
        consent();
    }
    template <class Call> auto probe(Call call) {
        r.checks.clear();
        r.judged.reset();
        r.attempt.reset();
        r.resumeChecks = 0;
        seen.clear();
        extra().at = [this](Step step, const SqliteWorkSession *s) {
            seen.push_back(step);
            if (const auto f = on.find(step); f != on.end())
                f->second(s);
        };
        auto a = call(StartRig::lookup(q.account.principal_ref.front()));
        extra().at = {};
        on.clear();
        return a;
    }
    Attempted attempt(D status) {
        const auto asked = q;
        auto a = probe([&](auto proof) {
            return ReviewFixture::attempt(*c.rules, asked, proof, r.absent ? nullptr : &r);
        });
        if (a.status != status)
            require(false,
                    QString("attempt status %1, expected %2").arg(int(a.status)).arg(int(status)));
        require(a.details.has_value() ==
                    (status == D::stale || status == D::held || status == D::finished),
                "only the documented facts");
        return a;
    }
    // Refused before the attempt: nothing is written and the read ended normally.
    Attempted refused(D status, const Checks &checks = all) {
        const auto image = c.r.image();
        const auto n = r.changes();
        auto a = attempt(status);
        require(c.r.image() == image && r.changes() == n, "no preflight write");
        require(r.checks == checks && a.attempt == (checks.empty() ? idle : undone) &&
                    a.work == idle && a.closure == idle && a.unit.empty() && !a.prepared,
                "refused in the first read");
        return a;
    }
    // Only the attempt is committed before the work. The work leaves nothing and its kind 0 is the
    // only later change. `drift` changes facts between the two, while the writer is idle.
    Attempted closes(D status, const Edit &drift = {}) {
        std::map<QString, SqlRows> kept;
        const auto n = r.changes();
        qint64 m{};
        on[Step::attempt] = [n](auto *s) { require(changes(*s) == n + 1, "one attempt row"); };
        on[Step::between] = [&](auto *) {
            if (drift)
                drift(*this);
            kept = tables();
            m = r.changes();
        };
        on[Step::prepared] = [&](auto *s) { require(changes(*s) == m, "no write in the work"); };
        on[Step::closure] = [&](auto *s) { require(changes(*s) == m + 1, "one closure row"); };
        auto a = attempt(status);
        auto after = tables();
        require(!kept.empty() && after[closures].size() == kept[closures].size() + 1,
                "the work ran after the attempt and was closed");
        after[closures] = kept[closures];
        require(after == kept && r.changes() == m + 1, "nothing but the closure");
        require(a.attempt == done && a.work == undone && a.closure == done &&
                    a.prepared == (status == D::write_failed) && r.checks == twice,
                "both checks and three known outcomes");
        return a;
    }
    // Reads the rows changed so far, then ends the simulated process.
    void crash(Step step) {
        wrote.reset();
        on[step] = [this, n = r.changes()](auto *s) {
            if (s)
                wrote = changes(*s) - n;
            throw Crash{};
        };
    }
    void lost(Fault fault) {
        require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *c.r.writer, fault) == StorageError::none,
                "lose the next acknowledgement");
    }
    // The new process opens a copy, because the old path stays latched.
    void copied() {
        lane.reset();
        c.rules.reset();
        c.r.stop();
        c.r.db = restart_store::copy(c.r.db);
        c.launch();
        enter();
    }
    void halted() {
        require(c.turn(Outcome::stopped) && r.call().status == S::unavailable, "no further turn");
        attempt(D::unavailable);
        resume(RS::unavailable);
    }

    // The whole chain of receipt 1, and its contribution still pending without any credit.
    void chain(const std::vector<Unit> &units) {
        const QByteArray root = "rule-intake:1";
        SqlRows expected;
        for (const auto &u : units)
            expected.append({QByteArray("I"), root, "U" + QByteArray::number(u.number), 0, root,
                             num(1), root, u.kind, u.decision});
        require(c.r.inspect("SELECT a.installation_ref,a.root_ref,a.unit_ref,a.purpose,"
                            "a.anchor_ref,a.receipt_id,a.normalized_occurrence_ref,"
                            "ifnull(c.kind,-1),ifnull(c.decision_ref,X'') FROM " +
                            attempts + " a LEFT JOIN " + closures +
                            " c USING(installation_ref,root_ref,unit_ref) "
                            "WHERE a.receipt_id=X'0000000000000001' ORDER BY a.unit_ref") ==
                    expected,
                "attempts and closures");
        pair(0, 3, 1, int(units.size()));
        require(!c.r.count("subathon_review_work") && !c.r.count("subathon_review_entries") &&
                    c.head().timer.main_remaining_ms == 80000,
                "no decision, key or credit");
    }
    void visible() {
        r.q.previous.reset();
        r.expect(S::needs_resume);
    }

    // Resume. An authorized answer names the verified pair and the exact stored unit.
    template <class Call> rc::ResumeReply recovery(RS status, const std::string &unit, Call call) {
        auto a = probe(call);
        if (a.status != status)
            require(false,
                    QString("resume status %1, expected %2").arg(int(a.status)).arg(int(status)));
        const bool facts = status == RS::open || status == RS::resumed || status == RS::repeated;
        auto same = [&](const std::optional<rc::AttemptFacts> &v) {
            return v && v->subject.cid == q.subject.cid &&
                   v->subject.receipt == q.subject.receipt && v->unit == unit;
        };
        require(a.attempt.has_value() == facts && r.resumeChecks == r.checks.size() &&
                    (!facts || (r.checks == all && same(a.attempt) && same(r.attempt))),
                "separate permission and the exact unit");
        return a;
    }
    rc::ResumeReply resume(RS status, const std::string &unit = "U1",
                           const std::string &ref = "r1") {
        const rc::ResumeRequest ask{q.account, q.subject, unit, ref};
        return recovery(status, unit, [&](auto proof) {
            return c.rules->resume_review(ask, proof, r.absent ? nullptr : &r);
        });
    }
    void unchanged(const std::function<rc::ResumeReply()> &call, const Checks &checks) {
        const auto image = c.r.image();
        const auto n = r.changes();
        const auto a = call();
        require(c.r.image() == image && r.changes() == n && r.checks == checks &&
                    Stage{a.transaction, a.error} == (checks.empty() ? idle : undone),
                "read only");
    }
    void look(RS status = RS::open, const Checks &checks = all, const std::string &unit = "U1") {
        unchanged(
            [&] {
                return recovery(status, unit, [&](auto proof) {
                    return c.rules->review_attempt(q.account, q.subject, proof, &r);
                });
            },
            checks);
    }
    void keeps(RS status, const Checks &checks = all, const std::string &unit = "U1",
               const std::string &ref = "r1") {
        unchanged([&] { return resume(status, unit, ref); }, checks);
    }
    // The decision audit of r1. Its principal lives in memory only (#1112).
    void audited(const std::optional<std::string> &principal) {
        const auto review = std::get<RuleReview>(c.rules->review());
        std::vector<rs::Audit> found;
        for (const auto &a : review.audits.value())
            if (a.kind == rs::AuditKind::decision)
                found.push_back(a);
        require(found.size() == 1 && found[0].ref == "r1" && found[0].principal == principal &&
                    found[0].chain && found[0].chain->installation == "I" &&
                    found[0].chain->root == "rule-intake:1",
                "one audited decision");
    }
    void closed(const std::string &unit = "U1") {
        auto kept = tables();
        const auto n = r.changes();
        const auto a = resume(RS::resumed, unit);
        auto after = tables();
        after[closures] = kept[closures];
        require(after == kept && r.changes() == n + 1 && a.transaction == Tx::committed &&
                    a.error == WorkError::none,
                "one acknowledged closure");
    }
};
using Case = std::function<void(Try &)>;

// D, K. One changed fact, met by the first check or, with the attempt stored, by the second.
struct Drift {
    D status;
    Edit change;
    std::vector<R> blockers{};
    QByteArray file = goals();
    int bits = 250;
    Edit before{};
};
inline void drift(bool work, const Drift &d) {
    Try x(d.file, d.bits);
    if (d.before)
        d.before(x);
    if (!work)
        d.change(x);
    const auto a = work ? x.closes(d.status, d.change) : x.refused(d.status);
    require(!a.details ||
                (a.details->blockers == d.blockers && (d.blockers.empty() || !a.details->award)),
            "reason, and no amount beside it");
    x.chain(work ? std::vector<Unit>{{1, 0}} : std::vector<Unit>{});
}
// The request is immutable, so the fixture puts another real consent to the second check.
inline void otherConsent(bool work, const std::function<rc::Basis(Rig &)> &other) {
    rc::Basis basis{};
    drift(work, {D::stale,
                 [&](Rig &x) {
                     if (work)
                         x.extra().recheck = basis;
                     else
                         x.q.basis = basis;
                 },
                 {},
                 goals(),
                 250,
                 [&](Rig &x) {
                     basis = other(x);
                     require(basis != x.q.basis, "another consent");
                 }});
}
inline rc::Basis consentOf(Rig &x, const std::string &principal, I intent) {
    const auto mine = x.q;
    x.r.q.account.principal_ref = principal;
    x.r.q.intent = intent;
    x.consent();
    const auto basis = x.q.basis;
    x.use(mine);
    x.r.q.intent = mine.intent;
    return basis;
}
inline void loseUse(Rig &x) {
    x.c.work([](auto &s) {
        const auto trust = combined_permission_graph_trust();
        SqlitePermissionGraphUnit graph(s, "I", trust);
        auto g = std::get<StoredPermissionGraph>(graph.load());
        auto owner =
            std::ranges::find(g.use.accounts, "A", &core::PermissionEditableAccount::account);
        require(owner != g.use.accounts.end() &&
                    std::erase_if(
                        owner->individual_entries,
                        [](auto &e) { return e.operation == "rule.delta.micro_points"; }) == 1 &&
                    graph.replace_use(g.revision, g.use) == PermissionGraphWrite::staged,
                "remove only score USE");
    });
}

// M, O, P. `at` is the last step before the process or an acknowledgement ends, `wrote` the rows
// changed there. `left` is what the restart finds.
struct End {
    D status;
    Stage attempt, work, closure;
    Step at;
    std::optional<qint64> wrote;
    std::vector<Unit> left;
};
inline void ends(Try &x, const End &e) {
    auto kept = x.tables();
    const auto a = x.attempt(e.status);
    require(a.attempt == e.attempt && a.work == e.work && a.closure == e.closure,
            "the outcome of each stage");
    require(!x.seen.empty() && x.seen.back() == e.at && x.wrote == e.wrote, "ended at this step");
    auto after = x.tables();
    for (const auto &name : {attempts, closures})
        after[name] = kept[name];
    require(after == kept, "nothing but the attempt and its closure");
    if (e.status != D::write_failed)
        x.halted();
    if (e.status == D::uncertain)
        x.copied();
    else
        x.reopen();
    x.chain(e.left);
    if (!e.left.empty() && e.left.back().kind < 0)
        return x.visible();
    // No Resume happened, so the first consent is still good.
    x.closes(D::write_failed);
    auto next = e.left;
    next.push_back({int(next.size()) + 1, 0});
    x.chain(next);
}
inline void crashed(Step step, const End &e, Step then = Step::none) {
    Try x;
    x.crash(step);
    if (then != Step::none)
        x.on[then] = x.on.at(step);
    ends(x, e);
}
inline void unacknowledged(Fault fault, const End &e, bool closing = false) {
    Try x;
    if (closing)
        x.on[Step::closing] = [&](auto *) { x.lost(fault); };
    else
        x.lost(fault);
    ends(x, e);
}

// R. A real attempt whose process ended inside the work, read back by the reviewer.
inline void interrupt(Try &x, int unit = 1) {
    x.crash(Step::prepared);
    x.on[Step::closing] = [](auto *) { throw Crash{}; };
    x.attempt(D::needs_resume);
    require(x.wrote == 1, "ended after the second check");
    x.reopen();
    x.look(RS::open, all, "U" + std::to_string(unit));
}
// However the Resume of U1 ends, it credits nothing and asks for a new consent.
inline void recovery(const Case &resume) {
    Try x;
    const auto old = x.q.basis;
    interrupt(x);
    resume(x);
    x.chain({{1, 1, "r1"}});
    x.r.q.previous = old;
    x.r.expect(S::stale);
    x.consent();
}
inline void resumeRolledBack(Step step, qint64 wrote) {
    recovery([=](Try &x) {
        const auto image = x.c.r.image();
        x.crash(step);
        const auto a = x.resume(RS::write_failed);
        require(Stage{a.transaction, a.error} == thrown && x.wrote == wrote &&
                    x.c.r.image() == image,
                "known rollback");
        x.reopen();
        x.chain({{1}});
        x.visible();
        x.closed();
    });
}
inline void resumeDurable(bool lost) {
    recovery([=](Try &x) {
        if (lost)
            x.lost(Fault::lose_next_commit_ack);
        else
            x.crash(Step::resumed);
        const auto a = x.resume(lost ? RS::uncertain : RS::committed_unavailable);
        require(Stage{a.transaction, a.error} == (lost ? unknown : late), "the writer's report");
        x.halted();
        lost ? x.copied() : x.reopen();
        x.audited({});
        x.keeps(RS::repeated);
    });
}

// The rows that an interrupted first attempt leaves, without running one.
inline void orphan(Credit &c, int unit = 1, int receipt = 1) {
    const auto root = "rule-intake:" + QByteArray::number(receipt);
    c.work([&](auto &s) {
        (void)s.execute(
            {"INSERT INTO " + attempts +
                 "(installation_ref,root_ref,unit_ref,purpose,anchor_ref,receipt_id,"
                 "normalized_occurrence_ref) VALUES(X'49',?,?,0,?,?,?)",
             {root, "U" + QByteArray::number(unit), root, num(quint64(receipt)), root}});
    });
}
inline void scope(RS status, const Checks &checks, const Edit &change,
                  const std::string &unit = "U1") {
    Try x;
    orphan(x.c);
    change(x);
    if (unit == "U1")
        x.look(status, checks);
    x.keeps(status, checks, unit);
    const auto &asked = x.r.attempt;
    require(asked.has_value() == (checks.size() > 1) &&
                (!asked || (asked->subject.cid == core::ContributionId{0} &&
                            asked->subject.receipt == core::ReceiptId{1} && asked->unit == "U1" &&
                            asked->decision_ref == "r1")),
            "checked the stored pair and its exact unit");
    x.chain({{1}});
}
inline void denied(C step) {
    scope(RS::denied, Checks(all.begin(), all.begin() + int(step) + 1),
          [=](Rig &x) { x.r.deny = step; });
}

// The generic recovery of a host made of the shipped parts, as in precredit().
struct Generic {
    rs::RootCapture root;
    rule_intake::Arrivals arrivals{"I", root, 1};
    SetupPorts ports;
    ServerFileResolution file;
    ServerFileRuleActions actions{file, ports};
    PermissionGraphRuleAuthority authority{"I", combined_permission_graph_trust()};
    rs::RuleChainHost host;
    explicit Generic(Credit &c)
        : root{c.file.rules, std::vector<std::string>(c.file.rules.data().rules.size(), "A")},
          ports(c), file(c.file), host(*c.r.writer, "I", {arrivals, actions, ports, &authority}) {
        require(host.start() == rs::ChainRefusal::none, "generic host");
    }
    bool offered() const {
        return std::ranges::any_of(host.review().value(), [](const rs::HeldItem &item) {
            return item.receipt == core::ReceiptId{1} && item.attempt_unit == "U1" &&
                   std::ranges::find(item.offers, rs::Offer::resume) != item.offers.end();
        });
    }
    rs::ChainRefusal resume(std::uint64_t receipt = 1, const std::string &unit = "U1") {
        return host.resume({{},
                            core::ReceiptId{receipt},
                            rs::HoldReason::first_unit,
                            {rs::Offer::resume},
                            unit,
                            {},
                            {},
                            rs::ChainRefusal::none},
                           {"g1", "A"});
    }
};
inline void genericReviewed() {
    Try x;
    orphan(x.c);
    const auto image = x.c.r.image();
    Generic g(x.c);
    require(!g.offered(), "no generic offer for a reviewed attempt");
    require(g.resume() == rs::ChainRefusal::not_offered && x.c.r.image() == image,
            "an item built by hand closes nothing");
    x.chain({{1}});
    x.visible();
}
inline void genericLive() {
    Credit c;
    Cheer lane(c, true);
    lane.ready();
    orphan(c);
    Generic g(c);
    require(g.offered() && g.resume() == rs::ChainRefusal::none && !g.offered(), "live Resume");
    require(g.host.step().outcome == Outcome::committed && c.follows(85000), "one live credit");
    // The sequence counts the committed units before this one. The closed attempt left none.
    require(c.r.inspect("SELECT a.unit_ref,ifnull(c.kind,-1),ifnull(c.decision_ref,X''),"
                        "ifnull(u.sequence,-1) FROM " +
                        attempts + " a LEFT JOIN " + closures +
                        " c USING(installation_ref,root_ref,unit_ref) LEFT JOIN "
                        "subathon_rule_chain_units u USING(installation_ref,root_ref,unit_ref) "
                        "ORDER BY a.unit_ref") ==
                SqlRows{{QByteArray("U1"), 1, QByteArray("g1"), -1},
                        {QByteArray("U2"), -1, QByteArray(""), 0}},
            "one fresh live pass");
}

// Damaged: the attempts under the root of held receipt 1 also name live receipt 2 (R1611-8). U2 is
// open and names `open`, the closed U1 names the other one. Neither may be offered or closed.
inline void mixed(int open) {
    Try x;
    x.c.manual(false);
    x.lane->ready(2);
    orphan(x.c);
    orphan(x.c, 2);
    x.r.change("UPDATE " + attempts + " SET receipt_id=X'0000000000000002' WHERE unit_ref=X'" +
               (open == 2 ? "5532" : "5531") + "'");
    x.r.change("INSERT INTO " + closures +
               " SELECT installation_ref,root_ref,unit_ref,0,NULL FROM " + attempts +
               " WHERE unit_ref=X'5531'");
    const auto image = x.c.r.image();
    Generic g(x.c);
    const auto held = g.host.review().value();
    require(std::ranges::all_of(held, [](const auto &item) { return item.offers.empty(); }),
            "no offer for a mixed history");
    require(std::ranges::any_of(held,
                                [](const auto &item) {
                                    return item.reason == rs::HoldReason::history_unavailable &&
                                           !item.chain;
                                }),
            "the damage is listed");
    require(g.resume(open, "U2") == rs::ChainRefusal::not_offered && x.c.r.image() == image,
            "an item built by hand closes nothing");
    if (open == 2) // Its open attempt still blocks the live event.
        require(g.host.step().outcome == Outcome::idle && x.c.r.image() == image, "no live credit");
    x.r.q.previous.reset();
    x.r.expect(S::unavailable);
}

// Many stored events (R1611-1, R1611-2), always with the real limits of one work: 4096 statements
// and 8192 result rows. The rows are prepared while no server runs.
using Table = std::pair<QString, QString>; // with the column that finds the row to copy
inline const std::vector<Table> custody{{"subathon_retained_contexts", "reference"},
                                        {"subathon_receipts", "receipt_id"},
                                        {"subathon_receipt_attempts", "receipt_id"},
                                        {"subathon_contributions", "original_receipt_id"},
                                        {"subathon_intake_entries", "receipt_id"},
                                        {"subathon_rule_intake", "receipt_id"},
                                        {attempts, "receipt_id"}};
inline const std::vector<Table> credited{{"subathon_app_states", "token"},
                                         {"subathon_app_operations", "receipt_id"},
                                         {"subathon_rule_chain_roots", "root_ref"},
                                         {"subathon_rule_chain_captures", "root_ref"},
                                         {"subathon_rule_chain_events", "receipt_id"},
                                         {"subathon_rule_chain_units", "receipt_id"}};
// Copies the rows of receipt `of` as the receipts `first` to `last`, with every row that a foreign
// key needs. Only the values that name the event change.
inline void copies(const SqliteWorkSession &s, int of, int first, int last,
                   const std::vector<Table> &from) {
    const QString number = "unhex(printf('%016x',k.n))", own = "CAST('copy-'||k.n AS BLOB)",
                  root = "CAST('rule-intake:'||k.n AS BLOB)",
                  arrival = "CAST('rule-intake:'||k.n||'/arrival' AS BLOB)";
    const std::map<QString, QString> named{
        {"receipt_id", number},
        {"original_receipt_id", number},
        {"contribution_id", number},
        {"reference", arrival},
        {"opaque_id", own},
        {"intake_ref", own},
        {"operation_ref", own},
        {"token", own},
        {"after_token", own},
        {"root_ref", root},
        {"event_ref", root},
        {"anchor_ref", root},
        {"normalized_occurrence_ref", root},
        {"admission_ref", "CAST('rule-chain.admission:'||k.n AS BLOB)"}};
    for (const auto &[table, key] : from) {
        QStringList columns;
        for (const auto &row :
             s.execute({"SELECT name FROM pragma_table_info('" + table + "') ORDER BY cid", {}})) {
            const auto name = row[0].toString(), column = "t." + name;
            const auto found = named.find(name);
            if (table == "subathon_rule_intake" && name == "capture_ref")
                columns += arrival;
            else if (found == named.end())
                columns += column;
            else
                columns += "CASE WHEN " + column + " IS NOT NULL THEN " + found->second + " END";
        }
        auto original = named.at(key);
        original.replace("k.n", QString::number(of));
        if (key == "token")
            original = "(SELECT after_token FROM subathon_app_operations WHERE receipt_id=" +
                       QString(number).replace("k.n", QString::number(of)) + ")";
        (void)s.execute({"INSERT INTO " + table +
                             " WITH RECURSIVE k(n) AS (VALUES(?) UNION ALL SELECT n+1 FROM k "
                             "WHERE n<?) SELECT " +
                             columns.join(',') + " FROM " + table + " t,k WHERE t." + key + "=" +
                             original,
                         {first, last}});
    }
}
// 300 credited events and 39 live ones with an open first attempt. The last of these is also the
// last root, so its Resume meets every other one first.
inline void crowdedLive() {
    Credit c;
    {
        Cheer lane(c, true);
        lane.ready();
        require(c.enter().status == rs::ChainRefusal::none && c.turn(Outcome::committed),
                "one real credit");
        lane.ready(2);
    }
    orphan(c, 1, 2);
    c.rules.reset();
    c.r.stop();
    seed::commit(c.r.db, [](auto &s) {
        copies(s, 1, 1000, 1298, custody);
        copies(s, 1, 1000, 1298, credited);
        copies(s, 2, 9001, 9038, custody);
    });
    require(c.r.count("subathon_rule_chain_roots") == 300 && c.r.count(attempts) == 339 &&
                c.r.inspect("SELECT phase,count(*) FROM subathon_rule_intake GROUP BY phase") ==
                    SqlRows{{2, 39}, {4, 300}} &&
                !c.r.count(closures),
            "300 credited and 39 open live events");
    c.launch();
    Generic g(c);
    qint64 before{}, after{};
    c.work([&](auto &s) { before = changes(s); });
    const auto refusal = g.resume(9038);
    require(refusal == rs::ChainRefusal::none,
            QString("live Resume beside many events: refusal %1").arg(int(refusal)));
    c.work([&](auto &s) { after = changes(s); });
    require(
        after == before + 1 &&
            c.r.inspect("SELECT root_ref,unit_ref,kind,decision_ref FROM " + closures) ==
                SqlRows{{QByteArray("rule-intake:9038"), QByteArray("U1"), 1, QByteArray("g1")}},
        "exactly one closure and no other change");
}
// Held contribution 1 has an open attempt `unit` beside `fill`. A restart must still reach it.
inline void crowdedRestart(int unit, int all,
                           const std::function<void(const SqliteWorkSession &)> &fill) {
    Try x;
    orphan(x.c, unit);
    x.lane.reset();
    x.c.rules.reset();
    x.c.r.stop();
    seed::commit(x.c.r.db, fill);
    require(x.c.r.count(attempts) == all && x.c.r.count(closures) == all - 1 &&
                !x.c.r.count("subathon_rule_chain_roots"),
            "one open attempt beside the closed ones");
    x.c.launch();
    x.enter();
    x.visible();
    const auto held = std::get<RuleReview>(x.c.rules->review()).held;
    require(held && std::ranges::none_of(*held,
                                         [](const rs::HeldItem &item) {
                                             return std::ranges::find(item.offers,
                                                                      rs::Offer::resume) !=
                                                    item.offers.end();
                                         }),
            "a readable general list without a Resume");
    const auto open = "U" + std::to_string(unit);
    x.closed(open);
    require(x.c.r.inspect("SELECT root_ref,unit_ref,decision_ref FROM " + closures +
                          " WHERE kind<>0") ==
                SqlRows{{QByteArray("rule-intake:1"), QByteArray::fromStdString(open),
                         QByteArray("r1")}},
            "closed exactly this attempt");
}

// X. Nothing is read for an input that breaks a limit or ends inside a character.
inline void input(const std::function<void(rc::DecisionRequest &)> &change) {
    Try x;
    change(x.q);
    x.r.q.account = x.q.account;
    x.refused(D::unavailable, {});
    x.chain({});
}
inline void conflicting() {
    Try x;
    const auto accept = x.q;
    x.r.q.intent = I::reject;
    x.consent();
    x.reject();
    const auto kept = x.decisions();
    x.r.q.intent = I::accept;
    x.q = accept;
    x.refused(D::conflict);
    require(x.r.judged && x.same(*x.r.judged), "asked for the stored Reject, without effects");
    require(x.decisions() == kept, "the first decision stays");
}
inline void nested() {
    Try x;
    orphan(x.c);
    const auto image = x.c.r.image();
    const Stage busy{Tx::not_started, WorkError::busy};
    x.c.work([&](auto &) {
        const auto a = x.attempt(D::unavailable);
        require(a.attempt == busy && a.work == idle && a.closure == idle && x.r.checks.empty(),
                "no nested attempt");
        const auto b = x.resume(RS::unavailable);
        require(Stage{b.transaction, b.error} == busy && x.r.checks.empty(), "no nested Resume");
    });
    require(x.c.r.image() == image, "nothing written");
}

struct Row {
    std::string name;
    std::function<void()> run;
};
// One row per example and variant of the contract and the #1611 brief.
inline const std::vector<Row> rows = [] {
    std::vector<Row> out;
    auto row = [&](std::string name, std::function<void()> run) {
        out.push_back({std::move(name), std::move(run)});
    };
    for (const bool work : {false, true}) {
        const std::string d = work ? "D_work_" : "D_first_";
        auto consent = [&](const char *name, std::function<rc::Basis(Rig &)> other) {
            row(d + name, [=] { otherConsent(work, other); });
        };
        auto change = [&](const char *name, const Drift &f) {
            row(d + name, [=] { drift(work, f); });
        };
        consent("basis", [](Rig &x) {
            auto basis = x.q.basis;
            basis[0] ^= 1;
            return basis;
        });
        consent("reviewer", [](Rig &x) { return consentOf(x, "A", I::accept); });
        consent("verb", [](Rig &x) { return consentOf(x, "B", I::reject); });
        consent("file", [](Rig &) { return Try(goals(3, 5)).q.basis; });
        change("grant", {D::stale, [](Rig &x) { grant(x.c, false); }});
        change("pause", {D::stale, [](Rig &x) { x.c.manual(false); }});
        change("crossing", {D::stale,
                            [](Rig &x) { x.credit(251); },
                            {},
                            goals(),
                            250,
                            [](Rig &x) {
                                x.c.manual(false);
                                x.consent();
                            }});
        change("author_use", {D::held, loseUse, {R::author_use}});
        change("author_grant", {D::held, [](Rig &x) { grant(x.c, true); }, {R::author_grant}});
        change("end", {D::finished, later, {R::finished}, ending(), 249});
        auto proposes = [](P p) { return [=](Rig &x) { x.extra().proposal = p; }; };
        change("group", {D::unsupported, proposes(P::group)});
        change("unknown", {D::unsupported, proposes(P::unknown)});
        change("generated", {D::unsupported, proposes(P::generated)});
    }

    auto guard = [&](const char *name, R reason, const Edit &change) {
        row(name, [=] { drift(false, {D::held, change, {reason}}); });
    };
    auto fact = [&](const char *name, R reason, const char *set) {
        const auto sql = QString("UPDATE subathon_contributions SET ") + set;
        guard(name, reason, [=](Rig &x) { x.r.change(sql); });
    };
    row("K_finished", [] { drift(false, {D::finished, later, {R::finished}, ending()}); });
    fact("K_evidence", R::evidence, "payment_evidence=0");
    fact("K_valuation", R::valuation, "monetary=1,missing_rate=1");
    fact("K_settlement", R::settlement, "settlement=0");
    guard("K_recovery", R::recovery, [](Rig &x) { x.extra().recovery = true; });
    guard("K_ordinary", R::ordinary, [](Rig &x) { x.extra().ordinary_version = "one"; });
    guard("K_financial", R::financial, [](Rig &x) { x.extra().financial = true; });
    guard("K_repeated", R::repeated_payment, [](Rig &x) { x.extra().repeated = true; });

    const Unit open{1}, rolledBack{1, 0};
    row("M_attempt", [] {
        crashed(Step::attempt, {D::write_failed, thrown, idle, idle, Step::attempt, 1, {}});
    });
    row("M_attempted", [=] {
        crashed(Step::attempted,
                {D::committed_unavailable, late, idle, idle, Step::attempted, {}, {open}});
    });
    row("M_prepared", [=] {
        crashed(Step::prepared, {D::needs_resume, done, thrown, idle, Step::closing, 1, {open}},
                Step::closing);
    });
    row("O_before", [=] {
        crashed(Step::prepared, {D::needs_resume, done, thrown, thrown, Step::closure, 2, {open}},
                Step::closure);
    });
    row("O_after", [=] {
        crashed(Step::closed,
                {D::committed_unavailable, done, undone, late, Step::closed, {}, {rolledBack}});
    });
    row("O_commit_ack", [=] {
        unacknowledged(Fault::lose_next_commit_ack,
                       {D::uncertain, done, undone, unknown, Step::closure, {}, {rolledBack}},
                       true);
    });
    row("O_rollback_ack", [=] {
        unacknowledged(Fault::lose_next_rollback_ack,
                       {D::uncertain, done, unknown, idle, Step::prepared, {}, {open}});
    });
    row("P_commit_ack", [=] {
        unacknowledged(Fault::lose_next_commit_ack,
                       {D::uncertain, unknown, idle, idle, Step::attempt, {}, {open}});
    });

    row("R_unit", [] { scope(RS::wrong_target, all, [](Rig &) {}, "U2"); });
    row("R_pair", [] { scope(RS::unavailable, admission, [](Rig &x) { x.other(0, 2); }); });
    row("R_phase", [] {
        scope(RS::unavailable, admission, [](Rig &x) {
            x.c.manual(false);
            x.lane->ready(2);
            x.r.q.subject = x.q.subject = {{1}, {2}};
            orphan(x.c, 1, 2);
        });
    });
    row("R_admission", [] { denied(C::admission); });
    row("R_authorize", [] { denied(C::authorize); });
    row("R_disclosure", [] { denied(C::disclose); });
    row("R_unstable", [] {
        scope(RS::unavailable, {C::admission, C::authorize}, [](Rig &x) { x.r.unstable = true; });
    });

    row("R_before", [] { resumeRolledBack(Step::resuming, 0); });
    row("R_insert", [] { resumeRolledBack(Step::resume, 1); });
    row("R_reply", [] { resumeDurable(false); });
    row("R_commit_ack", [] { resumeDurable(true); });
    row("R_repeat", [] {
        recovery([](Try &x) {
            x.closed();
            x.audited("B");
            x.keeps(RS::repeated);
            x.audited("B");
            x.reopen();
            x.keeps(RS::repeated);
            x.audited({});
        });
    });
    row("R_reference", [] {
        recovery([](Try &x) {
            x.closed();
            x.keeps(RS::wrong_target, all, "U1", "r2");
        });
    });
    row("R_newer", [] {
        Try x;
        interrupt(x);
        x.closed();
        x.consent();
        interrupt(x, 2);
        x.keeps(RS::repeated);
        x.chain({{1, 1, "r1"}, {2}});
        x.visible();
    });
    row("R_generic_reviewed", genericReviewed);
    row("R_generic_live", genericLive);
    row("R_mixed", [] {
        mixed(2);
        mixed(1);
    });
    row("R_many_live", crowdedLive);
    row("R_many_held", [] {
        crowdedRestart(1, 410, [](const SqliteWorkSession &s) {
            copies(s, 1, 2, 410, custody);
            (void)s.execute({"INSERT INTO " + closures +
                                 " SELECT installation_ref,root_ref,unit_ref,0,NULL FROM " +
                                 attempts + " WHERE root_ref<>CAST('rule-intake:1' AS BLOB)",
                             {}});
        });
    });
    row("R_long_history", [] {
        crowdedRestart(4097, 4097, [](const SqliteWorkSession &s) {
            (void)s.execute({"INSERT INTO " + attempts +
                                 " WITH RECURSIVE k(n) AS (VALUES(1) UNION ALL SELECT n+1 FROM k "
                                 "WHERE n<4096) SELECT installation_ref,root_ref,"
                                 "CAST('U'||k.n AS BLOB),purpose,anchor_ref,receipt_id,"
                                 "normalized_occurrence_ref FROM " +
                                 attempts + ",k",
                             {}});
            (void)s.execute({"INSERT INTO " + closures +
                                 " SELECT installation_ref,root_ref,unit_ref,0,NULL FROM " +
                                 attempts + " WHERE unit_ref<>CAST('U4097' AS BLOB)",
                             {}});
        });
    });

    auto invalid = [&](const char *name, std::function<void(rc::DecisionRequest &)> f) {
        row(name, [=] { input(f); });
    };
    invalid("X_work", [](auto &q) { q.work_ref = std::string(227, 'k'); });
    invalid("X_principal", [](auto &q) { q.account.principal_ref = std::string(4097, 'B'); });
    invalid("X_decision", [](auto &q) { q.decision_ref = std::string(4097, 'd'); });
    invalid("X_reason", [](auto &q) { q.reason = std::string(61440, 'r'); });
    row("X_reason_utf8", [] {
        input([](auto &q) { q.reason = "ends inside \xC3"; });
        Try x;
        x.q.reason = "ends after \xC3\xA9";
        x.closes(D::write_failed);
    });
    row("X_resume_utf8", [] {
        Try x;
        orphan(x.c);
        x.keeps(RS::unavailable, {}, "U1", "r\xC3");
        x.chain({{1}});
    });
    row("X_plan", [] {
        Try x;
        orphan(x.c);
        // Its optional settlement row refers to the revision.
        x.c.work([](auto &s) {
            (void)s.execute({"DELETE FROM subathon_plan_revision_settlements", {}});
        });
        x.r.change("DELETE FROM subathon_plan_revisions");
        x.keeps(RS::unavailable, admission);
        x.chain({{1}});
    });
    row("X_gap", [] {
        Try x;
        orphan(x.c, 2);
        x.keeps(RS::unavailable, admission, "U2");
        x.chain({{2}});
    });
    row("X_conflict", conflicting);
    row("X_busy", nested);
    return out;
}();
} // namespace api009a4::attempt
