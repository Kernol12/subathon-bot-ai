// SPDX-License-Identifier: GPL-3.0-or-later
// #1465. Real writer, independent PG §3 framing and the #1305 synthetic file.
#include "../config_1305/fixture.hpp"
#include "../support/fresh_head_fixture.hpp"
#include "../support/session_installation_epoch_fixture.hpp"
#include "../support/sqlite_permission_graph_fixture.hpp"
#include "../support/sqlite_rate_override_writer_fixture.hpp"
#include "combined_permissions_internal.hpp"
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/rule_action_authority.hpp>

namespace {
using namespace permission_graph_fixture;
namespace epoch = installation_epoch_fixture;
namespace rate = rate_fixture;
using Old = PreviousCatalog;
using Graph = SqlitePermissionGraphUnit;
using Session = const SqliteWorkSession &;
using Entries = std::vector<PermissionPolicyEntry>;
using Mode = PermissionQuantityMode;
using Result = PermissionOutcome;
using Refusal = TimerRefusal;
using Timer = TimerPermission;
const auto active = epoch::lookup(epoch::record());
const auto staged = PermissionGraphWrite::staged;
const auto removeOp = "credentials.remove.v1", resetOp = "credentials.recovery-reset.v1";
const auto adjustOp = "timer.adjust";
const std::string lowest = "-9223372036854775808", highest = "9223372036854775807";

// PG §§1,6, RO:33–41, TL/MP G1 and rule_action_authority.hpp:21–42.
PermissionGraphTrust catalog(std::optional<Old> old = {}) {
    auto t = trust();
    auto add = [&](std::string op, std::vector<std::string> resources,
                   std::vector<PermissionQuantityDefinition> quantities = {}) {
        t.catalog.operations.push_back(
            {op, PermissionOperationClass::ordinary, resources, quantities, {}});
    };
    if (old == Old::reference)
        return t;
    if (old != Old::credentials)
        add(rate::operation, {"pair"});
    if (old != Old::rates)
        for (auto op : {removeOp, resetOp})
            add(op, {"provider", "connector"});
    if (old) {
        t.catalog.revision =
            *old == Old::rates ? "permission-rates-v1" : "permission-credentials-v1";
        return t;
    }
    t.catalog.revision = "permission-combined-v1";
    for (auto op : {"timer.state.read", "timer.start", "timer.manual_pause"})
        add(op, {"timer"});
    add("milestone.progress.read", {"track"});
    using Kind = PermissionNumberKind;
    for (std::string unit : {"milliseconds", "micro_points", "whole_count"})
        add("rule.delta." + unit, {"target"},
            {{"amount", unit, unit == "whole_count" ? Kind::integer : Kind::rational, {}, {}, 13}});
    add("rule.modifier.activate", {"definition"});
    add("rule.modifier.extend", {"modifier"},
        {{"duration", "milliseconds", Kind::integer, PermissionRational{"1", "1"},
          PermissionRational{"9223372036854775807", "1"}, 15}});
    add("rule.modifier.terminate", {"modifier"});
    add("rule.chat", {"route", "sender"});
    add("rule.announcement", {"presentation"});
    add("rule.animation", {"animation"});
    add("rule.timer", {"timer", "command"});
    add("rule.emit", {"name"});
    add("rule.connector", {"connection", "operation"});
    return t;
}
const auto combinedV1 = catalog();
// #1588: v2 keeps v1 as it is and appends the signed correction of one timer in whole ms.
const auto combined = [] {
    auto t = combinedV1;
    t.catalog.revision = "permission-combined-v2";
    t.catalog.operations.push_back(
        {adjustOp,
         PermissionOperationClass::ordinary,
         {"timer"},
         {{"adjustment", "ms", PermissionNumberKind::integer, PermissionRational{lowest, "1"},
           PermissionRational{highest, "1"}, 13}},
         {}});
    return t;
}();
PermissionResourceConstraint only(std::string slot, std::string ref) {
    return {slot, PermissionResourceMode::allowed_set, {ref}};
}
PermissionPolicyEntry allow(std::string op, std::vector<PermissionResourceConstraint> resources) {
    return {PermissionOrigin::individual, op, {}, op, PermissionEffect::allow, "1", resources, {}};
}
PermissionEditableState policy(const Entries &entries) {
    return {PermissionFactsState::complete, {}, {{"A", {}, entries}, {"B", {}, {}}}};
}
Entries oldRows(Old old) {
    if (old == Old::rates)
        return {rate::grant()};
    if (old == Old::reference)
        return {allow("timer.snapshot.read", {only("timer", "main")})};
    const std::vector resources{only("provider", "\1"), only("connector", "C")};
    return {allow(removeOp, resources), allow(resetOp, resources)};
}
PermissionPolicyEntry delta(std::string unit, std::string target) {
    auto e = allow("rule.delta." + unit, {only("target", target)});
    e.quantities = {{"amount", unit, Mode::any, {}, {}}};
    return e;
}
PermissionPolicyEntry correction(std::string timer) {
    auto e = allow(adjustOp, {only("timer", timer)});
    e.quantities = {{"adjustment", "ms", Mode::any, {}, {}}};
    return e;
}
// The owner's rights: six USE entries of v1, the correction of #1588 behind them, two GRANT.
struct Grants {
    std::string timer = "main", track = "track";
    Entries grant{delta("milliseconds", timer), delta("micro_points", track)};
    Entries six{allow("timer.state.read", {only("timer", timer)}),
                allow("timer.start", {only("timer", timer)}),
                allow("timer.manual_pause", {only("timer", timer)}),
                allow("milestone.progress.read", {only("track", track)}),
                grant[0],
                grant[1]};
    Entries use{six[0], six[1], six[2], six[3], six[4], six[5], correction(timer)};
};
void exact(const PermissionGraphRead<StoredPermissionGraph> &read, const PermissionGraphTrust &t,
           uint64_t revision, const Entries &use, const Entries &grant) {
    auto g = std::get_if<StoredPermissionGraph>(&read);
    require(g && g->installation == "I" && g->revision == revision && g->owner.account == "A" &&
                g->owner.state == PermissionOwnerState::present &&
                encoded(g->catalog) == encoded(t.catalog) &&
                encoded(g->use) == encoded(policy(use)) &&
                encoded(g->grant) == encoded(policy(grant)) &&
                g->current_installation.revision_ref == "J" &&
                g->current_accounts.at(0).revision_ref == "K",
            "Exact graph, owner, revisions and both policies");
}
const QStringList tables =
    epoch::identity_tables + QStringList{"subathon_permission_head", "subathon_permission_roles",
                                         "subathon_permission_accounts",
                                         "subathon_identity_enrollment_control",
                                         "subathon_identity_security_audit"};
struct Store {
    QTemporaryDir dir;
    epoch::Clock clock;
    Store() {
        require(dir.isValid(), "Disposable database");
        SqliteWriter writer;
        open(writer);
        fresh_head_fixture::store(writer);
        work([](Session s) {
            epoch::seed_identity(s, "AB");
            (void)s.execute({"INSERT INTO main.subathon_identity_enrollment_control "
                             "VALUES(X'49',X'52',1,NULL,NULL,NULL)",
                             {}});
            (void)s.execute({"INSERT INTO main.subathon_identity_security_audit "
                             "VALUES(X'49',1,'initial_owner_enrolled',X'45',NULL,X'41',NULL,1000)",
                             {}});
        });
    }
    void open(SqliteWriter &writer) {
        constexpr StorageLimits limits{64, 4096, 65536, 1048576, 8192, 16777216};
        require(writer.open(dir.filePath("I"), limits) == StorageError::none, "Open writer");
    }
    // Every call reopens after the previous writer's destruction.
    void work(const std::function<void(Session)> &body) {
        SqliteWriter writer;
        open(writer);
        (void)run(writer, [&](auto c) -> QVariant {
            auto s = c.begin();
            Cleanup clean{s};
            body(s);
            s.commit();
            return 1;
        });
    }
    void seed(const PermissionGraphTrust &t, Entries rows = {}) {
        auto p = policy(rows);
        work([&](Session s) { require(Graph(s, "I", t).bootstrap("A", p, p) == staged, "Seed"); });
    }
    ResolvedAccountSession actor(Session s, char account = 'A') {
        const auto row = epoch::record(account);
        SqliteAccountSessionUnit accounts(s, {});
        auto r = resolve_current_account_session(epoch::lookup(row), false, accounts, clock);
        epoch::exact_session(r, row);
        return std::get<ResolvedAccountSession>(r);
    }
    void provisioned(const Grants &g, const std::string &ref,
                     const PermissionGraphTrust &t = combined) {
        seed(trust());
        work([&](Session s) {
            (void)actor(s);
            Graph graph(s, "I", t);
            require(graph.synchronize_catalog(1) == staged &&
                        graph.replace_use(2, policy(g.use)) == staged &&
                        graph.replace_grant_from_owner(3, policy(g.grant)) == staged,
                    "Independent head 4");
            (void)s.execute(
                {"INSERT INTO main.subathon_identity_security_audit "
                 "VALUES(X'49',2,'owner_permissions_provisioned',X'50',X'41',X'41',?,2000)",
                 {blob(ref)}});
        });
    }
    // #1792: the grant is staged, then its transaction ends without a commit. No process crash.
    void interrupted(const std::function<OwnerSetup(Session)> &grant) {
        epoch::Image before, inside;
        auto result = OwnerSetup::unavailable;
        {
            SqliteWriter writer;
            open(writer);
            epoch::rolled_back(account_sessions_fixture::outcome(writer, [&](auto c) -> QVariant {
                auto s = c.begin();
                Cleanup clean{s};
                before = epoch::active_image(s, tables);
                result = grant(s);
                inside = epoch::active_image(s, tables);
                s.rollback();
                return 1;
            }));
        }
        require(result == OwnerSetup::staged && inside != before, "Staged before the rollback");
        work([&](Session s) {
            require(epoch::active_image(s, tables) == before, "Rollback keeps the exact image");
        });
    }
};

ServerFileConfiguration config(bool score = true) {
    auto bytes = config_1305::f();
    if (score)
        bytes = config_1305::edit(bytes, "\"actions\": [",
                                  R"("actions": [{"action_ref":"points","version_ref":"1",
        "delta":{"unit":"micro_points","target_ref":"track","fixed":"25"}},)");
    return config_1305::resolved(decode_server_file(bytes));
}
// #1792: the only action gives points in place of time.
ServerFileConfiguration pointsOnly() {
    return config_1305::resolved(decode_server_file(config_1305::edit(
        config_1305::f(), R"("unit": "milliseconds", "target_ref": "main", "fixed": "60000")",
        R"("unit": "micro_points", "target_ref": "track", "fixed": "25")")));
}
// #1792: no rules and no milestones, with another timer and another track.
ServerFileConfiguration emptyLists() {
    auto bytes =
        config_1305::edit(config_1305::f(), R"("timer_ref": "main")", R"("timer_ref": "t2")");
    bytes = bytes.first(bytes.indexOf("\"milestones\"")) +
            R"("milestones": {"track_ref": "p2", "targets": []}, "rules": {
            "maximum_chain_depth": 32, "maximum_generated_events": 256, "definitions": []}})";
    return config_1305::resolved(decode_server_file(bytes));
}

