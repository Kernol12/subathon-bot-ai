// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../support/restart_store_copy.hpp"
#include "reviewed_credit_cases.hpp"
#include <map>

// #1610, reviewed_credit.hpp revision 2. The stored bytes are built here from the layout in that
// header and contribution-review-writer-v1, never with the server's codecs.
namespace api009a4::decision {
using namespace preview;
using D = rc::DecisionStatus;
using C = rc::Check;
using Fault = subathon::server::testing::WorkControlFault;
using Step = ReviewFixture::Step;
using P = ReviewFixture::Proposal;
inline const Checks all{C::admission, C::authorize, C::disclose}, admission{C::admission};

inline QByteArray num(quint64 value, int width = 8) {
    QByteArray out;
    while (width--)
        out.append(char(value >> (8 * width)));
    return out;
}
inline QByteArray field(QByteArrayView value) {
    return num(quint64(value.size()), 4) + value.toByteArray();
}
inline const QByteArray noHolds = num(0, 4);

struct Rig {
    Credit c;
    std::optional<Cheer> lane;
    Review r{c};
    rc::DecisionRequest q;

    explicit Rig(const QByteArray &file = goals(), int bits = 250) : c(file) {
        r.q.intent = I::reject;
        lane.emplace(c, true);
        r.held(*lane, bits);
        consent();
    }
    auto &extra() { return ReviewFixture::facts(*c.rules); }
    // The reviewer's fresh Ready preview, and the request that consents to it.
    rc::Details consent(const std::string &key = "w1") {
        r.q.previous.reset();
        const auto p = r.expect(S::ready);
        q = {r.q.account, r.q.subject, r.q.intent, *p.basis, key, "d1", "not eligible"};
        return *p.details;
    }
    void use(const rc::DecisionRequest &request) {
        q = request;
        r.q.account = q.account;
        r.q.subject = q.subject;
    }
    bool same(const rc::StoredDecision &v) const {
        return v.subject.cid == q.subject.cid && v.subject.receipt == q.subject.receipt &&
               v.intent == I::reject && v.actor == q.account.principal_ref &&
               v.decision_ref == q.decision_ref && v.reason == q.reason && v.effects.empty();
    }
    rc::DecisionReply decide(D status) {
        r.checks.clear();
        r.judged.reset();
        const auto proof = StartRig::lookup(q.account.principal_ref.front());
        auto a = c.rules->decide_review(q, proof, r.absent ? nullptr : &r);
        if (a.status != status)
            require(false,
                    QString("decision status %1, expected %2").arg(int(a.status)).arg(int(status)));
        const bool stored = status == D::rejected || status == D::repeated;
        require(a.stored.has_value() == stored &&
                    a.details.has_value() == (status == D::stale || status == D::held),
                "only the documented facts");
        require(!stored || (same(*a.stored) && r.checks == all), "stored decision");
        return a;
    }
    // Every answer without a decision: no write, and the read ended normally.
    rc::DecisionReply refuse(D status, const std::optional<Checks> &checks = all) {
        const auto image = c.r.image();
        const auto n = r.changes();
        auto a = decide(status);
        require(c.r.image() == image && r.changes() == n, "no write");
        require(!checks || r.checks == *checks, "access order");
        require(r.checks.empty()
                    ? a.transaction == Tx::not_started
                    : a.transaction == Tx::rolled_back && a.error == WorkError::not_committed,
                "normal end of the read");
        return a;
    }
    void repeat() {
        refuse(D::repeated);
        require(r.judged && same(*r.judged), "reauthorized the stored record");
    }

