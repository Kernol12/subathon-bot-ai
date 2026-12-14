// SPDX-License-Identifier: GPL-3.0-or-later
// RULES (#1113): the permission-graph rule authority adapter (rule_action_authority.hpp) on a real
// SQLite store. Rows C1-C2, A1-A8, N1, S1 and R1-R8 of the #1113 PR examples table; B1-B4 are in
// rules_007/chain_tests.cpp. Expected values are independent literals from the header's catalog
// table and the examples table. Decisions run the returned facts through the public
// core::revalidate_permission_automation with the row's single action, the bound request as a
// point capability; snapshots are an independent SHA-256 of the bytes the header states.
// Synthetic store: installation inst-a, owner acct-owner, author acct-author. Each row's graph is
// bootstrapped under permission-reference-v1, then synchronized to permission-rules-v1, then its
// USE and GRANT stored (head revision 4), unless the row says otherwise.
#include "support/sqlite_permission_graph_fixture.hpp"

#include <QCryptographicHash>
#include <subathon/server/rule_action_authority.hpp>

using namespace permission_graph_fixture;
namespace {
using Effect = PermissionEffect;
using Mode = PermissionResourceMode;
using Quantity = PermissionQuantityMode;
using Outcome = PermissionOutcome;
using Disposition = PermissionAutomationDisposition;
using Facts = std::optional<RuleActionAuthorityFacts>;

const std::string inst = "inst-a", owner = "acct-owner", author = "acct-author";
constexpr auto ms_op = "rule.delta.milliseconds";
constexpr auto rules_revision = "permission-rules-v1";
constexpr auto head_revision = 4; // bootstrap 1, synchronize 2, USE 3, GRANT 4

// (Qt defines `slots` as a macro, hence `resources`.)
void push(PermissionGraphTrust &t, std::string op, std::vector<std::string> resources,
          std::vector<PermissionQuantityDefinition> quantities = {}) {
    t.catalog.operations.push_back({std::move(op), PermissionOperationClass::ordinary,
                                    std::move(resources), std::move(quantities), std::nullopt});
}
// The header's catalog table as an independent literal: the reference trust unchanged, then the
// twelve rows in order. Modes 13 = any | closed_interval | magnitude_at_most (bits 0, 2, 3).
PermissionGraphTrust rules_trust() {
    auto t = trust();
    t.catalog.revision = rules_revision;
    const auto rational = PermissionNumberKind::rational, integer = PermissionNumberKind::integer;
    push(t, "rule.delta.milliseconds", {"target"},
         {{"amount", "milliseconds", rational, std::nullopt, std::nullopt, 13}});
    push(t, "rule.delta.micro_points", {"target"},
         {{"amount", "micro_points", rational, std::nullopt, std::nullopt, 13}});
    push(t, "rule.delta.whole_count", {"target"},
         {{"amount", "whole_count", integer, std::nullopt, std::nullopt, 13}});
    push(t, "rule.modifier.activate", {"definition"});
    push(t, "rule.modifier.extend", {"modifier"},
         {{"duration", "milliseconds", integer, PermissionRational{"1", "1"},
           PermissionRational{"9223372036854775807", "1"}, 15}});
    push(t, "rule.modifier.terminate", {"modifier"});
    push(t, "rule.chat", {"route", "sender"});
    push(t, "rule.announcement", {"presentation"});
    push(t, "rule.animation", {"animation"});
    push(t, "rule.timer", {"timer", "command"});
    push(t, "rule.emit", {"name"});
    push(t, "rule.connector", {"connection", "operation"});
    return t;
}

// ---- Store: the existing writer, compiled account prefix and the fixture's step9 DDL. ----
struct Store {
    QTemporaryDir directory;
    QString path{directory.filePath("rules-authority.sqlite")};
    SqliteWriter writer;
    explicit Store(bool author_enabled = true) {
        require(directory.isValid(), "Disposable store directory");
        require(writer.open(path, account_sessions_fixture::limits()) == StorageError::none,
                "Real writer opens");
        const auto migration = migrate(writer, account_session_repository_manifest());
        require(migration.reason == MigrationReason::none && migration.report &&
                    migration.report->version == 8 &&
                    migration.work.transaction == TransactionOutcome::committed,
                "Compiled account prefix");
        work([&](const auto &s) {
            for (const auto &sql : step9(account_sessions_fixture::Data{}.manifest()).sql)
                (void)s.execute({sql, {}});
            SqliteAccountSessionUnit accounts(s, {{}});
            require(accounts.insert_installation({{inst, "epoch-i"}, "rev-i"}) ==
                        LifecycleWriteResult::staged,
                    "Installation inst-a");
            require(accounts.insert_account({{inst, owner, "epoch-o", true}, "rev-owner"}) ==
                        LifecycleWriteResult::staged,
                    "Owner account");
            require(accounts.insert_account({{inst, author, "epoch-a", author_enabled},
                                             "rev-author-1"}) == LifecycleWriteResult::staged,
                    "Author account");
        });
    }
    template <class Body> void work(Body body) {
        (void)run(writer, [&](auto context) -> QVariant {
            const auto s = context.begin();
            Cleanup cleanup{s};
            body(s);
            s.commit();
            return 1;
        });
    }
    // The raw store's own read, as a precondition of a row; never an expected value.
    PermissionGraphRead<StoredPermissionGraph> load(const PermissionGraphTrust &t,
                                                    PermissionGraphLimits l = {},
                                                    const std::string &at = inst) {
        std::optional<PermissionGraphRead<StoredPermissionGraph>> out;
        work([&](const auto &s) { out = SqlitePermissionGraphUnit(s, at, t, l).load(); });
        return *out;
    }
    Facts ask(PermissionGraphRuleAuthority &adapter, const std::string &who,
              const PermissionRequest &request) {
        Facts out;
        work([&](const auto &s) { out = adapter.facts(s, who, request); });
        return out;
    }
};

// Author first: the store lists accounts in unsigned byte order.
PermissionEditableState graph(std::vector<PermissionPolicyEntry> author_rows = {},
                              std::vector<std::string> author_roles = {},
                              std::vector<PermissionEditableRole> roles = {},
                              std::vector<PermissionPolicyEntry> owner_rows = {}) {
    return {PermissionFactsState::complete,
            std::move(roles),
            {{author, std::move(author_roles), std::move(author_rows)},
             {owner, {}, std::move(owner_rows)}}};
}
void seed(Store &db, const PermissionEditableState &use, const PermissionEditableState &grant) {
    const auto reference = trust(), rules = rules_trust();
    db.work([&](const auto &s) {
        SqlitePermissionGraphUnit initial(s, inst, reference);
        require(initial.bootstrap(owner, graph(), graph()) == PermissionGraphWrite::staged,
                "Bootstrap under permission-reference-v1");
        SqlitePermissionGraphUnit unit(s, inst, rules);
        require(unit.synchronize_catalog(1) == PermissionGraphWrite::staged &&
                    unit.replace_use(2, use) == PermissionGraphWrite::staged &&
                    unit.replace_grant_from_owner(3, grant) == PermissionGraphWrite::staged,
                "Synchronized to permission-rules-v1, then USE and GRANT stored");
    });
}

PermissionResourceConstraint set(std::string slot, std::string value) {
    return {std::move(slot), Mode::allowed_set, {std::move(value)}};
}
PermissionResourceConstraint any(std::string slot) { return {std::move(slot), Mode::any, {}}; }
PermissionQuantityConstraint interval(std::string lower, std::string upper) {
    return {"amount", "milliseconds", Quantity::closed_interval,
            PermissionRational{std::move(lower), "1"}, PermissionRational{std::move(upper), "1"}};
}
PermissionQuantityConstraint magnitude(std::string upper) {
    return {"amount", "milliseconds", Quantity::magnitude_at_most, std::nullopt,
            PermissionRational{std::move(upper), "1"}};
}
PermissionPolicyEntry allow(std::string op, std::string source,
                            std::vector<PermissionResourceConstraint> resources,
                            std::vector<PermissionQuantityConstraint> quantities = {}) {
    PermissionPolicyEntry e;
    e.source = std::move(source);
    e.operation = std::move(op);
    e.grant = "g-" + e.source;
    e.resources = std::move(resources);
    e.quantities = std::move(quantities);
    return e;
}
PermissionPolicyEntry ms_allow(std::string source, std::string target, std::string lower,
                               std::string upper) {
    return allow(ms_op, std::move(source), {set("target", std::move(target))},
                 {interval(std::move(lower), std::move(upper))});
}
// A1's tuple: rule.delta.milliseconds, target {timer-a}, amount [0, 300000].
PermissionPolicyEntry a1_row(std::string source = "i-use") {
    return ms_allow(std::move(source), "timer-a", "0", "300000");
}
PermissionPolicyEntry as_role(PermissionPolicyEntry e, std::string role) {
    e.origin = PermissionOrigin::role;
    e.role = std::move(role);
    return e;
}

PermissionRequest ms(std::string target, std::string amount) {
    return {ms_op, {{"target", std::move(target)}}, {{"amount", "milliseconds", {amount, "1"}}}};
}
PermissionRequest chat(std::string sender) {
    return {"rule.chat", {{"route", "route-1"}, {"sender", std::move(sender)}}, {}};
}
// The bound request as the single action capability: each resource exactly, each quantity as
// the closed interval of its one value.
DelegatedPermissionGrant point(const PermissionRequest &r) {
    DelegatedPermissionGrant g{r.operation, {}, {}};
    for (const auto &b : r.resources)
        g.resources.push_back(set(b.slot, b.resource));
    for (const auto &q : r.quantities)
        g.quantities.push_back({q.slot, q.unit, Quantity::closed_interval, q.value, q.value});
    return g;
}
PermissionAutomationActionDecision decide(const RuleActionAuthorityFacts &f, const std::string &who,
                                          const PermissionRequest &r) {
    const auto d = revalidate_permission_automation(
        {who, f.snapshot, f.catalog, f.owner, f.use, f.grant, {point(r)}});
    require(d.actions.size() == 1, "One decision for the row's single action");
    return d.actions.front();
}
void decision(const PermissionAutomationActionDecision &d, Outcome use, Outcome grant,
              Disposition disposition, const char *what) {
    require(d.use == use && d.grant == grant && d.disposition == disposition, what);
}
void channel(const PermissionPolicyFacts &f, const std::vector<std::string> &roles,
             const std::vector<PermissionPolicyEntry> &entries, const char *what) {
    require(f.state == PermissionFactsState::complete && f.assigned_roles == roles &&
                encoded(f.entries) == encoded(entries),
            what);
}
// Catalog and owner exactly as stored: permission-rules-v1 and the present owner.
void stored_head(const RuleActionAuthorityFacts &f) {
    require(encoded(f.catalog) == encoded(rules_trust().catalog), "Catalog = the loaded catalog");
    require(f.owner.state == PermissionOwnerState::present && f.owner.account == owner,
            "Owner = the loaded owner");
}
RuleActionAuthorityFacts present(Facts f, const char *what) {
    require(f.has_value(), what);
    return std::move(*f);
}

SqlRows physical(Observer &o) {
    SqlRows rows = o.rows("SELECT installation_ref,revision,owner_ref,catalog FROM "
                          "subathon_permission_head ORDER BY installation_ref");
    rows.append(o.rows("SELECT installation_ref,channel,role_ref,entries FROM "
                       "subathon_permission_roles ORDER BY channel,role_ref"));
    rows.append(o.rows("SELECT installation_ref,channel,account_ref,memberships,entries FROM "
                       "subathon_permission_accounts ORDER BY channel,account_ref"));
    rows.append(
        o.rows("SELECT installation_ref,account_ref,application_access_enabled,"
               "session_epoch_ref,revision_ref FROM subathon_accounts ORDER BY account_ref"));
    return rows;
}

// Header [D5]: "rule-authority/1/" + hex SHA-256 of u32 BE length-prefixed installation, the
// graph revision as u64 BE, then length-prefixed catalog revision, author and account
// revision_ref, then one enabled byte 01.
std::string expected_snapshot(std::uint64_t revision, const std::string &revision_ref) {
    QByteArray bytes;
    const auto text = [&](const std::string &v) {
        const auto n = std::uint32_t(v.size());
        for (int shift = 24; shift >= 0; shift -= 8)
            bytes.append(char((n >> shift) & 255));
        bytes.append(v.data(), qsizetype(v.size()));
    };
    text(inst);
    for (int shift = 56; shift >= 0; shift -= 8)
        bytes.append(char((revision >> shift) & 255));
    text(rules_revision);
    text(author);
    text(revision_ref);
    bytes.append(char(1));
    return "rule-authority/1/" +
           QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
}

template <class T>
void read_failure(const PermissionGraphRead<T> &v, PermissionGraphFailure expected,
                  const char *what) {
    require(std::holds_alternative<PermissionGraphFailure>(v) &&
                std::get<PermissionGraphFailure>(v) == expected,
            what);
}
void refused(const Facts &f, const char *what) { require(!f.has_value(), what); }

class RulesAuthorityTests final : public QObject {
    Q_OBJECT
  private slots:
    // C1: the production trust is the header's table exactly.
    void c1RuleTrustIsReferenceThenTwelveRuleOperations() {
        scenario([] {
            const auto actual = rule_permission_graph_trust();
            require(actual.catalog.revision == rules_revision, "Revision permission-rules-v1");
            const auto reference = trust();
            require(actual.catalog.operations.size() == 22, "Ten reference plus twelve rows");
            for (std::size_t i = 0; i < 10; ++i)
                require(encoded(actual.catalog.operations[i]) ==
                            encoded(reference.catalog.operations[i]),
                        "Reference definitions byte-identical and in order");
            require(encoded(actual) == encoded(rules_trust()),
                    "Twelve rows exactly, three bindings unchanged");
        });
    }
    // C2: a graph at permission-reference-v1 with USE and GRANT rows synchronizes to the rule
    // trust with both channels unchanged; load() under the rule trust then succeeds.
    void c2SynchronizeFromReferenceKeepsBothChannels() {
        scenario([] {
            Store db;
            const auto reference = trust();
            const auto use = graph({allowance("i-use")}), grant = graph({allowance("i-grant")});
            db.work([&](const auto &s) {
                require(
                    SqlitePermissionGraphUnit(s, inst, reference).bootstrap(owner, use, grant) ==
                        PermissionGraphWrite::staged,
                    "Reference graph with rows");
            });
            const auto rules = rule_permission_graph_trust();
            db.work([&](const auto &s) {
                require(SqlitePermissionGraphUnit(s, inst, rules).synchronize_catalog(1) ==
                            PermissionGraphWrite::staged,
                        "synchronize_catalog staged");
            });
            const auto loaded = db.load(rules);
            require(std::holds_alternative<StoredPermissionGraph>(loaded),
                    "load() under the rule trust succeeds");
            const auto &g = std::get<StoredPermissionGraph>(loaded);
            require(g.revision == 2 && encoded(g.catalog) == encoded(rules_trust().catalog),
                    "Rule catalog at the next head");
            require(encoded(g.use) == encoded(use) && encoded(g.grant) == encoded(grant),
                    "Both channels unchanged");
        });
    }
    // A1: stored facts unchanged, permit/permit/authorized, nothing written.
    void a1IndividualUseAndGrantAuthorizeAndWriteNothing() {
        scenario([] {
            Store db;
            seed(db, graph({a1_row("i-use")}), graph({a1_row("i-grant")}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            Observer observer(db.path);
            const auto before = physical(observer);
            const auto f = db.ask(adapter, author, ms("timer-a", "60000"));
            require(physical(observer) == before, "No row written");
            const auto &facts = present(f, "Facts returned");
            stored_head(facts);
            channel(facts.use, {}, {a1_row("i-use")}, "USE = the stored entry exactly");
            channel(facts.grant, {}, {a1_row("i-grant")}, "GRANT = the stored entry exactly");
            decision(decide(facts, author, ms("timer-a", "60000")), Outcome::permit,
                     Outcome::permit, Disposition::authorized, "Authorized");
        });
    }
    // A2: USE only through role-ops: assigned_roles and the role's entries are returned.
    void a2RoleUseExpandsTheAssignedRole() {
        scenario([] {
            Store db;
            const auto role_row = as_role(a1_row("r-ops"), "role-ops");
            seed(db, graph({}, {"role-ops"}, {{"role-ops", {role_row}}}),
                 graph({a1_row("i-grant")}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            const auto &facts = present(db.ask(adapter, author, ms("timer-a", "60000")), "Facts");
            channel(facts.use, {"role-ops"}, {role_row}, "Role entries in USE");
            decision(decide(facts, author, ms("timer-a", "60000")), Outcome::permit,
                     Outcome::permit, Disposition::authorized, "Authorized through the role");
        });
    }
    // A3: a role allow and a role deny (target Any), both assigned: both entries are returned
    // unchanged in assigned_roles order, and the deny wins in the core.
    void a3RoleDenyWinsOverRoleAllow() {
        scenario([] {
            Store db;
            const auto ops = as_role(a1_row("r-ops"), "role-ops");
            PermissionPolicyEntry deny;
            deny.source = "r-deny";
            deny.operation = ms_op;
            deny.effect = Effect::deny;
            deny.resources = {any("target")};
            deny.quantities = {
                {"amount", "milliseconds", Quantity::any, std::nullopt, std::nullopt}};
            deny = as_role(deny, "role-deny");
            seed(db,
                 graph({}, {"role-ops", "role-deny"}, {{"role-deny", {deny}}, {"role-ops", {ops}}}),
                 graph({a1_row("i-grant")}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            const auto &facts = present(db.ask(adapter, author, ms("timer-a", "60000")), "Facts");
            channel(facts.use, {"role-ops", "role-deny"}, {ops, deny},
                    "Both role entries, unchanged, in assigned_roles order");
            decision(decide(facts, author, ms("timer-a", "60000")), Outcome::deny, Outcome::permit,
                     Disposition::hold, "Role deny wins");
        });
    }
    // A4 (spec l.373): grant 1 fits the target but not the amount, grant 2 the amount but not the
    // target; no single complete grant fits, so the USE channel denies.
    void a4OneCompleteGrantMustFit() {
        scenario([] {
            Store db;
            const std::vector rows{ms_allow("i-1", "timer-a", "0", "300000"),
                                   ms_allow("i-2", "timer-b", "0", "600000")};
            seed(db, graph(rows), graph(rows));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            const auto request = ms("timer-a", "600000");
            const auto &facts = present(db.ask(adapter, author, request), "Facts");
            const auto d = decide(facts, author, request);
            require(d.use == Outcome::deny && d.disposition == Disposition::hold, "Hold, use deny");
        });
    }
    // A5: USE as A1, no GRANT rows: GRANT is complete and empty, so the core holds.
    void a5NoGrantRowsIsKnownEmptyAndHolds() {
        scenario([] {
            Store db;
            seed(db, graph({a1_row()}), graph());
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            const auto &facts = present(db.ask(adapter, author, ms("timer-a", "60000")), "Facts");
            channel(facts.grant, {}, {}, "GRANT complete and empty");
            decision(decide(facts, author, ms("timer-a", "60000")), Outcome::permit, Outcome::deny,
                     Disposition::hold, "Use permit, grant deny, hold");
        });
    }
    // A6 [D9]: the owner as author with no rows gets no implicit USE or GRANT.
    void a6OwnerHasNoImplicitUseOrGrant() {
        scenario([] {
            Store db;
            seed(db, graph(), graph());
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            const auto &facts =
                present(db.ask(adapter, owner, ms("timer-a", "60000")), "Facts, not nullopt");
            stored_head(facts);
            channel(facts.use, {}, {}, "USE complete and empty");
            channel(facts.grant, {}, {}, "GRANT complete and empty");
            decision(decide(facts, owner, ms("timer-a", "60000")), Outcome::deny, Outcome::deny,
                     Disposition::hold, "No owner bypass");
        });
    }
    // A7 [D7]: magnitude_at_most 300000 on the signed delta admits -300000, not -600000.
    void a7SignedDeltaUsesMagnitude() {
        scenario([] {
            Store db;
            const auto row =
                allow(ms_op, "i-mag", {set("target", "timer-a")}, {magnitude("300000")});
            seed(db, graph({row}), graph({row}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            for (const auto &[amount, authorized] : {std::pair{std::string("-600000"), false},
                                                     std::pair{std::string("-300000"), true}}) {
                const auto request = ms("timer-a", amount);
                const auto &facts = present(db.ask(adapter, author, request), "Facts");
                const auto d = decide(facts, author, request);
                require(d.disposition == (authorized ? Disposition::authorized : Disposition::hold),
                        authorized ? "-300000 authorized" : "-600000 held");
            }
        });
    }
    // A8: the sender is its own resource; bot never implies broadcaster.
    void a8ChatSenderIsSeparate() {
        scenario([] {
            Store db;
            const auto row =
                allow("rule.chat", "i-chat", {set("route", "route-1"), set("sender", "bot")});
            seed(db, graph({row}), graph({row}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            for (const auto &[sender, authorized] : {std::pair{std::string("broadcaster"), false},
                                                     std::pair{std::string("bot"), true}}) {
                const auto request = chat(sender);
                const auto &facts = present(db.ask(adapter, author, request), "Facts");
                const auto d = decide(facts, author, request);
                require(d.disposition == (authorized ? Disposition::authorized : Disposition::hold),
                        authorized ? "bot authorized" : "broadcaster held");
            }
        });
    }
    // N1: an author with no rows in either channel gets known-empty facts (the owner's rows are
    // not the author's), never nullopt, and the core holds.
    void n1AuthorWithoutRowsIsKnownEmpty() {
        scenario([] {
            Store db;
            seed(db, graph({}, {}, {}, {a1_row("o-use")}), graph({}, {}, {}, {a1_row("o-grant")}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            const auto &facts = present(db.ask(adapter, author, ms("timer-a", "60000")), "Facts");
            channel(facts.use, {}, {}, "USE complete and empty");
            channel(facts.grant, {}, {}, "GRANT complete and empty");
            decision(decide(facts, author, ms("timer-a", "60000")), Outcome::deny, Outcome::deny,
                     Disposition::hold, "Hold");
        });
    }
    // S1 [D5]: the digest of the specified bytes; stable on one graph, new after a USE write
    // (+1 revision) and after an author account revision change (outside the graph revision).
    void s1SnapshotDigestFollowsGraphAndAccountRevisions() {
        scenario([] {
            Store db;
            const auto use = graph({a1_row("i-use")});
            seed(db, use, graph({a1_row("i-grant")}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            const auto request = ms("timer-a", "60000");
            const auto first = present(db.ask(adapter, author, request), "Facts").snapshot;
            const auto again = present(db.ask(adapter, author, request), "Facts").snapshot;
            require(first == expected_snapshot(head_revision, "rev-author-1"),
                    "Digest of the specified bytes");
            require(again == first, "Identical across two calls on one graph");
            const auto rules = rules_trust();
            db.work([&](const auto &s) {
                require(SqlitePermissionGraphUnit(s, inst, rules).replace_use(head_revision, use) ==
                            PermissionGraphWrite::staged,
                        "replace_use: +1 revision");
            });
            const auto second = present(db.ask(adapter, author, request), "Facts").snapshot;
            require(second == expected_snapshot(head_revision + 1, "rev-author-1") &&
                        second != first,
                    "New digest after the graph revision");
            db.work([&](const auto &s) {
                SqliteAccountSessionUnit accounts(s, {{}});
                require(accounts.replace_account({{inst, author, "epoch-a", true}, "rev-author-1"},
                                                 {{inst, author, "epoch-a", true},
                                                  "rev-author-2"}) == LifecycleWriteResult::staged,
                        "Author account revision changes");
            });
            const auto third = present(db.ask(adapter, author, request), "Facts").snapshot;
            require(third == expected_snapshot(head_revision + 1, "rev-author-2") &&
                        third != second,
                    "New digest after the account revision");
        });
    }
    // R1: no graph head for inst-a.
    void r1MissingGraphIsNullopt() {
        scenario([] {
            Store db;
            const auto rules = rules_trust();
            read_failure(db.load(rules), PermissionGraphFailure::missing, "Precondition: missing");
            PermissionGraphRuleAuthority adapter(inst, rules);
            refused(db.ask(adapter, author, ms("timer-a", "60000")), "nullopt");
        });
    }
    // R2 [D1, 1113.1]: a graph left at permission-reference-v1 is unavailable under the rule
    // trust; and only permission-rules-v1 is accepted, so an adapter given another trust that
    // loads that graph still answers nothing.
    void r2OtherRevisionIsNullopt() {
        scenario([] {
            Store db;
            const auto reference = trust();
            db.work([&](const auto &s) {
                require(SqlitePermissionGraphUnit(s, inst, reference)
                                .bootstrap(owner, graph({allowance("i-use")}),
                                           graph({allowance("i-grant")})) ==
                            PermissionGraphWrite::staged,
                        "Graph at permission-reference-v1");
            });
            const auto rules = rules_trust();
            read_failure(db.load(rules), PermissionGraphFailure::unavailable,
                         "Precondition: unavailable");
            PermissionGraphRuleAuthority adapter(inst, rules);
            refused(db.ask(adapter, author, ms("timer-a", "60000")), "nullopt");
            require(std::holds_alternative<StoredPermissionGraph>(db.load(reference)),
                    "Precondition: the reference graph loads under its own trust");
            PermissionGraphRuleAuthority other(inst, reference);
            refused(db.ask(other, author,
                           {"reference.application-read.v1",
                            {{"installation", "I"}, {"timer", "T"}, {"source", "S"}},
                            {}}),
                    "nullopt for a revision other than permission-rules-v1");
        });
    }
    // R3: a corrupted graph payload (invalid_data).
    void r3InvalidDataIsNullopt() {
        scenario([] {
            Store db;
            seed(db, graph({a1_row()}), graph({a1_row("i-grant")}));
            corrupt(db.path,
                    {"UPDATE subathon_permission_head SET revision=X'000000000000000100'"});
            const auto rules = rules_trust();
            read_failure(db.load(rules), PermissionGraphFailure::invalid_data,
                         "Precondition: invalid_data");
            PermissionGraphRuleAuthority adapter(inst, rules);
            refused(db.ask(adapter, author, ms("timer-a", "60000")), "nullopt");
        });
    }
    // R4: the adapter's limits (rows = 1) refuse the load (resource_limit).
    void r4ResourceLimitIsNullopt() {
        scenario([] {
            Store db;
            seed(db, graph({a1_row()}), graph({a1_row("i-grant")}));
            PermissionGraphLimits limits;
            limits.rows = 1;
            const auto rules = rules_trust();
            read_failure(db.load(rules, limits), PermissionGraphFailure::resource_limit,
                         "Precondition: resource_limit");
            PermissionGraphRuleAuthority adapter(inst, rules, limits);
            refused(db.ask(adapter, author, ms("timer-a", "60000")), "nullopt");
        });
    }
    // R5: an adapter for inst-b, where only inst-a has a graph.
    void r5ForeignInstallationIsNullopt() {
        scenario([] {
            Store db;
            seed(db, graph({a1_row()}), graph({a1_row("i-grant")}));
            const auto rules = rules_trust();
            require(std::holds_alternative<PermissionGraphFailure>(db.load(rules, {}, "inst-b")),
                    "Precondition: inst-b has no graph");
            PermissionGraphRuleAuthority adapter("inst-b", rules);
            refused(db.ask(adapter, author, ms("timer-a", "60000")), "nullopt");
        });
    }
    // R6 [D4]: acct-ghost is not a current account.
    void r6AbsentAuthorIsNullopt() {
        scenario([] {
            Store db;
            seed(db, graph({a1_row()}), graph({a1_row("i-grant")}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            refused(db.ask(adapter, "acct-ghost", ms("timer-a", "60000")), "nullopt");
        });
    }
    // R7 [D4]: the author account's application_access_enabled is false; its rows are as A1.
    void r7DisabledAuthorIsNullopt() {
        scenario([] {
            Store db(false);
            seed(db, graph({a1_row()}), graph({a1_row("i-grant")}));
            const auto rules = rules_trust();
            require(std::holds_alternative<StoredPermissionGraph>(db.load(rules)),
                    "Precondition: the graph loads");
            PermissionGraphRuleAuthority adapter(inst, rules);
            refused(db.ask(adapter, author, ms("timer-a", "60000")), "nullopt");
        });
    }
    // R8 [D6]: a session rolled back before the call: the original SqliteWorkFailure propagates.
    void r8WriterFailurePropagates() {
        scenario([] {
            Store db;
            seed(db, graph({a1_row()}), graph({a1_row("i-grant")}));
            PermissionGraphRuleAuthority adapter(inst, rules_trust());
            bool observed = false;
            (void)qt_test_support::run_work(
                db.writer,
                [&](auto context) -> QVariant {
                    const auto s = context.begin();
                    Cleanup cleanup{s};
                    s.rollback();
                    work_error([&] { (void)adapter.facts(s, author, ms("timer-a", "60000")); },
                               WorkError::session_closed);
                    observed = true;
                    return 1;
                },
                10000);
            require(observed, "Throws the original SqliteWorkFailure, never nullopt");
        });
    }
};
} // namespace

QTEST_GUILESS_MAIN(RulesAuthorityTests)
#include "rules_authority_tests.moc"
