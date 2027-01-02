// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007 scenario fixture: a disposable real SQLite store at the shipped v23 base,
// advanced to fixture vN (v25 on the rates copy, K19) by the test body through RULES-007's own
// entry. Restart closes the host and the writer and reopens both on the same file.
#include "../storage_021/fake_ops02_update_hold.hpp"
#include "../storage_021/owner_checks.hpp"
#include "../support/restart_store_copy.hpp"
#include "fakes.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <subathon/server/receipt_intake.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <subathon/server/testing/rule_chain_state_access.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

#include "sqlite_clock_checkpoint.hpp"

namespace rules_007 {
using subathon::server::rule_chain_state::testing::Corruption;

// The stopped v23 base, built once per process from a blank file by the shipped W1 v22 advance
// and the private v23 rebuild, as storage_036's advance_v22/advance_v23 do. Scenarios copy it.
// 1026.7: at exactly v22 it also stages W1's initial clock checkpoint and application head
// through the shipped owner (stage_clock_checkpoint_initial, as storage_035's E12 store), so
// every rule-chain unit operation can advance the head (route (a), 1026.3 Q2). The rebuild
// keeps them; each unit stage then appends one clock evidence row. build_v23_base builds one such
// base with `head` as W1's head; its token must be "A", which s3::seed_root echoes.
// #738: on the releases of format 2 the base is release 1, with the same W1 and no rebuild.
inline void build_v23_base(const storage_003_fixture::DisposableFile &file,
                           const ApplicationStateSnapshot &head) {
    namespace s3 = storage_003_fixture;
    {
#ifdef SUBATHON_RULES_007_RELEASES
        make_donor(file.path(), head);
        domain::write_first(file.path());
#else
        file.create_blank();
        {
            const auto witness =
                s3::candidate(file, {0, sqlite_detail::ClockPredecessor::blank, {}, {}});
            SqliteWriter writer;
            require(writer.open(file.path(), s3::profile(s3::blank_advance)) == StorageError::none,
                    "Open the blank base");
            s3::expect_guarded_v22_advance(writer, s3::compiled_successor(), witness);
            s3::shutdown_writer(writer);
        }
#endif
        {
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open v22 for the clock checkpoint");
            std::optional<std::variant<SqliteBundleInitialDisposition, WorkError>> staged;
            s3::expect_commit(writer.run_idle_owner_work([&staged, &head](auto context) {
                const auto session = context.begin();
                staged = sqlite_detail::stage_clock_checkpoint_initial(
                    session,
                    {{RetainedKind::configuration, head.configuration_ref}, "configuration", {}},
                    head, {"I", "T", "L", {"S", "J"}, 1000, 0, s3::slot_document, s3::seed_root});
                session.commit();
                return 1;
            }));
            require(staged && std::get_if<SqliteBundleInitialDisposition>(&*staged) &&
                        std::get<SqliteBundleInitialDisposition>(*staged) ==
                            SqliteBundleInitialDisposition::inserted,
                    "W1 stages the clock checkpoint and head at v22");
            s3::shutdown_writer(writer);
        }
#ifndef SUBATHON_RULES_007_RELEASES
        auto inspected = sqlite_detail::inspect_v22_pre_open(file.path(), s3::setup_profile);
        require(std::holds_alternative<sqlite_detail::V22PreOpenWitness>(inspected),
                "Authentic v22 base");
        SqliteWriter writer;
        require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open v22");
        s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                               return sqlite_detail::enqueue_v23_rebuild(
                                   std::get<sqlite_detail::V22PreOpenWitness>(inspected),
                                   sqlite_detail::testing::FakeOps02UpdateHoldIssuer::issue(),
                                   sqlite_detail::V23RebuildAccess::acquire(writer), {}, {},
                                   std::move(done));
                           }),
                           23, 1);
        s3::shutdown_writer(writer);