    std::map<QString, SqlRows> tables() {
        const auto names = c.r.inspect("SELECT name FROM sqlite_schema WHERE type='table' AND name "
                                       "NOT LIKE 'sqlite_%' ORDER BY name");
        const auto image = c.r.image();
        std::map<QString, SqlRows> out;
        for (qsizetype i = 0; i < names.size(); ++i)
            out[names[i][0].toString()] = image.at(std::size_t(i));
        return out;
    }
    SqlRows decisions() {
        return c.r.inspect("SELECT * FROM subathon_review_work JOIN subathon_review_entries "
                           "USING(installation_ref,work_scope,work_ref)");
    }
    // `live` is the head token at the decision, `blockers` the core codes in ascending order.
    void stored(const std::string &live, const QByteArray &blockers, const QByteArray &holds) {
        const QByteArray key = "reviewed-credit:" + QByteArray::fromStdString(q.work_ref);
        const QByteArray basis(reinterpret_cast<const char *>(q.basis.data()), 32);
        const auto cid = num(q.subject.cid.value), receipt = num(q.subject.receipt.value);
        const auto who = field(q.account.principal_ref), decision = field(q.decision_ref);
        const auto plan = "rule-intake:" + QByteArray::number(q.subject.receipt.value) + "/plan";
        const auto manifest = "SRW1" + field("I") + field("review") + field(key) + num(0, 1) + who +
                              who + num(1, 4) + cid + receipt + num(1, 1) + field("SRP1" + basis) +
                              QByteArray(10, '\0') + decision + field(q.reason);
        const auto outcome = "SRO1" + num(2, 1) + decision + field(plan) + num(1) + num(1) +
                             field(live) + cid + receipt + num(0, 1) +
                             num(quint64(blockers.size()), 4) + blockers + num(0, 1) + holds +
                             num(0, 4) + num(0, 1);
        require(c.r.inspect("SELECT manifest,entry_count,next_ordinal,ordinal,status,decision_kind,"
                            "contribution_id,receipt_id,outcome,application_scope IS NULL,"
                            "application_ref IS NULL FROM subathon_review_work JOIN "
                            "subathon_review_entries USING(installation_ref,work_scope,work_ref) "
                            "WHERE installation_ref=X'49' AND work_scope=CAST('review' AS BLOB) "
                            "AND work_ref=X'" +
                            key.toHex() + "'") ==
                    SqlRows{{manifest, 1, 2, 1, 2, 2, cid, receipt, outcome, 1, 1}},
                "independent SRW1 and SRO1");
        require(c.r.count("subathon_review_work") == 1 && c.r.count("subathon_review_entries") == 1,
                "one terminal entry");
    }
    // The first final decision: four changed rows and nothing else in any table.
    void reject(const QByteArray &blockers = {}, const QByteArray &holds = noHolds) {
        auto before = tables();
        const auto live = c.head().token;
        const auto n = r.changes();
        const auto a = decide(D::rejected);
        require(a.transaction == Tx::committed && a.error == WorkError::none &&
                    r.changes() == n + 4,
                "one acknowledged commit of four rows");
        stored(live, blockers, holds);
        auto after = tables();
        for (auto name : {"subathon_review_work", "subathon_review_entries"})
            require(before[name].isEmpty() && !after[name].isEmpty(), "first decision"),
                after[name].clear();
        // Column 12 is review. Contribution IDs start at zero in row order.
        before["subathon_contributions"][qsizetype(q.subject.cid.value)][12] = 3;
        require(before == after, "one contribution cell and the journal only");
        pair(3);
    }
    // Phase, review, application and attempts of one receipt. No pass, operation, claim or job.
    void pair(int review, int phase = 3, int receipt = 1, int attempts = 0) {
        const auto rows = c.r.inspect(QString(R"(SELECT i.phase,k.review,k.application,
(SELECT count(*) FROM subathon_rule_chain_attempts a WHERE a.receipt_id=i.receipt_id),
(SELECT count(*) FROM subathon_rule_chain_units u WHERE u.receipt_id=i.receipt_id),
(SELECT count(*) FROM subathon_app_operations o WHERE o.receipt_id=i.receipt_id
 OR o.contribution_id=i.contribution_id),
(SELECT count(*) FROM subathon_app_claims m WHERE (m.subject_kind=0
 AND m.subject_id=i.contribution_id) OR (m.subject_kind=1 AND m.subject_id=i.receipt_id)),
(SELECT count(*) FROM subathon_app_jobs)
FROM subathon_rule_intake i JOIN subathon_contributions k
ON k.contribution_id=i.contribution_id WHERE i.receipt_id=X'%1')")
                                          .arg(num(quint64(receipt)).toHex()));
        require(rows == SqlRows{{phase, review, 0, attempts, 0, 0, 0, 0}}, "uncredited pair");
    }
    void pending() {
        pair(0);
        require(!c.r.count("subathon_review_work") && !c.r.count("subathon_review_entries"),
                "no reserved key");
    }

    void enter() { require(c.enter().status == rs::ChainRefusal::none, "started host"); }
    void reopen() {
        lane.reset();
        c.reopen();
        enter();
    }
    // Mixed with a second held Cheer (contribution 1, receipt 2).
    void other(std::uint64_t cid, std::uint64_t receipt) {
        lane->ready(2, 250, 3);
        r.q.subject = q.subject = {{cid}, {receipt}};
    }
    // The caller unpauses first.
    void credit(int bits = 250) {
        lane->ready(2, bits);
        require(c.turn(Outcome::committed), "live credit of the second Cheer");
    }
    void stopped() {
        require(c.turn(Outcome::stopped) && r.call().status == S::unavailable, "no further turn");
        decide(D::unavailable);
    }
    // One lost acknowledgement. The old path stays latched, a copy stands for the new process.
    void lose(Fault fault) {
        require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *c.r.writer, fault) == StorageError::none,
                "lose the next acknowledgement");
        const auto a = decide(D::uncertain);
        require(a.transaction == Tx::outcome_unknown && a.error == WorkError::uncertain_outcome,
                "the writer's own report");
        stopped();
        lane.reset();
        c.rules.reset();
        c.r.stop();
        c.r.db = restart_store::copy(c.r.db);
        c.launch();
        enter();
    }
};
using Edit = std::function<void(Rig &)>;
inline void later(Rig &x) { x.c.r.now = {1000, 2000}; }
inline QByteArray ending() {
    return edit(fileFor(), R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 2000)");
}

