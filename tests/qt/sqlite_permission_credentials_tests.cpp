// SPDX-License-Identifier: GPL-3.0-or-later
// #1083 tests stage: catalog revision permission-credentials-v1, contract
// sqlite-permission-graph-v1 §6 and PR #1157 examples E1-E16. Expected values are
// independent literals; the producer is only ever the value under test. E15/E17/E18
// credential-use admission belongs to #730 (plan Q1) and is not authored here.
#include "support/sqlite_permission_graph_fixture.hpp"

#include <array>
#include <functional>

using namespace permission_graph_fixture;
namespace {
using Effect = PermissionEffect;
using Mode = PermissionResourceMode;
using Outcome = PermissionOutcome;
using Reason = PermissionReason;

constexpr auto credential_revision = "permission-credentials-v1";
constexpr auto remove_op = "credentials.remove.v1";
constexpr auto reset_op = "credentials.recovery-reset.v1";
constexpr std::array operations{remove_op, reset_op};
constexpr std::array effects{Effect::allow, Effect::deny};
const std::string p1(1, '\x01'); // Twitch provider tag.

// Independent §6 value: §1's reference literal, then the two table rows in order.
PermissionGraphTrust expected_trust() {
    auto t = trust();
    t.catalog.revision = credential_revision;
    for (const auto *op : operations)
        t.catalog.operations.push_back(
            {op, PermissionOperationClass::ordinary, {"provider", "connector"}, {}, std::nullopt});
    return t;
}
// Literal permission-rates-v1 trust (sqlite-rate-overrides-v1.md l.67-70).
PermissionGraphTrust rates_trust() {
    auto t = trust();
    t.catalog.revision = "permission-rates-v1";
    t.catalog.operations.push_back(
        {"rates.override.edit.v1", PermissionOperationClass::ordinary, {"pair"}, {}, std::nullopt});
    return t;
}

PermissionResourceConstraint any(std::string slot) { return {std::move(slot), Mode::any, {}}; }
PermissionResourceConstraint set(std::string slot, std::string value) {
    return {std::move(slot), Mode::allowed_set, {std::move(value)}};
}
// One complete tuple; allows carry a grant identity, denies none.
PermissionPolicyEntry entry(const char *op, Effect effect, PermissionResourceConstraint provider,
                            PermissionResourceConstraint connector, std::string source = "i1") {
    PermissionPolicyEntry e;
    e.source = std::move(source);
    e.operation = op;
    e.effect = effect;
    if (effect == Effect::allow)
        e.grant = "g";
    e.resources = {std::move(provider), std::move(connector)};
    return e;
}
PermissionPolicyEntry as_role(PermissionPolicyEntry e) {
    e.origin = PermissionOrigin::role;
    e.role = "R";
    e.source = "r1";
    return e;
}
// Account A holds the single row; every other fact is empty and complete.
PermissionEditableState with_row(const PermissionPolicyEntry &e) {
    auto g = empty_graph();
    g.accounts[0].individual_entries = {e};
    return g;
}

SqlRows physical(Observer &o) {
    SqlRows rows = o.rows("SELECT installation_ref,revision,owner_ref,catalog FROM "
                          "subathon_permission_head ORDER BY installation_ref");
    rows.append(o.rows("SELECT installation_ref,channel,role_ref,entries FROM "
                       "subathon_permission_roles ORDER BY channel,role_ref"));
    rows.append(o.rows("SELECT installation_ref,channel,account_ref,memberships,entries FROM "
                       "subathon_permission_accounts ORDER BY channel,account_ref"));
    return rows;
}
template <class F> void storage_error(F f, PermissionGraphFailure expected, const char *what) {
    bool reached = false;
    try {
        f();
    } catch (const PermissionGraphStorageFailure &e) {
        reached = true;
        require(e.code() == expected, what);
    }
    require(reached, what);
}
template <class T>
void read_failure(const PermissionGraphRead<T> &v, PermissionGraphFailure expected,
                  const char *what) {
    require(std::holds_alternative<PermissionGraphFailure>(v) &&
                std::get<PermissionGraphFailure>(v) == expected,
            what);
}
// Fix round 5 (V1083T-3): one call in its own committed work, with its own no-write snapshot.
template <class F> void no_writes(Database &db, F call) {
    Observer observer(db.path);
    const auto before = physical(observer);
    db.work(call);
    require(physical(observer) == before, "No writes by this call");
}
template <class F>
void refuses(Database &db, const PermissionGraphTrust &t, PermissionGraphInputError code, F call) {
    no_writes(db, [&](const auto &s) {
        SqlitePermissionGraphUnit unit(s, "I", t);
        input_error([&] { call(unit); }, code);
    });
}
void refuses_bootstrap(Database &db, const PermissionGraphTrust &t, PermissionGraphInputError code,
                       const PermissionEditableState &row) { // In the USE, then the GRANT channel.
    refuses(db, t, code, [&](auto &u) { (void)u.bootstrap("O", row, empty_graph()); });
    refuses(db, t, code, [&](auto &u) { (void)u.bootstrap("O", empty_graph(), row); });
}
template <class F> void store_error(Database &db, PermissionGraphFailure code, F call) {
    no_writes(db, [&](const auto &s) { storage_error([&] { call(s); }, code, "Typed refusal"); });
}
template <class F> void read_error(Database &db, PermissionGraphFailure code, F call) {
    no_writes(db, [&](const auto &s) { read_failure(call(s), code, "Typed read refusal"); });
}
void four_unavailable(Database &db, const PermissionGraphTrust &t) {
    const auto unit = [&](const auto &s) { return SqlitePermissionGraphUnit(s, "I", t); };
    const auto no = PermissionGraphFailure::unavailable;
    read_error(db, no, [&](const auto &s) { return unit(s).load(); });
    read_error(db, no, [&](const auto &s) { return unit(s).describe_use_edit(use_graph()); });
    store_error(db, no, [&](const auto &s) { (void)unit(s).replace_use(1, use_graph()); });
    store_error(db, no,
                [&](const auto &s) { (void)unit(s).replace_grant_from_owner(1, grant_graph()); });
}
void invalid_data_both(Database &db, const PermissionGraphTrust &t) {
    const auto unit = [&](const auto &s) { return SqlitePermissionGraphUnit(s, "I", t); };
    read_error(db, PermissionGraphFailure::invalid_data,
               [&](const auto &s) { return unit(s).load(); });
    store_error(db, PermissionGraphFailure::invalid_data,
                [&](const auto &s) { (void)unit(s).synchronize_catalog(1); });
}
void store_trust(Database &db, const PermissionGraphTrust &t) {
    corrupt(db.path, {"UPDATE subathon_permission_head SET catalog=X'" +
                      QString::fromLatin1(encoded(t).toHex()) + "'"});
}
void bootstrap_staged(const PermissionGraphTrust &t, const PermissionEditableState &use,
                      const PermissionEditableState &grant, PermissionGraphLimits limits = {}) {
    Database fresh(false);
    fresh.work([&](const auto &s) {
        require(SqlitePermissionGraphUnit(s, "I", t, limits).bootstrap("O", use, grant) ==
                    PermissionGraphWrite::staged,
                "Credential trust stores the row");
    });
}
// The expected trust stored under another revision name: every load and write is
// unavailable to the credential trust, with no writes (§1 l.44 "No aliases", l.48-50).
void another_revision(const PermissionGraphTrust &credential, const std::string &revision) {
    auto stored = expected_trust();
    stored.catalog.revision = revision;
    Database db;
    store_trust(db, stored);
    Observer observer(db.path);
    const auto before = physical(observer);
    four_unavailable(db, credential);
    require(physical(observer) == before, "No writes for another revision");
}

EffectivePermissionInput request(const PermissionCatalog &catalog, const char *op,
                                 PermissionPolicyFacts policy, std::string connector = "C1") {
    return {"A",
            "S",
            catalog,
            {PermissionOwnerState::present, std::string("O")},
            std::move(policy),
            {op, {{"provider", p1}, {"connector", std::move(connector)}}, {}}};
}
void decides(const EffectivePermissionInput &in, Outcome outcome, Reason reason, const char *what) {
    const auto decision = evaluate_effective_permission(in);
    const auto &d = decision.data();
    require(d.outcome == outcome && d.reason == reason &&
                d.catalog_revision == std::string(credential_revision) &&
                d.request.operation == in.request.operation,
            what);
}
void refuses_request(const EffectivePermissionInput &in, const char *what) {
    bool reached = false;
    try {
        (void)evaluate_effective_permission(in);
    } catch (const EffectivePermissionFailure &e) {
        reached = true;
        require(e.code() == EffectivePermissionError::invalid_request, what);
    }
    require(reached, what);
}
PermissionDelegationDecision delegate(const PermissionCatalog &catalog, const char *op,
                                      std::optional<PermissionPolicyFacts> grant = {}) {
    PermissionDelegationInput in;
    in.actor = "A";
    in.snapshot = "S";
    in.catalog = catalog;
    in.owner = {PermissionOwnerState::present, std::string("O")};
    in.delegation = {PermissionFactsState::complete,
                     {},
                     {entry(op, Effect::allow, any("provider"), any("connector"), "d1")}};
    if (grant) // Fix round 5: the GRANT facts as reloaded from the store.
        in.delegation = *grant;
    in.context = PermissionDelegationContext::individual_override;
    in.target = "A";
    in.proposed = {{op, {set("provider", p1), set("connector", "C1")}, {}}};
    return evaluate_permission_delegation(in);
}
// Fix rounds 5-6 (V1083T-1, T1083-8): one single-leaf forgery per leaf, leaf-table order.
using Forgery = std::function<void(PermissionGraphTrust &)>;
std::vector<Forgery> leaf_forgeries() {
    using Op = PermissionOperationDefinition;
    using C = PermissionOperationClass;
    using T = PermissionGraphTrust;
    const PermissionQuantityDefinition amount{"amount",
                                              "count",
                                              PermissionNumberKind::integer,
                                              PermissionRational{"0", "1"},
                                              PermissionRational{"10", "1"},
                                              15};
    std::vector<Forgery> f;
    const auto ops = expected_trust().catalog.operations;
    for (std::size_t i = 0; i < ops.size(); ++i) {
        const auto add = [&](auto change) {
            f.push_back([i, change](T &t) { change(t.catalog.operations[i]); });
        };
        const auto &d = ops[i];
        add([](Op &o) { o.operation += "x"; });
        const auto to = d.classification == C::protected_recovery ? C::protected_access_management
                                                                  : C::protected_recovery;
        add([to](Op &o) { o.classification = to; });
        for (std::size_t j = 0; j < d.resource_slots.size(); ++j)
            add([j](Op &o) { o.resource_slots[j] += "x"; });
        add([](Op &o) { o.resource_slots.push_back("x"); }); // Fix round 6: slot-list length.
        if (d.resource_slots.size() > 1)
            add([](Op &o) { std::swap(o.resource_slots[0], o.resource_slots[1]); });
        if (d.helper_target_slot)
            add([](Op &o) { o.helper_target_slot.reset(); });
        else if (!d.resource_slots.empty())
            add([](Op &o) { o.helper_target_slot = o.resource_slots[0]; });
        add([amount](Op &o) { o.quantity_slots.push_back(amount); }); // Round 6: list length.
        if (!d.quantity_slots.empty()) {
            add([](Op &o) { o.quantity_slots[0].slot += "x"; });
            add([](Op &o) { o.quantity_slots[0].unit = "s"; });
            add([](Op &o) { o.quantity_slots[0].kind = PermissionNumberKind::rational; });
            add([](Op &o) { o.quantity_slots[0].minimum = PermissionRational{"1", "1"}; });
            add([](Op &o) { o.quantity_slots[0].maximum = PermissionRational{"1", "1"}; });
            add([](Op &o) { o.quantity_slots[0].allowed_modes = 7; });
        }
    }
    for (auto b : {&T::role_edit, &T::membership_edit, &T::override_edit}) {
        const std::string other =
            (expected_trust().*b).operation == "overrides.edit" ? "members.edit" : "overrides.edit";
        f.push_back([b, other](T &t) { t.*b = {other, "account"}; });
        f.push_back([b](T &t) { (t.*b).target_slot += "x"; });
    }
    f.push_back([](T &t) { t.catalog.state = PermissionFactsState::unknown; });
    f.push_back([](T &t) { t.catalog.operations.pop_back(); });
    f.push_back([](T &t) {
        t.catalog.operations.push_back(t.catalog.operations[9]);
        t.catalog.operations.back().operation += "x";
    });
    return f;
}

class SqlitePermissionCredentialsTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void e01ProducerIsReferencePlusTwoOrderedOperations() {
        scenario([] {
            const auto produced = credential_permission_graph_trust();
            const auto expected = expected_trust();
            const auto &ops = produced.catalog.operations;
            require(produced.catalog.state == PermissionFactsState::complete &&
                        produced.catalog.revision == std::string(credential_revision) &&
                        ops.size() == 12,
                    "Exact revision token and twelve operations");
            for (std::size_t i = 0; i < 10; ++i)
                require(encoded(ops[i]) == encoded(trust().catalog.operations[i]),
                        "Reference definition byte-equal and in its position");
            for (std::size_t i = 0; i < 2; ++i)
                require(ops[10 + i].operation == std::string(operations[i]) &&
                            ops[10 + i].classification == PermissionOperationClass::ordinary &&
                            ops[10 + i].resource_slots ==
                                std::vector<std::string>{"provider", "connector"} &&
                            ops[10 + i].quantity_slots.empty() && !ops[10 + i].helper_target_slot,
                        "Appended credential operation, exact leaves and order");
            for (const auto &[got, want] :
                 {std::pair{produced.role_edit, expected.role_edit},
                  std::pair{produced.membership_edit, expected.membership_edit},
                  std::pair{produced.override_edit, expected.override_edit}})
                require(got.operation == want.operation && got.target_slot == want.target_slot,
                        "Unchanged management binding");
            require(encoded(produced) == encoded(expected), "Whole trust byte-equal");

            // Whole-token probes: each near miss changes the compared value.
            const std::array<std::pair<std::size_t, const char *>, 4> names{
                {{10, "credentials.remove.v10"},
                 {10, "credentials.remove.v"},
                 {11, "credentials.recovery-reset.v1x"},
                 {11, "credentials.recovery.v1"}}};
            for (const auto &[index, name] : names) {
                auto probe = expected;
                probe.catalog.operations[index].operation = name;
                require(encoded(probe) != encoded(produced), "Operation near miss detected");
            }
            for (const auto *revision :
                 {"permission-credentials-v1x", "permission-credentials-v"}) {
                auto probe = expected;
                probe.catalog.revision = revision;
                require(encoded(probe) != encoded(produced), "Revision near miss detected");
            }
            for (const auto *slot : {"providers", "connector "}) {
                auto probe = expected;
                probe.catalog.operations[10].resource_slots[0] = slot;
                require(encoded(probe) != encoded(produced), "Slot near miss detected");
            }
        });
    }

