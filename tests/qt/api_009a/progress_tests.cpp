// SPDX-License-Identifier: GPL-3.0-or-later
#include "../rules_007/fakes.hpp"
#include "program/milestone_read.hpp"
#include "reviewed_credit_cases.hpp"
#include <subathon/server/milestone_group_decisions.hpp>

using namespace api009a4;
namespace {
// The group owner stages jobs, decisions and memberships with each origin.
void groups(Credit &c, std::string op, std::vector<std::string> ids) {
    auto input = receipt(c, op, "milestone");
    c.work([&](auto &s) {
        auto b = fin::File::receipt_application(s, input, op);
        auto q = fin::request(fin::Unit::micro_points, 0, "track");
        fin::File::retain_plan(s, b.intent.plan, fin::File::plain_capture(input, {}, {q}));
        b.effects.push_back(fin::direct(1, q, fin::CK::score));
        bindCut(b, fixtureCut(c, b.advanced_before));
        std::vector<CapturedMilestoneGroup> captures;
        std::vector<DeliveryCapture> jobs;
        PausedMilestoneAcceptance decisions{PausedAcceptanceMode::normal, {"A", op}, {}};
        for (const auto &id : ids) {
            MilestoneOccurrenceKey occurrence{id};
            auto job = "job-" + id;
            auto action = "action-" + id;
            b.jobs.push_back({job, {}, id, 1, {delivery_job_format, "payload"}});
            jobs.push_back({job, "route", DeliverySenderSelection::configured_default, "sender",
                            action, "v1"});
            captures.push_back({{{"target-" + id, "definition", id == "a" ? 2 : 1, 3, "context"},
                                 {{MilestoneActionKind::automation, action, "v1"}},
                                 {},
                                 occurrence},
                                {{1, {b.intent.operation, job}}}});
            decisions.choices.push_back({occurrence, id == "a" ? MilestoneActionChoice::defer
                                                               : MilestoneActionChoice::run});
        }
        require(SqliteDeliveryJobStore(s).stage(b, jobs).disposition ==
                    SqliteBundleStageDisposition::staged,
                "origin and jobs");
        SqliteMilestoneGroupStore(s).stage(b.intent.operation, captures);
        SqliteMilestoneGroupDecisions(s).record_acceptance(b.intent.operation, decisions);
    });
}

// G7 and C12, rules_007/chain_tests.cpp. Only this fixture can produce
// named children. The shipped host performs every admission and cutoff.
struct Named final : rs::ActionOwner {
    SetupPorts ports;
    ServerFileResolution file;
    ServerFileRuleActions actions;
    explicit Named(Credit &c) : ports(c), file(c.file), actions(file, ports) {}
    void begin_unit(const SqliteWorkSession &s) override { actions.begin_unit(s); }
    rs::UnitEffects unit_effects(const SqliteWorkSession &s) override {
        return actions.unit_effects(s);
    }
    core::RuleGate execution(const core::RuleBoundAction &, std::string_view) override {
        return core::RuleGate::permit;
    }
    bool checks_target() const override { return true; }
    bool valid_target(const core::RuleBoundAction &b) override {
        return std::holds_alternative<core::RuleNamedEvent>(b.payload);
    }
    core::RuleCapability capability(const core::RuleBoundAction &) override {
        return core::RuleCapability::supported;
    }
    core::RuleOwnerResult apply(const SqliteWorkSession &, const rs::ActionRequest &) override {
        throw std::logic_error("unexpected action");
    }
    std::vector<std::string> modifiers(const SqliteWorkSession &) override { return {}; }
    std::optional<std::vector<rs::UndispatchedJob>>
    undispatched(const SqliteWorkSession &) override {
        return std::vector<rs::UndispatchedJob>{};
    }
    void dispatch(const std::string &) override { throw std::logic_error("dispatch"); }
};
const rs::chain::ChainKey key{"I", "R"};
void cutoff(Credit &c) {
    auto input = receipt(c, "R", "cheer");
    auto rule = [](std::string id, std::string name, std::vector<std::string> children) {
        core::RuleDefinition def{};
        def.rule_ref = def.name = id;
        def.version_ref = "v1";
        core::RuleCondition condition;
        if (!name.empty())
            condition.push_back(
                core::RulePredicate{core::RuleComparison<core::RuleText, core::RuleEquality>{
                    {core::RuleTextField::event_name, name}, core::RuleEquality::equal}});
        def.triggers = {
            {name.empty() ? core::RuleTriggerKind::cheer : core::RuleTriggerKind::named_event,
             condition}};
        for (auto &child : children)
            def.actions.push_back({child, "v1", core::RuleNamedEvent{child, {}}});
        return def;
    };
    rules_007::FakeArrivals arrivals;
    arrivals.active.emplace(rs::RootCapture{
        core::validate_rule_configuration(
            {"children",
             {2, 256},
             {rule("S", "", {"a", "b"}), rule("A", "a", {"a2"}), rule("B", "b", {"b2"})}}),
        {"A", "A", "A"}});
    arrivals.seeds.push_back({{input.id,
                               "R",
                               "event",
                               core::RuleTriggerKind::cheer,
                               {core::RuleCount{core::RuleCountField::bits, 100}}},
                              arrivals.active});
    rules_007::FakeAuthority authority;
    Named producer(c);
    rs::RuleChainHost host(*c.r.writer, "I", {arrivals, producer, producer.ports, &authority});
    require(host.start() == rs::ChainRefusal::none, "G7 host start");
    require(host.step().outcome == Outcome::committed && host.step().outcome == Outcome::committed,
            "G7 root and A");
    auto rows = host.rows(key);
    require(rows && rows->cutoff && rows->cutoff->reason == rs::chain::CutoffReason::depth &&
                rows->cutoff->last.ordinal == 3 && rows->events.size() == 4,
            "committed depth cutoff");
}
DeliveryJob queued(Credit &c) {
    auto jobs = c.r.inspect("SELECT operation_scope,operation_ref,job_ref FROM subathon_app_jobs");
    require(jobs.size() == 1, "single notice");
    auto ref = [&](int n) { return jobs[0][n].toByteArray().toStdString(); };
    std::optional<DeliveryJob> result;
    c.work([&](auto &s) { result = SqliteDeliveryJobStore(s).lookup({{ref(0), ref(1)}, ref(2)}); });
    require(result && result->state == DeliveryJobState::queued && !result->attempt &&
                result->revision == 1 && result->action_document.startsWith("RCN1"),
            "queued cutoff job without dispatch");
    return *result;
}
bool recovered(Credit &c, const DeliveryJob &job) {
    auto result = c.rules->review(key);
    auto report = std::get_if<RuleReview>(&result);
    auto after = queued(c);
    return report && report->rows && report->rows->terminal && report->rows->events.size() == 4 &&
           report->rows->cutoff && report->rows->cutoff->last.ordinal == 3 && report->audits &&
           std::ranges::count_if(
               *report->audits,
               [](auto &a) { return a.kind == rs::AuditKind::cutoff && a.chain == key; }) == 1 &&
           report->notices && report->notices->size() == 1 &&
           report->notices->front().kind == rs::NoticeKind::cutoff &&
           report->notices->front().ordinal == 3 && report->notices->front().chain == key &&
           after.key.job_ref == job.key.job_ref &&
           fin::same(after.key.operation, job.key.operation) &&
           after.action_document == job.action_document;
}
Answer<core::MilestoneProgressionData> projection(Credit &c) {
    Answer<core::MilestoneProgressionData> result;
    c.work([&](auto &s) {
        result = ProgramMilestones{}.progress(s, c.file, c.file.configuration_ref);
    });
    return result;
}
QByteArray positive() {
    auto doc = QJsonDocument::fromJson(fileFor(80000, false, "1500000000", true)).object();
    auto rules = doc["rules"].toObject();
    auto defs = rules["definitions"].toArray();
    auto second = QJsonDocument(defs.at(0).toObject()).toJson();
    second.replace("1500000000", "500000000")
        .replace("250", "251")
        .replace("\"sub\"", "\"extra\"")
        .replace("\"add\"", "\"more\"");
    defs.append(QJsonDocument::fromJson(second).object());
    rules["definitions"] = defs;
    doc["rules"] = rules;
    return QJsonDocument(doc).toJson();
}
// #1771. goals() of reviewed_credit_cases.hpp: 250 bits give 2.5 points at the targets 1, 2 and 4,
// or 64 points at 1 to 64. 251 bits always give one point.
const Targets three{point, 2 * point, 4 * point};
Targets sixtyFour() {
    Targets out;
    for (int i = 1; i <= 64; ++i)
        out.push_back(i * point);
    return out;
}
rs::chain::ChainKey credited(Credit &c) {
    const auto value = c.step();
    const auto *turn = std::get_if<rs::Turn>(&value);
    require(turn && turn->outcome == Outcome::committed && turn->chain, "credited turn");
    return *turn->chain;
}
// An event that an older version started: both documents and a score, no milestone history.
void olderEvent(Credit &c, qint64 score) {
    c.work([&](auto &s) {
        const auto &t = c.file.timer;
        const auto &ref = c.file.configuration_ref;
        const core::TimerState timer{core::TimerLifecycle::Active, core::CountdownPhase::Main,
                                     t.initial_main_ms, t.config.grace_duration_ms, false};
        const sd::TimerStartStage stage{
            {"I", t.timer_ref, "L", seed::start_key("\x01"), ref, timer, 1000},
            {"seed-observation", "seed-lineage", 1000},
            {{RetainedKind::configuration, ref}, c.file.rules_document, {}},
            ref,
            {{ApplicationBalanceKind::score, c.file.milestones.track_ref, score}}};
        require(std::get<sd::TimerStartStageResult>(sd::stage_timer_start(s, stage)) ==
                        sd::TimerStartStageResult::staged &&
                    !retain_server_file(s, c.file),
                "Start of an older version");
    });
    c.reopen();
    noHistory(c);
}
// #1793. One live credit at a server time of its own.
void creditAt(Credit &c, Cheer &lane, qint64 utc, int id = 1, int bits = 251) {
    lane.ready(id, bits);
    c.r.now = {0, utc};
    (void)credited(c);
}
const std::vector<qint64> none{0, 0, point, -1, -1}, two{2, 0, 1500000, 500000, 2000000},
    all{3, 0, -1, -1, -1};
// Two milestones at 1100 and one point more at 1200.
void twoCredits(Credit &c, Cheer &lane) {
    c.enter();
    creditAt(c, lane, 1100, 1, 250);
    creditAt(c, lane, 1200, 2);
}
void refused(Credit &c) {
    const auto reply = details(c);
    QCOMPARE(reply.body, std::string(R"({"code":"unavailable","correlation_id":null})"));
    QCOMPARE(reply.status, 503);
}
// `change` damages the state that the first of three credits left. Only details needs it.
void damaged(const QString &change) {
    row([&] {
        Credit c(preview::goals());
        Cheer lane(c, true);
        twoCredits(c, lane);
        creditAt(c, lane, 1300, 3);
        const auto old = [&] {
            SqliteReader reader;
            require(reader.open(c.r.db) == StorageError::none, "progress reader");
            return milestone::observe(reader, &c.file, milestone::Stored{}).body;
        };
        const QString state =
            " WHERE token=CAST('rule-chain.state:" + unitOperation(1, 1) + "' AS BLOB)";
        const QString facts =
            "SELECT format_ref,document,main_remaining_ms FROM subathon_app_states" + state;
        const auto body = old();
        const auto before = c.r.inspect(facts);
        sql::corrupt(c.r.db, {"UPDATE subathon_app_states SET " + change + state});
        const auto after = c.r.inspect(facts);
        QVERIFY(before.size() == 1 && after.size() == 1 && before != after);
        QVERIFY(body.starts_with(R"({"completed_count":"3",)") && old() == body);
        refused(c);
    });
}
// Sixty-four credits of one point, a millisecond apart.
void oneByOne(const QByteArray &file, const QString &name) {
    row([&] {
        require(std::holds_alternative<ServerFileConfiguration>(decode_server_file(file)),
                "the server decodes this file");
        Credit c(file, true, {136, 4096, 65536, 33554432, 8192, 33554432});
        Cheer lane(c, true);
        c.enter();
        std::vector<qint64> times;
        for (int i = 1; i <= 64; ++i) {
            creditAt(c, lane, 1000 + i, i);
            times.push_back(1000 + i);
        }
        QCOMPARE(c.r.count("subathon_milestone_prefix_members"), 2080);
        const auto reply = shows(c, {sixtyFour(), 64 * point, {64, 0, -1, -1, -1}, times, name});
        QVERIFY(reply.body.size() <= 62373);
    });
}
} // namespace
class ProgressTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void L1_negative_points_data() {
        QTest::addColumn<QByteArray>("amount");
        QTest::newRow("integer") << QByteArray("-1");
        QTest::newRow("rounds-to-zero") << QByteArray("-0.1");
    }
    void L1_negative_points() {
        QFETCH(QByteArray, amount);
        row([&] {
            for (auto allowed : {"0", "-0.00", "1"})
                QVERIFY(std::holds_alternative<ServerFileConfiguration>(
                    decode_server_file(fileFor(80000, false, allowed, true))));
            QVERIFY(std::holds_alternative<ServerFileConfiguration>(
                decode_server_file(fileFor(80000, false, "-1", false))));
            const auto result = decode_server_file(fileFor(80000, false, amount, true));
            const auto *failure = std::get_if<ServerFileUnresolved>(&result);
            QVERIFY2(failure, "negative micro_points must fail decoding");
            QCOMPARE(failure->refusal, ServerFileRefusal::unsupported_value);
            QCOMPARE(failure->key_path, std::string("rules.definitions[0].actions[0].delta.fixed"));
        });
    }
    void M02_committed_credit() {
        row([] {
            Credit c(positive());
            Cheer lane(c);
            lane.ready();
            precredit(c);
            require(c.follows(80000, 1500000000), "fixed credit committed");
            SqliteReader reader;
            QCOMPARE(reader.open(c.r.db), StorageError::none);
            const auto reply = milestone::observe(reader, &c.file, milestone::Derive{});
            QCOMPARE(reply.status, 200);
            const auto body = QJsonDocument::fromJson(QByteArray::fromStdString(reply.body));
            // Same amounts as M02, with this fixture's track, m1 and m2 identifiers.
            const auto expected = QJsonDocument::fromJson(R"({
                "track_ref":"747261636b","score_micro_points":"1500000000",
                "milestones":[{"milestone_ref":"6d31","target_micro_points":"1000000000"},
                              {"milestone_ref":"6d32","target_micro_points":"2000000000"}],
                "completed_count":"1","deficit_micro_points":"0","remaining_micro_points":"500000000",
                "interval":{"earned_micro_points":"500000000","span_micro_points":"1000000000"}})");
            QCOMPARE(body, expected);
            QVERIFY(c.follows(80000, 1500000000) && !c.r.count("subathon_app_jobs"));
        });
    }
    void M02p_committed_credit_while_paused() {
        row([] {
            Credit c(positive());
            Cheer lane(c);
            lane.ready();
            precredit(c);
            require(c.follows(80000, 1500000000), "fixed credit committed");
            const auto entry = c.enter();
            require(entry.status == rs::ChainRefusal::none && entry.cut, "adopt credited head");
            c.manual(true);
            QCOMPARE(c.r.call(Route::state),
                     api009a3::state("active", "main", 80000, 120000, R"(["manual"])", 1000));
            SqliteReader reader;
            QCOMPARE(reader.open(c.r.db), StorageError::none);
            const auto reply = milestone::observe(reader, &c.file, milestone::Derive{});
            QCOMPARE(reply.status, 200);
            const auto body = QJsonDocument::fromJson(QByteArray::fromStdString(reply.body));
            // Same amounts as M02, with this fixture's track, m1 and m2 identifiers.
            const auto expected = QJsonDocument::fromJson(R"({
                "track_ref":"747261636b","score_micro_points":"1500000000",
                "milestones":[{"milestone_ref":"6d31","target_micro_points":"1000000000"},
                              {"milestone_ref":"6d32","target_micro_points":"2000000000"}],
                "completed_count":"1","deficit_micro_points":"0","remaining_micro_points":"500000000",
                "interval":{"earned_micro_points":"500000000","span_micro_points":"1000000000"}})");
            QCOMPARE(body, expected);
            QVERIFY(c.follows(80000, 1500000000) && !c.r.count("subathon_app_jobs"));
        });
    }
    void G2_substituted_targets_data() {
        QTest::addColumn<bool>("identity");
        QTest::newRow("amount") << false;
        QTest::newRow("identity") << true;
    }
    void G2_substituted_targets() {
        QFETCH(bool, identity);
        row([&] {
            Credit c(positive());
            Cheer lane(c);
            lane.ready();
            precredit(c);
            require(c.follows(80000, 1500000000), "fixed credit committed");
            auto changed = c.file;
            auto &first = changed.milestones.targets.front();
            if (identity)
                first.milestone_ref = "replacement";
            else
                first.target_micro_points = 900000000;
            SqliteReader reader;
            QCOMPARE(reader.open(c.r.db), StorageError::none);
            const auto reply = milestone::observe(reader, &changed, milestone::Derive{});
            QCOMPARE(reply.status, 503);
            QCOMPARE(reply.body, std::string(R"({"code":"unavailable","correlation_id":null})"));
            QVERIFY(!c.r.count("subathon_app_jobs"));
        });
    }
    void C13a_known_empty() {
        row([] {
            Credit c;
            Cheer lane(c);
            lane.ready();
            auto chain = precredit(c);
            auto op = c.r.inspect("SELECT operation_ref FROM subathon_rule_chain_units")[0][0]
                          .toByteArray()
                          .toStdString();
            Answer<Groups> read;
            c.work([&](auto &s) {
                try {
                    read = ProgramMilestones{}.staged(s, "I", op);
                } catch (Inert &) {
                }
            });
            auto g = std::get_if<std::optional<Groups>>(&read);
            QVERIFY(g && *g && (*g)->empty());
            c.enter();
            QVERIFY(c.turn(Outcome::idle));
            auto review = std::get<RuleReview>(c.rules->review(chain));
            QVERIFY(review.rows && review.rows->terminal && review.held && review.held->empty());
        });
    }
    void C13b_unavailable_holds() {
        row([] {
            Credit c;
            Cheer lane(c);
            lane.ready();
            auto chain = precredit(c);
            c.rules = std::make_unique<RulePorts>(*c.r.program, "I", "A",
                                                  ProgramMilestones(OperationReader{}));
            c.enter();
            auto result = c.rules->review(chain);
            auto r = std::get_if<RuleReview>(&result);
            QVERIFY(r && r->rows && !r->rows->terminal && r->held && r->held->size() == 1);
            QVERIFY(r->held->front().chain == chain &&
                    r->held->front().reason == rs::HoldReason::groups_unavailable &&
                    r->held->front().offers == std::vector{rs::Offer::end_chain});
        });
    }
    void C13c_operation_groups() {
        row([] {
            Credit c;
            groups(c, "selected", {"z", "a"});
            groups(c, "other", {"third"});
            auto released = awaitResult<MilestoneReleaseCompletion>([&](auto done) {
                require(release_milestone_head(*c.r.writer, {"z"}, done) == StorageError::none,
                        "group release admission");
            });
            require(released.disposition == MilestoneReleaseDisposition::released &&
                        released.work.transaction == Tx::committed,
                    "release first");
            bool match = false;
            c.work([&](auto &s) {
                ProgramMilestones port;
                try {
                    auto g = port.staged(s, "test", "selected");
                    match = g && g->size() == 2 && g->at(0).occurrence_ref == "z" &&
                            g->at(0).milestone_ref == "target-z" && g->at(0).queue_order == 1 &&
                            g->at(1).occurrence_ref == "a" &&
                            g->at(1).milestone_ref == "target-a" && g->at(1).queue_order == 2 &&
                            port.state(s, "z") == rs::GroupState::released &&
                            port.state(s, "a") == rs::GroupState::defer;
                } catch (Inert &) {
                }
            });
            QVERIFY2(match, "released and deferred groups in queue order");
            QCOMPARE(c.r.count("subathon_app_jobs"), 3);
        });
    }
    void C14_cutoff_recovery() {
        row([] {
            Credit c;
            cutoff(c);
            auto job = queued(c);
            c.reopen();
            c.enter();
            QVERIFY(c.turn(Outcome::committed));
            QVERIFY(c.turn(Outcome::committed));
            QVERIFY(c.turn(Outcome::idle) && recovered(c, job));
            c.reopen();
            c.enter();
            QVERIFY(c.turn(Outcome::idle) && recovered(c, job));
        });
    }
    void C15a_between() {
        row([] {
            Credit c(positive());
            Cheer lane(c);
            lane.ready();
            precredit(c);
            require(c.follows(80000, 1500000000), "first fixed credit");
            auto value = projection(c);
            auto p = std::get_if<std::optional<core::MilestoneProgressionData>>(&value);
            QVERIFY(p && *p && (*p)->completed_prefix.size() == 1);
            QVERIFY((*p)->projection.next && (*p)->projection.next->milestone_ref == "m2" &&
                    (*p)->projection.remaining_micro_points == 500000000 &&
                    !c.r.count("subathon_app_jobs"));
        });
    }
    void C15b_complete() {
        row([] {
            Credit c(positive());
            Cheer lane(c);
            lane.ready();
            precredit(c);
            require(c.follows(80000, 1500000000), "first fixed credit");
            lane.ready(2, 251);
            precredit(c);
            require(c.follows(80000, 2000000000), "second fixed credit");
            auto value = projection(c);
            auto p = std::get_if<std::optional<core::MilestoneProgressionData>>(&value);
            QVERIFY(p && *p && (*p)->completed_prefix.size() == 2);
            QVERIFY(!(*p)->projection.next && !(*p)->projection.remaining_micro_points &&
                    !c.r.count("subathon_app_jobs"));
        });
    }

    // #1771, sqlite-milestone-target-edits-v1 revision 3.
    void MR01a_start() {
        row([] {
            Credit c(preview::goals(), false);
            noHistory(c);
            c.begin();
            definition(c, three);
            reached(c, three, {});
        });
    }
    void MR01b_start_without_targets() {
        row([] {
            Credit c(fileFor(), false);
            noHistory(c);
            c.begin();
            definition(c, {});
            reached(c, {}, {});
        });
    }
    void MR02_first_crossings() {
        row([] {
            Credit c(preview::goals());
            Cheer lane(c, true);
            lane.ready();
            c.enter();
            const auto chain = credited(c);
            const auto h = c.head();
            require(h.timer.main_remaining_ms == 82000 && h.time_debt_ms == 0 &&
                        h.balances.at(0).units == 2500000 &&
                        c.r.inspect("SELECT component_kind,units FROM subathon_app_components "
                                    "ORDER BY component_kind") ==
                            SqlRows{{0, 2000}, {1, 0}, {2, 2500000}, {5, 3000}},
                    "credit of example A");
            reached(c, three, {{1, 2500000, 2}});
            definition(c, three);
            QCOMPARE(figures(c), (std::vector<qint64>{2, 0, 1500000, 500000, 2000000}));
            const auto review = std::get<RuleReview>(c.rules->review(chain));
            QVERIFY(review.rows && review.rows->terminal && review.held && review.held->empty());
            QVERIFY(c.turn(Outcome::idle));
        });
    }
    void MR03_restart() {
        row([] {
            Credit c(preview::goals());
            {
                Cheer lane(c, true);
                lane.ready();
                c.enter();
                (void)credited(c);
            }
            c.reopen();
            c.enter();
            reached(c, three, {{1, 2500000, 2}});
            QCOMPARE(figures(c), (std::vector<qint64>{2, 0, 1500000, 500000, 2000000}));
            QVERIFY(c.turn(Outcome::idle));
        });
    }
    void MR08_damaged_history() {
        row([] {
            Credit c(preview::goals());
            Cheer lane(c, true);
            lane.ready();
            c.enter();
            (void)credited(c);
            reached(c, three, {{1, 2500000, 2}});
            SqliteReader reader;
            QCOMPARE(reader.open(c.r.db), StorageError::none);
            QVERIFY(c.rules->reread(reader));
            const QString checkpoint = "SELECT * FROM subathon_clock_checkpoint";
            const auto cut = c.r.inspect(checkpoint);
            sql::corrupt(c.r.db, {"DELETE FROM subathon_milestone_prefix_members WHERE ordinal=2"});
            require(c.r.inspect("SELECT p.prefix_length,(SELECT count(*) FROM "
                                "subathon_milestone_prefix_members) FROM "
                                "subathon_milestone_prefix_heads JOIN "
                                "subathon_milestone_prefix_revisions p USING(prefix_revision)") ==
                        SqlRows{{2, 1}},
                    "one member of two is lost");
            const auto image = c.r.image();
            QVERIFY(figures(c).empty());
            QVERIFY(!c.rules->reread(reader));
            QVERIFY(c.r.image() == image && c.r.inspect(checkpoint) == cut);
            QVERIFY(std::holds_alternative<sd::LiveCut>(c.r.program->project(c.head())));
        });
    }
    void MR09_older_event_read() {
        row([] {
            Credit c(fileFor(80000, false, "5000", true), false);
            olderEvent(c, 1500000000);
            const auto image = c.r.image();
            SqliteReader reader;
            QCOMPARE(reader.open(c.r.db), StorageError::none);
            const auto reply = milestone::observe(reader, &c.file, milestone::Derive{});
            QCOMPARE(reply.status, 200);
            const auto body = QJsonDocument::fromJson(QByteArray::fromStdString(reply.body));
            QCOMPARE(body["completed_count"].toString(), QString("1"));
            QCOMPARE(figures(c),
                     (std::vector<qint64>{1, 0, 500 * point, 500 * point, 1000 * point}));
            QVERIFY(c.rules->reread(reader) && c.r.image() == image);
        });
    }
    void MR10_older_event_accept() {
        row([] {
            Credit c(preview::goals(), false);
            olderEvent(c, 1500000);
            Cheer lane(c, true);
            preview::Review review(c);
            review.held(lane);
            preview::capped(review, 2000, {{"m2", 2 * point}, {"m3", 4 * point}});
            const reviewed_credit::DecisionRequest request{review.q.account,
                                                           review.q.subject,
                                                           review.q.intent,
                                                           review.q.previous.value(),
                                                           "w1",
                                                           "d1",
                                                           "approved"};
            const auto reply = c.rules->decide_review(
                request, StartRig::lookup(request.account.principal_ref.front()), &review);
            QVERIFY(reply.status == reviewed_credit::DecisionStatus::applied);
            const auto h = c.head();
            QVERIFY(h.timer.main_remaining_ms == 82000 && h.balances.at(0).units == 4 * point);
            QVERIFY(c.r.count("subathon_app_claims") == 1 &&
                    c.r.count("subathon_review_entries") == 1);
            QCOMPARE(figures(c), (std::vector<qint64>{3, 0, -1, -1, -1}));
            noHistory(c);
        });
    }
    void MR11_all_at_once() {
        row([] {
            Credit c(preview::goals(64));
            Cheer lane(c, true);
            lane.ready();
            c.enter();
            (void)credited(c);
            reached(c, sixtyFour(), {{1, 64 * point, 64}});
            QCOMPARE(figures(c), (std::vector<qint64>{64, 0, -1, -1, -1}));
        });
    }
    void MR12_later_crossing() {
        row([] {
            Credit c(preview::goals());
            Cheer lane(c, true);
            lane.ready();
            c.enter();
            (void)credited(c);
            const Reached first{1, 2500000, 2};
            reached(c, three, {first});
            lane.ready(2, 251);
            (void)credited(c);
            reached(c, three, {first});
            QCOMPARE(figures(c), (std::vector<qint64>{2, 0, 500000, 1500000, 2000000}));
            lane.ready(3, 251);
            (void)credited(c);
            reached(c, three, {first, {3, 4500000, 1}});
            QCOMPARE(figures(c), (std::vector<qint64>{3, 0, -1, -1, -1}));
        });
    }
    void MR13_one_by_one() {
        row([] {
            constexpr StorageLimits production{136, 4096, 65536, 33554432, 8192, 33554432};
            Credit c(preview::goals(64), true, production);
            std::vector<Reached> credits;
            {
                Cheer lane(c, true);
                c.enter();
                for (int i = 1; i <= 65; ++i) {
                    lane.ready(i, 251);
                    (void)credited(c);
                    if (i <= 64)
                        credits.push_back({i, i * point, 1});
                    if (i == 1)
                        reached(c, sixtyFour(), credits);
                }
            }
            reached(c, sixtyFour(), credits);
            QCOMPARE(c.r.count("subathon_milestone_prefix_members"), 2080);
            c.work([&](auto &s) {
                ProgramMilestones port;
                for (const auto &credit : credits) {
                    const auto groups =
                        port.staged(s, "I", unitOperation(credit.receipt, 1).toStdString());
                    require(groups && groups->empty(), "no group blocks the chain");
                }
                const auto roots = port.uncertified_roots(s, "I");
                require(roots && roots->empty() && SqliteMilestoneGroupStore(s).pending().empty(),
                        "nothing waits");
            });
            c.reopen();
            c.enter();
            QVERIFY(c.turn(Outcome::idle));
        });
    }
    // #1793: the details read, http-api-milestone-progress-v1 section 2.1.
    void J1_before_a_credit() {
        row([] {
            Credit c(preview::goals());
            shows(c, {three, 0, none, {}});
        });
    }
    void J2_held() {
        row([] {
            Credit c(preview::goals());
            Cheer lane(c, true);
            preview::Review review(c);
            review.held(lane);
            shows(c, {three, 0, none, {}});
        });
    }
    void J3_live() {
        row([] {
            Credit c(preview::goals());
            Cheer lane(c, true);
            c.enter();
            creditAt(c, lane, 1100, 1, 250);
            shows(c, {three, 2500000, two, {1100, 1100}});
        });
    }
    void J4_accepted_later() {
        row([] {
            Credit c(preview::goals());
            Cheer lane(c, true);
            preview::Review review(c);
            review.held(lane);
            c.r.now = {0, 2000};
            preview::capped(review, 2000, preview::firstTwo);
            const reviewed_credit::DecisionRequest request{review.q.account,
                                                           review.q.subject,
                                                           review.q.intent,
                                                           review.q.previous.value(),
                                                           "w1",
                                                           "d1",
                                                           "approved"};
            const auto reply = c.rules->decide_review(
                request, StartRig::lookup(request.account.principal_ref.front()), &review);
            QVERIFY(reply.status == reviewed_credit::DecisionStatus::applied);
            shows(c, {three, 2500000, two, {2000, 2000}});
        });
    }
    void J5_three_credits_and_restart() {
        row([] {
            Credit c(preview::goals());
            {
                Cheer lane(c, true);
                twoCredits(c, lane);
                shows(c, {three, 3500000, {2, 0, 500000, 1500000, 2000000}, {1100, 1100}});
                creditAt(c, lane, 1300, 3);
                shows(c, {three, 4500000, all, {1100, 1100, 1300}});
            }
            c.reopen();
            shows(c, {three, 4500000, all, {1100, 1100, 1300}});
        });
    }
    void J7_older_event() {
        row([] {
            Credit c(fileFor(80000, false, "5000", true), false);
            olderEvent(c, 1500 * point);
            shows(c, {{1000 * point, 2000 * point},
                      1500 * point,
                      {1, 0, 500 * point, 500 * point, 1000 * point},
                      {}});
        });
    }
    void J8_lost_member() {
        row([] {
            Credit c(preview::goals());
            Cheer lane(c, true);
            c.enter();
            creditAt(c, lane, 1100, 1, 250);
            sql::corrupt(c.r.db, {"DELETE FROM subathon_milestone_prefix_members WHERE ordinal=2"});
            QCOMPARE(c.r.count("subathon_milestone_prefix_members"), 1);
            refused(c);
        });
    }
    void J9_short_state() { damaged("document=substr(document,1,length(document)-1)"); }
    void J10_long_state() { damaged("document=zeroblob(43009)"); }
    void J11_other_format() { damaged("format_ref=CAST('other' AS BLOB)"); }
    void J12_other_timer() { damaged("main_remaining_ms=main_remaining_ms+1"); }
    // The document holds 1100 first as the observation and then as the end of the last clock step.
    // Only the observation becomes 1101.
    void J15_other_observation() {
        const QString at = "instr(document,X'000000000000044C')";
        damaged("document=CAST(substr(document,1," + at + "-1)||X'000000000000044D'||" +
                "substr(document," + at + "+8) AS BLOB)");
    }
    void J13_sixty_four_times() { oneByOne(preview::goals(64), {}); }
    void J14_longest_names() {
        const QString name(160, '"');
        auto file = QJsonDocument::fromJson(preview::goals(64)).object();
        auto track = file["milestones"].toObject();
        QJsonArray targets;
        for (const auto &value : track["targets"].toArray()) {
            auto target = value.toObject();
            target["name"] = name;
            targets.append(target);
        }
        track["targets"] = targets;
        file["milestones"] = track;
        file["revision"] = 3;
        oneByOne(QJsonDocument(file).toJson(), name);
    }
    void MR14_resent() {
        row([] {
            Credit c(preview::goals());
            Cheer lane(c, true);
            lane.ready();
            c.enter();
            (void)credited(c);
            const auto rows = [&] {
                std::vector<SqlRows> out;
                for (const auto *table :
                     {"app_head", "app_effects", "app_claims", "app_operations", "app_results",
                      "milestone_definition_versions", "milestone_definition_targets",
                      "milestone_definition_heads", "milestone_prefix_revisions",
                      "milestone_prefix_heads", "milestone_prefix_members", "milestone_groups"})
                    out.push_back(c.r.inspect(QString("SELECT * FROM subathon_") + table));
                return out;
            };
            const auto before = rows();
            QCOMPARE(lane.receive(1, 250), ci::IntakeStatus::exact_replay);
            QCOMPARE(c.r.inspect("SELECT i.phase,k.application,r.format_ref,length(r.document),"
                                 "(SELECT count(*) FROM subathon_app_claims) "
                                 "FROM subathon_rule_intake i JOIN subathon_contributions k "
                                 "USING(contribution_id) JOIN subathon_rule_chain_units u "
                                 "USING(receipt_id) JOIN subathon_app_results r "
                                 "USING(operation_scope,operation_ref)"),
                     (SqlRows{{4, 1, QByteArray("rule-chain.unit-result.v1"), 0, 1}}));
            QVERIFY(c.turn(Outcome::idle) && rows() == before);
        });
    }
};
QTEST_GUILESS_MAIN(ProgressTests)
#include "progress_tests.moc"