// D. A changed projection refuses. Fresh consent then reuses the same key.
inline void revalidate(const Edit &change, D refusal = D::stale,
                       const std::vector<R> &appeared = {}, const QByteArray &file = goals(),
                       int bits = 250) {
    Rig x(file, bits);
    change(x);
    const auto a = x.refuse(refusal);
    require(!a.details || a.details->blockers == appeared, "stale before the decision");
    x.pending();
    x.extra() = {};
    const auto fresh = x.consent();
    require(fresh.blockers == appeared && fresh.award.has_value() == appeared.empty(),
            "fresh verified consent");
    x.reject();
}
inline void unsupported(P proposal) {
    revalidate([=](Rig &x) { x.extra().proposal = proposal; }, D::unsupported);
}

// E. The same access on a first Reject and on the retry of a stored one.
inline void access(const Edit &change, D status, const Checks &checks, bool retry = false) {
    Rig x;
    if (retry)
        x.reject();
    change(x);
    x.refuse(status, checks);
    if (!retry)
        return x.pending();
    x.r.deny.reset();
    x.repeat();
}
inline void deny(C step, bool retry) {
    access([=](Rig &x) { x.r.deny = step; }, D::denied,
           Checks(all.begin(), all.begin() + int(step) + 1), retry);
}

// F, R1589-4. The paused preview or Reject of one Cheer never releases another one.
inline void isolation(bool rejected) {
    Rig x;
    if (rejected)
        x.reject();
    x.lane->ready(2, 250, 3);
    x.pair(0, 3, 2);
    if (!rejected) {
        x.r.q.previous = x.q.basis;
        x.r.expect(S::ready);
        x.reject();
    }
    x.pair(0, 3, 2);
    require(x.c.turn(Outcome::idle) &&
                std::get<sd::LiveCut>(x.c.r.program->project(x.c.head())).paused,
            "host stays paused");
}

// G, I. The first decision stays the only one and repeats after any later event.
inline void repeats(const Edit &event, const QByteArray &file = goals()) {
    Rig x(file);
    x.reject();
    const auto kept = x.decisions();
    event(x);
    x.repeat();
    require(x.decisions() == kept, "one first decision");
    x.pair(3);
}
inline void conflict(const Edit &change) {
    repeats([&](Rig &x) {
        const auto first = x.q;
        change(x);
        x.use(rc::DecisionRequest(x.q));
        x.refuse(D::conflict);
        x.use(first);
        require(x.r.judged && x.same(*x.r.judged), "asked for the stored record");
    });
}
inline void final(const Edit &event, const QByteArray &file = goals()) {
    repeats(
        [&](Rig &x) {
            event(x);
            require(x.c.turn(Outcome::idle) && x.c.r.count("subathon_rule_intake") == 1 &&
                        x.c.r.count("subathon_contributions") == 1,
                    "one original and no turn");
        },
        file);
}
inline void order(bool ownerFirst) {
    Rig x;
    auto first = x.q;
    x.r.q.account.principal_ref = "A";
    x.consent("w2");
    auto second = x.q;
    if (ownerFirst)
        std::swap(first, second);
    x.use(first);
    x.reject();
    x.use(second);
    x.refuse(D::unavailable, admission);
    x.use(first);
    x.repeat();
    require(x.c.r.count("subathon_review_work") == 1, "loser's key unused");
}
inline void replay(Rig &x) {
    const IntakePolicy::Enrollment enrollment{x.lane->cfg, x.lane->reg.registry_revision,
                                              "activation"};
    x.lane.reset();
    require(Recovery{}.reopen(x.c, enrollment).state == IntakeState::committed,
            "startup recovery finds no open work");
    x.enter();
}
inline void changeRules(Rig &x) {
    x.lane.reset();
    x.c.rules.reset();
    x.c.r.stop();
    const auto file = std::exchange(x.c.r.bytes, goals(3, 5));
    require(x.c.r.launch(limits).status == Status::configuration_changed, "changed rules");
    x.pair(3);
    x.c.r.stop();
    x.c.r.bytes = file;
    x.c.launch();
    x.enter();
}
inline void again(Rig &x, I intent) {
    x.r.q.intent = intent;
    x.r.q.previous.reset();
    x.r.expect(S::unavailable);
    x.r.q.intent = I::reject;
}

// A well-formed refund of the rejected pair. It has neither money nor a credited original.
inline void refund(Rig &x) {
    const auto id = receipt(x.c, "reversal", "refund", core::ReceiptMoney{"5.00", "EUR"}).id;
    const auto image = x.c.r.image();
    x.c.work([&](auto &s) {
        const ApplicationPlanKey plan{"rule-intake:1/plan", 1};
        const auto in = SqliteApplicationBundleStore(s)
                            .read_inputs(plan, ApplicationSubjectKind::contribution)
                            .inputs.value();
        const VerifiedRefundCorrelation link{
            {in.selected_plan.captured.event.identity.origin, {"payment", "P"}, {1}},
            {"refund", "reversal"},
            "verified",
            {0},
            {"test", "missing"},
            plan};
        fin::Authority permitted;
        fin::Inputs current;
        const auto &state = in.current_contribution->contribution.state;
        const ApplicationPrincipalBinding who{ApplicationPrincipalKind::account, "install",
                                              "tester"};
        const ApplicationAudit audit{"tester", "reverse", "synthetic", fin::document()};
        const FinancialRefundCommand command{{"test", "reverse"},
                                             id,
                                             link,
                                             {"refund-plan", 1},
                                             0,
                                             in.current_state.token,
                                             state,
                                             who,
                                             audit};
        const auto quote = fin::quote(0, 50, 200, false, {}, {});
        const auto reply = stage_live_financial_refund(s, command, quote, permitted, current);
        require(reply.disposition == FinancialDisposition::invalid_financial_input &&
                    !current.calls,
                "nothing to refund");
    });
    require(x.c.r.image() == image, "refund changes nothing");
}

