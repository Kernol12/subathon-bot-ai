// SPDX-License-Identifier: GPL-3.0-or-later
#include "milestone_fixture.hpp"
#include <algorithm>

using namespace progress_test;
namespace {
namespace domain = subathon::core;
using Prefix = std::vector<domain::MilestoneCompletion>;

ms::Reply projection(std::int64_t score, const ms::Source &source = ms::Derive{}, int count = 2) {
    const auto file = settings(count);
    return ms::project(&file, snapshotOf(file, score), source);
}

// The access check has already succeeded. Execution resolves the same digest
// again at age 300001 ms, before the session's actual expiry.
struct Execution final : CurrentSessionSource, CurrentSessionClock {
    SessionLookupRequest lookup{"I", {}};
    bool current = true, outage = false, enabled = true;
    std::string trace;
    SqliteWorkResult work{TransactionOutcome::committed, WorkError::none, QVariant(1)};
    domain::EffectivePermissionInput facts;

    Execution() {
        facts.catalog = combined_permission_graph_trust().catalog;
        facts.owner = {domain::PermissionOwnerState::present, "A"};
        facts.policy = {domain::PermissionFactsState::complete,
                        {},
                        {{domain::PermissionOrigin::individual,
                          "source",
                          {},
                          "milestone.progress.read",
                          domain::PermissionEffect::allow,
                          "grant",
                          {{"track", domain::PermissionResourceMode::allowed_set, {"t"}}},
                          {}}}};
        const auto access = resolve_current_account_session(lookup, false, *this, *this);
        require(std::holds_alternative<ResolvedAccountSession>(access) &&
                    !std::get<ResolvedAccountSession>(access).fresh,
                "valid earlier access outside freshness window");
        trace.clear();
    }
    SessionLookup load_current(const SessionLookupRequest &, const SessionLimits &) override {
        trace += "session ";
        if (outage)
            return SessionSourceUnavailable{};
        return CompleteSessionFacts{{"I", "A", "S", "i", "a", "r", lookup.digest,
                                     SessionRecordState::active, 1000, 1000, 86401000},
                                    {"I", "A", "a", true},
                                    {"I", "i"},
                                    "snapshot"};
    }
    SessionClockResolution sample_current() override { return SessionClockSample{301001}; }

    std::optional<ms::Reply> finish(ms::Access access) {
        return ms::complete(
            work, access, current,
            [&] {
                trace += "enabled ";
                return enabled;
            },
            [&] {
                trace += "observe";
                return projection(1500000000);
            });
    }
    std::optional<ms::Reply> run() {
        auto access = ms::authorize(current, lookup, *this, *this, [&](const auto &actor) {
            trace += "permission ";
            facts.actor = actor.account_ref;
            facts.snapshot = actor.snapshot_ref;
            return ms::check_use(facts, "t");
        });
        return finish(access);
    }
    void refused(int status, const std::string &order) {
        const auto reply = run();
        QVERIFY(reply.has_value());
        refusal(*reply, status);
        QCOMPARE(trace, order);
    }
};

void disabled(bool granted) {
    namespace api = api_negotiation;
    constexpr std::array enabled{"api.milestone-progress.v1"sv};
    auto profile = api::make_profile(true, enabled, origin);
    QVERIFY(std::holds_alternative<api::Profile>(profile));
    constexpr std::array fields{api::Field{"Content-Type", "application/json"}};
    constexpr auto offer =
        R"({"supported_versions":["api.v1"],"required_capabilities":["api.milestone-progress.v1"]})"sv;
    const auto negotiated =
        api::negotiate(std::get<api::Profile>(profile),
                       {"POST", "/api/v1/negotiate", fields, std::as_bytes(std::span(offer))});
    QCOMPARE(negotiated.status, 200);
    Execution e;
    e.enabled = false;
    if (!granted)
        e.facts.policy.entries.front().resources.front().allowed = {"other"};
    e.refused(granted ? 503 : 403, granted ? "session permission enabled " : "session permission ");
}
} // namespace