#endif
        {
            SqliteWriter check;
            require(check.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open v23 to check the clock checkpoint");
            qint64 checkpoints = 0, heads = 0;
            s3::expect_commit(check.run_idle_owner_work([&](auto context) {
                const auto session = context.begin();
                checkpoints =
                    session.execute({"SELECT count(*) FROM main.subathon_clock_checkpoint", {}})
                        .at(0)
                        .at(0)
                        .toLongLong();
                heads = session.execute({"SELECT count(*) FROM main.subathon_app_head", {}})
                            .at(0)
                            .at(0)
                            .toLongLong();
                session.commit();
                return 1;
            }));
            require(checkpoints == 1 && heads == 1,
                    "The v23 base keeps the clock checkpoint and head");
            s3::shutdown_writer(check);
        }
    }
}
inline const QString &v23_base() {
    static const storage_003_fixture::DisposableFile file;
    static const bool built = [] {
        using namespace subathon::core;
        build_v23_base(file, {"A",
                              {"E", "active"},
                              "W",
                              {TimerLifecycle::Active, CountdownPhase::Main, 10000, 0, false},
                              0,
                              {}});
        return true;
    }();
    static_cast<void>(built);
    static const QString path = file.path();
    return path;
}
// #1121 rows B1-B4: the same base with head H of the #1121 examples table (configuration W,
// which is the server file's R in those rows; main 3600000; the score balance of track-a).
inline const QString &v23_credit_base() {
    static const storage_003_fixture::DisposableFile file;
    static const bool built = [] {
        using namespace subathon::core;
        build_v23_base(file, {"A",
                              {"E", "active"},
                              "W",
                              {TimerLifecycle::Active, CountdownPhase::Main, 3600000, 0, false},
                              0,
                              {{ApplicationBalanceKind::score, "track-a", 0}}});
        return true;
    }();
    static_cast<void>(built);
    static const QString path = file.path();
    return path;
}
// A literal of a row that runs on both lists: on the releases of format 2, and on the old list.
template <class T> constexpr T per_list(T domain, T old) {
#ifdef SUBATHON_RULES_007_RELEASES
    return static_cast<void>(old), domain;
#else
    return static_cast<void>(domain), old;
#endif
}
namespace faults = subathon::server::testing;
using Kind = core::RuleTriggerKind;
using Actions = std::vector<core::RuleActionDefinition>;

inline const char *name(ChainRefusal r) {
    static const char *names[] = {"none",           "not_implemented",     "conflict",
                                  "resource_limit", "history_unavailable", "capacity_hold",
                                  "unavailable",    "unsupported_version", "invalid_manifest",
                                  "not_offered"};
    return names[int(r)];
}
// Every scenario's first RULES-007 call; in the tests stage it stops at not_implemented.
#define CHAIN_OK(expr)                                                                             \
    do {                                                                                           \
        const auto chain_result_ = (expr);                                                         \
        QVERIFY2(chain_result_ == ChainRefusal::none,                                              \
                 qPrintable(QString("first stop: %1").arg(::rules_007::name(chain_result_))));     \
    } while (false)

inline core::RuleActionDefinition spawn(std::string id, std::string event) {
    return {std::move(id), "v1", core::RuleNamedEvent{std::move(event), {}}};
}
inline core::RuleActionDefinition add(std::string id, std::int64_t ms) {
    return {std::move(id), "v1",
            core::RuleDeltaAction{core::RuleDeltaUnit::milliseconds, "main",
                                  core::RuleFixedDelta{std::to_string(ms)}}};
}
inline core::RuleActionDefinition activate(std::string id, std::string modifier) {
    return {std::move(id), "v1",
            core::RuleActivateModifier{std::move(modifier),
                                       core::ModifierTriggerTiming::subsequent_only}};
}
inline core::RuleActionDefinition chat(std::string id) {
    return {std::move(id), "v1",
            core::RuleChatAction{"route", core::RuleChatSender::bot, "tpl", {}}};
}
// An empty `on` is unconditional; otherwise named_event or milestone_completion match it.
inline core::RuleDefinition rule(std::string ref, Kind kind, std::string on, Actions actions) {
    core::RuleCondition condition;
    if (!on.empty())
        condition.push_back(
            core::RulePredicate{core::RuleComparison<core::RuleText, core::RuleEquality>{
                {kind == Kind::named_event ? core::RuleTextField::event_name
                                           : core::RuleTextField::milestone_ref,
                 std::move(on)},
                core::RuleEquality::equal}});
    return {ref,
            "v1",
            ref,
            {},
            true,
            0,
            {},
            {},
            {},
            {{kind, std::move(condition)}},
            std::move(actions)};
}
// One configuration_ref per configuration built, so no ref ever holds two contents
// (§3 _configurations, #944 r5 X9).
inline RootCapture configure(core::RuleGenerationLimits limits,
                             std::vector<core::RuleDefinition> rules,
                             std::string author = "author") {
    static int built = 0;
    const auto count = rules.size();
    const auto ref = "cfg-" + std::to_string(++built);
    return {core::validate_rule_configuration({ref, limits, std::move(rules)}),
            std::vector<std::string>(count, std::move(author))};
}