// One real ordinary hold of the shipped store. Its cause stays, only the version moves.
struct Hold {
    Credit &c;
    ApplicationHoldDetection d;
    explicit Hold(Credit &credit) : c(credit) {
        const ApplicationHoldObservation seen{
            c.head().token, fin::document(), "policy", "permissions", "tester", "decision", 100, 0};
        auto &cause = d.cause;
        cause.hold_ref = "hold";
        cause.source = {{core::ContributionId{0}}, {1},      {}, {}, {},
                        c.file.configuration_ref,  "context"};
        cause.command = {{"test", "hold"}, fin::document()};
        cause.first_observation = seen;
        cause.kind = ApplicationHoldCauseKind::unresolved_policy;
        cause.missing_policy_reason = "synthetic open question";
        cause.plan_evidence = {ApplicationHoldPlanKind::failed_capture,
                               {},
                               ApplicationHoldExtent::known_prefix,
                               ApplicationHoldStoppedFor::unresolved_capture_policy,
                               fin::document(),
                               {}};
        d.request = {{}, {}, {}, seen, fin::document()};
    }
    QByteArray version(const std::string &next) {
        auto &q = d.request;
        if (!q.proposed_version_ref.empty())
            q.expected_version_ref = q.proposed_version_ref;
        q.proposed_version_ref = next;
        q.mutation_ref = "detect-" + next;
        c.work([&](auto &s) {
            require(SqliteApplicationHoldStore(s).record_detection(d).disposition ==
                        SqliteHoldMutationDisposition::recorded,
                    "ordinary hold version");
        });
        return num(1, 4) + field("hold") + field(next);
    }
};
// J, R1589-6. The hold is shown without an amount. Without it the suppressed award is shown.
inline void blocker(bool first, const std::string &next, bool removed = false) {
    Rig x;
    Hold hold(x.c);
    auto holds = first ? hold.version("v1") : noHolds;
    if (removed)
        x.extra().ordinary_version = "synthetic";
    bool blocked = first || removed;
    auto shown = [&](const rc::Details &d) {
        require(d.blockers == (blocked ? std::vector{R::ordinary} : std::vector<R>{}) &&
                    d.award.has_value() != blocked,
                "blocker or suppressed award, never both");
        if (!blocked)
            timeAward(*d.award, 5000, 2000, 0, 3000);
    };
    shown(x.consent());
    if (removed || !next.empty()) {
        x.extra().ordinary_version.reset();
        if (!next.empty())
            holds = hold.version(next);
        blocked = !removed;
        shown(*x.refuse(D::stale).details);
        x.pending();
        shown(x.consent());
    }
    x.reject({}, holds);
}
// Two active holds in one record. The references are short on purpose: such a text lies inside
// its element, so a reader that keeps a view into a growing list reads freed memory.
inline void twoHolds() {
    Rig x;
    Hold first(x.c), second(x.c);
    second.d.cause.hold_ref = "hold2";
    second.d.cause.command = {{"test", "hold2"}, fin::document()};
    first.version("v1");
    second.version("v2");
    const auto shown = x.consent();
    require(shown.blockers == std::vector{R::ordinary} && !shown.award, "two holds, no amount");
    x.reject({}, num(2, 4) + field("hold") + field("v1") + field("hold2") + field("v2"));
    const auto kept = x.decisions();
    x.repeat();
    require(x.decisions() == kept, "one record with both holds");
}

// K. `codes` are the core::ContributionBlocker values that stay after the review.
inline void eligible(R reason, const Edit &change, const QByteArray &codes = {},
                     const QByteArray &file = fileFor()) {
    Rig x(file);
    change(x);
    const auto d = x.consent();
    require(d.blockers == std::vector{reason} && !d.award, "reason without an amount");
    x.reject(codes);
}
inline void barred(R reason, const Edit &change) {
    Rig x;
    change(x);
    const auto d = x.refuse(D::held).details.value();
    require(d.blockers == std::vector{reason} && !d.award, "held before the old consent");
    x.pending();
}

