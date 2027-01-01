// SPDX-License-Identifier: GPL-3.0-or-later
#include "../api_006/intake_fixture.hpp"
#include "../api_882/fixture.hpp"
#include "../rules_007/fakes.hpp"
#include "../storage_035/format2/domain_advance.hpp"
#include "clock_head_move_p.hpp"
#include "clock_start_checkpoint.hpp"
#include "connector_intake_owner_p.hpp"
#include "sqlite_successor_catalog.hpp"
#include <QSqlDatabase>
#include <QSqlQuery>
#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/rule_action_owner.hpp>
#include <subathon/server/rule_intake_handover.hpp>
#include <subathon/server/testing/rule_chain_state_access.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

namespace {
using namespace api_006_fixture;
namespace ri = rule_intake;
namespace rs = rule_chain_state;
namespace sd = subathon::server::detail;
namespace tw = twitch_intake;
namespace es = twitch_eventsub;
namespace domain = storage_035_domain;
using Status = intake::IntakeStatus;
constexpr StorageLimits limits{64, 4096, 65536, 33554432, 8192, 33554432};

auto config(std::string ref = "cfg", std::string amount = "5000") {
    core::RuleDefinition rule{};
    rule.rule_ref = "cheer-250";
    rule.name = "Cheer";
    rule.version_ref = "1";
    rule.triggers = {{core::RuleTriggerKind::cheer,
                      {core::RulePredicate{core::RuleComparison<core::RuleCount, core::RuleOrder>{
                          {core::RuleCountField::bits, 250}, core::RuleOrder::equal}}}}};
    rule.actions = {{"add-five", "1",
                     core::RuleDeltaAction{core::RuleDeltaUnit::milliseconds, "T",
                                           core::RuleFixedDelta{amount}}}};
    return core::validate_rule_configuration({ref, {}, {rule}});
}

int fresh(SqliteWriter &w) {
    auto m = storage::finance::completed<MigrationResult>(
        [&](auto done) { return sd::enqueue_fresh_store(w, {}, std::move(done)).error; });
    storage::finance::normal(m.work);
    require(m.report && m.report->version == sd::sqlite_successor_catalog().entries.back().version,
            "sealed head");
    return m.report->version;
}
void start(const SqliteWorkSession &s, const RetainedDocument &,
           const ApplicationStateSnapshot &h) {
    auto result = sd::stage_timer_start(
        s, {{"install", "T", "line", {"S", "J"}, "cfg", h.timer, 8000},
            {"obs", "clock", 8000},
            {{RetainedKind::configuration, "cfg"}, encode_rule_configuration(config()), {}},
            "policy",
            h.balances});
    require(std::get<sd::TimerStartStageResult>(result) == sd::TimerStartStageResult::staged, "W1");
}
auto cheer(int id) {
    const auto frame = R"({"metadata":{"message_id":"m-)" + std::to_string(id) +
                       R"(","message_type":"notification",
"message_timestamp":"2026-01-02T03:04:05.1Z","subscription_type":"channel.cheer","subscription_version":"1"},
"payload":{"subscription":{"id":"sub","status":"enabled","type":"channel.cheer","version":"1","cost":0,
"condition":{"broadcaster_user_id":"1001"},"transport":{"method":"websocket","session_id":"session"},
"created_at":"2026-01-02T03:00:00.0Z"},"event":{"broadcaster_user_id":"1001","user_id":"2001",
"user_login":"viewer","user_name":"Viewer","bits":250,"message":"test","is_anonymous":false}}})";
    return tw::to_item(std::get<es::Event>(
        es::normalize(frame, {"1001"}, {8000, "connection", "cfg", "arrival-L"})));
}

struct Rig : RuleCreditClock, rs::MilestonePort, rs::AuthorityPort {
    Fixture f{storage::finance::FreshHead{fresh, start}};
    tw::Registration reg{source.scope, "tw.reg.r1", source.profile, cursor, "g3"};
    tw::History history{reg};
    tw::Live live;
    ri::Cut cut{false, "author"};
    core::EvidencePolicy policy = core::EvidencePolicy::accept_provider_report;
    ServerFileResolution file = ServerFileConfiguration{"cfg",
                                                        "cfg/file",
                                                        encode_rule_configuration(config()),
                                                        {},
                                                        "EUR",
                                                        {"T", 80000, {}, {}},
                                                        {},
                                                        {"score", {}},
                                                        config(),
                                                        {},
                                                        {}};
    ServerFileRuleActions actions{file, *this};
    rs::RootCapture current{config("other", "9"), {"new"}};
    ri::Arrivals arrivals{"install", current, 1};
    std::vector<std::string> authors;

    tw::Registration second{{"install", "P", "B", "S"}, "tw.reg.b", source.profile, cursor, "g3"};
    tw::History secondHistory{second};
    tw::Live secondLive;

