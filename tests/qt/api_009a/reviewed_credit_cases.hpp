// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "credit_fixture.hpp"
#include "program/milestone_read.hpp"
#include <algorithm>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_receipts.hpp>

namespace subathon::server::program {
struct ReviewFixture {
    static auto &facts(RulePorts &ports) { return ports.extra_; }
    using Proposal = RulePorts::TrialInputs::Proposal;
    using Step = RulePorts::TrialInputs::Step;
    using Attempted = RulePorts::Attempted;
    using Stage = Attempted::Stage;
    static Attempted attempt(RulePorts &ports, const reviewed_credit::DecisionRequest &request,
                             const SessionLookupRequest &proof,
                             reviewed_credit::Reviewer *reviewer) {
        return ports.attempt_review(request, proof, reviewer);
    }
};
} // namespace subathon::server::program

namespace api009a4::preview {
namespace rc = reviewed_credit;
using S = rc::Status;
using R = rc::Reason;
using I = rc::Intent;
using Checks = std::vector<rc::Check>;
using Crossings = std::vector<rc::Crossing>;
inline const Crossings firstTwo{{"m1", 1000000}, {"m2", 2000000}};

// A, D, F, N. A distinct trigger can move only the score in a live turn.
inline QByteArray goals(int count = 3, int last = 4) {
    auto doc = QJsonDocument::fromJson(fileFor(80000, true)).object();
    QJsonArray targets;
    for (int i = 1; i <= count; ++i)
        targets.append(
            QJsonObject{{"milestone_ref", "m" + QString::number(i)},
                        {"target_points", QString::number(count == 3 && i == 3 ? last : i)}});
    doc["milestones"] = QJsonObject{{"track_ref", "goals"}, {"targets", targets}};
    auto rules = doc["rules"].toObject();
    auto def = rules["definitions"].toArray().first().toObject();
    auto actions = def["actions"].toArray();
    auto score = [](QString amount) {
        return QJsonObject{{"unit", "micro_points"}, {"target_ref", "goals"}, {"fixed", amount}};
    };
    auto points = actions.first().toObject();
    points["action_ref"] = "points";
    points["delta"] = score(count == 3 ? "2500000" : "64000000");
    actions.append(points);
    def["actions"] = actions;
    auto other = def;
    other["rule_ref"] = "other";
    points["action_ref"] = "move";
    points["delta"] = score("1000000");
    other["actions"] = QJsonArray{points};
    other["triggers"] =
        QJsonDocument::fromJson(
            R"([{"kind":"cheer","condition":[{"count":{"field":"bits","op":"equal","value":251}}]}])")
            .array();
    rules["definitions"] = QJsonArray{def, other};
    doc["rules"] = rules;
    return QJsonDocument(doc).toJson();
}

struct Review : rc::Reviewer {
    Credit &c;
    rc::Request q{{ApplicationPrincipalKind::account, "I", "B"}, {{0}, {1}}, I::accept};
    std::optional<rc::Check> deny;
    std::string revision = "one";
    Checks checks;
    bool absent{}, sawAmounts{};
    bool unstable{};                          // another authority revision at every check
    std::optional<rc::StoredDecision> judged; // the last stored record put to this reviewer
    std::optional<rc::AttemptFacts> attempt;  // the last attempt put to this reviewer
    std::size_t resumeChecks{};               // how many of the checks used the Resume permission
    explicit Review(Credit &store) : c(store) {}
    rc::Decision check(const SqliteWorkSession &s, rc::Check step,
                       const ApplicationPrincipalBinding &who, const SessionLookupRequest &proof,
                       const rc::Details *facts) override {
        checks.push_back(step);
        require(who.principal_ref == q.account.principal_ref &&
                    proof.digest == StartRig::lookup(who.principal_ref.front()).digest &&
                    !s.execute({"SELECT 1", {}}).empty(),
                "current reviewer on writer");
        require((step == rc::Check::admission) == !facts, "admit before protected details");
        if (facts) {
            require(facts->subject.cid == q.subject.cid &&
                        facts->subject.receipt == q.subject.receipt && facts->intent == q.intent,
                    "authorize canonical pair and verb");
            if (step == rc::Check::authorize && facts->award) {
                const auto &a = *facts->award;
                sawAmounts = a.requests.size() == 2 && a.actuals.size() == 2 &&
                             a.requests[0].target_ref == "main" &&
                             a.requests[0].requested_units == 5000 && a.main_added_ms == 2000 &&
                             a.track_ref == "goals" && a.micro_points == 2500000;
            }
        }
        return answer(step);
    }
    rc::Decision check_stored(const SqliteWorkSession &s, rc::Check step,
                              const ApplicationPrincipalBinding &who,
                              const SessionLookupRequest &proof,
                              const rc::StoredDecision &record) override {
        checks.push_back(step);
        require(step != rc::Check::admission && who.principal_ref == q.account.principal_ref &&
                    proof.digest == StartRig::lookup(who.principal_ref.front()).digest &&
                    !s.execute({"SELECT 1", {}}).empty(),
                "current reviewer of a stored record");
        judged = record;
        return answer(step);
    }
    rc::Decision check_resume(const SqliteWorkSession &s, rc::Check step,
                              const ApplicationPrincipalBinding &who,
                              const SessionLookupRequest &proof,
                              const rc::AttemptFacts *facts) override {
        checks.push_back(step);
        ++resumeChecks;
        require((step == rc::Check::admission) == !facts &&
                    who.principal_ref == q.account.principal_ref &&
                    proof.digest == StartRig::lookup(who.principal_ref.front()).digest &&
                    !s.execute({"SELECT 1", {}}).empty(),
                "current reviewer of an attempt");
        if (facts)
            attempt = *facts;
        return answer(step);
    }
    rc::Decision answer(rc::Check step) const {
        return {deny == step ? rc::Access::denied : rc::Access::permit,
                unstable ? revision + std::to_string(checks.size()) : revision};
    }
    // Contributions start at zero and receipts at one. A correction can consume only a receipt.
    void checkPair(rc::Selector pair) {
        require(c.r.inspect("SELECT contribution_id,receipt_id FROM subathon_rule_intake "
                            "ORDER BY receipt_id DESC LIMIT 1") ==
                    SqlRows{{encode_contribution_id(pair.cid),
                             encode_receipt_uint64(pair.receipt.value)}},
                "expected original pair in custody");
    }
    void held(Cheer &lane, int bits = 250) {
        c.manual(true);
        lane.ready(1, bits, 3);
        checkPair(q.subject);
        require(c.enter().status == rs::ChainRefusal::none, "started host");
    }
    rc::Preview call() {
        checks.clear();
        sawAmounts = false;
        return c.rules->preview_review(q, StartRig::lookup(q.account.principal_ref.front()),
                                       absent ? nullptr : this);
    }
    // SQLite total_changes also catches rolled-back DML. The table image covers
    // custody, all balances, awards, audits, attempts, jobs and dispatch state.
    qint64 changes() {
        qint64 n{};
        c.work([&](auto &s) {
            n = s.execute({"SELECT total_changes()", {}}).front().front().toLongLong();
        });
        return n;
    }
    rc::Preview expect(S status, int times = 1) {
        auto image = c.r.image();
        const auto n = changes();
        rc::Preview result;
        for (int i = 0; i < times; ++i) {
            result = call();
            if (result.status != status)
                require(false, QString("preview status %1, expected %2")
                                   .arg(int(result.status))
                                   .arg(int(status)));
            require(result.basis.has_value() == (status == S::ready), "only Ready issues consent");
            if (status == S::denied || status == S::unavailable)
                require(!result.details, "redacted refusal");
            if (status == S::ready || status == S::held) {
                require(result.details && result.details->subject.cid == q.subject.cid &&
                            result.details->subject.receipt == q.subject.receipt &&
                            result.details->intent == q.intent &&
                            checks == Checks{rc::Check::admission, rc::Check::authorize,
                                             rc::Check::disclose},
                        "checked canonical preview");
            }
        }
        require(c.r.image() == image && changes() == n, "no preview writes or dispatch");
        return result;
    }
    rc::Preview first() {
        auto image = c.r.image();
        auto n = changes();
        auto p = call();
        require(c.r.image() == image && changes() == n, "initial read only");
        q.previous = p.basis;
        return p;
    }
    void refuseSelection() {
        auto p = first();
        require(
            (p.status == S::unavailable || p.status == S::denied || p.status == S::unsupported) &&
                !p.details && !p.basis,
            "unverified selection refuses without details");
    }
    rc::Award award() {
        auto result = expect(S::ready);
        require(result.details->award && result.details->stops.empty() &&
                    result.details->blockers.empty(),
                "known award");
        q.previous = result.basis;
        return *result.details->award;
    }
    void change(QString sql) {
        c.work([&](auto &s) {
            (void)s.execute({sql, {}});
            require(s.execute({"SELECT changes()", {}}).front().front().toInt() == 1,
                    "one fixture edit");
        });
    }
};

inline void timeAward(const rc::Award &a, int requested, int main, int debt, int loss) {
    require(a.main_added_ms == main && a.debt_repaid_ms == debt && a.cap_loss_ms == loss &&
                a.requests.size() == a.actuals.size() && !a.requests.empty(),
            "time totals");
    const auto &r = a.requests.front();
    const auto &e = a.actuals.front();
    const auto &v = e.components;
    require(r.action_ref == "add" && r.rule_ref == "sub" && r.target_ref == "main" &&
                r.requested_units == requested && e.request_ordinal == 1 &&
                e.requested_units == requested && v.size() == 3 &&
                v[0].kind == fin::CK::main_delta && v[0].units == main &&
                v[1].kind == fin::CK::debt_delta && v[1].units == -debt &&
                v[2].kind == fin::CK::cap_limited_time && v[2].units == loss,
            "ordered actual time");
}
inline void capped(Review &review, int main = 2000, const Crossings &expected = firstTwo) {
    const auto a = review.award();
    timeAward(a, 5000, main, 0, 5000 - main);
    require(a.requests.size() == 2 && a.requests[1].action_ref == "points" &&
                a.requests[1].target_ref == "goals" && a.requests[1].requested_units == 2500000 &&
                a.actuals[1].request_ordinal == 2 && a.actuals[1].components.size() == 1 &&
                a.actuals[1].components[0].kind == fin::CK::score &&
                a.actuals[1].components[0].target_ref == "goals" &&
                a.actuals[1].components[0].units == 2500000 && a.track_ref == "goals" &&
                a.micro_points == 2500000 && a.crossings == expected,
            "configured score and crossings");
}

inline void parity() {
    Credit live(goals());
    Cheer source(live, true);
    source.ready();
    live.enter();
    require(live.turn(Outcome::committed), "live pass");
    auto h = live.head();
    require(h.timer.main_remaining_ms == 82000 && h.time_debt_ms == 0 &&
                h.balances.at(0).target_ref == "goals" && h.balances.at(0).units == 2500000 &&
                live.r.inspect("SELECT component_kind,units FROM subathon_app_components ORDER BY "
                               "component_kind") ==
                    SqlRows{{0, 2000}, {1, 0}, {2, 2500000}, {5, 3000}},
            "live components");
    live.work([&](auto &s) {
        auto p = ProgramMilestones{}.progress(s, live.file, live.file.configuration_ref);
        auto done =
            std::get<std::optional<core::MilestoneProgressionData>>(p).value().completed_prefix;
        require(done.size() == 2 && done[0].milestone_ref == "m1" && done[1].milestone_ref == "m2",
                "live crossings");
    });
    Credit c(goals());
    Cheer lane(c, true);
    Review review(c);
    review.held(lane);
    capped(review);
    h = c.head();
    require(review.sawAmounts && h.timer.main_remaining_ms == 80000 &&
                h.balances.at(0).units == 0 &&
                std::get<sd::LiveCut>(c.r.program->project(h)).paused &&
                c.r.inspect("SELECT phase FROM subathon_rule_intake") == SqlRows{{3}} &&
                !c.r.count("subathon_app_claims") && c.turn(Outcome::idle),
            "still paused and pending");
}

inline void paused(I intent) {
    auto doc = QJsonDocument::fromJson(fileFor(80000, false, "1000.5")).object();
    auto rules = doc["rules"].toObject();
    auto def = rules["definitions"].toArray().first().toObject();
    def["common_condition"] =
        QJsonDocument::fromJson(R"([{"flag":{"field":"paused","op":"equal","value":true}}])")
            .array();
    rules["definitions"] = QJsonArray{def};
    doc["rules"] = rules;
    Credit c(QJsonDocument(doc).toJson());
    Cheer lane(c, true);
    Review review(c);
    review.held(lane);
    c.manual(false);
    review.q.intent = intent;
    auto a = review.award();
    timeAward(a, 1000, 1000, 0, 0);
    require(a.requests.front().exact_requested_units * 2 == 2001, "retain exact half");
    review.q.intent = intent == I::accept ? I::reject : I::accept;
    review.expect(S::stale);
}

// #1781: the event runs on exactly the file with 65 milestones, valid but for their number.
inline void startedOver(Credit &c) {
    const auto bytes = goals(65);
    const auto ref =
        "server-file/1/" +
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
    for (const auto &file : {c.file, *c.r.program->configuration()})
        require(file.file_document == bytes && file.configuration_ref == ref &&
                    file.file_ref == ref + "/file" &&
                    file.rules_document == c.file.rules_document &&
                    file.milestones.targets.size() == 65 &&
                    file.milestones.targets.back().target_micro_points == 65000000,
                "all 65 milestones in both settings");
    const auto h = c.head();
    require(h.configuration_ref == ref && h.balances.size() == 1 &&
                h.balances[0].kind == ApplicationBalanceKind::score &&
                h.balances[0].target_ref == "goals" && h.balances[0].units == 0,
            "one zero balance");
    c.work([&](auto &s) {
        const auto retained = [&](const std::string &key, const QByteArray &document) {
            const auto r = SqliteRetainedContextStore(s).find({RetainedKind::configuration, key});
            return r && !r->configuration && r->document == document;
        };
        require(retained(ref, c.file.rules_document) && retained(ref + "/file", bytes) &&
                    std::holds_alternative<milestone::Derive>(milestone::stored(s, c.file)),
                "retained rules and file, no milestone history");
    });
}

inline void targetLimit(int count) {
    Credit c = count == 65 ? Credit(StartedOver{}, goals(65), goals(64)) : Credit(goals(count));
    if (count == 65)
        startedOver(c);
    Cheer lane(c, true);
    Review review(c);
    review.held(lane);
    if (count == 65) {
        auto p = review.expect(S::unsupported);
        require(!p.details || !p.details->award, "no partial crossings");
        require(review.checks ==
                    Checks{rc::Check::admission, rc::Check::authorize, rc::Check::disclose},
                "every check before unsupported");
        return;
    }
    auto a = review.award();
    require(a.micro_points == 64000000 && a.crossings.size() == 64, "64 crossings");
    for (int i = 1; i <= 64; ++i)
        require(a.crossings[i - 1] == rc::Crossing{"m" + std::to_string(i), i * 1000000},
                "ordered threshold");
}

inline void grant(Credit &c, bool revoke, bool restore = false) {
    c.work([&](auto &s) {
        auto trust = combined_permission_graph_trust();
        SqlitePermissionGraphUnit graph(s, "I", trust);
        auto g = std::get<StoredPermissionGraph>(graph.load());
        auto changed = g.grant;
        if (revoke) {
            auto owner =
                std::ranges::find(changed.accounts, "A", &core::PermissionEditableAccount::account);
            require(owner != changed.accounts.end(), "owner grant account");
            auto &entries = owner->individual_entries;
            require(
                std::erase_if(
                    entries, [](auto &e) { return e.operation == "rule.delta.micro_points"; }) == 1,
                "remove only score GRANT");
        }
        require(graph.replace_grant_from_owner(g.revision, changed) == PermissionGraphWrite::staged,
                "grant revision");
        if (restore)
            require(graph.replace_grant_from_owner(g.revision + 1, g.grant) ==
                        PermissionGraphWrite::staged,
                    "restore grant");
    });
}

inline void freshness(QByteArray tag) {
    Credit c(tag == "E_running" ? fileFor() : goals());
    Cheer lane(c, true);
    Review review(c);
    review.held(lane);
    if (tag.startsWith("E_") || tag == "F_score")
        c.manual(false);
    auto &extra = ReviewFixture::facts(*c.rules);
    if (tag == "F_hold") {
        extra.ordinary_version = "first";
        review.q.intent = I::reject;
    }
    auto before = review.first();
    if (tag == "F_score") {
        lane.ready(2, 251);
        require(c.turn(Outcome::committed) && c.head().balances.at(0).units == 1000000,
                "one point independently credited");
    } else if (tag == "F_grant")
        grant(c, false);
    else if (tag == "F_revision")
        review.revision = "two";
    else if (tag == "F_pause")
        c.manual(false);
    else if (tag == "F_reviewer")
        review.q.account.principal_ref = "A";
    else if (tag == "F_hold")
        extra.ordinary_version = "second";
    else if (tag == "N_file") {
        Credit other(goals(3, 5));
        Cheer source(other, true);
        Review changed(other);
        changed.held(source);
        changed.q.previous = before.basis;
        changed.expect(S::stale);
        require(before.status == S::ready && before.basis, "initial consent");
        changed.q.previous.reset();
        capped(changed);
        return;
    } else
        c.r.now = {1000, 2000};
    if (tag == "E_running")
        timeAward(review.award(), 5000, 5000, 0, 0);
    else if (tag == "N_paused")
        capped(review);
    else if (tag == "E_capped") { // #2123: the time that fits now, by the first consent
        capped(review, 3000);
        require(review.q.previous == before.basis, "the same consent");
    } else {
        review.expect(S::stale);
        review.q.previous.reset();
        if (tag == "F_score")
            capped(review, 2000, {{"m2", 2000000}});
    }
    require(before.status == S::ready && before.basis, "initial consent");
}

inline void access(QByteArray tag) {
    Credit c(goals());
    Cheer lane(c, true);
    Review review(c);
    if (tag == "G_author") {
        c.manual(true);
        missingAuthor(lane, true);
        review.checkPair(review.q.subject);
        c.enter();
        review.refuseSelection();
        return;
    }
    review.held(lane);
    review.q.previous = rc::Basis{};
    if (tag == "G_grant" || tag == "G_restored") {
        const bool restore = tag == "G_restored";
        grant(c, true, restore);
        if (restore) {
            review.q.previous.reset();
            return capped(review);
        }
        auto d = review.expect(S::held).details.value();
        require(!d.award && d.blockers == std::vector{R::author_grant} && d.stops.size() == 1 &&
                    d.stops[0].rule_ref == "sub" && d.stops[0].position == 1 &&
                    d.stops[0].refusal == core::RuleActionRefusal::authorization_hold &&
                    d.stops[0].channel == core::RuleAuthorityChannel::grant,
                "whole award held");
        return;
    }
    using enum rc::Check;
    if (tag == "G_absent") {
        review.absent = true;
        review.expect(S::unavailable);
        return;
    }
    review.deny = tag == "G_session" ? admission : tag == "G_verb" ? authorize : disclose;
    review.expect(S::denied);
    Checks expected{admission, authorize, disclose};
    expected.resize(tag == "G_session" ? 1 : tag == "G_verb" ? 2 : 3);
    require(review.checks == expected && (tag == "G_session" || review.sawAmounts), "access order");
}

inline void blocker(QByteArray tag) {
    const bool end = tag.startsWith("H_finished");
    auto file = fileFor();
    if (end)
        file = edit(file, R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 2000)");
    Credit c(file);
    Cheer lane(c, true);
    Review review(c);
    review.held(lane, tag == "H_finished_zero" ? 249 : 250);
    auto &extra = ReviewFixture::facts(*c.rules);
    R reason = R::finished;
    if (end)
        c.r.now = {1000, 2000};
    else if (tag == "H_evidence") {
        review.change("UPDATE subathon_contributions SET payment_evidence=0");
        reason = R::evidence;
    } else if (tag == "H_valuation") {
        review.change("UPDATE subathon_contributions SET monetary=1,missing_rate=1");
        reason = R::valuation;
    } else if (tag == "H_settlement") {
        review.change("UPDATE subathon_contributions SET settlement=0");
        reason = R::settlement;
    } else if (tag == "H_recovery") {
        extra.recovery = true;
        reason = R::recovery;
    } else if (tag == "H_ordinary") {
        extra.ordinary_version = "one";
        reason = R::ordinary;
    } else if (tag == "H_repeated") {
        extra.repeated = true;
        reason = R::repeated_payment;
    } else {
        extra.financial = true;
        reason = R::financial;
    }
    review.q.previous = rc::Basis{};
    auto p = review.expect(end ? S::finished : S::held);
    if (!end)
        require(p.details->blockers == std::vector{reason} && !p.details->award, "specific hold");
    review.q.previous.reset();
    review.q.intent = I::reject;
    auto denied = reason == R::repeated_payment || reason == R::financial;
    auto d = review.expect(denied ? S::held : S::ready).details.value();
    require(d.blockers == std::vector{reason} && !d.award, "preserve blocker on Reject");
}

inline void selection(QByteArray tag) {
    Credit c;
    Cheer lane(c, tag != "I_context");
    Review review(c);
    if (tag == "I_live" || tag == "I_claimed") {
        lane.ready();
        review.checkPair(review.q.subject);
        c.enter();
        if (tag == "I_claimed")
            require(c.turn(Outcome::committed) && c.r.count("subathon_app_claims") == 1,
                    "claimed original");
    } else {
        review.held(lane);
        if (tag == "I_receipt" || tag == "I_cid") {
            lane.ready(2, 250, 3);
            const rc::Selector other{{1}, {2}};
            review.checkPair(other);
            if (tag == "I_receipt")
                review.q.subject.receipt = other.receipt;
            else
                review.q.subject.cid = other.cid;
        } else if (tag == "I_installation")
            review.q.account.installation_ref = "other";
        else if (tag == "I_rejected")
            review.change("UPDATE subathon_contributions SET review=3");
        else if (tag == "I_withheld")
            review.change("UPDATE subathon_retained_contexts SET document=zeroblob(4101) WHERE "
                          "reference IN (SELECT capture_ref FROM subathon_rule_intake)");
    }
    review.refuseSelection();
}

inline void resume() {
    Credit c;
    Review review(c);
    {
        Cheer lane(c, true);
        review.held(lane);
    }
    auto before = review.first();
    review.change(R"(INSERT INTO subathon_rule_chain_attempts
        (installation_ref,root_ref,unit_ref,purpose,anchor_ref,receipt_id,normalized_occurrence_ref)
        SELECT installation,CAST('rule-intake:1' AS BLOB),CAST('U1' AS BLOB),0,
        CAST('rule-intake:1' AS BLOB),receipt_id,CAST('rule-intake:1' AS BLOB)
        FROM subathon_rule_intake)");
    c.reopen();
    c.enter();
    review.expect(S::needs_resume);
    require(before.status == S::ready && before.basis, "pre-interruption consent");
    review.change(R"(INSERT INTO subathon_rule_chain_closures
        (installation_ref,root_ref,unit_ref,kind,decision_ref)
        SELECT installation_ref,root_ref,unit_ref,1,CAST('resume' AS BLOB)
        FROM subathon_rule_chain_attempts)");
    c.reopen();
    c.enter();
    review.expect(S::stale);
    review.q.previous.reset();
    timeAward(review.award(), 5000, 5000, 0, 0);
    require(c.turn(Outcome::idle) &&
                c.r.inspect("SELECT phase FROM subathon_rule_intake") == SqlRows{{3}} &&
                c.follows(80000) && !c.r.count("subathon_app_operations"),
            "Resume never credits");
}

inline void clock(QByteArray tag) {
    Credit c;
    Cheer lane(c, true);
    Review review(c);
    review.held(lane);
    c.manual(false);
    if (tag == "L_sample") {
        require(c.r.inspect("SELECT phase FROM subathon_rule_intake") == SqlRows{{3}},
                "resuming the timer leaves the contribution held");
        require(bool(c.r.wake), "armed before failing sample");
        c.r.qualified = false;
        review.expect(S::unavailable);
        require(c.r.program->unavailable() == Off::unqualified && !c.r.wake, "unqualified latch");
        return;
    }
    int id = 2;
    if (tag == "L_after_credit") {
        lane.ready(id++);
        require(c.turn(Outcome::committed), "prior live credit");
    }
    review.expect(S::ready, 1025);
    lane.ready(id);
    require(c.turn(Outcome::committed) && c.follows(id == 2 ? 85000 : 90000),
            "live after journal wrap");
    auto h = c.head();
    require(std::holds_alternative<sd::LiveCut>(c.r.program->project(h)) &&
                c.r.fire({5000, 6000}) && c.r.fire({5000, 6000}),
            "adoption and wakes");
    auto slot = awaitResult<sd::LiveReadOutcome>([&](auto done) {
        require(sd::LiveClockStore::read(*c.r.writer, done) == StorageError::none,
                "read heartbeat");
    });
    require(slot.cut && slot.cut->heartbeat && slot.cut->heartbeat->elapsed_ms == 5000,
            "heartbeat saved");
}

inline void writer(bool busy) {
    Credit c;
    Cheer lane(c, true);
    Review review(c);
    review.held(lane);
    auto image = c.r.image();
    rc::Preview p;
    if (busy) {
        c.work([&](auto &) { p = review.call(); });
    } else {
        require(
            subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                *c.r.writer, subathon::server::testing::WorkControlFault::lose_next_rollback_ack) ==
                StorageError::none,
            "lose acknowledgement");
        p = review.call();
    }
    require(p.status == S::unavailable && !p.details && !p.basis && c.r.image() == image,
            "no facts or changes on writer failure");
    if (busy)
        require(review.checks.empty(), "no nested work");
    else
        require(c.r.writer->run_idle_owner_work({}).error == WorkError::writer_unavailable,
                "writer closed");
}