class Scenario {
  public:
    FakeSuccessorCatalog successor;
    FakeArrivals arrivals;
    FakeActions actions;
    FakeMilestones milestones;
    FakeAuthority authority;
    // The authority port the host is made with ([69]); a row may set it to nullptr (no port).
    AuthorityPort *authority_port = &authority;
    // The action owner the host is made with; #1121's rows B1-B4 set the production owner.
    ActionOwner *action_port = &actions;
    ChainStoreLimits limits;
    std::unique_ptr<SqliteWriter> writer;
    std::unique_ptr<RuleChainHost> host;

    explicit Scenario(ChainStoreLimits l = {}, const QString &base = v23_base()) : limits(l) {
        require(dir_.isValid(), "Disposable store directory");
        require(QFile::copy(base, path()), "Copy the stopped v23 base");
        open();
        // Receipts need retained documents (FKs, sqlite_receipts.cpp:41-44). RCF1 and a
        // receipt-bound MCA1 do not exist before #944, so arrivals reference one opaque,
        // not-recorded pair under refs no configuration uses; FakeArrivals resolves
        // the configuration and supplies the root's modifier context (gate #944).
        normal(qt_test_support::run_work(
            *writer,
            [](SqliteWorkContext ctx) {
                const auto session = ctx.begin();
                SqliteRetainedContextStore retained(session);
                require(retained.retain({{RetainedKind::configuration, arrival_configuration},
                                         "configuration",
                                         {}}) == RetainDisposition::inserted &&
                            retained.retain({{RetainedKind::arrival_context, "ctx"},
                                             "arrival",
                                             ConfigurationReference{arrival_configuration}}) ==
                                RetainDisposition::inserted,
                        "Retained arrival documents");
                session.commit();
                return QVariant(1);
            },
            10000));
        // 776.64 seed rows: the origin's receipt through its owner, then its FK parents and the
        // origin operation in one session (fakes.hpp, seed).
        normal(qt_test_support::run_work(
            *writer,
            [](SqliteWorkContext ctx) {
                SqliteReceiptRepository repository(ctx);
                (void)ReceiptIntake(repository)
                    .ingest(receipt(seed::receipt_root, seed::receipt_provider));
                return QVariant(1);
            },
            10000));
        normal(qt_test_support::run_work(
            *writer,
            [](SqliteWorkContext ctx) {
                const auto session = ctx.begin();
                seed::origin(session);
                session.commit();
                return QVariant(1);
            },
            10000));
#ifdef SUBATHON_RULES_007_RELEASES
        expect_before_steps(path(), base);
#endif
    }
    QString path() const { return path_; }
    chain::ChainKey key(const std::string &root) const { return {"I", root}; }