    explicit Rig(bool twoScopes = false) {
        f.registry.bind(source.scope, tw::profile(reg, history, live));
        f.inputs.disjointness = tw::validator(reg);
        auto cohort = baseline();
        if (twoScopes) {
            f.registry.bind(second.scope, tw::profile(second, secondHistory, secondLive));
            cohort.members.append(
                {second.scope, "individual", "main", "overlap-b", true, "lane-b"});
            f.inputs.disjointness = [this, a = tw::validator(reg), b = tw::validator(second)](
                                        const auto &selection, const auto &item) {
                return (selection.scope == second.scope ? b : a)(selection, item);
            };
        }
        f.inputs.capture = [this](const auto &) {
            core::ContributionConditions c{};
            c.review = core::ContributionReview::not_required;
            c.settlement = core::SettlementGate::clear;
            c.evidence_admission = {policy, "policy", {}};
            c.valuation.monetary = false;
            return intake::CapturedSupport{{8000, "connection", "cfg", "arrival-L"},
                                           c,
                                           {core::PlanValuationState::not_applicable, {}, {}},
                                           {},
                                           {},
                                           {}};
        };
        require(f.activate(cohort).status == Status::committed, "activate Twitch");
        f.store.db.reopen(limits);
    }
    auto receive(int id = 1, const intake::Scope &scope = source.scope) {
        auto selected = intake::Selection{scope, f.fence(scope), source.profile};
        return f
            .complete(f.execution_account,
                      [&](auto &owner, auto done) {
                          return ri::receive(
                              owner, selected, cheer(id), [this](auto &) { return cut; },
                              std::move(done));
                      })
            .status;
    }
    void next() {
        f.complete(f.execution_account,
                   [](auto &owner, auto done) { return ri::advance(owner, std::move(done)); });
    }
    void ready(int id = 1) {
        receive(id);
        next();
        next();
    }
    void restart() { f.store.db.restart(limits); }
    auto host() {
        auto h = std::make_unique<rs::RuleChainHost>(f.store.db.writer(), "install",
                                                     rs::HostPorts{arrivals, actions, *this, this});
        require(h->start() == rs::ChainRefusal::none, "start host");
        return h;
    }
    std::optional<core::RuleActionAuthorityFacts> facts(const SqliteWorkSession &s,
                                                        std::string_view author,
                                                        const core::PermissionRequest &r) override {
        authors.emplace_back(author);
        return rules_007::FakeAuthority{}.facts(s, author, r);
    }
    std::optional<RuleCreditCut> advance(const SqliteWorkSession &,
                                         const ApplicationStateSnapshot &h) override {
        return RuleCreditCut{h, {}, {}, false};
    }
    std::vector<rs::StagedGroup> stage(const SqliteWorkSession &,
                                       const rs::chain::EventBinding &) override {
        return {};
    }
    std::optional<std::vector<rs::StagedGroup>>
    staged(const SqliteWorkSession &, const std::string &, const std::string &) override {
        return std::vector<rs::StagedGroup>{};
    }
    std::optional<rs::GroupState> state(const SqliteWorkSession &, const std::string &) override {
        return {};
    }

    SqlRows rows(QString sql) { return f.store.db.rows(sql); }
    int count(QString table) {
        return rows("SELECT count(*) FROM subathon_" + table)[0][0].toInt();
    }
    bool phase(int p) {
        const auto result =
            rows("SELECT phase,receipt_id,contribution_id,installation,attempt_ordinal FROM "
                 "subathon_rule_intake");
        return storage::matches_sql_rows(
            result,
            SqlRows{{p, blob8(1), p ? QVariant(blob8(0)) : QVariant{}, QByteArray("install"), 1}});
    }
    bool ledger(int n) {
        for (auto table :
             {"app_operations", "app_claims", "app_effects", "app_results", "rule_chain_units"})
            if (count(table) != n)
                return false;
        auto head = rows(
            R"(SELECT s.document,main_remaining_ms,time_debt_ms FROM subathon_app_states s JOIN subathon_app_head USING(token)
JOIN subathon_clock_checkpoint c ON c.base_token=token AND c.main_ms=main_remaining_ms)");
        if (head.size() != 1)
            return false;
        const auto state = sd::clock_head::decode_sas1(head[0][0].toByteArray());
        return state && state->timer.main_remaining_ms == 80000 + n * 5000 && state->debt == 0 &&
               head[0][1].toInt() == 80000 + n * 5000 && head[0][2].toInt() == 0 &&
               count("app_jobs") == 0;
    }
    bool credited() {
        return phase(4) && ledger(1) && count("receipts") == 1 && count("contributions") == 1 &&
               rows(
                   R"(SELECT o.receipt_id,o.contribution_id,o.operation_kind,o.subject_kind,c.application
FROM subathon_app_operations o JOIN subathon_app_claims a USING(operation_scope,operation_ref,subject_kind)
JOIN subathon_rule_chain_units u USING(operation_scope,operation_ref,receipt_id)
JOIN subathon_app_results USING(operation_scope,operation_ref)
JOIN subathon_contributions c ON c.contribution_id=o.contribution_id AND c.original_receipt_id=o.receipt_id
WHERE a.subject_id=o.contribution_id AND u.pass_document IS NOT NULL)") ==
                   SqlRows{{blob8(1), blob8(0), 0, 0, 1}} &&
               rows(
                   R"(SELECT q.action_ref,q.action_version_ref,q.rule_ref,q.target_ref,q.unit,q.exact_numerator,
q.exact_denominator,q.requested_units,e.residual_numerator,e.residual_denominator
FROM subathon_app_operations o JOIN subathon_app_effects e USING(operation_scope,operation_ref,plan_ref,plan_revision)
JOIN subathon_plan_requests q ON q.plan_ref=o.plan_ref AND q.revision=o.plan_revision AND q.ordinal=e.request_ordinal
WHERE e.unit=q.unit AND e.exact_numerator=q.exact_numerator AND e.exact_denominator=q.exact_denominator
AND e.requested_units=q.requested_units AND q.ordinal=1)") ==
                   SqlRows{{QByteArray("add-five"), QByteArray("1"), QByteArray("cheer-250"),
                            QByteArray("T"), 0, QByteArray("5000"), QByteArray("1"), 5000,
                            QByteArray("0"), QByteArray("1")}} &&
               rows("SELECT component_kind, units FROM subathon_app_components ORDER BY "
                    "component_kind") == SqlRows{{0, 5000}, {1, 0}, {5, 0}};
    }
    void credit(const char *why) {
        require(host()->step().outcome == rs::TurnOutcome::committed && credited(), why);
    }
};