class MilestoneReadTests final : public QObject {
    Q_OBJECT
  private slots:
    void M01_before() { success(projection(250000000), example("before-first")); }
    void M02_between() { success(projection(1500000000), example("between")); }
    void M03_complete() { success(projection(2000000000), example("all-completed")); }
    void M04_deficit() {
        const Prefix history{{"a", "earlier", 1000000000, 1100000000, "previous"}};
        success(projection(800000000, history), example("deficit"));
    }
    void M05_empty() { success(projection(500000000, ms::Derive{}, 0), example("empty-track")); }
    void M08_unknown_facts() {
        Execution e;
        e.facts.policy = {};
        e.refused(403, "session permission ");
    }
    void M09_old_session() {
        Execution e;
        const auto reply = e.run();
        QVERIFY(reply.has_value());
        success(*reply, example("between"));
        QCOMPARE(e.trace, std::string("session permission enabled observe"));
    }
    void M10_disabled() { disabled(true); }
    void M10_denied() { disabled(false); }
    void M12_changed() {
        const auto file = settings();
        auto head = snapshotOf(file, 1500000000);
        head.configuration_ref = "another-version";
        refusal(ms::project(&file, head, ms::Derive{}));
    }
    void M12_unresolved() {
        const auto head = snapshotOf(settings(), 1500000000);
        refusal(ms::project(nullptr, head, ms::Derive{}));
    }
    void M13_missing() {
        const auto file = settings();
        auto head = snapshotOf(file, 1500000000);
        head.balances.front().target_ref = "other";
        refusal(ms::project(&file, head, ms::Derive{}));
    }
    void M14_limit() {
        auto expected = example("before-first").object();
        auto targets = expected["milestones"].toArray();
        for (int n = 3; n <= 64; ++n) {
            targets.append(
                QJsonObject{{"milestone_ref", QString::fromLatin1(QByteArray::number(n).toHex())},
                            {"target_micro_points", QString::number(n) + "000000000"}});
        }
        expected["milestones"] = targets;
        success(projection(250000000, ms::Derive{}, 64), QJsonDocument(expected));
    }
    void M14_over_limit() { refusal(projection(250000000, ms::Derive{}, 65)); }
    void M15_crossing() {
        refusal(projection(1000000000, Prefix{}));
        auto expected = example("between").object();
        expected["score_micro_points"] = "1000000000";
        expected["remaining_micro_points"] = "1000000000";
        expected["interval"] =
            QJsonObject{{"earned_micro_points", "0"}, {"span_micro_points", "1000000000"}};
        success(projection(1000000000), QJsonDocument(expected));
    }
    void M19_changed_pin() {
        Execution e;
        e.current = false;
        e.refused(503, "");
    }
    void M19_outage() {
        Execution e;
        e.outage = true;
        e.refused(503, "session ");
    }
    void G1_missing_operation() {
        Execution e;
        e.facts.policy.entries.clear();
        QCOMPARE(
            std::erase_if(e.facts.catalog.operations,
                          [](const auto &op) { return op.operation == "milestone.progress.read"; }),
            1);
        e.refused(503, "session permission ");
    }
    void G2_no_source() { refusal(projection(1500000000, ms::Unavailable{})); }
    void OBS_rollback() {
        Execution e;
        e.work = {TransactionOutcome::rolled_back, WorkError::not_committed, {}};
        const auto reply = e.finish(ms::Access::permit);
        QVERIFY(reply.has_value());
        refusal(*reply);
        QVERIFY(e.trace.empty());
    }
    void OBS_unknown() {
        Execution e;
        e.work = {TransactionOutcome::outcome_unknown, WorkError::uncertain_outcome, {}};
        QVERIFY(!e.finish(ms::Access::permit) && e.trace.empty());
    }
    void OBS_abnormal() {
        Execution e;
        e.work = {TransactionOutcome::committed, WorkError::work_exception, {}};
        QVERIFY(!e.finish(ms::Access::permit) && e.trace.empty());
    }
};
QTEST_GUILESS_MAIN(MilestoneReadTests)
#include "milestone_read_tests.moc"