    // §3.4 then §6: every example starts at vN.
    ChainRefusal vn() {
        make();
        successor.asked.clear();
        successor.reopened = 0;
#ifdef SUBATHON_RULES_007_RELEASES
        // The host knows no step of this list, so the real port runs without it. Every row that
        // the case wrote before the advance stays, and the owner has reopened its writer.
        const auto before = domain::contents(path());
        const auto advanced = successor.advance(*writer, {});
        require(successor.applied == 2 && successor.reopened == 1, "Two steps and one reopen");
        expect_advanced(path(), before);
#else
        const auto advanced = host->advance(successor);
        require(successor.asked.size() == 1 && successor.reopened == 1 &&
                    migration_content_sha256(successor.asked.front()).toHex() ==
                        "23025f12ccc2e148a47949a1e8e76710aabf5d4900f721d56450b7d5c8b2bbf6",
                "The host delegates once, with exactly fixture vN, and the owner reopens once");
#endif
        return advanced == ChainRefusal::none ? host->start() : advanced;
    }
    // #738, on the releases of format 2 alone: right before the step, after the arrival of "R", the
    // v23 store of this head, receipt 2 with its attempt, the allocator at 2, and nothing else. The
    // same without that store: both receipts and attempts as literals, and the fixed digest of the
    // start once the second of each is taken away in memory. A row in any other table changes it.
    void expect_arrival() const {
#ifdef SUBATHON_RULES_007_RELEASES
        // The type and the bytes; I is the ID of receipt `id`.
        const auto row = [](const QByteArray &cells, char id = 2) {
            frozen_v38::Row out;
            for (const auto &c : cells.split(' '))
                out.push_back(c == "I" ? frozen_v38::Cell{'b', QByteArray(7, '\0') + id}
                                       : frozen_v38::Cell{c.at(0), c.sliced(1)});
            return out;
        };
        const auto actual = domain::contents(path());
        const auto expect = [&actual](const char *table, const frozen_v38::Rows &rows) {
            const auto wrong =
                frozen_v38::compare_rows(QString(table) + " row ", actual.at(table), rows);
            require(wrong.isEmpty() && actual.at(table) == rows, wrong.join(", "));
        };
        expect("subathon_receipts",
               {row("i1 I bseed baccount bevent bid-seed-origin bcheer i1 n n n n n n n n n i1000 "
                    "bconnection barrival-cfg bctx",
                    1),
                row("i2 I btwitch baccount bevent bid-R bcheer i1 n n n n n n n n n i1000 "
                    "bconnection barrival-cfg bctx")});
        expect(
            "subathon_receipt_attempts",
            {row("i1 I i1 bcheer i1 n n n n n n n n n i1000 bconnection barrival-cfg bctx i0", 1),
             row("i2 I i1 bcheer i1 n n n n n n n n n i1000 bconnection barrival-cfg bctx i0")});
        expect("subathon_receipt_allocator", {row("i1 i1 I")});
        auto start = actual;
        start.at("subathon_receipts").pop_back();
        start.at("subathon_receipt_attempts").pop_back();
        start.at("subathon_receipt_allocator") = {row("i1 i1 I", 1)};
        domain::expect_digest(path(), start, donors().at(v23_base()).digest);
        auto expected = donors().at(v23_base()).tables;
        expected.at("subathon_receipts")
            .push_back(row("i2 I btwitch baccount bevent bid-R bcheer i1 n n n n n n n n n i1000 "
                           "bconnection barrival-cfg bctx"));
        expected.at("subathon_receipt_attempts")
            .push_back(row("i2 I i1 bcheer i1 n n n n n n n n n i1000 bconnection barrival-cfg "
                           "bctx i0"));
        expected.at("subathon_receipt_allocator") = {row("i1 i1 I")};
        QStringList wrong;
        for (const auto &[table, rows] : actual) // those of the release alone are empty
            wrong += frozen_v38::compare_rows(QString(table) + " row ", rows, expected[table]);
        require(wrong.isEmpty() && actual == expected,
                "The arrival adds its receipt and attempt alone: " + wrong.join(", "));
#endif
    }
    ChainRefusal restart(std::optional<ChainStoreLimits> l = {}) {
        host.reset();
        writer.reset();
        if (l)
            limits = *l;
        open();
        make();
        return host->start();
    }
    // A restart after an uncertain outcome: restart() on a complete copy of the stopped
    // store (restart_store_copy.hpp).
    ChainRefusal crash_restart(std::optional<ChainStoreLimits> l = {}) {
        host.reset();
        writer.reset();
        path_ = restart_store::copy(path_);
        return restart(l);
    }
    // Close, then copy the store file (OPS-02 backup and restore, C20).
    void copy_store(const QString &from, const QString &to) {
        host.reset();
        writer.reset();
        QFile::remove(to);
        require(QFile::copy(from, to), "Store file copied");
        open();
    }