struct Recovery final : Rig {
    struct Original {
        intake::Scope scope;
        intake::Fence fence;
        QByteArray key;
        int phase{};
        std::optional<core::ContributionId> cid{};
    };
    std::vector<Original> originals;
    bool denyA{};
    QList<intake::Scope> resumed;
    SqlRows blocked;

    explicit Recovery(int a = 1, int b = 1) : Rig(b != 0) {
        for (int id = 1; id <= a + b; ++id) {
            const auto &scope = id <= a ? source.scope : second.scope;
            originals.push_back({scope, f.fence(scope), cheer(id).key});
            receive(id, scope);
            require(result(Status::committed, id) && custody(), "one original in phase zero");
        }
        f.inputs.current_authority = [this, grant = f.inputs.current_authority](
                                         intake::Action action, const intake::Scope &scope) {
            if (action == intake::Action::resume) {
                resumed.append(scope);
                if (denyA && scope == source.scope)
                    return intake::Authorization::denied;
            }
            return grant(action, scope);
        };
    }

    const SqliteWorkResult *terminal() const {
        if (!f.last || f.last->admission != StorageError::none || !f.last->completion)
            return nullptr;
        return std::get_if<SqliteWorkResult>(&*f.last->completion);
    }
    bool result(Status expected, int id = 0) const {
        const auto *work = terminal();
        if (!work || work->transaction != TransactionOutcome::committed ||
            work->error != WorkError::none || !work->value || !f.last->result)
            return false;
        const auto &out = *f.last->result;
        if (out.status != expected || out.hold)
            return false;
        if (!id)
            return !out.attempt && !out.contribution;
        return out.attempt == intake::AttemptLocator{{static_cast<quint64>(id)}, 1} &&
               out.contribution == originals.at(id - 1).cid;
    }

    // Keep the entire refused entry and custody marker for comparison on every turn.
    SqlRows prefix(int n) {
        return f.store.db.rows(R"(SELECT r.*,e.* FROM subathon_rule_intake r
JOIN subathon_intake_entries e USING(receipt_id,attempt_ordinal,installation)
ORDER BY receipt_id LIMIT ?)",
                               {n});
    }
    void deny(int n = 1) {
        denyA = true;
        blocked = prefix(n);
        require(blocked.size() == n, "denied prefix present");
    }
    void regrant() {
        denyA = false;
        blocked.clear();
    }
    bool custody() {
        SqlRows expected;
        int contributions = 0;
        for (const auto &o : originals) {
            const auto receipt = blob8(expected.size() + 1);
            const auto cid = o.cid ? QVariant(blob8(o.cid->value)) : QVariant{};
            contributions += o.cid.has_value();
            expected.append({receipt, 1, o.scope.installation, o.scope.provider, o.scope.account,
                             o.scope.stream, o.key, o.fence.epoch, o.fence.policy_revision,
                             o.fence.generation, o.phase, cid, cid,
                             o.cid ? QVariant(receipt) : QVariant{},
                             o.cid ? QVariant(int(o.phase == 4)) : QVariant{}});
        }
        const auto actual = rows(R"(SELECT r.receipt_id,r.attempt_ordinal,r.installation,e.provider,
e.account,e.stream,e.intake_ref,e.epoch,e.policy_revision,e.generation,r.phase,r.contribution_id,
e.contribution_id,c.original_receipt_id,c.application FROM subathon_rule_intake r
JOIN subathon_intake_entries e USING(receipt_id,attempt_ordinal,installation)
LEFT JOIN subathon_contributions c ON c.contribution_id=r.contribution_id ORDER BY r.receipt_id)");
        if (!storage::matches_sql_rows(actual, expected)) {
            for (qsizetype i = 0; i < std::min(actual.size(), expected.size()); ++i) {
                if (!storage::matches_sql_rows({actual[i]}, {expected[i]})) {
                    qInfo() << "Receipt" << i + 1 << "phase and CID" << actual[i][10]
                            << actual[i][11] << "expected" << expected[i][10] << expected[i][11];
                    break;
                }
            }
            return false;
        }
        return count("receipts") == expected.size() && count("contributions") == contributions &&
               count("receipt_attempts") == expected.size() &&
               (blocked.empty() || prefix(int(blocked.size())) == blocked);
    }
    bool progress(int id, int phase, quint64 cid) {
        resumed.clear();
        next();
        auto &o = originals.at(id - 1);
        o.phase = phase;
        o.cid = core::ContributionId{cid};
        const bool durable = custody();
        const bool hasCredit =
            std::ranges::any_of(originals, [](const auto &row) { return row.phase == 4; });
        return result(Status::committed, id) && durable && resumed.contains(o.scope) &&
               (!denyA || resumed.contains(source.scope)) &&
               (hasCredit ? capped(false) : ledger(0));
    }
    bool probe(Status status) {
        resumed.clear();
        next();
        return custody() && result(status) && ledger(0) &&
               (status == Status::committed || resumed.contains(source.scope));
    }

    // One row per component, in credit order (CID 0 belongs to receipt 2).
    bool capped(bool both) {
        const int main = both ? 87000 : 85000;
        const int n = both ? 2 : 1;
        const auto head =
            rows(R"(SELECT s.document,c.main_ms,time_debt_ms FROM subathon_app_states s
JOIN subathon_app_head USING(token)
JOIN subathon_clock_checkpoint c ON c.base_token=token AND c.main_ms=main_remaining_ms)");
        if (head.size() != 1 || head[0][1].toLongLong() != main || head[0][2].toLongLong() != 0)
            return false;
        const auto state = sd::clock_head::decode_sas1(head[0][0].toByteArray());
        if (!state || state->timer.main_remaining_ms != main || state->debt != 0)
            return false;
        for (auto table :
             {"app_operations", "app_claims", "app_effects", "app_results", "rule_chain_units"})
            if (count(table) != n)
                return false;
        SqlRows expected{{blob8(2), blob8(0), 5000, 0, 5000},
                         {blob8(2), blob8(0), 5000, 1, 0},
                         {blob8(2), blob8(0), 5000, 5, 0}};
        if (both)
            expected.append(SqlRows{{blob8(1), blob8(1), 5000, 0, 2000},
                                    {blob8(1), blob8(1), 5000, 1, 0},
                                    {blob8(1), blob8(1), 5000, 5, 3000}});
        return rows(
                   R"(SELECT o.receipt_id,o.contribution_id,q.requested_units,p.component_kind,p.units
FROM subathon_app_operations o JOIN subathon_app_claims a USING(operation_scope,operation_ref,subject_kind)
JOIN subathon_rule_chain_units u USING(operation_scope,operation_ref,receipt_id)
JOIN subathon_app_results USING(operation_scope,operation_ref)
JOIN subathon_contributions c ON c.contribution_id=o.contribution_id AND c.original_receipt_id=o.receipt_id
JOIN subathon_app_effects e ON e.operation_scope=o.operation_scope AND e.operation_ref=o.operation_ref
 AND e.plan_ref=o.plan_ref AND e.plan_revision=o.plan_revision
JOIN subathon_plan_requests q ON q.plan_ref=o.plan_ref AND q.revision=o.plan_revision AND q.ordinal=e.request_ordinal
JOIN subathon_app_components p ON p.operation_scope=o.operation_scope AND p.operation_ref=o.operation_ref
 AND p.request_ordinal=e.request_ordinal
WHERE o.operation_kind=0 AND o.subject_kind=0 AND a.subject_id=o.contribution_id AND c.application=1
 AND u.pass_document IS NOT NULL AND q.unit=0 AND e.unit=q.unit AND e.requested_units=q.requested_units
ORDER BY o.contribution_id,p.component_kind)") == expected;
    }
};