// L. The stored edits keep the store's CHECKs and foreign keys but contradict the decision.
// The second Cheer lends a real operation, claim and pass.
inline void broken(const Edit &change) {
    Rig x;
    x.reject();
    x.c.manual(false);
    x.credit();
    change(x);
    x.refuse(D::unavailable, std::nullopt);
    x.q.work_ref = "w2";
    x.refuse(D::unavailable, std::nullopt);
}
// The record names plan revision 1. Without that row it is no evidence, for any request.
inline void planless(const Edit &ask) {
    Rig x;
    x.reject();
    // Its optional settlement row refers to it.
    x.c.work(
        [](auto &s) { (void)s.execute({"DELETE FROM subathon_plan_revision_settlements", {}}); });
    x.r.change("DELETE FROM subathon_plan_revisions");
    require(x.c.r.count("subathon_plan_headers") == 1, "the header stays");
    ask(x);
    x.refuse(D::unavailable, admission);
}
inline void cell(bool request, const std::function<void(QByteArray &)> &change) {
    broken([&](Rig &x) {
        const QString table = request ? "subathon_review_work" : "subathon_review_entries",
                      name = request ? "manifest" : "outcome";
        auto bytes = x.c.r.inspect("SELECT " + name + " FROM " + table)[0][0].toByteArray();
        change(bytes);
        x.c.work([&](auto &s) {
            require(s.execute({"UPDATE " + table + " SET " + name + "=? RETURNING 1", {bytes}})
                            .size() == 1,
                    "one cell");
        });
    });
}
// The last character of one stored text is cut off, in every column that has the text. Its length
// and all other bytes stay. The control reads the same record, with one real hold, before it.
inline void incomplete(const std::function<QByteArray(Rig &)> &stored,
                       const std::vector<const char *> &columns, int times = 1) {
    Rig x;
    Hold hold(x.c);
    const auto holds = hold.version("v1");
    x.consent();
    x.reject({}, holds);
    x.repeat();
    const auto text = stored(x);
    const auto old = field(text).repeated(times),
               cut = field(text.chopped(1) + '\xC3').repeated(times);
    for (const QString column : columns) {
        const QString table =
            column == "manifest" ? "subathon_review_work" : "subathon_review_entries";
        auto bytes = x.c.r.inspect("SELECT " + column + " FROM " + table)[0][0].toByteArray();
        require(bytes.count(old) == 1, "one stored place");
        bytes.replace(old, cut);
        x.r.change("UPDATE " + table + " SET " + column + "=X'" + bytes.toHex() + "'");
    }
    x.refuse(D::unavailable, admission);
}
// Further entries of the rejected contribution, each under a key of its own.
inline void others(Rig &x, int count, const QString &status, const QString &kind) {
    for (int i = 0; i < count; ++i) {
        const QString key = "X'" + num(quint64('x' + i), 1).toHex() + "'";
        x.r.change("INSERT INTO subathon_review_work SELECT installation_ref,work_scope," + key +
                   ",manifest,entry_count,next_ordinal FROM subathon_review_work "
                   "WHERE length(work_ref)>1");
        x.r.change("INSERT INTO subathon_review_entries SELECT installation_ref,work_scope," + key +
                   ",ordinal," + status + ",contribution_id,receipt_id," + kind +
                   ",outcome,NULL,NULL FROM subathon_review_entries WHERE length(work_ref)>1");
    }
}

// L2. Nothing is read for a malformed request, nothing after admission is disclosed otherwise.
inline void hidden(const Edit &change, const Checks &checks = admission) {
    Rig x;
    change(x);
    x.refuse(D::unavailable, checks);
    x.pending();
}
inline void malformed(const std::function<void(rc::DecisionRequest &)> &change) {
    hidden(
        [&](Rig &x) {
            change(x.q);
            x.r.q.account = x.q.account;
        },
        {});
}
// The proof names the same installation, so only the text check can refuse before admission.
inline void installed(const std::string &name, const Checks &checks = {}) {
    Rig x;
    x.q.account.installation_ref = name;
    auto proof = StartRig::lookup('B');
    proof.installation_ref = name;
    const auto image = x.c.r.image();
    const auto n = x.r.changes();
    x.r.checks.clear();
    const auto a = x.c.rules->decide_review(x.q, proof, &x.r);
    require(a.status == D::unavailable && !a.stored && !a.details && x.r.checks == checks,
            "refused at the documented step");
    require(a.transaction == (checks.empty() ? Tx::not_started : Tx::rolled_back) &&
                x.c.r.image() == image && x.r.changes() == n,
            "no write");
    x.pending();
}
// A text of `size` bytes that ends in one whole character of two bytes.
inline std::string whole(std::size_t size, char fill) {
    return std::string(size - 2, fill) + "\xC3\xA9";
}
// The longest request that the format holds is decided and repeats.
inline void longest(const Edit &change) {
    Rig x;
    change(x);
    x.reject();
    x.repeat();
}
inline void live() {
    Credit c;
    Cheer lane(c, true);
    lane.ready();
    c.enter();
    Review r(c);
    const auto image = c.r.image();
    const auto a = c.rules->decide_review(
        {r.q.account, r.q.subject, I::reject, {}, "w1", "d1", "live"}, StartRig::lookup('B'), &r);
    require(a.status == D::unavailable && !a.stored && !a.details && c.r.image() == image &&
                r.checks == admission &&
                c.r.inspect("SELECT phase FROM subathon_rule_intake") == SqlRows{{2}},
            "a live contribution is not reviewable");
}
inline void busy() {
    Rig x;
    const auto image = x.c.r.image();
    rc::DecisionReply a;
    x.c.work([&](auto &) { a = x.decide(D::unavailable); });
    require(a.transaction == Tx::not_started && a.error == WorkError::busy && x.r.checks.empty() &&
                x.c.r.image() == image,
            "no nested work");
}

