// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "reviewed_attempt_cases.hpp"
#include <QCryptographicHash>

// #1619, reviewed_credit.hpp revision 4. Amounts, record bytes and SQL rows are written here from
// that header, rule-chain-state-v1 §3 and specification v0.45 §3 to §6, §8 and §10, never with the
// server's codecs or from the evaluation under test.
namespace api009a4::accept {
using namespace attempt;

// What an Accept credits, one row per component: request, requested units, component kind, units
// and target. Kinds: 0 Main, 1 debt, 2 score, 5 cap loss.
inline SqlRows time(int requested, int main, int debt, int loss) {
    return {{1, requested, 0, main, QByteArray()},
            {1, requested, 1, -debt, QByteArray()},
            {1, requested, 5, loss, QByteArray()}};
}
inline SqlRows score(int units) { return {{2, units, 2, units, QByteArray("goals")}}; }
struct Want {
    SqlRows effects;
    int main, points{}, crossed{}; // The head and the reached milestones afterwards.
};
inline const Want exampleA{time(5000, 2000, 0, 3000) + score(2500000), 82000, 2500000, 2};

inline SqlRows listed(const std::vector<ApplicationEffect> &effects) {
    SqlRows out;
    for (const auto &e : effects)
        for (const auto &v : e.components)
            out.append({qint64(e.request_ordinal), qint64(e.requested_units), int(v.kind),
                        qint64(v.units), QByteArray::fromStdString(v.target_ref.value_or(""))});
    return out;
}
inline bool identical(const std::vector<ApplicationEffect> &a,
                      const std::vector<ApplicationEffect> &b) {
    return listed(a) == listed(b) && std::ranges::equal(a, b, [](const auto &x, const auto &y) {
               return x.arithmetic_role == y.arithmetic_role && x.unit == y.unit &&
                      x.exact_requested_units == y.exact_requested_units &&
                      x.rounding_residual == y.rounding_residual &&
                      x.maximum_main_ms == y.maximum_main_ms;
           });
}

// The tables that the work may change. Every other one keeps all its rows.
inline const std::vector<QString> replaced{"subathon_app_head", "subathon_clock_checkpoint"},
    grown{"subathon_app_audit",           "subathon_app_balances",
          "subathon_app_claims",          "subathon_app_components",
          "subathon_app_contributions",   "subathon_app_effects",
          "subathon_app_operations",      "subathon_app_results",
          "subathon_app_states",          "subathon_clock_evidence",
          "subathon_plan_headers",        "subathon_plan_requests",
          "subathon_plan_revisions",      "subathon_review_entries",
          "subathon_review_work",         "subathon_rule_chain_attempts",
          "subathon_rule_chain_captures", "subathon_rule_chain_configurations",
          "subathon_rule_chain_events",   "subathon_rule_chain_roots",
          "subathon_rule_chain_units"};

// SRO1 of an Applied. The damaged variants change one member.
struct Outcome1 {
    QByteArray decision, plan, live, cid, receipt, bundle;
    int revision = 1;
    QByteArray blockers = num(0, 4), holds = noHolds;
    QByteArray bytes() const {
        return "SRO1" + num(1, 1) + field(decision) + field(plan) + num(1) +
               num(quint64(revision)) + field(live) + cid + receipt + bundle + blockers +
               num(0, 1) + holds + num(0, 4) + num(0, 1);
    }
};

struct Accept : Try {
    Want want;              // Of the credit in this store.
    std::string live;       // The head token before it.
    rc::StoredDecision own; // Its first answer, when there was one.
    using Try::Try;

    void use(const rc::DecisionRequest &request) {
        Rig::use(request);
        r.q.intent = q.intent;
    }
    rc::DecisionReply ask(D status) {
        const auto asked = q;
        auto a = probe([&](auto proof) { return c.rules->decide_review(asked, proof, &r); });
        if (a.status != status)
            require(false,
                    QString("accept status %1, expected %2").arg(int(a.status)).arg(int(status)));
        require(a.stored.has_value() == (status == D::applied || status == D::repeated) &&
                    a.details.has_value() ==
                        (status == D::stale || status == D::held || status == D::finished),
                "only the documented facts");
        return a;
    }
    // Every answer that credits nothing now: no write, and the read ended normally.
    rc::DecisionReply refuse(D status, const Checks &checks = all) {
        const auto image = c.r.image();
        const auto n = r.changes();
        auto a = ask(status);
        require(c.r.image() == image && r.changes() == n, "no write");
        require(r.checks == checks && Stage{a.transaction, a.error} == undone,
                "access order and a normal end of the read");
        return a;
    }
    bool same(const rc::StoredDecision &v) const {
        return v.subject.cid == q.subject.cid && v.subject.receipt == q.subject.receipt &&
               v.intent == I::accept && v.actor == q.account.principal_ref &&
               v.decision_ref == q.decision_ref && v.reason == q.reason &&
               listed(v.effects) == want.effects;
    }
    void repeat() {
        const auto a = refuse(D::repeated);
        require(same(*a.stored) && r.judged && same(*r.judged) &&
                    (own.actor.empty() || (identical(a.stored->effects, own.effects) &&
                                           identical(r.judged->effects, own.effects))),
                "the first decision with its real effects, reauthorized");
    }