// #1588: what one stored channel answers to one request of a signed-in account.
using Answer = std::variant<EffectivePermissionDecisionData, EffectivePermissionError>;
Answer answer(const StoredPermissionGraph &graph, const PermissionEditableState &channel,
              const ResolvedAccountSession &actor, const PermissionRequest &request) {
    auto facts =
        detail::expand_permission_policy(channel, actor.account_ref, PermissionGraphLimits{}.items);
    require(facts.has_value(), "Stored policy of the account");
    try {
        return evaluate_effective_permission({actor.account_ref, actor.snapshot_ref, graph.catalog,
                                              graph.owner, *facts, request})
            .data();
    } catch (const EffectivePermissionFailure &e) {
        return e.code();
    }
}
PermissionRequest adjust(std::string timer, std::string ms, std::string per = "1") {
    return {adjustOp, {{"timer", timer}}, {{"adjustment", "ms", {ms, per}}}};
}
// A decision keeps the whole request, its bindings sorted by slot (effective-permissions-api-v1
// §4).
void decided(const Answer &answer, PermissionRequest request, PermissionReason reason) {
    std::ranges::sort(request.resources, {}, &PermissionResourceBinding::slot);
    std::ranges::sort(request.quantities, {}, &PermissionQuantityBinding::slot);
    auto d = std::get_if<EffectivePermissionDecisionData>(&answer);
    auto permit = reason == PermissionReason::individual_allow;
    const auto resource = [](const auto &b) { return std::tie(b.slot, b.resource); };
    const auto quantity = [](const auto &b) {
        return std::tie(b.slot, b.unit, b.value.numerator, b.value.denominator);
    };
    require(
        d && d->request.operation == request.operation &&
            std::ranges::equal(d->request.resources, request.resources, {}, resource, resource) &&
            std::ranges::equal(d->request.quantities, request.quantities, {}, quantity, quantity) &&
            d->outcome == (permit ? Result::permit : Result::deny) && d->reason == reason,
        "The decision names the whole request, the outcome and its reason");
}
void invalid(const Answer &answer) {
    auto e = std::get_if<EffectivePermissionError>(&answer);
    require(e && *e == EffectivePermissionError::invalid_request, "Invalid request");
}

