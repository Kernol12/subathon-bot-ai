// SPDX-License-Identifier: GPL-3.0-or-later
#include "../api_006/intake_fixture.hpp"
#include "../rules_007/fakes.hpp"
#include "clock_head_move_p.hpp"
#include "clock_start_checkpoint.hpp"
#include "connector_intake_owner_p.hpp"
#include "sqlite_successor_catalog.hpp"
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

    Rig() {
        f.registry.bind(source.scope, tw::profile(reg, history, live));
        f.inputs.disjointness = tw::validator(reg);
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
        require(f.activate(baseline()).status == Status::committed, "activate Twitch");
        f.store.db.reopen(limits);
    }
    auto receive(int id = 1) {
        auto selected = intake::Selection{source.scope, f.fence(source.scope), source.profile};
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
};
} // namespace
QTEST_GUILESS_MAIN(Handover)
#include "handover_tests.moc"