inline void run(QByteArray tag) {
    if (tag == "A")
        return parity();
    if (tag.startsWith("B_"))
        return paused(tag == "B_accept" ? I::accept : I::reject);
    if (tag.startsWith("D_"))
        return targetLimit(tag == "D_64" ? 64 : 65);
    if (tag.startsWith("E_") || tag.startsWith("F_") || tag.startsWith("N_"))
        return freshness(tag);
    if (tag.startsWith("G_"))
        return access(tag);
    if (tag.startsWith("H_"))
        return blocker(tag);
    if (tag.startsWith("I_"))
        return selection(tag);
    if (tag == "K")
        return resume();
    if (tag.startsWith("L_"))
        return clock(tag);
    if (tag.startsWith("M_"))
        return writer(tag == "M_busy");
    Credit c(goals());
    Cheer lane(c, true);
    Review review(c);
    if (tag == "C_zero") {
        review.held(lane, 249);
        auto a = review.award();
        require(a.requests.empty() && a.actuals.empty() && !a.main_added_ms && !a.debt_repaid_ms &&
                    !a.cap_loss_ms && !a.micro_points && a.crossings.empty(),
                "known zero");
        return;
    }
    review.held(lane);
    using enum ReviewFixture::Proposal;
    ReviewFixture::facts(*c.rules).proposal = tag == "J_group"     ? group
                                              : tag == "J_unknown" ? unknown
                                                                   : generated;
    review.q.previous = rc::Basis{};
    review.expect(S::unsupported);
}
} // namespace api009a4::preview