struct RollbackRig final : Rig {
    bool fail{}, witnessed{};

    std::vector<rs::StagedGroup> stage(const SqliteWorkSession &s,
                                       const rs::chain::EventBinding &) override {
        if (fail) {
            witnessed = s.execute({R"(SELECT count(*) FROM subathon_rule_chain_units u
JOIN subathon_app_operations o USING(operation_scope,operation_ref,receipt_id)
JOIN subathon_contributions c USING(contribution_id)
WHERE c.application=1 AND c.original_receipt_id=u.receipt_id AND u.pass_document IS NOT NULL)",
                                   {}}) == SqlRows{{1}};
            (void)s.execute({"SELECT * FROM main.no_such_table", {}});
        }
        return {};
    }
};

class Handover final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    void deniedAfterRestart() {
        check([] {
            Recovery r(1, 2);
            r.deny();
            r.restart();
            QVERIFY2(r.progress(2, 1, 0), "D first B receipt gets CID 0");
            QVERIFY(r.progress(3, 1, 1));
            QVERIFY(r.progress(2, 2, 0));
            QVERIFY(r.progress(3, 2, 1));
            QVERIFY(r.probe(Status::denied));
        });
    }
    void staleGeneration() {
        check([] {
            Recovery r;
            QVERIFY(r.progress(1, 1, 0));
            QVERIFY(r.progress(2, 1, 1));
            const auto &a = source.scope;
            auto moved = r.f.fence(a);
            const auto other = r.f.fence(r.second.scope);
            moved.generation = "g4";
            r.f.store.db.write([&](const auto &s) {
                (void)s.execute(
                    {"UPDATE subathon_intake_sources SET generation=? WHERE "
                     "installation=? AND provider=? AND account=? AND stream=? AND generation=?",
                     {moved.generation, a.installation, a.provider, a.account, a.stream,
                      QByteArray("g3")}});
                require(s.execute({"SELECT changes()", {}}) == SqlRows{{1}}, "move A alone");
            });
            r.blocked = r.prefix(1);
            require(r.f.fence(a) == moved && r.f.fence(r.second.scope) == other && r.custody(),
                    "only A head moved, entries still original");
            QVERIFY2(r.progress(2, 2, 1), "F B keeps CID 1 and becomes eligible");
            QVERIFY(r.resumed.contains(a));
            QVERIFY(r.probe(Status::stale));
        });
    }
    void sameScopeConflict() {
        check([] {
            Recovery r(2, 0);
            r.f.store.db.write([](const auto &s) {
                (void)s.execute({"UPDATE subathon_intake_entries SET disposition=3 WHERE "
                                 "receipt_id=? AND attempt_ordinal=1 AND disposition=0",
                                 {blob8(1)}});
                require(s.execute({"SELECT changes()", {}}) == SqlRows{{1}},
                        "only first audit-only");
            });
            r.blocked = r.prefix(1);
            require(r.rows("SELECT disposition FROM subathon_intake_entries ORDER BY receipt_id") ==
                            SqlRows{{3}, {0}} &&
                        r.custody(),
                    "one conflicting admission");
            QVERIFY2(r.progress(2, 1, 0), "K valid sibling in A gets CID 0");
            QVERIFY(r.progress(2, 2, 0));
            QVERIFY(r.probe(Status::conflict));
        });
    }
    void regrantRestoresOrder() {
        check([] {
            Recovery r;
            r.deny();
            QVERIFY2(r.progress(2, 1, 0), "R B advances before A is regranted");
            r.regrant();
            QVERIFY(r.progress(1, 1, 1));
            QVERIFY(r.progress(1, 2, 1));
            QVERIFY(r.progress(2, 2, 0));
            QVERIFY(r.probe(Status::committed));
            r.f.store.db.write([&](const auto &s) {
                const auto first = r.arrivals.pending(s);
                const auto second = r.arrivals.page_after(s, {1});
                require(first.size() == 1 && first.front().receipt == core::ReceiptId{1} &&
                            second.size() == 1 && second.front().receipt == core::ReceiptId{2} &&
                            r.arrivals.page_after(s, {2}).empty(),
                        "phase two pages in receipt order");
            });
        });
    }
    void lostProgressAcknowledgement() {
        check([] {
            Recovery r(1, 2);
            r.deny();
            r.f.arm_loss();
            r.next();
            QVERIFY(r.terminal() && !r.f.last->result);
            r.f.stopped(*r.terminal());
            r.restart();
            r.originals[1].phase = 1;
            r.originals[1].cid = core::ContributionId{0};
            QVERIFY2(r.custody() && r.ledger(0), "U only receipt 2 has durable evidence and CID 0");
            QVERIFY(r.resumed.contains(source.scope) && r.resumed.contains(r.second.scope));
        });
    }
    void capFollowsCreditOrder() {
        check([] {
            Recovery r;
            std::get<ServerFileConfiguration>(r.file).timer.maximum_main_ms = 87000;
            r.deny();
            QVERIFY2(r.progress(2, 1, 0), "C B advances while A is denied");
            QVERIFY(r.progress(2, 2, 0));
            auto host = r.host();
            QCOMPARE(host->step().outcome, rs::TurnOutcome::committed);
            r.originals[1].phase = 4;
            QVERIFY(r.custody() && r.capped(false));
            r.regrant();
            QVERIFY(r.progress(1, 1, 1));
            QVERIFY(r.progress(1, 2, 1));
            QCOMPARE(host->step().outcome, rs::TurnOutcome::committed);
            r.originals[0].phase = 4;
            QVERIFY(r.custody() && r.capped(true));
            host.reset();
            r.restart();
            QCOMPARE(r.host()->step().outcome, rs::TurnOutcome::idle);
            QVERIFY(r.custody() && r.capped(true));
        });
    }
    void deniedPrefixWithinWriterLimits() {
        check([] {
            Recovery r(30, 1);
            r.deny(30);
            r.f.store.db.reopen(StorageLimits{});
            QVERIFY2(r.progress(31, 1, 0),
                     "N one committed turn passes 30 denials within default limits");
        });
    }
    void pausedAtReceipt() {
        check([] {
            Rig r;
            r.cut.paused = true;
            r.receive();
            r.cut.paused = false;
            r.restart();
            auto rows = r.rows("SELECT provenance FROM subathon_intake_entries");
            auto captured = rows.size() == 1
                                ? intake::owner::decode_capture(rows[0][0].toByteArray())
                                : std::nullopt;
            QVERIFY2(r.phase(0) && captured &&
                         captured->support.conditions.review == core::ContributionReview::pending,
                     "C09 paused capture");
            r.next();
            r.next();
            require(r.receive() == Status::exact_replay &&
                        r.host()->step().outcome == rs::TurnOutcome::idle && r.phase(3) &&
                        r.ledger(0) && r.count("plan_revisions") == 1 &&
                        r.rows("SELECT review,application FROM subathon_contributions") ==
                            SqlRows{{0, 0}},
                    "C09 no auto release");
        });
    }
    void oneOriginal() {
        check([] {
            Rig r;
            r.ready();
            QVERIFY2(r.phase(2) && r.ledger(0), "C10 only ready before pass");
            r.credit("C10 one credit");
            require(r.receive() == Status::exact_replay && r.credited(), "C10 replay");
            r.restart();
            require(r.host()->step().outcome == rs::TurnOutcome::idle && r.credited(),
                    "C10 no second credit");
        });
    }