    core::ReceiptId arrive(const std::string &root, const RootCapture &capture,
                           bool resolves = true, const std::string &provider = "twitch") {
        const auto input = receipt(root, provider);
        core::ReceiptId id{0};
        normal(qt_test_support::run_work(
            *writer,
            [&](SqliteWorkContext ctx) {
                SqliteReceiptRepository repository(ctx);
                id = ReceiptIntake(repository).ingest(input).receipt_id;
                return QVariant(1);
            },
            10000));
        arrivals.seeds.push_back({{id,
                                   root,
                                   "normalized-" + root.substr(0, 64),
                                   Kind::cheer,
                                   {core::RuleCount{core::RuleCountField::bits, 100}}},
                                  resolves ? std::optional{capture} : std::nullopt});
        arrivals.active.emplace(capture);
        return id;
    }
    static core::ReceiptInput receipt(const std::string &root, const std::string &provider) {
        return {{{provider, "account"}, "event", "id-" + root.substr(0, 64)},
                {"cheer", 1, {}, {}, {}, {}, {}, {}},
                {1000, "connection", arrival_configuration, "ctx"}};
    }
    Turn step() { return host->step(); }
    std::vector<Turn> run() {
        std::vector<Turn> turns;
        for (int i = 0; i < 4096; ++i) {
            auto turn = host->step();
            if (turn.outcome == TurnOutcome::idle || turn.outcome == TurnOutcome::stopped)
                return turns;
            turns.push_back(std::move(turn));
        }
        require(false, "Turns drain within 4096 steps");
        return turns;
    }
    ChainRows rows(const std::string &root) const {
        auto found = host->rows(key(root));
        require(found.has_value(), "Chain rows are readable");
        return *found;
    }
    // [73] (1026.13 Q1026-N): review(), notices() and audits() say unavailable with nullopt.
    // These unwrap a reader a row needs available, behind an explicit has_value() check: an
    // unavailable reader fails the row instead of reading as an empty list.
    template <class T>
    static std::vector<T> available(std::optional<std::vector<T>> read, const char *reader) {
        require(read.has_value(), std::string(reader) + " is available");
        return std::move(*read);
    }
    std::vector<HeldItem> review() const { return available(host->review(), "review()"); }
    std::vector<Notice> notices() const { return available(host->notices(), "notices()"); }
    std::vector<Audit> audits() const { return available(host->audits(), "audits()"); }
    std::string event(const std::string &root, std::size_t ordinal) const {
        return rows(root).events.at(ordinal).event.binding.event;
    }
    std::int64_t credit(const std::string &event) {
        return scalar("SELECT COALESCE(SUM(ms),0) FROM rules007_effects WHERE event=?",
                      {QByteArray::fromStdString(event)});
    }
    qint64 scalar(const QString &sql, const QList<QVariant> &bindings = {}) {
        qint64 value = 0;
        normal(qt_test_support::run_work(
            *writer,
            [&](SqliteWorkContext ctx) {
                const auto session = ctx.begin();
                const auto rows = session.execute({sql, bindings});
                value = rows.isEmpty() ? 0 : rows.at(0).at(0).toLongLong();
                session.commit();
                return QVariant(1);
            },
            10000));
        return value;
    }
    void group(const std::string &occurrence, GroupState state) {
        (void)scalar("UPDATE rules007_groups SET state=? WHERE occurrence=? RETURNING 1",
                     {int(state), QByteArray::fromStdString(occurrence)});
    }
    void expire(const std::string &modifier) {
        (void)scalar("UPDATE rules007_modifiers SET active=0 WHERE name=? RETURNING 1",
                     {QByteArray::fromStdString(modifier)});
    }
    // The next unit's COMMIT lands and its acknowledgement is lost (seam arm_unit_fault).
    [[nodiscard]] ChainRefusal lose_unit_commit_ack() {
        return unit_fault(faults::WorkControlFault::lose_next_commit_ack);
    }
    // The next operator decision's first COMMIT that writes its closure, cancellation unit or
    // attempt, or applied _cancellations row lands and its ack is lost; audit-only skipped.
    [[nodiscard]] ChainRefusal lose_decision_commit_ack() {
        return subathon::server::rule_chain_state::testing::ChainStoreAccess::arm_decision_fault(
            *host, faults::WorkControlFault::lose_next_commit_ack);
    }
    // The next unit fails inside its transaction and its rollback ack is lost: the
    // attempt row stays open with no unit and no closure, as after a crash.
    [[nodiscard]] ChainRefusal crash_next_unit() {
        const auto failed = fail_next_unit();
        return failed == ChainRefusal::none
                   ? unit_fault(faults::WorkControlFault::lose_next_rollback_ack)
                   : failed;
    }
    // The next §5 unit transaction hits a real SQL failure: the writer reports rolled_back.
    [[nodiscard]] ChainRefusal fail_next_unit() {
        return subathon::server::rule_chain_state::testing::ChainStoreAccess::fail_next_unit(*host);
    }
    ChainRefusal corrupt(const std::string &root, const std::string &anchor, Corruption c) {
        return subathon::server::rule_chain_state::testing::ChainStoreAccess::apply(
            *writer, key(root), anchor, c);
    }
    ChainRefusal reset(std::vector<std::string> milestones_, const std::string &ref,
                       bool replay = false) {
        for (const auto &m : milestones_)
            (void)scalar(
                "UPDATE rules007_groups SET state=? WHERE occurrence IN (SELECT "
                "occurrence_ref FROM main.subathon_milestone_groups WHERE milestone_ref=?) "
                "AND state<>? RETURNING 1",
                {int(GroupState::reset), QByteArray::fromStdString(m), int(GroupState::released)});
        return FakeResetOwner::reset(
            *host, {std::move(milestones_), ref, {"reset-" + ref, "operator"}, replay});
    }