// Q. An interruption with its normal rollback, then the same key again after the restart.
// `wrote` rows were changed before it.
inline void interrupted(Step step, bool lost = false, qint64 wrote = 0) {
    Rig x;
    x.extra().interrupt = step;
    if (lost)
        x.lose(Fault::lose_next_rollback_ack);
    else {
        const auto image = x.c.r.image();
        const auto n = x.r.changes();
        const auto a = x.decide(D::write_failed);
        require(x.r.changes() == n + wrote, "interrupted after exactly these writes");
        require(a.transaction == Tx::rolled_back && x.c.r.image() == image, "known rollback");
        x.reopen();
    }
    x.pending();
    x.consent();
    x.reject();
}
inline void durable(bool lost) {
    Rig x;
    const auto live = x.c.head().token;
    if (lost)
        x.lose(Fault::lose_next_commit_ack);
    else {
        x.extra().interrupt = Step::commit;
        require(x.decide(D::committed_unavailable).transaction == Tx::committed, "known commit");
        x.stopped();
        x.reopen();
    }
    x.stored(live, {}, noHolds);
    x.pair(3);
    x.repeat();
}

struct Row {
    const char *name;
    std::function<void()> run;
};
// One row per example and variant of the contract and the #1610 brief.
inline const std::vector<Row> rows = [] {
    std::vector<Row> out;
    auto row = [&](const char *name, std::function<void()> run) { out.push_back({name, run}); };
    auto stale = [&](const char *name, Edit f) { row(name, [=] { revalidate(f); }); };
    stale("D_basis", [](Rig &x) { x.q.basis[0] ^= 1; });
    stale("D_accept", [](Rig &x) {
        x.r.q.intent = I::accept;
        x.consent();
        x.r.q.intent = x.q.intent = I::reject;
    });
    stale("D_reviewer", [](Rig &x) { x.r.q.account = x.q.account = {x.q.account.kind, "I", "A"}; });
    stale("D_revision", [](Rig &x) { x.r.revision = "two"; });
    stale("D_grant", [](Rig &x) { grant(x.c, false); });
    stale("D_pause", [](Rig &x) { x.c.manual(false); });
    stale("D_file", [](Rig &x) { x.q.basis = Rig(goals(3, 5)).q.basis; });
    stale("D_crossing", [](Rig &x) {
        x.c.manual(false);
        x.consent();
        x.credit(251);
    });
    row("D_author",
        [] { revalidate([](Rig &x) { grant(x.c, true); }, D::stale, {R::author_grant}); });
    row("D_end", [] { revalidate(later, D::stale, {R::finished}, ending(), 249); });
    row("D_group", [] { unsupported(P::group); });
    row("D_unknown", [] { unsupported(P::unknown); });
    row("D_generated", [] { unsupported(P::generated); });
    row("D_clock", [] {
        Rig x(fileFor());
        x.c.manual(false);
        x.consent();
        later(x);
        x.reject();
    });

    row("E_denied_pair", [] {
        access(
            [](Rig &x) {
                x.r.deny = C::admission;
                x.r.q.subject.receipt = x.q.subject.receipt = {99};
                x.r.expect(S::denied);
                require(x.r.checks == admission, "preview denied before selection");
            },
            D::denied, admission);
    });
    row("E_absent", [] { access([](Rig &x) { x.r.absent = true; }, D::unavailable, {}); });
    row("E_unstable", [] {
        access([](Rig &x) { x.r.unstable = true; }, D::unavailable, {C::admission, C::authorize});
    });
    row("E_verb", [] { deny(C::authorize, false); });
    row("E_disclosure", [] { deny(C::disclose, false); });
    row("E_retry_admission", [] { deny(C::admission, true); });
    row("E_retry_verb", [] { deny(C::authorize, true); });
    row("E_retry_disclosure", [] { deny(C::disclose, true); });
    row("F_preview", [] { isolation(false); });
    row("F_reject", [] { isolation(true); });

    auto repeat = [&](const char *name, Edit f) { row(name, [=] { repeats(f); }); };
    repeat("G_now", [](Rig &) {});
    repeat("G_head", [](Rig &x) {
        x.c.manual(false);
        x.credit();
    });
    repeat("G_restart", [](Rig &x) { x.reopen(); });
    auto differs = [&](const char *name, Edit f) { row(name, [=] { conflict(f); }); };
    differs("G_basis", [](Rig &x) { x.q.basis[31] ^= 1; });
    differs("G_reason", [](Rig &x) { x.q.reason += " "; });
    differs("G_decision", [](Rig &x) { x.q.decision_ref = "d2"; });
    differs("G_reviewer", [](Rig &x) { x.q.account.principal_ref = "A"; });
    differs("G_pair", [](Rig &x) {
        x.lane->ready(2, 250, 3);
        x.q.subject = {{1}, {2}};
    });
    row("H_reviewer", [] { order(false); });
    row("H_owner", [] { order(true); });

    auto last = [&](const char *name, Edit f) { row(name, [=] { final(f); }); };
    last("I_restart", [](Rig &x) { x.reopen(); });
    last("I_redeliver", [](Rig &x) {
        require(x.lane->receive() == ci::IntakeStatus::exact_replay, "same provider identity");
    });
    last("I_unpause", [](Rig &x) { x.c.manual(false); });
    last("I_rules", changeRules);
    last("I_refund", refund);
    last("I_accept", [](Rig &x) { again(x, I::accept); });
    last("I_reject", [](Rig &x) {
        again(x, I::reject);
        x.q.work_ref = "w2";
        x.refuse(D::unavailable, admission);
        x.q.work_ref = "w1";
    });
    row("I_replay", [] { final(replay, providerFile(true, false)); });

    row("J_clear", [] { blocker(false, ""); });
    row("J_hold", [] { blocker(true, ""); });
    row("J_added", [] { blocker(false, "v1"); });
    row("J_changed", [] { blocker(true, "v2"); });
    row("J_removed", [] { blocker(false, "", true); });
    row("J_two", twoHolds);
    auto fact = [&](const char *name, R reason, const char *set, const QByteArray &codes) {
        const auto sql = QString("UPDATE subathon_contributions SET ") + set;
        row(name, [=] { eligible(reason, [=](Rig &x) { x.r.change(sql); }, codes); });
    };
    fact("K_evidence", R::evidence, "payment_evidence=0", num(1, 1));
    fact("K_valuation", R::valuation, "monetary=1,missing_rate=1", num(3, 1) + num(4, 1));
    fact("K_settlement", R::settlement, "settlement=0", num(9, 1));
    row("K_finished", [] { eligible(R::finished, later, {}, ending()); });
    row("K_recovery", [] { eligible(R::recovery, [](Rig &x) { x.extra().recovery = true; }); });
    row("K_financial", [] { barred(R::financial, [](Rig &x) { x.extra().financial = true; }); });
    row("K_repeated",
        [] { barred(R::repeated_payment, [](Rig &x) { x.extra().repeated = true; }); });

    auto sql = [&](const char *name, std::vector<QString> edits) {
        row(name, [=] {
            broken([&](Rig &x) {
                for (const auto &edit : edits)
                    x.r.change(edit);
            });
        });
    };
    const QString work = "UPDATE subathon_review_work SET ",
                  entry = "UPDATE subathon_review_entries SET ",
                  contribution = "UPDATE subathon_contributions SET %1 WHERE "
                                 "original_receipt_id=X'0000000000000001'";
    sql("L_entry", {"DELETE FROM subathon_review_entries"});
    sql("L_both", {"DELETE FROM subathon_review_entries", "DELETE FROM subathon_review_work"});
    sql("L_cursor", {work + "next_ordinal=1"});
    sql("L_count", {work + "entry_count=2"});
    sql("L_kind", {entry + "decision_kind=3"});
    sql("L_pair", {entry + "receipt_id=X'0000000000000002'"});
    sql("L_link", {entry + "status=1,decision_kind=1,(application_scope,application_ref)=(SELECT "
                           "operation_scope,operation_ref FROM subathon_app_operations)"});
    sql("L_opposite", {"INSERT INTO subathon_review_work SELECT installation_ref,work_scope,X'78',"
                       "manifest,entry_count,next_ordinal FROM subathon_review_work",
                       "INSERT INTO subathon_review_entries SELECT installation_ref,work_scope,"
                       "X'78',ordinal,0,contribution_id,receipt_id,1,outcome,NULL,NULL FROM "
                       "subathon_review_entries"});
    sql("L_claim_cid", {"UPDATE subathon_app_claims SET subject_id=X'0000000000000000'"});
    sql("L_claim_receipt",
        {"UPDATE subathon_app_claims SET subject_kind=1,subject_id=X'0000000000000001'"});
    sql("L_operation", {"UPDATE subathon_app_operations SET receipt_id=X'0000000000000001'"});
    sql("L_pass", {"UPDATE subathon_rule_chain_units SET receipt_id=X'0000000000000001'"});
    sql("L_review", {contribution.arg("review=0")});
    sql("L_applied", {contribution.arg("application=1")});
    sql("L_phase",
        {"UPDATE subathon_rule_intake SET phase=2 WHERE receipt_id=X'0000000000000001'"});

    row("L_plan_repeat", [] { planless([](Rig &) {}); });
    row("L_plan_conflict", [] { planless([](Rig &x) { x.q.reason += " "; }); });

    using Bytes = std::function<void(QByteArray &)>;
    auto manifest = [&](const char *name, Bytes f) { row(name, [=] { cell(true, f); }); };
    auto outcome = [&](const char *name, Bytes f) { row(name, [=] { cell(false, f); }); };
    manifest("L_manifest_short", [](auto &v) { v.chop(1); });
    manifest("L_manifest_long", [](auto &v) { v += '\0'; });
    manifest("L_manifest_large", [](auto &v) { v += QByteArray(65536, '\0'); });
    manifest("L_manifest_legacy", [](auto &v) { v.replace("SRP1", "SRP0"); });
    outcome("L_outcome_short", [](auto &v) { v.chop(1); });
    outcome("L_outcome_long", [](auto &v) { v += '\0'; });
    outcome("L_outcome_large", [](auto &v) { v.resize(61440, '\0'); });
    outcome("L_outcome_decision", [](auto &v) { v.replace("d1", "d2"); });
    row("L_reason_cut", [] { incomplete([](Rig &) { return "not eligible"; }, {"manifest"}); });
    // Principal and actor stand side by side.
    row("L_principal_cut", [] { incomplete([](Rig &) { return "B"; }, {"manifest"}, 2); });
    row("L_decision_cut", [] { incomplete([](Rig &) { return "d1"; }, {"manifest", "outcome"}); });
    row("L_token_cut", [] {
        incomplete([](Rig &x) { return QByteArray::fromStdString(x.c.head().token); }, {"outcome"});
    });
    row("L_hold_cut", [] { incomplete([](Rig &) { return "v1"; }, {"outcome"}); });
    row("L_undecided", [] {
        Rig x;
        x.reject();
        others(x, 2, "5", "NULL");
        x.repeat();
    });
    row("L_other_kinds", [] { broken([](Rig &x) { others(x, 3, "2", "3"); }); });

    row("L2_busy", busy);
    row("L2_live", live);
    row("L2_receipt", [] { hidden([](Rig &x) { x.other(0, 2); }); });
    row("L2_cid", [] { hidden([](Rig &x) { x.other(1, 1); }); });
    row("L2_cut", [] {
        hidden([](Rig &x) {
            x.c.manual(false);
            x.consent();
            x.c.r.qualified = false;
        });
    });
    row("L2_key_max", [] {
        Rig x;
        x.consent(std::string(226, 'k'));
        x.reject();
    });
    auto invalid = [&](const char *name, std::function<void(rc::DecisionRequest &)> f) {
        row(name, [=] { malformed(f); });
    };
    invalid("L2_key_long", [](auto &q) { q.work_ref = std::string(227, 'k'); });
    invalid("L2_key_empty", [](auto &q) { q.work_ref.clear(); });
    invalid("L2_decision_empty", [](auto &q) { q.decision_ref.clear(); });
    invalid("L2_reason_empty", [](auto &q) { q.reason.clear(); });
    invalid("L2_no_receipt", [](auto &q) { q.subject.receipt = {0}; });
    invalid("L2_entry_large", [](auto &q) { q.reason = std::string(61440, 'r'); });
    // Principal and actor alone exceed the 4096 bytes up to the count.
    invalid("L2_envelope_large", [](auto &q) { q.account.principal_ref = std::string(2100, 'B'); });
    // Bytes: 51 + installation + work_ref + 2 * principal <= 4096.
    // 75 + decision_ref + reason <= 61440.
    row("L2_key_whole", [] { longest([](Rig &x) { x.consent(whole(226, 'k')); }); });
    invalid("L2_key_cut", [](auto &q) { q.work_ref = std::string(225, 'k') + '\xC3'; });
    row("L2_decision_max", [] { longest([](Rig &x) { x.q.decision_ref = whole(4096, 'd'); }); });
    invalid("L2_decision_long", [](auto &q) { q.decision_ref = whole(4097, 'd'); });
    invalid("L2_decision_cut", [](auto &q) { q.decision_ref = "d\xE2\x82"; });
    row("L2_reason_max", [] { longest([](Rig &x) { x.q.reason = whole(61363, 'r'); }); });
    invalid("L2_reason_long", [](auto &q) { q.reason = whole(61364, 'r'); });
    invalid("L2_reason_cut", [](auto &q) { q.reason = "not eligible \xF0\x9F\x98"; });
    row("L2_principal_max", [] {
        longest([](Rig &x) {
            x.r.q.account.principal_ref = whole(2021, 'B');
            x.consent();
        });
    });
    invalid("L2_principal_long", [](auto &q) { q.account.principal_ref = whole(2022, 'B'); });
    invalid("L2_principal_cut", [](auto &q) { q.account.principal_ref = "B\xC3"; });
    row("L2_installation_max", [] { installed(whole(4041, 'I'), admission); });
    row("L2_installation_long", [] { installed(whole(4042, 'I')); });
    row("L2_installation_cut", [] { installed("I\xC3"); });

    row("Q_consent", [] { interrupted(Step::consent, false, 0); });
    row("Q_patch", [] { interrupted(Step::patch, false, 1); });
    row("Q_work", [] { interrupted(Step::work, false, 2); });
    row("Q_entry", [] { interrupted(Step::entry, false, 3); });
    row("Q_cursor", [] { interrupted(Step::cursor, false, 4); });
    row("Q_rollback_ack", [] { interrupted(Step::patch, true); });
    row("Q_reply", [] { durable(false); });
    row("Q_commit_ack", [] { durable(true); });
    repeat("Q_repeat_ack", [](Rig &x) { x.lose(Fault::lose_next_rollback_ack); });
    return out;
}();
} // namespace api009a4::decision