class Permissions final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void combinedTrust() {
        QVERIFY(encoded(combined_permission_graph_trust()) == encoded(combined));
    }
    void legacy_data() {
        QTest::addColumn<Old>("old");
        for (auto p : {Old::reference, Old::rates, Old::credentials}) {
            QTest::addRow("V0%d", int(p) + 1) << p;
            QTest::addRow("U0%d", int(p) + 1) << p;
        }
        QTest::newRow("U04") << Old::rates;
    }
    void legacy() {
        QFETCH(Old, old);
        scenario([&] {
            Store db;
            std::string_view id = QTest::currentDataTag();
            bool upgrade = id.starts_with("U") && id != "U04";
            auto t = catalog(old);
            auto rows = oldRows(old);
            db.seed(t, rows);
            db.work([&](Session s) {
                exact(Graph(s, "I", t).load(), t, 1, rows, rows);
                auto before = epoch::active_image(s, tables);
                if (id.starts_with("V"))
                    exact(inspect_permission_upgrade(s, "I", old), t, 1, rows, rows);
                else {
                    auto expected = upgrade ? staged : PermissionGraphWrite::stale;
                    auto result = upgrade_permission_catalog(s, "I", old, upgrade ? 1 : 2);
                    require(result == decltype(result){expected}, "Exact upgrade CAS result");
                }
                if (!upgrade)
                    require(before == epoch::active_image(s, tables), "No writes");
            });
            db.work([&](Session s) {
                const auto &after = upgrade ? combined : t;
                exact(Graph(s, "I", after).load(), after, upgrade ? 2 : 1, rows, rows);
            });
        });
    }

  private:
    // The owner's rate is saved and recovered on either revision of the catalog.
    static void savesRate(const PermissionGraphTrust &t) {
        scenario([&] {
            Store db;
            db.seed(t, {rate::grant()});
            auto p = rate::first_preview();
            for (auto origin : {RateReceiptOrigin::newly_staged, RateReceiptOrigin::retained})
                db.work([&](Session s) {
                    auto graph = Graph(s, "I", t).load();
                    rate::Authority source(RateAuthorityFacts{
                        db.actor(s), epoch::selected<StoredPermissionGraph>(graph)});
                    SqliteRateOverrideUnit unit(s);
                    auto receipt = [&](auto result) {
                        auto r = std::get_if<RateReceiptSelection>(&result);
                        require(r, "Combined trust admitted for EUR/USD");
                        rate::expect_receipt(*r, origin, p);
                    };
                    if (origin == RateReceiptOrigin::newly_staged)
                        receipt(unit.save(source, t, p.edit, p, p.basis, [] { return 2000; }));
                    else
                        receipt(unit.recover(source, t, p.edit, p));
                    require(s.execute({"SELECT count(*) FROM main.subathon_rate_decisions", {}}) ==
                                SqlRows{{1}},
                            "One decision");
                });
        });
    }

  private slots:
    void enrolledRate() { savesRate(combinedV1); }
    void A3_enrolledRateOnV2() { savesRate(combined); }
    void setup_data() {
        QTest::addColumn<OwnerSetup>("expected");
        // P01 (1465.4, #1792): any fixed amount of both kinds on the exact configured targets,
        // whatever the rules of the file give.
        QTest::newRow("P01") << OwnerSetup::staged;
        QTest::newRow("P01-time") << OwnerSetup::staged;
        QTest::newRow("P01-points") << OwnerSetup::staged;
        QTest::newRow("P01-empty") << OwnerSetup::staged;
        QTest::newRow("P08") << OwnerSetup::staged;
        QTest::newRow("P02") << OwnerSetup::unauthenticated;
        QTest::newRow("P03") << OwnerSetup::not_owner;
        QTest::newRow("P04") << OwnerSetup::stale;
        QTest::newRow("P05") << OwnerSetup::already_provisioned;
        QTest::newRow("P06") << OwnerSetup::catalog_unavailable;
    }
    void setup() {
        QFETCH(OwnerSetup, expected);
        scenario([&] {
            Store db;
            std::string_view id = QTest::currentDataTag();
            auto account = id == "P02" ? 'Z' : (id == "P03" ? 'B' : 'A');
            auto revision = id == "P04" ? 2 : (id == "P05" ? 4 : 1);
            auto file = id == "P01-points"  ? pointsOnly()
                        : id == "P01-empty" ? emptyLists()
                                            : config(id != "P01-time" && id != "P08");
            const auto g = id == "P01-empty" ? Grants{"t2", "p2"} : Grants{};
            if (id == "P05")
                db.provisioned(g, file.configuration_ref);
            else if (id != "P06")
                db.seed(trust());
            if (id == "P08")
                db.interrupted([&](Session s) {
                    return provision_owner_permissions(s, active, {}, db.clock, file, "P0", 1);
                });
            epoch::Image before;
            db.work([&](Session s) {
                before = epoch::active_image(s, tables);
                auto who = epoch::lookup(epoch::record(account));
                auto result =
                    provision_owner_permissions(s, who, {}, db.clock, file, "P", revision);
                require(result == expected, "Exact owner setup result");
            });
            db.work([&](Session s) {
                auto after = epoch::active_image(s, tables);
                if (expected != OwnerSetup::staged) {
                    require(after == before, "Refusal leaves every table unchanged");
                    return;
                }
                exact(Graph(s, "I", combined).load(), combined, 4, g.use, g.grant);
                before.back().append(SqlRow{blob("I"), 2, "owner_permissions_provisioned",
                                            blob("P"), blob("A"), blob("A"),
                                            blob(file.configuration_ref), 2000});
                require(after.back() == before.back() && after[7] == before[7] &&
                            after.mid(0, 4) == before.mid(0, 4),
                        "Exact audit append, identity and enrollment preserved");
            });
        });
    }
    // #1792: an installation from before keeps its rights for time only, also with a file that
    // now gives both kinds.
    void P07_earlierInstallation() {
        scenario([] {
            Store db;
            Grants old;
            old.use = old.six;
            old.use.pop_back();
            old.grant.pop_back();
            db.provisioned(old, config(false).configuration_ref, combinedV1);
            const auto file = config();
            epoch::Image before;
            db.work([&](Session s) { before = epoch::active_image(s, tables); });
            for (auto operation : {"P2", "P3"}) {
                db.work([&](Session s) {
                    require(provision_owner_permissions(s, active, {}, db.clock, file, operation,
                                                        1) == OwnerSetup::already_provisioned,
                            "The earlier sign-in stays the only grant");
                });
                db.work([&](Session s) {
                    exact(Graph(s, "I", combinedV1).load(), combinedV1, 4, old.use, old.grant);
                    require(epoch::active_image(s, tables) == before,
                            "Graph and audit stay as they were");
                });
            }
            // #1588: its rights are for the earlier catalog, so the current one refuses Start.
            db.work([&](Session s) {
                require(startOnMain(db, s) == Checked{Refusal::catalog_unavailable} &&
                            epoch::active_image(s, tables) == before,
                        "Start refused on the earlier catalog without writes");
            });
        });
    }
    // #1588: the owner may correct the configured timer by any whole amount, nobody else may.
    void A1_correction() {
        scenario([] {
            Store db;
            db.provisioned({}, config().configuration_ref);
            db.work([&](Session s) {
                const auto before = epoch::active_image(s, tables);
                const auto a = db.actor(s), b = db.actor(s, 'B');
                const auto read = Graph(s, "I", combined).load();
                const auto &graph = epoch::selected<StoredPermissionGraph>(read);
                for (auto ms : std::vector<std::string>{lowest, "-1", "0", "1", highest}) {
                    const auto own = adjust("main", ms), other = adjust("other", ms);
                    decided(answer(graph, graph.use, a, own), own,
                            PermissionReason::individual_allow);
                    decided(answer(graph, graph.use, b, own), own, PermissionReason::default_deny);
                    decided(answer(graph, graph.use, a, other), other,
                            PermissionReason::default_deny);
                    decided(answer(graph, graph.grant, a, own), own,
                            PermissionReason::default_deny);
                }
                invalid(answer(graph, graph.use, a, {adjustOp, {{"timer", "main"}}, {}}));
                invalid(answer(graph, graph.use, a, adjust("main", "1", "2")));
                invalid(answer(graph, graph.use, a, adjust("main", "-9223372036854775809")));
                invalid(answer(graph, graph.use, a, adjust("main", "9223372036854775808")));

                // The earlier addition keeps its own three slots and stays without negatives.
                const auto adding = policy({allowance()});
                PermissionRequest add{allowance().operation,
                                      {{"installation", "I"}, {"timer", "T"}, {"source", "S"}},
                                      {{"adjustment", "ms", {"0", "1"}}}};
                decided(answer(graph, adding, a, add), add, PermissionReason::individual_allow);
                add.quantities[0].value.numerator = "-1";
                invalid(answer(graph, adding, a, add));
                require(epoch::active_image(s, tables) == before, "Reads and refusals write none");
            });
        });
    }
    // #1588: a removed right stays removed, also after the next sign-in.
    void A2_removedCorrection() {
        scenario([] {
            Store db;
            const Grants g;
            const auto file = config();
            db.provisioned(g, file.configuration_ref);
            db.work([&](Session s) {
                require(Graph(s, "I", combined).replace_use(4, policy(g.six)) == staged,
                        "Remove the correction");
            });
            epoch::Image before;
            db.work([&](Session s) {
                before = epoch::active_image(s, tables);
                require(provision_owner_permissions(s, active, {}, db.clock, file, "P2", 1) ==
                            OwnerSetup::already_provisioned,
                        "The next sign-in grants nothing");
            });
            db.work([&](Session s) {
                const auto read = Graph(s, "I", combined).load();
                exact(read, combined, 5, g.six, g.grant);
                const auto &graph = epoch::selected<StoredPermissionGraph>(read);
                const auto a = db.actor(s);
                const auto request = adjust("main", "-1");
                for (auto channel : {&graph.use, &graph.grant})
                    decided(answer(graph, *channel, a, request), request,
                            PermissionReason::default_deny);
                require(epoch::active_image(s, tables) == before, "Graph and audit unchanged");
                require(startOnMain(db, s) == Checked{std::uint64_t(5)},
                        "Start stays permitted at head 5");
            });
        });
    }
    void execution_data() {
        QTest::addColumn<QString>("id");
        // B02g EU-pending (1465.2): a changed fixed amount on main still fits.
        for (auto id : {"B01", "B02a", "B02b", "B02c", "B02d", "B02e", "B02f", "B02g"})
            QTest::newRow(id) << QString(id);
    }
    void execution() {
        QFETCH(QString, id);
        scenario([&] {
            Store db;
            Grants g;
            if (id != "B02d")
                db.provisioned(g, config().configuration_ref);
            db.work([&](Session s) {
                (void)db.actor(s);
                Graph graph(s, "I", combined);
                if (id == "B02a") {
                    g.grant.pop_back();
                    require(graph.replace_grant_from_owner(4, policy(g.grant)) == staged,
                            "Remove score GRANT");
                }
                if (id == "B02f") {
                    g.use.erase(g.use.begin() + 1);
                    require(graph.replace_use(4, policy(g.use)) == staged, "Remove Start USE");
                }
                if (id == "B02e")
                    (void)s.execute(
                        {"UPDATE main.subathon_account_sessions SET state=1 WHERE account_ref=?",
                         {blob("A")}});
            });
            db.work([&](Session s) {
                auto before = epoch::active_image(s, tables);
                auto timer = [&](Timer op) {
                    return check_timer_permission(s, active, {}, db.clock, op, "main");
                };
                if (id == "B02d" || id == "B02e" || id == "B02f") {
                    auto why = id == "B02d"
                                   ? Refusal::catalog_unavailable
                                   : (id == "B02e" ? Refusal::unauthenticated : Refusal::denied);
                    auto result = timer(Timer::start);
                    require(result == decltype(result){why}, "Current timer refusal");
                } else {
                    exact(Graph(s, "I", combined).load(), combined, id == "B02a" ? 5 : 4, g.use,
                          g.grant);
                    if (id == "B01")
                        for (auto op : {Timer::start, Timer::state_read, Timer::manual_pause})
                            require(epoch::selected<uint64_t>(timer(op)) == 4,
                                    "Timer USE at head 4");
                    rule(s, id, g);
                }
                require(epoch::active_image(s, tables) == before, "No repair on execution");
            });
        });
    }

  private:
    using Checked = std::variant<std::uint64_t, Refusal>;
    static Checked startOnMain(Store &db, Session s) {
        return check_timer_permission(s, active, {}, db.clock, Timer::start, "main");
    }
    static void rule(Session s, const QString &id, const Grants &g) {
        PermissionGraphRuleAuthority authority("I", combined);
        auto check = [&](std::string unit, std::string target, std::string amount) {
            PermissionRational value{amount, "1"};
            PermissionRequest request{
                "rule.delta." + unit, {{"target", target}}, {{"amount", unit, value}}};
            if (id == "B02c")
                require(!authority.facts(s, "Z", request), "Missing author unavailable");
            auto f = authority.facts(s, "A", request);
            require(f && f->owner.account == "A" &&
                        encoded(f->catalog) == encoded(combined.catalog) &&
                        encoded(f->use.entries) == encoded(g.use) &&
                        encoded(f->grant.entries) == encoded(g.grant),
                    "Current combined author and both channels");
            DelegatedPermissionGrant point{request.operation,
                                           {only("target", target)},
                                           {{"amount", unit, Mode::closed_interval, value, value}}};
            auto d = revalidate_permission_automation(
                {"A", f->snapshot, f->catalog, f->owner, f->use, f->grant, {point}});
            auto a = d.actions.at(0);
            auto use = id == "B02b" ? Result::deny : Result::permit;
            auto grant = id == "B02a" ? Result::deny : use;
            using D = PermissionAutomationDisposition;
            require(a.use == use && a.grant == grant &&
                        a.disposition == (grant == Result::permit ? D::authorized : D::hold),
                    "Exact point USE, GRANT and disposition");
        };
        if (id == "B01" || id == "B02g")
            check("milliseconds", "main", id == "B02g" ? "60001" : "60000");
        if (id != "B02g")
            check("micro_points", id == "B02b" ? "X" : "track", "25");
    }
};
} // namespace
QTEST_GUILESS_MAIN(Permissions)
#include "permissions_tests.moc"