  private:
    QTemporaryDir dir_;
    QString path_{dir_.filePath("store.sqlite")};
    void open() {
        writer = std::make_unique<SqliteWriter>();
        reopen();
    }
    // Opens the existing writer object on the store; the host keeps its reference.
    void reopen() {
        StorageLimits budget;
        budget.statements_per_batch = 16384;
        budget.statement_utf8_bytes = 4 * 1024 * 1024;
        budget.bound_value_bytes = 32 * 1024 * 1024; // As the shipped full-catalog fixtures.
        budget.result_rows = 65536;
        budget.result_value_bytes = 32 * 1024 * 1024;
        require(writer->open(path(), budget) == StorageError::none, "Writer opens the store");
    }
    void make() {
        successor.reopen = [this] { reopen(); };
        host = std::make_unique<RuleChainHost>(
            *writer, "I", HostPorts{arrivals, *action_port, milestones, authority_port}, limits);
    }
    ChainRefusal unit_fault(faults::WorkControlFault f) {
        return subathon::server::rule_chain_state::testing::ChainStoreAccess::arm_unit_fault(*host,
                                                                                             f);
    }
    static void normal(const SqliteWorkResult &r) {
        require(r.transaction == TransactionOutcome::committed && r.error == WorkError::none,
                "Fixture work commits");
    }
};

// C776-1: a cancellation unit carries the anchor's own internal receipt and an
// operation, has a fresh attempt, and is linked from _cancellations as applied.
inline void expect_cancellation_unit(const ChainRows &r, const std::string &event,
                                     std::size_t selected_rule) {
    const auto ev = std::ranges::find_if(
        r.events, [&](const auto &e) { return e.event.binding.event == event; });
    const auto c = std::ranges::find_if(r.cancellations, [&](const auto &x) {
        return x.event == event && x.kind == CancellationKind::applied;
    });
    require(ev != r.events.end() && c != r.cancellations.end() && c->unit,
            "_cancellations applied row");
    const auto u = std::ranges::find_if(r.units, [&](const auto &x) { return x.unit == *c->unit; });
    require(u != r.units.end() && u->anchor == event &&
                u->purpose == chain::UnitPurpose::event_pass && u->receipt == ev->receipt &&
                !u->operation_ref.empty(),
            "Cancellation unit: anchor receipt and operation");
    require(std::ranges::any_of(r.attempts, [&](const auto &a) { return a.unit == u->unit; }),
            "Fresh attempt for the cancellation unit");
    // The child's capture selects exactly `selected_rule`, which has actions, so its report
    // must stop at position 0 with handler_refusal "reset_cancelled" (V776T-3).
    require(u->pass && u->pass->rules.size() == 1, "Cancellation pass reports the selected rule");
    const auto &report = u->pass->rules.at(0);
    const auto &stop = report.stop;
    require(report.captured_index == selected_rule && report.accepted.empty() && stop &&
                stop->position == 0 && stop->refusal == core::RuleActionRefusal::handler_refusal &&
                stop->detail && stop->detail->opaque_reason == "reset_cancelled",
            "Cancellation pass stops the selected rule with reset_cancelled");
}
inline std::size_t count(const auto &range, auto p) {
    return std::size_t(std::ranges::count_if(range, p));
}
} // namespace rules_007