    QByteArray root() const { return "rule-intake:" + QByteArray::number(q.subject.receipt.value); }
    // [63]: the SHA-256 of the framed namespace, root and unit.
    QByteArray operation(int unit) const {
        return QCryptographicHash::hash(field("rule-chain.operation") + field(root()) +
                                            field("U" + QByteArray::number(unit)),
                                        QCryptographicHash::Sha256)
            .toHex();
    }
    Outcome1 outcome(int unit = 1) const {
        return {QByteArray::fromStdString(q.decision_ref),
                root() + "/plan",
                QByteArray::fromStdString(live),
                num(q.subject.cid.value),
                num(q.subject.receipt.value),
                num(1, 1) + field("I") + field(operation(unit))};
    }
    QByteArray manifest() const {
        const auto who = field(q.account.principal_ref);
        return "SRW1" + field("I") + field("review") +
               field("reviewed-credit:" + QByteArray::fromStdString(q.work_ref)) + num(0, 1) + who +
               who + num(1, 4) + num(q.subject.cid.value) + num(q.subject.receipt.value) +
               num(0, 1) +
               field("SRP1" + QByteArray(reinterpret_cast<const char *>(q.basis.data()), 32)) +
               QByteArray(10, '\0') + field(q.decision_ref) + field(q.reason);
    }
    // Everything that one Accept leaves in the store, also after a restart.
    void credited(int unit = 1) {
        const auto id = QString(num(q.subject.receipt.value).toHex());
        const auto name = "U" + QByteArray::number(unit), op = operation(unit);
        require(c.r.inspect(QString(R"(SELECT i.phase,k.review,k.application,u.root_ref,
u.unit_ref,u.pass_format,u.operation_scope,u.operation_ref,o.operation_kind,o.subject_kind,
(SELECT count(*) FROM subathon_rule_chain_attempts a WHERE a.receipt_id=i.receipt_id),
(SELECT count(*) FROM subathon_app_claims WHERE (subject_kind,subject_id) IN
(VALUES(0,i.contribution_id),(1,i.receipt_id))),(SELECT count(*) FROM subathon_app_jobs)
FROM subathon_rule_intake i
JOIN subathon_contributions k ON k.contribution_id=i.contribution_id
JOIN subathon_rule_chain_units u ON u.receipt_id=i.receipt_id
JOIN subathon_app_operations o USING(operation_scope,operation_ref)
JOIN subathon_app_claims m ON m.operation_scope=o.operation_scope AND
m.operation_ref=o.operation_ref AND m.subject_kind=0 AND m.subject_id=i.contribution_id
WHERE i.receipt_id=X'%1')")
                                .arg(id)) ==
                    SqlRows{{4, 2, 1, root(), name, 0, QByteArray("I"), op, 0, 0, unit, 1, 0}},
                "accepted, applied, phase 4, one claim, operation and unit, no job");
        require(c.r.inspect("SELECT e.request_ordinal,e.requested_units,p.component_kind,p.units,"
                            "ifnull(p.target_ref,X'') FROM subathon_app_effects e JOIN "
                            "subathon_app_components p USING(operation_scope,operation_ref,"
                            "request_ordinal) WHERE operation_ref=CAST('" +
                            op + "' AS BLOB) ORDER BY 1,3") == want.effects,
                "stored effects");
        require(
            c.r.inspect("SELECT manifest,entry_count,next_ordinal,ordinal,status,"
                        "decision_kind,contribution_id,receipt_id,outcome,application_scope,"
                        "application_ref FROM subathon_review_work JOIN "
                        "subathon_review_entries USING(installation_ref,work_scope,work_ref) "
                        "WHERE installation_ref=X'49' AND work_scope=CAST('review' AS BLOB)") ==
                SqlRows{{manifest(), 1, 2, 1, 1, 1, num(q.subject.cid.value),
                         num(q.subject.receipt.value), outcome(unit).bytes(), QByteArray("I"), op}},
            "one linked decision, independent SRW1 and SRO1");
        const auto h = c.head();
        require(h.timer.main_remaining_ms == want.main && h.time_debt_ms == 0 &&
                    h.timer.phase == core::CountdownPhase::Main && h.balances.size() == 1 &&
                    h.balances[0].units == want.points &&
                    c.r.inspect("SELECT base_token,main_ms FROM subathon_clock_checkpoint") ==
                        SqlRows{{QByteArray::fromStdString(h.token), want.main}},
                "head and checkpoint");
        if (c.file.milestones.targets.empty())
            return;
        c.work([&](auto &s) {
            const auto p = ProgramMilestones{}.progress(s, c.file, c.file.configuration_ref);
            const auto done =
                std::get<std::optional<core::MilestoneProgressionData>>(p).value().completed_prefix;
            require(int(done.size()) == want.crossed, "crossings");
            for (std::size_t i = 0; i < done.size(); ++i)
                require(done[i].milestone_ref == "m" + std::to_string(i + 1), "in order");
        });
    }
    // The first credit of this store. The fresh preview still shows exactly this award.
    void apply(const Want &expected, int unit = 1) {
        want = expected;
        r.q.previous = q.basis;
        const auto shown = r.expect(S::ready).details->award.value();
        const auto pause = std::get<sd::LiveCut>(c.r.program->project(c.head())).paused;
        auto kept = tables();
        live = c.head().token;
        const auto a = ask(D::applied);
        own = *a.stored;
        require(Stage{a.transaction, a.error} == done && r.checks == twice && !r.judged &&
                    seen == std::vector{Step::attempt, Step::attempted, Step::between,
                                        Step::prepared, Step::credited, Step::published,
                                        Step::finishing},
                "attempt and credit, each acknowledged once");
        require(same(own) && identical(own.effects, shown.actuals), "credited as shown");
        auto after = tables();
        for (const auto &name : replaced)
            after[name] = kept[name];
        for (const auto &name : grown) {
            require(std::ranges::all_of(kept[name],
                                        [&](const auto &row) { return after[name].contains(row); }),
                    "no stored row changed");
            after[name] = kept[name];
        }
        // Column 12 is review and 18 application, column 4 of the custody its phase.
        for (auto &row : kept["subathon_contributions"])
            if (row[0] == num(q.subject.cid.value))
                row[12] = 2, row[18] = 1;
        for (auto &row : kept["subathon_rule_intake"])
            if (row[0] == num(q.subject.receipt.value))
                row[4] = 4;
        // #1771. Every row of these four tables, exactly. This is the store's first credit.
        Targets targets;
        for (const auto &target : c.file.milestones.targets)
            targets.push_back(target.target_micro_points);
        std::vector<Reached> credits;
        if (want.crossed)
            credits.push_back({int(q.subject.receipt.value), want.points, want.crossed, unit});
        reached(c, targets, credits);
        for (const auto *name :
             {"subathon_milestone_groups", "subathon_milestone_prefix_revisions",
              "subathon_milestone_prefix_members", "subathon_milestone_prefix_heads"})
            after[name] = kept[name];
        require(after == kept, "nothing else changed");
        credited(unit);
        require(std::get<sd::LiveCut>(c.r.program->project(c.head())).paused == pause,
                "the paused flag stays");
    }
    // Equal to the same Cheer credited live in its own store. Neither its tokens nor the pause at
    // the arrival are part of these rows.
    void asLive(const QByteArray &file, int bits) {
        Credit other(file);
        Cheer source(other, true);
        source.ready(1, bits);
        other.enter();
        require(other.turn(Outcome::committed), "live pass");
        for (const auto *name :
             {"app_effects", "app_components", "app_claims", "app_results", "app_audit",
              "rule_chain_roots", "rule_chain_events", "rule_chain_attempts", "rule_chain_units"}) {
            const auto all = "SELECT * FROM subathon_" + QString(name);
            require(c.r.inspect(all) == other.r.inspect(all), "as live: " + all);
        }
    }
};
using Do = std::function<void(Accept &)>;

// Rows of the work for example A: the 29 that the live pass of the same Cheer writes after its
// attempt, the review of the contribution, and one work, entry and cursor of the decision.
constexpr qint64 workRows = 33;
// #1771. Its two milestones: two groups, one revision, two members and the head.
constexpr qint64 reachedRows = 2 + 1 + 2 + 1;

inline void exampleAccepted() {
    Accept x;
    qint64 before{}, written{};
    x.on[Step::prepared] = [&](auto *s) { before = changes(*s); };
    x.on[Step::credited] = [&](auto *s) { written = changes(*s) - before; };
    x.apply(exampleA);
    require(written == workRows + reachedRows, QString("rows of the work: %1").arg(written));
    x.asLive(goals(), 250);
}
inline void otherStays() {
    Accept x;
    x.apply(exampleA);
    x.lane->ready(2, 250, 3);
    x.pair(0, 3, 2);
    require(x.c.turn(Outcome::idle) &&
                std::get<sd::LiveCut>(x.c.r.program->project(x.c.head())).paused &&
                x.c.r.count("subathon_app_claims") == 1,
            "still paused, the new Cheer waits");
}

// B. The arrival was paused, so its rule still matches after the pause ended.
inline QByteArray pausedOnly() {
    const auto file = QJsonDocument::fromJson(fileFor(80000, false, "1000.5"));
    return edit(file.toJson(QJsonDocument::Compact), R"("common_condition":[])",
                R"("common_condition":[{"flag":{"field":"paused","op":"equal","value":true}}])");
}
inline void amounts(const QByteArray &file, int bits, bool running, const Want &want) {
    Accept x(file, bits);
    if (running) {
        x.c.manual(false);
        x.consent();
    }
    x.apply(want);
    if (want.effects.isEmpty())
        x.asLive(file, bits);
}
// B2. A real refund leaves the debt: 75000 of the credited 300000 are reversed with 72000 left.
inline void graceDebt() {
    Accept x(fileFor(2000));
    x.c.manual(false);
    Payment p(x.c, false);
    require(p.original(), "reversible original");
    x.c.r.now = {230000, 231000};
    const auto cmd = p.command();
    (void)fin::accepted(
        p.refund(cmd, fin::quote(0, 50, 200, false, fin::time(0, {}, {75000, 0}, 75000, -75000, 0),
                                 {fin::link(fin::CK::score, 2, 2, 0, 0, 10000000,
                                            fin::fraction(1, 4), 10000000, false)})));
    const auto h = x.c.head();
    require(h.time_debt_ms == 3000 && h.timer.main_remaining_ms == 0 &&
                h.timer.phase == core::CountdownPhase::Grace,
            "Grace with debt 3000");
    x.consent();
    x.apply({time(5000, 2000, 3000, 0), 2000, 30000000});
}

// C, #2123. The read at a later time keeps the first consent and shows what fits now.
inline void keepsConsent(Accept &x) {
    x.r.q.previous = x.q.basis;
    require(x.r.expect(S::ready).basis == x.q.basis, "the same consent");
}
// A running clock. Without a cap the same credit follows, with one only the split changes.
inline void clockRan(bool capped) {
    Accept x(capped ? goals() : fileFor());
    x.c.manual(false);
    const auto first = x.consent();
    later(x);
    if (!capped)
        return x.apply({time(5000, 5000, 0, 0), 84000});
    timeAward(first.award.value(), 5000, 2000, 0, 3000);
    keepsConsent(x);
    timeAward(x.r.award(), 5000, 3000, 0, 2000);
    x.apply({time(5000, 3000, 0, 2000) + score(2500000), 82000, 2500000, 2});
}
// The only credit of this store, by the first consent. Unlike apply() it asks for no new preview.
inline void decides(Accept &x, const Want &want) {
    x.want = want;
    x.live = x.c.head().token;
    const auto a = x.ask(D::applied);
    x.own = *a.stored;
    require(Stage{a.transaction, a.error} == done && x.r.checks == twice && x.same(x.own),
            "one acknowledged credit after both checks");
}
// One second passes between U1 and its work. Only what fits then is stored.
inline void ranBetween() {
    Accept x;
    x.c.manual(false);
    timeAward(x.consent().award.value(), 5000, 2000, 0, 3000);
    x.on[Step::between] = [&](auto *) { later(x); };
    decides(x, {time(5000, 3000, 0, 2000) + score(2500000), 82000, 2500000, 2});
    x.credited();
    x.reopen();
    x.repeat();
    x.credited();
}
// Main ends 500 ms before the Accept. Only added time leads back from Grace, which keeps its rest.
inline void ranIntoGrace(bool matches) {
    Accept x(fileFor(500), matches ? 250 : 249);
    x.c.manual(false);
    const auto shown = x.consent().award.value();
    require(shown.main_added_ms == (matches ? 5000 : 0) && shown.actuals.size() == matches,
            "the award in Main");
    later(x);
    if (!matches)
        keepsConsent(x);
    decides(x, matches ? Want{time(5000, 5000, 0, 0), 5000} : Want{{}, 0});
    if (matches)
        x.credited();
    const auto h = x.c.head();
    const auto phase = matches ? core::CountdownPhase::Main : core::CountdownPhase::Grace;
    require(h.timer.phase == phase && h.timer.main_remaining_ms == x.want.main &&
                h.timer.grace_remaining_ms == 119500 && !h.timer.awaiting_confirmation &&
                h.time_debt_ms == 0 && h.balances.at(0).units == 0 &&
                x.c.r.count("subathon_app_claims") == 1,
            "Grace is kept");
    x.repeat();
}
// goals(), where the other rule adds one millionth of a point.
inline QByteArray smallOther() { return edit(goals(), "\"1000000\"", "\"1\""); }
// Any other changed fact refuses, although the clock and with it the split moved too.
inline void stillStale(const Do &change, const QByteArray &file = goals(), bool running = true) {
    Accept x(file);
    if (running) {
        x.c.manual(false);
        x.consent();
    }
    change(x);
    later(x);
    const auto award = x.refuse(D::stale).details->award.value();
    timeAward(award, 5000, 3000, 0, 2000);
    require(award.requests.size() == 2 && award.micro_points == 2500000 &&
                award.crossings == firstTwo,
            "the same requests and crossings");
    x.chain({});
}

// G. The first credit stays the only one and repeats after any later event.
inline void repeats(const Do &event) {
    Accept x;
    x.apply(exampleA);
    event(x);
    x.repeat();
}
inline void conflicts(const std::function<void(Accept &)> &change) {
    repeats([&](Accept &x) {
        const auto first = x.q;
        change(x);
        x.use(rc::DecisionRequest(x.q));
        x.refuse(D::conflict);
        x.use(first);
        require(x.r.judged && x.same(*x.r.judged), "asked for the stored Accept");
    });
}
inline void deniedRepeat(C step) {
    repeats([=](Accept &x) {
        x.repeat();
        x.r.deny = step;
        x.refuse(D::denied, Checks(all.begin(), all.begin() + int(step) + 1));
        x.r.deny.reset();
    });
}
// Z. More closed attempts and closures than the 8,192 rows that one work may read (`limits`).
// U2 to U4096 are copies of U1, which the program closed.
inline void manyClosed() {
    Accept x;
    x.closes(D::write_failed);
    const QString copies = "WITH RECURSIVE n(i) AS (VALUES(2) UNION ALL SELECT i+1 FROM n WHERE "
                           "i<4096) INSERT INTO %1 SELECT installation_ref,root_ref,"
                           "CAST('U'||i AS BLOB),%2 FROM %1,n WHERE unit_ref=X'5531'";
    sql::corrupt(x.c.r.db,
                 {copies.arg(attempts, "purpose,anchor_ref,receipt_id,normalized_occurrence_ref"),
                  copies.arg(closures, "kind,decision_ref")});
    x.apply(exampleA, 4097);
    x.repeat();
    const auto first = x.q;
    x.q.reason += " ";
    x.refuse(D::conflict);
    x.q = first;
    x.reopen();
    x.repeat();
    x.credited(4097);
}
// The lost acknowledgement of a transaction. The old path stays latched, a copy is the restart.
inline void unknownEnd(Accept &x) {
    const auto a = x.ask(D::uncertain);
    require(Stage{a.transaction, a.error} == unknown, "the writer's own report");
    x.halted();
    x.copied();
}

// H. Two reviewers, each with a key and consent of their own. A always asks with an Accept.
inline void race(I verb, bool acceptFirst) {
    Accept x;
    auto first = x.q;
    x.r.q.account.principal_ref = "A";
    x.r.q.intent = verb;
    x.consent("w2");
    auto second = x.q;
    if (!acceptFirst)
        std::swap(first, second);
    x.use(first);
    const bool credit = first.intent == I::accept;
    if (!credit)
        repeats([](Accept &) {}); // An Accept that wins, in a store of its own.
    if (credit)
        x.apply(exampleA);
    else
        x.reject();
    x.use(second);
    x.refuse(D::unavailable, admission);
    require(x.c.r.count("subathon_review_work") == 1 &&
                x.c.r.count("subathon_review_entries") == 1 &&
                x.c.r.count("subathon_app_claims") == int(credit),
            "one terminal entry, credited only by an Accept");
    if (credit) {
        x.use(first);
        x.repeat();
    }
}

// L. One changed fact of the stored history. The control reads the same record before it.
struct Damage {
    std::string name;
    std::function<QStringList(Accept &)> sql;
    bool second{}; // Swaps with a second real credit.
    bool conflict{};
    bool earlier{}; // U1 is closed and U2 gets the credit.
    bool changed{}; // A changed request follows the same one.
};
inline void damaged(const Damage &d) {
    Accept x;
    if (d.earlier)
        x.closes(D::write_failed);
    x.apply(exampleA, d.earlier ? 2 : 1);
    if (d.second) {
        x.c.manual(false);
        x.credit();
    }
    x.repeat();
    const auto image = x.c.r.image();
    sql::corrupt(x.c.r.db, d.sql(x));
    require(x.c.r.image() != image, "damaged");
    if (d.conflict)
        x.q.reason += " ";
    x.refuse(D::unavailable, admission);
    if (d.changed) {
        x.q.reason += " ";
        x.refuse(D::unavailable, admission);
    }
    x.q.work_ref = "w2";
    x.refuse(D::unavailable, admission);
}
// One stored document with a changed value. Every other byte stays.
inline QString document(Accept &x, const QString &table, const QString &column,
                        const std::function<void(QByteArray &)> &change) {
    auto bytes = x.c.r.inspect("SELECT " + column + " FROM " + table)[0][0].toByteArray();
    const auto old = bytes;
    change(bytes);
    require(bytes != old, "changed document");
    return "UPDATE " + table + " SET " + column + "=X'" + bytes.toHex() + "'";
}
inline void swapped(QByteArray &bytes, const QByteArray &from, const QByteArray &to) {
    require(bytes.count(from) == 1, "one stored value");
    bytes.replace(from, to);
}
inline void damagedOutcome() {
    Accept x;
    x.apply(exampleA);
    x.repeat();
    const auto store = [&](const Outcome1 &o) {
        sql::corrupt(x.c.r.db,
                     {"UPDATE subathon_review_entries SET outcome=X'" + o.bytes().toHex() + "'"});
    };
    const std::vector<std::function<void(Outcome1 &)>> changes{
        [](auto &o) { o.decision = "d2"; },
        [](auto &o) { o.plan = "rule-intake:2/plan"; },
        [](auto &o) { o.revision = 2; },
        [](auto &o) { o.live = "other"; },
        [](auto &o) { o.receipt = num(2); },
        [&](auto &o) { o.bundle = num(1, 1) + field("I") + field(x.operation(2)); },
        [](auto &o) { o.blockers = num(1, 4) + num(1, 1); },
        [](auto &o) { o.holds = num(1, 4) + field("hold") + field("v1"); }};
    for (const auto &change : changes) {
        auto o = x.outcome();
        change(o);
        store(o);
        x.refuse(D::unavailable, admission);
        store(x.outcome());
        x.repeat();
    }
}
// The pass is larger than everything that one work of this server may read.
inline void withheldPass() {
    Accept x;
    x.apply(exampleA);
    auto small = limits;
    small.result_value_bytes = 262144;
    x.lane.reset();
    x.c.rules.reset();
    x.c.r.stop();
    x.c.launch(small);
    x.enter();
    x.repeat();
    sql::corrupt(x.c.r.db, {document(x, "subathon_rule_chain_units", "pass_document",
                                     [](auto &b) { b += QByteArray(300000, '\0'); })});
    const auto image = x.c.r.image();
    require(x.ask(D::unavailable).transaction == Tx::rolled_back && x.r.checks == admission &&
                x.c.r.image() == image,
            "withheld, not copied");
}

// N. The server stops at one write of the work: a real SQL failure at exactly this write.
inline void interrupted(const QString &write, bool closes) {
    const QString arm = "CREATE TRIGGER interrupted AFTER " + write +
                        " BEGIN SELECT RAISE(ABORT,'interrupted'); END",
                  drop = "DROP TRIGGER interrupted";
    for (const bool ends : {true, false}) {
        if (!ends && !closes)
            return;
        Accept x;
        auto kept = x.tables();
        x.on[Step::between] = [&](auto *) { sql::corrupt(x.c.r.db, {arm}); };
        x.on[Step::closing] = [&](auto *) {
            sql::corrupt(x.c.r.db, {drop});
            if (ends)
                throw Crash{};
        };
        const auto a = x.ask(ends ? D::needs_resume : D::write_failed);
        require(Stage{a.transaction, a.error} == Stage{Tx::rolled_back, WorkError::sql_failure},
                "the armed write failed and the work rolled back");
        auto after = x.tables();
        for (const auto &name : {attempts, closures})
            after[name] = kept[name];
        require(after == kept, "old head and checkpoint, no other row");
        if (ends) {
            x.halted();
            x.reopen();
            x.chain({{1}});
            x.visible();
        } else {
            x.chain({{1, 0}});
            x.apply(exampleA, 2);
        }
    }
}

// P. However the answer got lost, the credit is stored once and the same key returns it. A failure
// after the writer's work (`finishing`) leaves its report normal.
inline void afterCommit(D status, Step step = Step::published) {
    Accept x;
    if (status == D::applied) {
        x.apply(exampleA);
        x.reopen();
    } else {
        x.want = exampleA;
        x.live = x.c.head().token;
        if (status == D::uncertain) {
            x.on[Step::between] = [&](auto *) { x.lost(Fault::lose_next_commit_ack); };
            unknownEnd(x);
        } else {
            x.crash(step);
            const auto a = x.ask(status);
            require(Stage{a.transaction, a.error} == (step == Step::finishing ? done : late),
                    "known commit");
            x.halted();
            x.reopen();
        }
    }
    x.credited();
    x.repeat();
}

// R. An Accept that ended with every row written. The Resume credits nothing.
inline void resumed(bool lost) {
    Accept x;
    x.crash(Step::credited);
    x.on[Step::closing] = [](auto *) { throw Crash{}; };
    const auto a = x.ask(D::needs_resume);
    require(Stage{a.transaction, a.error} == thrown && x.wrote == workRows + reachedRows + 1,
            "every row of the attempt and the work, before the COMMIT");
    x.reopen();
    x.look();
    if (lost) {
        x.lost(Fault::lose_next_commit_ack);
        x.resume(RS::uncertain);
        x.halted();
        x.copied();
        x.keeps(RS::repeated);
    } else
        x.closed();
    x.chain({{1, 1, "r1"}});
    x.refuse(D::stale);
    x.consent();
    x.apply(exampleA, 2);
}

// R1611-4. U1 matches its second check and is named. U2 is refused there: stored, never named.
inline void unnamed(D status, const Edit &refusal, const Checks &second) {
    auto checks = all;
    checks.insert(checks.end(), second.begin(), second.end());
    Try x;
    require(x.closes(D::write_failed).unit == "U1", "a matched attempt is named");
    x.on[Step::between] = [&](auto *) { refusal(x); };
    const auto a = x.attempt(status);
    require(a.attempt == done && a.work == undone && a.closure == done && !a.prepared &&
                x.r.checks == checks,
            "refused by the second check");
    x.chain({{1, 0}, {2, 0}});
    require(a.unit.empty(), "no unit in a refused result");
}

// #1771. What an Accept of example A reaches: 1 and 2 of the targets 1, 2 and 4, at 2.5 points.
inline const Targets three{point, 2 * point, 4 * point};
inline void acceptReaches() {
    Accept x;
    x.r.q.previous = x.q.basis;
    x.r.expect(S::ready, 2); // Two previews of the crossings change no table.
    x.apply(exampleA);
    reached(x.c, three, {{1, 2500000, 2}});
    x.repeat();
    reached(x.c, three, {{1, 2500000, 2}});
    require(std::get<sd::LiveCut>(x.c.r.program->project(x.c.head())).paused, "still paused");
}
// The write of the members fails. All of the work rolls back, and U2 earns both once.
inline void reachRolledBack() {
    Accept x;
    auto kept = x.tables();
    x.on[Step::between] = [&](auto *) {
        sql::corrupt(
            x.c.r.db,
            {"CREATE TRIGGER interrupted AFTER INSERT ON subathon_milestone_prefix_members "
             "BEGIN SELECT RAISE(ABORT,'interrupted'); END"});
    };
    x.on[Step::closing] = [&](auto *) { sql::corrupt(x.c.r.db, {"DROP TRIGGER interrupted"}); };
    const auto a = x.ask(D::write_failed);
    require(Stage{a.transaction, a.error} == Stage{Tx::rolled_back, WorkError::sql_failure},
            "the armed write failed and the work rolled back");
    auto after = x.tables();
    for (const auto &name : {attempts, closures})
        after[name] = kept[name];
    require(after == kept, "nothing but the attempt and its closure");
    x.chain({{1, 0}});
    x.apply(exampleA, 2);
    reached(x.c, three, {{1, 2500000, 2, 2}});
}
// The acknowledgement of the work's COMMIT is lost. The copy has the credit and both milestones.
inline void reachUncertain() {
    Accept x;
    x.want = exampleA;
    x.live = x.c.head().token;
    x.on[Step::between] = [&](auto *) { x.lost(Fault::lose_next_commit_ack); };
    unknownEnd(x);
    x.credited();
    x.repeat();
    reached(x.c, three, {{1, 2500000, 2}});
}

// One row per example and variant of the contract and the #1619 brief.
inline const std::vector<attempt::Row> rows = [] {
    std::vector<attempt::Row> out;
    auto row = [&](std::string name, std::function<void()> run) {
        out.push_back({std::move(name), std::move(run)});
    };
    row("A_credit", exampleAccepted);
    row("A_other", otherStays);
    row("B_half", [] { amounts(pausedOnly(), 250, true, {time(1000, 1000, 0, 0), 81000}); });
    row("B_zero", [] { amounts(goals(), 249, false, {{}, 80000}); });
    row("B_64", [] {
        amounts(goals(64), 250, false,
                {time(5000, 2000, 0, 3000) + score(64000000), 82000, 64000000, 64});
    });
    row("B2_debt", graceDebt);
    row("C_uncapped", [] { clockRan(false); });
    row("C_capped", [] { clockRan(true); });
    row("C_between", ranBetween);
    row("C_grace", [] { ranIntoGrace(true); });
    row("C_zero_grace", [] { ranIntoGrace(false); });
    row("C_balance", [] {
        stillStale(
            [](Accept &x) {
                x.credit(251);
                require(x.c.head().balances.at(0).units == 1, "the balance alone");
            },
            smallOther());
    });
    row("C_pause", [] { stillStale([](Accept &x) { x.c.manual(false); }, goals(), false); });
    row("C_rights", [] { stillStale([](Accept &x) { x.r.revision = "two"; }); });
    row("C_rules", [] {
        stillStale([](Accept &x) {
            Accept other(smallOther());
            other.c.manual(false);
            other.consent();
            x.q.basis = other.q.basis;
        });
    });

    row("G_now", [] { repeats([](Accept &) {}); });
    row("G_restart", [] { repeats([](Accept &x) { x.reopen(); }); });
    row("G_later", [] {
        repeats([](Accept &x) {
            x.c.manual(false);
            x.credit();
        });
    });
    auto differs = [&](const char *name, std::function<void(Accept &)> f) {
        row(name, [=] { conflicts(f); });
    };
    differs("G_basis", [](auto &x) { x.q.basis[31] ^= 1; });
    differs("G_reason", [](auto &x) { x.q.reason += " "; });
    differs("G_decision", [](auto &x) { x.q.decision_ref = "d2"; });
    differs("G_pair", [](auto &x) {
        x.lane->ready(2, 250, 3);
        x.q.subject = {{1}, {2}};
    });
    differs("G_verb", [](auto &x) { x.q.intent = I::reject; });
    differs("G_principal", [](auto &x) { x.q.account.principal_ref = "A"; });
    row("G_admission", [] { deniedRepeat(C::admission); });
    row("G_authorize", [] { deniedRepeat(C::authorize); });
    row("G_disclose", [] { deniedRepeat(C::disclose); });
    row("G_rollback_ack", [] {
        repeats([](Accept &x) {
            x.repeat();
            x.lost(Fault::lose_next_rollback_ack);
            unknownEnd(x);
        });
    });
    row("Z_many_closed", manyClosed);
    row("H_accepts", [] { race(I::accept, true); });
    row("H_accepts_swapped", [] { race(I::accept, false); });
    row("H_reject_second", [] { race(I::reject, true); });
    row("H_reject_first", [] { race(I::reject, false); });

    auto damage = [&](const char *name, const QStringList &sql, bool second = false,
                      bool conflict = false) {
        row(std::string("L_") + name,
            [=] { damaged({name, [=](Accept &) { return sql; }, second, conflict}); });
    };
    auto bytes = [&](const char *name, const QString &table, const QString &column,
                     std::function<void(QByteArray &)> change) {
        row(std::string("L_") + name, [=] {
            damaged(
                {name, [=](Accept &x) { return QStringList{document(x, table, column, change)}; }});
        });
    };
    const QString work = "subathon_review_work", entry = "subathon_review_entries",
                  setWork = "UPDATE " + work + " SET ", setEntry = "UPDATE " + entry + " SET ",
                  unit = "subathon_rule_chain_units", setUnit = "UPDATE " + unit + " SET ",
                  other = "(SELECT operation_ref FROM subathon_app_operations WHERE "
                          "receipt_id=X'0000000000000002')";
    damage("work", {"DELETE FROM " + entry, "DELETE FROM " + work});
    damage("entry", {"DELETE FROM " + entry});
    damage("count", {setWork + "entry_count=2"});
    damage("cursor", {setWork + "next_ordinal=1"});
    bytes("manifest", work, "manifest", [](auto &b) { b.chop(1); });
    bytes("manifest_size", work, "manifest", [](auto &b) { b += QByteArray(65536, '\0'); });
    bytes("reason", work, "manifest",
          [](auto &b) { swapped(b, "not eligible", "not eligibl\xC3"); });
    bytes("actor", work, "manifest",
          [](auto &b) { swapped(b, field("B") + field("B"), field("B") + field("A")); });
    damage("ordinal", {setEntry + "ordinal=2"});
    damage("status", {setEntry + "status=0"});
    damage("kind", {setEntry + "decision_kind=3"});
    damage("pair", {setEntry + "receipt_id=X'0000000000000002'"});
    damage("opposite", {"INSERT INTO " + work +
                            " SELECT installation_ref,work_scope,X'78',"
                            "manifest,entry_count,next_ordinal FROM " +
                            work,
                        "INSERT INTO " + entry +
                            " SELECT installation_ref,work_scope,X'78',"
                            "ordinal,2,contribution_id,receipt_id,2,outcome,NULL,NULL FROM " +
                            entry});
    damage("link", {setEntry + "application_ref=" + other}, true);
    bytes("outcome_short", entry, "outcome", [](auto &b) { b.chop(1); });
    bytes("outcome_long", entry, "outcome", [](auto &b) { b += '\0'; });
    row("L_outcome", damagedOutcome);
    damage("review", {"UPDATE subathon_contributions SET review=3"});
    damage("phase", {"UPDATE subathon_rule_intake SET phase=3"});
    const QStringList planless{
        "DELETE FROM subathon_plan_revisions WHERE plan_ref=CAST('rule-intake:1/plan' AS BLOB)"};
    damage("plan", planless);
    damage("plan_conflict", planless, false, true);
    damage("claim_receipt",
           {"UPDATE subathon_app_claims SET subject_kind=1,subject_id=X'0000000000000001'"});
    damage("claim_other",
           {"DELETE FROM subathon_app_claims WHERE subject_id=X'0000000000000001'",
            "UPDATE subathon_app_claims SET operation_ref=" + other},
           true);
    damage("audit", {"UPDATE subathon_app_audit SET format_ref=X'78'"});
    damage("chain_plan", {"UPDATE subathon_app_operations SET plan_revision=X'0000000000000002'"});
    damage("component",
           {"UPDATE subathon_app_components SET units=units-1 WHERE component_kind=0"});
    damage("root", {"UPDATE subathon_rule_chain_roots SET root_ref=CAST('rule-intake:9' AS BLOB)"});
    damage("unit", {setUnit + "unit_ref=X'5532'"});
    damage("pass", {setUnit + "pass_document=NULL,pass_format=NULL"});
    damage("pass_format", {setUnit + "pass_format=1"});
    row("L_pass_withheld", withheldPass);
    bytes("pass_effects", unit, "pass_document",
          [](auto &b) { swapped(b, num(5000) + num(2000), num(5000) + num(1999)); });
    damage("attempt", {"DELETE FROM " + attempts});
    row("L_capture", [] {
        damaged({.name = "capture",
                 .sql =
                     [](Accept &x) {
                         return QStringList{document(x, "subathon_rule_chain_captures", "document",
                                                     [](auto &b) { b.truncate(1); })};
                     },
                 .changed = true});
    });
    // The file has the rules 0 and 1. The pass starts with its tag, the rule count and this index.
    bytes("captured_rule", unit, "pass_document", [](auto &b) {
        require(b.startsWith("RCP1" + num(1, 4)), "one selected rule");
        b.replace(8, 8, num(2));
    });
    row("L_earlier_attempt", [] {
        damaged({.name = "earlier_attempt",
                 .sql =
                     [](Accept &) {
                         return QStringList{"UPDATE " + attempts +
                                            " SET anchor_ref=X'78' WHERE unit_ref=X'5531'"};
                     },
                 .earlier = true});
    });
    auto closureOfU1 = [&](const char *name, const QString &sql) {
        row(std::string("L_") + name, [=] {
            damaged(
                {.name = name, .sql = [=](Accept &) { return QStringList{sql}; }, .earlier = true});
        });
    };
    closureOfU1("closure_missing", "DELETE FROM " + closures);
    closureOfU1("closure_misplaced", "UPDATE " + closures + " SET unit_ref=X'5539'");
    closureOfU1("closure_extra", "INSERT INTO " + closures +
                                     " SELECT installation_ref,root_ref,X'5539',"
                                     "kind,decision_ref FROM " +
                                     closures);
    damage("closure", {"INSERT INTO " + closures +
                       " SELECT installation_ref,root_ref,unit_ref,0,NULL FROM " + unit});

    // Every write of the work in its order.
    for (const char *write :
         {"UPDATE OF review ON subathon_contributions", "INSERT ON subathon_rule_chain_captures",
          "INSERT ON subathon_rule_chain_roots", "INSERT ON subathon_rule_chain_events",
          "INSERT ON subathon_plan_revisions", "INSERT ON subathon_app_claims",
          "INSERT ON subathon_app_effects", "UPDATE OF application ON subathon_contributions",
          "UPDATE ON subathon_app_head", "UPDATE ON subathon_clock_checkpoint",
          "UPDATE OF phase ON subathon_rule_intake", "INSERT ON subathon_rule_chain_units",
          "INSERT ON subathon_review_work", "INSERT ON subathon_review_entries",
          "UPDATE OF next_ordinal ON subathon_review_work"})
        row(std::string("N ") + write,
            [=] { interrupted(write, QString(write).contains("next_ordinal")); });
    row("P_commit_ack", [] { afterCommit(D::uncertain); });
    row("P_published", [] { afterCommit(D::committed_unavailable); });
    row("P_finish", [] { afterCommit(D::committed_unavailable, Step::finishing); });
    row("P_restart", [] { afterCommit(D::applied); });
    row("R_resume", [] { resumed(false); });
    row("R_resume_ack", [] { resumed(true); });
    auto refusedUnit = [&](const char *name, C step) {
        row(name, [=] {
            unnamed(
                D::denied, [=](Rig &x) { x.r.deny = step; },
                Checks(all.begin(), all.begin() + int(step) + 1));
        });
    };
    row("MR05_reached", acceptReaches);
    row("MR06_rolled_back", reachRolledBack);
    row("MR07_uncertain", reachUncertain);
    refusedUnit("U_admission", C::admission);
    refusedUnit("U_authorize", C::authorize);
    refusedUnit("U_disclose", C::disclose);
    row("U_unstable", [] {
        unnamed(D::unavailable, [](Rig &x) { x.r.unstable = true; }, {C::admission, C::authorize});
    });
    return out;
}();
} // namespace api009a4::accept