#endif
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    void M05_upgrade_and_resume_data() {
        QTest::addColumn<int>("start");
        QTest::newRow("custody") << 1;
        QTest::newRow("restore-review") << 2;
    }
    void M05_upgrade_and_resume() {
        QFETCH(int, start);
        check([start] {
            const auto upgrade = [start](auto &db, StorageLimits profile, auto prepare) {
                // Prepare a stopped predecessor by removing exactly the empty additive delta.
                storage_003_fixture::shutdown_writer(db.writer());
                {
                    domain::Observer q(db.path());
                    QStringList steps{"BEGIN", "DROP TABLE fixture_domain_c",
                                      "DROP TABLE fixture_domain_b"};
                    if (start == 1)
                        steps << "DROP TABLE fixture_domain_a";
                    for (const auto &sql :
                         steps << QString("DELETE FROM subathon_migration_history WHERE version>%1")
                                      .arg(start)
                               << "COMMIT")
                        (void)q.rows(sql);
                }
                domain::require_version(db.path(), start);
                db.reopen(profile);
                require(storage_035_fixture::head(db.writer()) == start,
                        "Authenticated custody head");
                prepare();
                domain::advance(db.writer(), db.path(), start);
                db.reopen(profile);
            };
            Rig r;
            auto &db = r.f.store.db;
            upgrade(db, limits, [&] {
                r.ready();
                require(r.phase(2), "Capture pending on predecessor");
            });
            r.restart();
            db.write([&](const auto &s) {
                const auto page = r.arrivals.pending(s);
                const auto old = r.arrivals.resolve(s, {1});
                require(page.size() == 1 && page[0].receipt.value == 1 &&
                            r.arrivals.page_after(s, {1}).empty() &&
                            old.status == rs::Resolution::resolved && old.capture &&
                            old.capture->authors == std::vector<std::string>{"author"} &&
                            encode_rule_configuration(old.capture->configuration) ==
                                encode_rule_configuration(config()),
                        "Durable page and capture");
            });
            r.credit("Resume one credit after upgrade");
            require(r.credited() && r.receive() == Status::exact_replay, "Replay preserves credit");
            r.ready(2);
            db.write([&](const auto &s) {
                const auto page = r.arrivals.pending(s);
                require(page.size() == 1 && page.front().receipt.value == 2 &&
                            r.arrivals.resolve(s, {2}).status == rs::Resolution::resolved,
                        "Fresh capture on the upgraded writer");
            });

            // Repeat API-882 E12 after upgrade, including the first-connect cut.
            api_882::Holds f(api_882::M::review, false);
            upgrade(f.store.db, work_profile, []{});
            auto request = api_882::open_catch_up(f);
            const auto reference = api_882::pay("tx-1");
            auto history = api_882::support("H", "H", reference);
            history.position = "13";
            request.items = {api_882::support("kA", "A", reference), history};
            require(f.send(request).status == Status::committed, "History page committed");
            const auto a = f.receipt("A"), h = f.receipt("H");
            using api_882::operator==;
            require(!a.isEmpty(), "A has a receipt");
            require(!h.isEmpty(), "H has a receipt");
            require(a != h, "A and H have distinct receipts");
            require(f.holds() == SqlRows{api_882::hold0("H", h)}, "One hold row for H");
            require(f.keys() == SqlRows{api_882::key_receipt("tx-1", a)},
                    "One registry row naming A");
            require(f.inspect("H").hold == api_882::HR::repeated_payment_reference,
                    "Inspect of H reports the repeated payment reference");
        });
    }