    void e02ReferenceStoreIsUnavailableToCredentialTrust() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            Database db; // Head revision 1 under permission-reference-v1.
            Observer observer(db.path);
            const auto before = physical(observer);
            four_unavailable(db, credential);
            require(physical(observer) == before, "No writes before synchronization");
        });
    }

    // Fix round 3 (T1083-5): a stored trust under a different revision of the same length
    // (last, first or one middle byte changed) is another revision: unavailable, no writes.
    void e02bEqualLengthRevisionNearMissesAreUnavailable() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            for (const auto *revision : {"permission-credentials-v2", "qermission-credentials-v1",
                                         "permission_credentials-v1"}) {
                auto stored = expected_trust();
                stored.catalog.revision = revision;
                require(stored.catalog.revision.size() == std::string(credential_revision).size(),
                        "Near miss keeps the revision length");
                Database db;
                store_trust(db, stored);
                Observer observer(db.path);
                const auto before = physical(observer);
                four_unavailable(db, credential);
                require(physical(observer) == before, "No writes for another revision");
            }
        });
    }

    // Fix round 4 (T1083-6): every single-byte change at positions 0-24 is another revision.
    // Uncovered gates are the stated limit in plan-507febc9-r6.md (T1083-9).
    void e02cEverySingleBytePositionIsAnotherRevision() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            const std::string name(credential_revision);
            require(name.size() == 25, "Revision literal is 25 bytes");
            for (std::size_t k = 0; k < name.size(); ++k) {
                auto revision = name;
                revision[k] = revision[k] == 'z' ? 'y' : 'z'; // Never a case-only change.
                another_revision(credential, revision);
            }
            for (std::size_t k = 0; k < name.size(); ++k) // Fix round 5 (V1083T-4): case flips.
                if (name[k] >= 'a' && name[k] <= 'z') {
                    auto revision = name;
                    revision[k] = char(name[k] - 'a' + 'A');
                    another_revision(credential, revision);
                }
        });
    }

    // Fix round 4 (T1083-6): letter case is part of the revision; no case-folded alias.
    void e02dCaseVariantsAreAnotherRevision() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            for (const auto *revision : {"Permission-credentials-v1", "PERMISSION-CREDENTIALS-V1"})
                another_revision(credential, revision);
        });
    }

    void e03SynchronizeKeepsBothChannelsByteIdentical() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            Database db;
            Observer observer(db.path);
            const auto before = physical(observer);
            db.work([&](const auto &s) {
                require(SqlitePermissionGraphUnit(s, "I", credential).synchronize_catalog(1) ==
                            PermissionGraphWrite::staged,
                        "Explicit CAS synchronization stages");
            });
            auto after = physical(observer);
            require(after.front() == SqlRow{QByteArray("I"), encoded(std::uint64_t(2)),
                                            QByteArray("O"), encoded(expected_trust())},
                    "Head r+1, same owner, independently encoded new trust");
            after.removeFirst();
            auto rows = before;
            rows.removeFirst();
            require(after == rows, "USE and GRANT role/account rows byte-identical");
            db.work([&](const auto &s) {
                const auto v = SqlitePermissionGraphUnit(s, "I", credential).load();
                require(std::holds_alternative<StoredPermissionGraph>(v), "Load now complete");
                const auto &g = std::get<StoredPermissionGraph>(v);
                require(g.revision == 2 && g.owner.account == "O" &&
                            encoded(g.catalog) == encoded(expected_trust().catalog) &&
                            encoded(g.use) == encoded(use_graph()) &&
                            encoded(g.grant) == encoded(grant_graph()),
                        "Both channels unchanged under the new catalog");
                const auto reference = trust();
                const auto rates = rates_trust();
                read_failure(SqlitePermissionGraphUnit(s, "I", reference).load(),
                             PermissionGraphFailure::unavailable, "Reference consumer excluded");
                read_failure(SqlitePermissionGraphUnit(s, "I", rates).load(),
                             PermissionGraphFailure::unavailable, "Rates consumer excluded");
            });
        });
    }

    void e04NewOperationsAreUnknownToReferenceTrust() {
        scenario([] {
            const auto reference = trust();
            Database empty(false), headed;
            for (const auto *op : operations)
                for (const auto effect : effects) {
                    const auto row =
                        with_row(entry(op, effect, set("provider", p1), set("connector", "C1")));
                    const auto in = PermissionGraphInputError::invalid_input;
                    refuses_bootstrap(empty, reference, in, row);
                    refuses(headed, reference, in, [&](auto &u) { (void)u.replace_use(1, row); });
                    refuses(headed, reference, in,
                            [&](auto &u) { (void)u.replace_grant_from_owner(1, row); });
                }
            const auto credential = credential_permission_graph_trust();
            for (const auto *op : operations)
                for (const auto effect : effects) {
                    const auto row =
                        with_row(entry(op, effect, set("provider", p1), set("connector", "C1")));
                    bootstrap_staged(credential, row, empty_graph());
                    bootstrap_staged(credential, empty_graph(), row);
                }
        });
    }

    void e05to07RoleAllowAndIndividualDenyPrecedence() {
        scenario([] {
            const auto catalog = credential_permission_graph_trust().catalog;
            for (const auto *op : operations) {
                const auto role =
                    as_role(entry(op, Effect::allow, any("provider"), any("connector")));
                PermissionPolicyFacts policy{PermissionFactsState::complete, {"R"}, {role}};
                decides(request(catalog, op, policy), Outcome::permit, Reason::role_allow,
                        "E5 role Any/Any allow");
                policy.entries.push_back(
                    entry(op, Effect::deny, any("provider"), set("connector", "C1")));
                decides(request(catalog, op, policy), Outcome::deny, Reason::individual_deny,
                        "E6 individual deny, no role fallback");
                decides(request(catalog, op, policy, "C2"), Outcome::permit, Reason::role_allow,
                        "E7 override does not cover C2");
            }
        });
    }

    void e08RemoveGrantDoesNotCoverReset() {
        scenario([] {
            const auto catalog = credential_permission_graph_trust().catalog;
            for (std::size_t i = 0; i < 2; ++i) {
                const PermissionPolicyFacts policy{
                    PermissionFactsState::complete,
                    {},
                    {entry(operations[i], Effect::allow, any("provider"), any("connector"))}};
                decides(request(catalog, operations[1 - i], policy), Outcome::deny,
                        Reason::default_deny, "Distinct remove and reset grants");
            }
        });
    }

    void e09GrantChannelAloneNeverPermitsUse() {
        scenario([] {
            const auto catalog = credential_permission_graph_trust().catalog;
            for (const auto *op : operations) {
                decides(request(catalog, op, {PermissionFactsState::complete, {}, {}}),
                        Outcome::deny, Reason::default_deny, "USE without a row denies");
                const auto d = delegate(catalog, op);
                require(d.grants == std::vector{Outcome::permit} && d.outcome == Outcome::permit &&
                            d.catalog_revision == std::string(credential_revision),
                        "GRANT authority still delegates within its bounds");
            }
        });
    }

    void e10ReceivedDelegationIsOrdinaryIndividualUse() {
        scenario([] {
            const auto catalog = credential_permission_graph_trust().catalog;
            for (const auto *op : operations) {
                require(delegate(catalog, op).outcome == Outcome::permit,
                        "Saved row lies within the grantor's GRANT bounds");
                const PermissionPolicyFacts use{
                    PermissionFactsState::complete,
                    {},
                    {entry(op, Effect::allow, set("provider", p1), set("connector", "C1"))}};
                decides(request(catalog, op, use), Outcome::permit, Reason::individual_allow,
                        "Received delegation is an individual-origin USE row");
            }
        });
    }

    // Fix round 5 (V1083T-2): E9/E10 facts stored, rows checked, decided after reloading.
    void e09e10RoundTripThroughTheStore() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            for (const auto *op : operations)
                for (const bool received : {false, true}) {
                    const auto grant =
                        with_row(entry(op, Effect::allow, any("provider"), any("connector"), "d1"));
                    const auto use = received
                                         ? with_row(entry(op, Effect::allow, set("provider", p1),
                                                          set("connector", "C1")))
                                         : empty_graph();
                    Database db(false);
                    db.work([&](const auto &s) {
                        require(SqlitePermissionGraphUnit(s, "I", credential)
                                        .bootstrap("O", use, grant) == PermissionGraphWrite::staged,
                                "Credential rows stored");
                    });
                    const auto none = encoded(std::vector<std::string>{});
                    SqlRows rows;
                    for (const auto *g : {&use, &grant})
                        if (!g->accounts[0].individual_entries.empty())
                            rows.append({QByteArray("I"), g == &use ? 0 : 1, QByteArray("A"), none,
                                         encoded(g->accounts[0].individual_entries)});
                    Observer observer(db.path);
                    auto stored = physical(observer); // Head, then no role rows, then accounts.
                    stored.removeFirst();
                    require(stored == rows, "Exact credential rows in their channels");
                    db.work([&](const auto &s) {
                        const auto v = SqlitePermissionGraphUnit(s, "I", credential).load();
                        const auto &g = std::get<StoredPermissionGraph>(v);
                        const auto facts = [](const PermissionEditableState &x) {
                            return PermissionPolicyFacts{PermissionFactsState::complete,
                                                         x.accounts[0].assigned_roles,
                                                         x.accounts[0].individual_entries};
                        };
                        decides(request(g.catalog, op, facts(g.use)),
                                received ? Outcome::permit : Outcome::deny,
                                received ? Reason::individual_allow : Reason::default_deny,
                                "Decision from the reloaded USE graph");
                        require(delegate(g.catalog, op, facts(g.grant)).outcome == Outcome::permit,
                                "Delegation within the reloaded GRANT graph");
                    });
                }
        });
    }

    void e11e12RequestShapeRefusals() {
        scenario([] {
            const auto catalog = credential_permission_graph_trust().catalog;
            const PermissionPolicyFacts none{PermissionFactsState::complete, {}, {}};
            for (const auto *op : operations) {
                const auto base = request(catalog, op, none);
                decides(base, Outcome::deny, Reason::default_deny, "Valid base request");
                for (const auto *extra : {"slot", "subject", "installation"}) {
                    auto in = base;
                    in.request.resources.push_back({extra, "X"});
                    refuses_request(in, "E11 extra non-permission slot");
                }
                for (std::size_t omitted = 0; omitted < 2; ++omitted) {
                    auto in = base;
                    in.request.resources.erase(in.request.resources.begin() + omitted);
                    refuses_request(in, "E11 missing provider or connector");
                }
                auto in = base;
                in.request.quantities.push_back({"amount", "count", {"1", "1"}});
                refuses_request(in, "E12 quantity binding");
            }
        });
    }

    void e13SameRevisionDifferentTrustIsInvalidData() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            using Change = void (*)(PermissionGraphTrust &);
            std::vector<Change> changes{
                [](PermissionGraphTrust &t) {
                    t.catalog.operations[10].resource_slots = {"connector", "provider"};
                },
                [](PermissionGraphTrust &t) {
                    t.catalog.operations[11].resource_slots = {"provider"};
                },
                [](PermissionGraphTrust &t) {
                    t.catalog.operations[10].operation = "credentials.remove.v10";
                },
                [](PermissionGraphTrust &t) {
                    std::swap(t.catalog.operations[10], t.catalog.operations[11]);
                },
                [](PermissionGraphTrust &t) { t.catalog.operations.pop_back(); },
                [](PermissionGraphTrust &t) {
                    t.catalog.operations.push_back({"credentials.rotate.v1",
                                                    PermissionOperationClass::ordinary,
                                                    {"provider", "connector"},
                                                    {},
                                                    std::nullopt});
                },
                [](PermissionGraphTrust &t) {
                    t.catalog.operations[10].classification =
                        PermissionOperationClass::protected_recovery;
                },
                [](PermissionGraphTrust &t) {
                    t.catalog.operations[10].helper_target_slot = "connector";
                },
                [](PermissionGraphTrust &t) { t.override_edit = {"members.edit", "account"}; }};
            // Fix round 1 (T1083-2): one leaf per remaining class of the plan's leaf table.
            changes.insert(
                changes.end(),
                {[](PermissionGraphTrust &t) { t.role_edit = {"overrides.edit", "account"}; },
                 [](PermissionGraphTrust &t) { t.membership_edit = {"overrides.edit", "account"}; },
                 [](PermissionGraphTrust &t) { t.override_edit.target_slot = "role"; },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[11].quantity_slots = {
                         {"amount", "count", PermissionNumberKind::integer,
                          PermissionRational{"0", "1"}, PermissionRational{"10", "1"}, 15}};
                 },
                 [](PermissionGraphTrust &t) { t.catalog.state = PermissionFactsState::unknown; },
                 // One change inside each of the ten retained definitions, in order.
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[0].quantity_slots[0].maximum =
                         PermissionRational{"9223372036854775806", "1"};
                 },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[1].resource_slots = {"installation", "timer"};
                 },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[2].resource_slots = {"installation", "source"};
                 },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[3].classification =
                         PermissionOperationClass::protected_recovery;
                 },
                 [](PermissionGraphTrust &t) { t.catalog.operations[4].resource_slots = {"role"}; },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[5].operation = "overrides.edit.v1";
                 },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[6].classification =
                         PermissionOperationClass::protected_recovery;
                 },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[7].classification =
                         PermissionOperationClass::protected_access_management;
                 },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[8].resource_slots = {"target", "timer"};
                 },
                 [](PermissionGraphTrust &t) {
                     t.catalog.operations[9].resource_slots = {"timer", "source"};
                 }});
            // Fix round 2 (T1083-4): V16, V19 and V20 are refused by shape validation, so
            // defs 1, 4 and 5 also get a shape-valid change only the same-revision rule refuses.
            // V8, V12 and V14 are also shape-refused: their groups are covered by other
            // variants or (catalog.state) have no shape-valid single-leaf change.
            changes.insert(changes.end(), {[](PermissionGraphTrust &t) {
                                               t.catalog.operations[1].resource_slots = {
                                                   "timer", "installation", "source"};
                                           },
                                           [](PermissionGraphTrust &t) {
                                               t.catalog.operations[4].classification =
                                                   PermissionOperationClass::protected_recovery;
                                           },
                                           [](PermissionGraphTrust &t) {
                                               t.catalog.operations[5].classification =
                                                   PermissionOperationClass::protected_recovery;
                                           }});
            for (const auto change : changes) {
                Database db;
                auto forged = expected_trust();
                change(forged);
                store_trust(db, forged);
                Observer observer(db.path);
                const auto before = physical(observer);
                invalid_data_both(db, credential); // Reused revision; sync never repairs.
                require(physical(observer) == before, "No writes; forged catalog retained");
            }
        });
    }

    // Fix round 5 (V1083T-1): each leaf forgery over an empty policy is invalid_data.
    void e13bLeafTableForgeriesAreInvalidData() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            Database db;
            corrupt(db.path, {"DELETE FROM subathon_permission_roles",
                              "DELETE FROM subathon_permission_accounts"});
            store_trust(db, expected_trust());
            db.work([&](const auto &s) {
                require(std::holds_alternative<StoredPermissionGraph>(
                            SqlitePermissionGraphUnit(s, "I", credential).load()),
                        "Control: the exact trust over an empty policy loads");
            });
            for (const auto &forge : leaf_forgeries()) {
                auto forged = expected_trust();
                forge(forged);
                store_trust(db, forged);
                invalid_data_both(db, credential);
            }
        });
    }

    void e14OwnerHasNoImplicitUse() {
        scenario([] {
            const auto catalog = credential_permission_graph_trust().catalog;
            for (const auto *op : operations) {
                auto in = request(catalog, op, {PermissionFactsState::complete, {}, {}});
                in.actor = "O";
                decides(in, Outcome::deny, Reason::default_deny, "Ordinary class, owner denied");
            }
        });
    }

    void e15GenericValidationIgnoresSlotDomainsWithinCodecLimits() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            const std::string long_connector(5000, 'c');
            Database shared(false);
            PermissionGraphLimits wide;
            wide.reference_bytes = 5000;
            for (const auto *op : operations)
                for (const auto effect : effects) {
                    const auto oversized = with_row(
                        entry(op, effect, any("provider"), set("connector", long_connector)));
                    const auto limit = PermissionGraphInputError::resource_limit;
                    refuses_bootstrap(shared, credential, limit, oversized);
                    const auto outside = with_row(entry(op, effect, set("provider", "\x08"),
                                                        set("connector", long_connector)));
                    bootstrap_staged(credential, outside, empty_graph(), wide);
                    bootstrap_staged(credential, empty_graph(), outside, wide);
                    // Fix round 1: oversized provider (T1083-3) and the in-domain edge
                    // control under default limits (T1083-1, ruling 1083.3).
                    const auto long_provider = with_row(
                        entry(op, effect, set("provider", long_connector), set("connector", "C1")));
                    refuses_bootstrap(shared, credential, limit, long_provider);
                    const auto edge = with_row(entry(op, effect, set("provider", "\x07"),
                                                     set("connector", std::string(4096, 'c'))));
                    bootstrap_staged(credential, edge, empty_graph());
                    bootstrap_staged(credential, empty_graph(), edge);
                }
        });
    }

    void e16RateStoreCannotSynchronize() {
        scenario([] {
            const auto credential = credential_permission_graph_trust();
            const auto rates = rates_trust();
            for (const auto channel : {0, 1})
                for (const auto effect : effects) {
                    auto rate =
                        entry("rates.override.edit.v1", effect, any("provider"), any("connector"));
                    rate.resources = {set("pair", "0000000345555200000003555344")};
                    const auto row = with_row(rate);
                    Database db(false);
                    db.work([&](const auto &s) {
                        require(SqlitePermissionGraphUnit(s, "I", rates)
                                        .bootstrap("O", channel ? empty_graph() : row,
                                                   channel ? row : empty_graph()) ==
                                    PermissionGraphWrite::staged,
                                "Rates store holding a rate row");
                    });
                    Observer observer(db.path);
                    const auto before = physical(observer);
                    store_error(db, PermissionGraphFailure::invalid_data, [&](const auto &s) {
                        (void)SqlitePermissionGraphUnit(s, "I", credential).synchronize_catalog(1);
                    });
                    require(physical(observer) == before, "No writes");
                }
        });
    }
};
} // namespace

QTEST_GUILESS_MAIN(SqlitePermissionCredentialsTests)
#include "sqlite_permission_credentials_tests.moc"
