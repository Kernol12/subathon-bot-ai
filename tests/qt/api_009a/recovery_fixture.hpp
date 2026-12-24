// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1622: the real intake on a store with many credited events, at the limits of the server program.
// Expected values come from the specification, rule-chain-state-v1 §3 to §6 with [66], [76], [81]
// and [83], and the examples of the pull request, never from the server's helpers.
#include "../rules_007/fakes.hpp"
#include "program/writer_profile.hpp"
#include "providers.hpp"

#include <QElapsedTimer>

namespace {
const rs::chain::ChainKey unfinishedKey{"I", "R"};
// Completed events. Before #1622 a restart read each of them with 12 statements beside 2 others, so
// `fits` was the last count within the 4,096 statements of one unit of database work.
constexpr int some = 300, fits = 341, many = fits + 1;

// `cheers` cheers, each with every row of its one credit of 5,000 ms, beside `others` passes
// without an effect. Time is fixed, so the timer holds exactly the sum.
void credits(Credit &c, int cheers, int others = 0) {
    const auto each = c.r.inspect(R"(SELECT count(*),count(DISTINCT i.receipt_id),
count(DISTINCT r.opaque_id),count(DISTINCT n.intake_ref),count(DISTINCT i.contribution_id),
count(DISTINCT a.subject_id),count(DISTINCT o.operation_ref),count(DISTINCT o.plan_ref),
count(DISTINCT o.after_token),count(DISTINCT u.root_ref)
FROM subathon_rule_intake i JOIN subathon_receipts r USING(receipt_id)
JOIN subathon_intake_entries n ON n.receipt_id=i.receipt_id AND n.contribution_id=i.contribution_id
JOIN subathon_contributions t ON t.contribution_id=i.contribution_id
 AND t.original_receipt_id=i.receipt_id
JOIN subathon_app_operations o ON o.receipt_id=i.receipt_id AND o.contribution_id=i.contribution_id
JOIN subathon_app_claims a ON a.operation_scope=o.operation_scope
 AND a.operation_ref=o.operation_ref AND a.subject_kind=0 AND a.subject_id=o.contribution_id
JOIN subathon_plan_requests q ON q.plan_ref=o.plan_ref AND q.revision=o.plan_revision
JOIN subathon_app_effects e ON e.operation_scope=o.operation_scope
 AND e.operation_ref=o.operation_ref AND e.plan_ref=q.plan_ref AND e.plan_revision=q.revision
 AND e.request_ordinal=q.ordinal
JOIN subathon_app_components p ON p.operation_scope=e.operation_scope
 AND p.operation_ref=e.operation_ref AND p.request_ordinal=e.request_ordinal
JOIN subathon_rule_chain_units u ON u.operation_scope=o.operation_scope
 AND u.operation_ref=o.operation_ref AND u.receipt_id=i.receipt_id
JOIN subathon_rule_chain_roots h ON h.root_ref=u.root_ref AND h.first_unit_ref=u.unit_ref
JOIN subathon_rule_chain_events v ON v.root_ref=u.root_ref AND v.event_ref=u.anchor_ref
 AND v.unit_ref=u.unit_ref AND v.receipt_id=i.receipt_id
JOIN subathon_rule_chain_captures k ON k.root_ref=v.root_ref AND k.capture_ref=v.capture_ref
JOIN subathon_rule_chain_configurations g ON g.configuration_ref=k.configuration_ref
WHERE i.phase=4 AND o.operation_kind=0 AND o.subject_kind=0 AND u.purpose=0 AND u.sequence=0
AND u.pass_format=0 AND v.ordinal=0 AND q.rule_ref=X'737562' AND q.target_ref=X'6D61696E'
AND e.requested_units=5000 AND p.component_kind=0 AND p.units=5000)");
    require(each == SqlRows{QList<QVariant>(10, cheers)},
            QString("%1 of %2 cheers have the rows of one credit")
                .arg(each.front().front().toInt())
                .arg(cheers));
    require(c.r.count("subathon_app_effects") == cheers &&
                c.r.count("subathon_app_operations") == cheers + others &&
                c.r.count("subathon_app_claims") == cheers + others &&
                c.r.count("subathon_rule_chain_units") == cheers + others &&
                !c.r.count("subathon_app_jobs") && !c.r.count("subathon_milestone_groups"),
            "no other pass, effect or job");
    require(c.r.inspect("SELECT (SELECT last_allocated FROM subathon_receipt_allocator)="
                        "(SELECT max(receipt_id) FROM subathon_receipts),"
                        "(SELECT last_allocated FROM subathon_contribution_allocator)="
                        "(SELECT max(contribution_id) FROM subathon_contributions),"
                        "(SELECT count(*) FROM pragma_foreign_key_check)") == SqlRows{{1, 1, 0}},
            "allocation and foreign keys");
    require(c.follows(80000 + 5000 * cheers), "head and checkpoint hold the sum");
}

// One server program with the real intake on a disposable store: a new one, or a copy of `store`.
struct Server {
    Providers p{true, false, Providers::BeforeStart{}};
    Credit &c = p.c;
    enum class Then { credit, interrupt, stop };