#else
    void M05_upgrade_and_resume_data() {
        QTest::addColumn<int>("start");
        QTest::newRow("custody") << 30;
        QTest::newRow("overlay") << 31;
        QTest::newRow("scene") << 32;
        QTest::newRow("past-days") << 33;
        QTest::newRow("rate-state") << 34;
        QTest::newRow("setup-sections") << 35;
        QTest::newRow("restore-review") << 36;
        QTest::newRow("timer-adjustments") << 37;
    }
    void M05_upgrade_and_resume() {
        QFETCH(int, start);
        check([start] {
            require(sd::sqlite_successor_catalog().entries.back().version == 38,
                    "Scene-publication migration available for the custody upgrade");
            const auto upgrade = [start](auto &db, StorageLimits profile, auto prepare) {
                // Prepare a stopped predecessor by removing exactly the empty additive delta.
                storage_003_fixture::shutdown_writer(db.writer());
                {
                    auto c = QSqlDatabase::addDatabase("QSQLITE", "handover-predecessor");
                    c.setDatabaseName(db.path());
                    require(c.open() && c.transaction(), "Open disposable predecessor");
                    QSqlQuery q(c);
                    require(q.exec("DROP TABLE subathon_scene_publications") &&
                                q.exec("DELETE FROM subathon_migration_history WHERE version=38") &&
                                q.numRowsAffected() == 1,
                            "Remove scene-publication delta");
                    if (start < 37)
                        require(
                            q.exec("DROP TABLE subathon_timer_adjustments") &&
                                q.exec("DELETE FROM subathon_migration_history WHERE version=37") &&
                                q.numRowsAffected() == 1,
                            "Remove timer-adjustment delta");
                    if (start < 36)
                        require(
                            q.exec("DROP TABLE subathon_restores") &&
                                q.exec("DELETE FROM subathon_migration_history WHERE version=36") &&
                                q.numRowsAffected() == 1,
                            "Remove restore-review delta");
                    if (start < 35)
                        require(
                            q.exec("DROP TABLE subathon_setup_sections") &&
                                q.exec("DELETE FROM subathon_migration_history WHERE version=35") &&
                                q.numRowsAffected() == 1,
                            "Remove setup-section delta");
                    if (start < 34)
                        require(
                            q.exec("DROP TABLE subathon_rate_sync_state") &&
                                q.exec("DELETE FROM subathon_migration_history WHERE version=34") &&
                                q.numRowsAffected() == 1,
                            "Remove rate-state delta");
                    if (start < 33)
                        require(
                            q.exec("DROP TABLE subathon_reporting_currency") &&
                                q.exec("DROP TABLE subathon_manual_history") &&
                                q.exec("DROP TABLE subathon_history_days") &&
                                q.exec("DELETE FROM subathon_migration_history WHERE version=33") &&
                                q.numRowsAffected() == 1,
                            "Remove past-day delta");
                    if (start < 32)
                        require(
                            q.exec("DROP TABLE subathon_scene_drafts") &&
                                q.exec("DROP TABLE subathon_scene_revisions") &&
                                q.exec("DELETE FROM subathon_migration_history WHERE version=32") &&
                                q.numRowsAffected() == 1,
                            "Remove scene delta");
                    if (start == 30)
                        require(
                            q.exec("DROP TABLE subathon_overlay_grants") &&
                                q.exec("DROP TABLE subathon_overlay_grant_audit") &&
                                q.exec("DELETE FROM subathon_migration_history WHERE version=31") &&
                                q.numRowsAffected() == 1,
                            "Exact v30 schema and history");
                    require(c.commit(), "Commit predecessor");
                }
                QSqlDatabase::removeDatabase("handover-predecessor");
                db.reopen(profile);
                require(storage_035_fixture::head(db.writer()) == start,
                        "Authenticated custody head");
                prepare();
                storage_003_fixture::expect_current(storage_035_fixture::advance(db.writer()), 38,
                                                    38 - start);
                db.reopen(profile);
            };
            Rig r;
            auto &db = r.f.store.db;
            upgrade(db, limits, [&] {
                r.ready();
                require(r.phase(2), "Capture pending on predecessor");
            });
            r.restart();
            db.write([&](const auto &s) {
                const auto page = r.arrivals.pending(s);
                const auto old = r.arrivals.resolve(s, {1});
                require(page.size() == 1 && page[0].receipt.value == 1 &&
                            r.arrivals.page_after(s, {1}).empty() &&
                            old.status == rs::Resolution::resolved && old.capture &&
                            old.capture->authors == std::vector<std::string>{"author"} &&
                            encode_rule_configuration(old.capture->configuration) ==
                                encode_rule_configuration(config()),
                        "Durable page and capture");
            });
            r.credit("Resume one credit after upgrade");
            require(r.credited() && r.receive() == Status::exact_replay, "Replay preserves credit");
            r.ready(2);
            db.write([&](const auto &s) {
                const auto page = r.arrivals.pending(s);
                require(page.size() == 1 && page.front().receipt.value == 2 &&
                            r.arrivals.resolve(s, {2}).status == rs::Resolution::resolved,
                        "Fresh capture on the upgraded writer");
            });

            // Repeat API-882 E12 after upgrade, including the first-connect cut.
            api_882::Holds f(api_882::M::review, false);
            upgrade(f.store.db, work_profile, [] {});
            auto request = api_882::open_catch_up(f);
            const auto reference = api_882::pay("tx-1");
            auto history = api_882::support("H", "H", reference);
            history.position = "13";
            request.items = {api_882::support("kA", "A", reference), history};
            require(f.send(request).status == Status::committed, "History page committed");
            const auto a = f.receipt("A"), h = f.receipt("H");
            using api_882::operator==;
            require(!a.isEmpty(), "A has a receipt");
            require(!h.isEmpty(), "H has a receipt");
            require(a != h, "A and H have distinct receipts");
            require(f.holds() == SqlRows{api_882::hold0("H", h)}, "One hold row for H");
            require(f.keys() == SqlRows{api_882::key_receipt("tx-1", a)},
                    "One registry row naming A");
            require(f.inspect("H").hold == api_882::HR::repeated_payment_reference,
                    "Inspect of H reports the repeated payment reference");
        });
    }
    void restartAfterMark() {
        check([] {
            Rig r;
            r.ready();
            r.restart();
            std::vector<rs::Arrival> page;
            r.f.store.db.write([&](const auto &s) { page = r.arrivals.pending(s); });
            QVERIFY2(page.size() == 1 && page[0].receipt.value == 1 &&
                         page[0].kind == core::RuleTriggerKind::cheer &&
                         std::ranges::count_if(page[0].facts,
                                               [](auto &fact) {
                                                   auto bits = std::get_if<core::RuleCount>(&fact);
                                                   return bits &&
                                                          bits->field ==
                                                              core::RuleCountField::bits &&
                                                          bits->value == 250;
                                               }) == 1,
                     "C12 durable cheer");
            r.f.store.db.write([&](const auto &s) {
                auto old = r.arrivals.resolve(s, {1});
                auto now = r.arrivals.in_force(s);
                require(old.status == rs::Resolution::resolved && old.capture &&
                            old.capture->authors == std::vector<std::string>{"author"} &&
                            encode_rule_configuration(old.capture->configuration) ==
                                encode_rule_configuration(config()) &&
                            now && now->authors == r.current.authors &&
                            encode_rule_configuration(now->configuration) ==
                                encode_rule_configuration(r.current.configuration),
                        "C12 original author and RCF1");
            });
            r.credit("C12 retained action");
            require(r.authors == std::vector<std::string>{"author"},
                    "C12 check original author only");
        });
    }
    void restartAfterReceipt() {
        check([] {
            Rig r;
            r.receive();
            r.restart();
            QVERIFY2(r.phase(0) && r.count("contributions") == 0, "C12-R receipt without CID");
            r.next();
            r.next();
            r.credit("C12-R recovered");
        });
    }
    void restartAfterEvidence() {
        check([] {
            Rig r;
            r.receive();
            r.next();
            r.restart();
            QVERIFY2(r.phase(1) && r.count("contributions") == 1 && r.ledger(0),
                     "C12-E one assigned CID");
            r.next();
            r.credit("C12-E recovered");
        });
    }
    void missingAuthor() {
        check([] {
            Rig valid;
            valid.ready();
            QVERIFY2(valid.host()->step().outcome == rs::TurnOutcome::committed && valid.credited(),
                     "C12-M known author control");
            Rig r;
            r.cut.author.reset();
            r.ready();
            auto h = r.host();
            (void)h->step();
            auto held = h->review();
            require(held && held->size() == 1 &&
                        held->front().reason == rs::HoldReason::no_root_capture &&
                        held->front().receipt == core::ReceiptId{1} && r.phase(2) && r.ledger(0),
                    "C12-M visible missing author");
        });
    }
    void ineligible() {
        check([] {
            Rig valid;
            valid.ready();
            QVERIFY2(valid.host()->step().outcome == rs::TurnOutcome::committed && valid.credited(),
                     "C12-I eligible control");
            Rig r;
            r.policy = core::EvidencePolicy::record_only;
            r.ready();
            require(r.host()->step().outcome == rs::TurnOutcome::idle && r.phase(3) &&
                        r.ledger(0) && r.count("contribution_observations") == 1 &&
                        r.rows("SELECT evidence_policy,application FROM subathon_contributions") ==
                            SqlRows{{2, 0}},
                    "C12-I record only");
        });
    }
    void boundedPending() {
        check([] {
            Rig r;
            int committed = 0;
            for (int i = 1; i <= 4; ++i) {
                r.ready(i);
                if (i <= 2 && r.host()->step().outcome == rs::TurnOutcome::committed)
                    ++committed;
            }
            std::vector<rs::Arrival> a, b, end;
            r.f.store.db.write([&](const auto &s) {
                a = r.arrivals.pending(s);
                b = r.arrivals.page_after(s, {3});
                end = r.arrivals.page_after(s, {4});
            });
            QVERIFY2(a.size() == 1 && a.front().receipt.value == 3 && b.size() == 1 &&
                         b.front().receipt.value == 4 && end.empty() && committed == 2,
                     "C12-P pending keys only");
            auto h = r.host();
            require(h->step().outcome == rs::TurnOutcome::committed &&
                        h->step().outcome == rs::TurnOutcome::committed &&
                        h->step().outcome == rs::TurnOutcome::idle && r.ledger(4),
                    "C12-P four credits");
        });
    }
    void openAttempt() {
        check([] {
            Rig r;
            r.ready();
            auto h = r.host();
            r.f.arm_loss();
            QVERIFY2(h->step().outcome == rs::TurnOutcome::stopped,
                     "C12-A stop after attempt loss");
            h.reset();
            r.restart();
            h = r.host();
            auto held = h->review();
            require(held && held->size() == 1 && held->front().receipt == core::ReceiptId{1} &&
                        held->front().reason == rs::HoldReason::first_unit &&
                        held->front().offers == std::vector{rs::Offer::resume} && r.ledger(0) &&
                        r.phase(2) &&
                        r.rows("SELECT application FROM subathon_contributions") == SqlRows{{0}} &&
                        r.count("rule_chain_attempts") == 1 && r.count("rule_chain_closures") == 0,
                    "C12-A first unit hold");
            require(h->resume(held->front(), {"decision", "operator"}) == rs::ChainRefusal::none &&
                        h->step().outcome == rs::TurnOutcome::committed && r.credited(),
                    "C12-A authorized resume");
        });
    }
    void rollbackUnit() {
        check([] {
            RollbackRig r;
            r.ready();
            auto h = r.host();
            r.fail = true;
            QVERIFY2(h->step().outcome == rs::TurnOutcome::rolled_back && r.witnessed,
                     "C12-B rollback staged operation and pass");
            require(r.phase(2) && r.ledger(0) &&
                        r.rows("SELECT application FROM subathon_contributions") == SqlRows{{0}} &&
                        r.rows("SELECT kind FROM subathon_rule_chain_closures") == SqlRows{{0}},
                    "C12-B all or none");
            r.fail = false;
            require(h->step().outcome == rs::TurnOutcome::committed && r.credited(),
                    "C12-B retry once");
        });
    }
    void unknownCommit() {
        check([] {
            Rig r;
            r.ready();
            auto h = r.host();
            require(rs::testing::ChainStoreAccess::arm_unit_fault(
                        *h, subathon::server::testing::WorkControlFault::lose_next_commit_ack) ==
                        rs::ChainRefusal::none,
                    "arm commit loss");
            QVERIFY2(h->step().outcome == rs::TurnOutcome::stopped, "C12-C stop on unknown commit");
            h.reset();
            r.restart();
            require(r.credited() && r.host()->step().outcome == rs::TurnOutcome::idle &&
                        r.credited() && r.count("rule_chain_attempts") == 1 &&
                        r.count("rule_chain_closures") == 0,
                    "C12-C reconcile without second pass");
        });
    }
#endif
};
} // namespace
QTEST_GUILESS_MAIN(Handover)
#include "handover_tests.moc"