    explicit Server(const QString &store = {}) {
        stop();
        if (!store.isEmpty()) {
            c.r.db = c.r.dir.filePath("history");
            require(QFile::copy(store, c.r.db), "own copy of the stopped store");
        }
        launch();
        if (store.isEmpty())
            c.begin();
    }
    void launch() {
        require(c.r.launch(production_profile.writer).status == Status::ready, "program ready");
        p.opens = 0;
    }
    void stop() {
        if (p.intake)
            p.detach();
        c.rules.reset();
        c.r.stop();
    }
    // The first settled result of the intake in this process.
    IntakeResult enter() {
        p.policy.limits = production_chain_limits(*c.r.writer);
        p.attach();
        return p.drive();
    }
    IntakeResult restart() {
        stop();
        launch();
        return enter();
    }
    bool connectedOnce() {
        return QTest::qWaitFor([&] { return p.opens == 1; }, 5000) && p.afterActivation;
    }
    // Cheers of 250 bits with these message ids. The server then credits them, or it ends before
    // it: with an open first attempt each (interrupt), or directly after the last receipt (stop).
    std::vector<ci::IntakeStatus> deliver(int first, int last, Then then = Then::credit) {
        const auto binding = p.intake->status().lanes->twitch.value();
        const core::ReceiptArrival arrival{1000, "connection", binding.configuration,
                                           binding.modifier_context};
        std::vector<ci::IntakeStatus> out;
        for (int id = first; id <= last; ++id) {
            const auto text =
                R"({"metadata":{"message_id":"m-)" + std::to_string(id) +
                R"(","message_type":"notification","subscription_type":"channel.cheer",
"subscription_version":"1"},"payload":{"subscription":{"type":"channel.cheer","version":"1",
"condition":{"broadcaster_user_id":"1001"}},"event":{"broadcaster_user_id":"1001",
"user_id":"2001","user_name":"Viewer","is_anonymous":false,"bits":250}}})";
            p.intake->receive(
                binding.active,
                tw::to_item(std::get<es::Event>(es::normalize(text, {"1001"}, arrival))), arrival,
                [&, then](IntakeResult r) {
                    if (then == Then::interrupt)
                        attemptOnly(r.intake->result->attempt.value().receipt);
                    out.push_back(r.intake->result->status);
                });
        }
        if (then == Then::stop)
            p.detach();
        require(QTest::qWaitFor([&] { return int(out.size()) == last - first + 1; }, 60000),
                "every receipt is acknowledged");
        if (then != Then::stop)
            (void)p.drive();
        return out;
    }
    // The row that the host commits before a first pass. Queued before the intake's next turn, so
    // that turn already meets the open attempt of an interrupted server.
    void attemptOnly(core::ReceiptId id) {
        const auto root = "rule-intake:" + QByteArray::number(id.value);
        const auto receipt = QByteArray::fromHex(
            QByteArray::number(qulonglong(id.value), 16).rightJustified(16, '0'));
        require(c.r.writer->enqueue_work(
                    [=](SqliteWorkContext context) -> QVariant {
                        auto s = context.begin();
                        (void)s.execute(
                            {"INSERT INTO subathon_rule_chain_attempts(installation_ref,root_ref,"
                             "unit_ref,purpose,anchor_ref,receipt_id,normalized_occurrence_ref) "
                             "VALUES(X'49',?,X'5531',0,?,?,?)",
                             {root, root, receipt, root}});
                        s.commit();
                        return true;
                    },
                    [](auto) {}) == StorageError::none,
                "attempt admitted");
    }
};

QByteArray told(const IntakeResult &r, const Server &s) {
    static constexpr const char *states[]{"inert",     "waiting", "refused", "admitted",
                                          "committed", "held",    "unknown", "stopped"};
    static constexpr const char *reasons[]{
        "none", "missing_identity", "source_changed", "authority", "key", "limits", "storage"};
    return QString("intake %1, reason %2, held list %3, %4 connections")
        .arg(states[int(r.state)], reasons[int(r.reason)],
             r.review && r.review->held ? QString::number(r.review->held->size()) : "absent")
        .arg(int(s.p.opens))
        .toUtf8();
}

// One stopped store, credited by the real intake and kept at `some`, `fits` and `many` completed
// events.
struct History {
    QTemporaryDir dir;
    QString at(int cheers) const { return dir.filePath(QString::number(cheers)); }
    History() {
        Server s;
        const auto keep = [&](int first, int last) {
            if (first > 1)
                s.launch();
            (void)s.enter();
            for (; first <= last; first += 25) // Each batch settles within one completion wait.
                (void)s.deliver(first, std::min(first + 24, last));
            // Only the rows count here. Whether the intake also settles is what the cases ask.
            credits(s.c, last);
            s.stop();
            require(!QFile::exists(s.c.r.db + "-wal") && QFile::copy(s.c.r.db, at(last)),
                    "copy of a stopped store");
        };
        keep(1, some);
        keep(some + 1, fits);
        keep(many, many);
    }
};

// A host of the shipped parts beside the stopped intake, for decisions that no route offers yet.
// Its group owner is the server program's own.
struct Operator {
    rs::RootCapture root;
    rule_intake::Arrivals arrivals{"I", root, 1};
    SetupPorts clock;
    ServerFileResolution file;
    ServerFileRuleActions actions{file, clock};
    ProgramMilestones milestones;
    PermissionGraphRuleAuthority authority{"I", combined_permission_graph_trust()};
    rs::RuleChainHost host;
    explicit Operator(Credit &c)
        : root{c.file.rules, std::vector<std::string>(c.file.rules.data().rules.size(), "A")},
          clock(c), file(c.file),
          host(*c.r.writer, "I", {arrivals, actions, milestones, &authority}) {
        require(host.start() == rs::ChainRefusal::none, "operator host");
    }
    rs::ChainRefusal resume(std::optional<rs::chain::ChainKey> chain,
                            std::optional<core::ReceiptId> receipt, const std::string &unit) {
        const auto reason = chain ? rs::HoldReason::open_attempt : rs::HoldReason::first_unit;
        return host.resume({std::move(chain),
                            receipt,
                            reason,
                            {rs::Offer::resume},
                            unit,
                            {},
                            {},
                            rs::ChainRefusal::none},
                           {"g1", "A"});
    }
};

// Named events only, as in progress_tests.cpp. The shipped host writes every row.
struct Emits final : rs::ActionOwner {
    SetupPorts ports;
    ServerFileResolution file;
    ServerFileRuleActions actions{file, ports};
    explicit Emits(Credit &c) : ports(c), file(c.file) {}
    void begin_unit(const SqliteWorkSession &s) override { actions.begin_unit(s); }
    rs::UnitEffects unit_effects(const SqliteWorkSession &s) override {
        return actions.unit_effects(s);
    }
    core::RuleGate execution(const core::RuleBoundAction &, std::string_view) override {
        return core::RuleGate::permit;
    }
    core::RuleCapability capability(const core::RuleBoundAction &) override {
        return core::RuleCapability::supported;
    }
    bool checks_target() const override { return true; }
    bool valid_target(const core::RuleBoundAction &) override { return true; }
    core::RuleOwnerResult apply(const SqliteWorkSession &, const rs::ActionRequest &) override {
        throw std::logic_error("unexpected action");
    }
    std::vector<std::string> modifiers(const SqliteWorkSession &) override { return {}; }
    void dispatch(const std::string &) override { throw std::logic_error("unexpected job"); }
};
// The chain (I, R): its first pass has committed and named one event, whose pass has not run.
void unfinished(Credit &c) {
    const auto input = receipt(c, "R", "cheer");
    core::RuleDefinition first{}, second{};
    first.rule_ref = first.name = "S";
    second.rule_ref = second.name = "A";
    first.version_ref = second.version_ref = "v1";
    first.triggers = {{core::RuleTriggerKind::cheer, {}}};
    first.actions = {{"a", "v1", core::RuleNamedEvent{"a", {}}}};
    second.triggers = {{core::RuleTriggerKind::named_event, {}}};
    rules_007::FakeArrivals arrivals;
    arrivals.active.emplace(rs::RootCapture{
        core::validate_rule_configuration({"children", {2, 256}, {first, second}}), {"A", "A"}});
    arrivals.seeds.push_back({{input.id,
                               "R",
                               "event",
                               core::RuleTriggerKind::cheer,
                               {core::RuleCount{core::RuleCountField::bits, 100}}},
                              arrivals.active});
    rules_007::FakeAuthority authority;
    Emits actions(c);
    rs::RuleChainHost host(*c.r.writer, "I", {arrivals, actions, actions.ports, &authority});
    require(host.start() == rs::ChainRefusal::none && host.step().outcome == Outcome::committed,
            "first pass of the unfinished chain");
    const auto rows = host.rows(unfinishedKey);
    require(rows && rows->events.size() == 2 && rows->units.size() == 1 && !rows->terminal &&
                host.load(unfinishedKey) == rs::ChainRefusal::none,
            "a readable chain with one outstanding event");
}
// Everything stored for the chain (I, R) that a pass or a decision could change.
std::vector<SqlRows> unfinishedRows(Credit &c) {
    std::vector<SqlRows> out;
    for (const auto *table : {"events", "attempts", "units", "closures", "ends"})
        out.push_back(c.r.inspect(QString("SELECT * FROM subathon_rule_chain_%1 WHERE "
                                          "root_ref=X'52' ORDER BY 1,2,3")
                                      .arg(table)));
    return out;
}
// The first unit of this chain in a stopped store then names a receipt that has no row. No foreign
// key prevents it. The receipts of the event and of the operation stay valid.
void loseReceipt(Server &s, const QByteArray &root) {
    seed::commit(s.c.r.db, [&](auto &db) {
        const QByteArray unused("\x7f\0\0\0\0\0\0\1", 8);
        (void)db.execute({"UPDATE subathon_rule_chain_units SET receipt_id=? WHERE root_ref=? AND "
                          "sequence=0",
                          {unused, root}});
        require(db.execute({"SELECT changes(),(SELECT count(*) FROM subathon_receipts WHERE "
                            "receipt_id=?)",
                            {unused}}) == SqlRows{{1, 0}},
                "one unit names a missing receipt");
    });
}
// The answer of the server program's group owner, in key order.
std::vector<std::string> uncertified(Credit &c) {
    std::optional<std::vector<std::string>> out;
    c.work([&](auto &s) { out = ProgramMilestones{}.uncertified_roots(s, "I"); });
    require(out.has_value(), "the program's group owner answers");
    std::ranges::sort(*out);
    return *out;
}
} // namespace
