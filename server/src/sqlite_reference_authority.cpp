// SPDX-License-Identifier: GPL-3.0-or-later
#include "application_reference_read_state.hpp"
#include "application_service_command_internal.hpp"
#include "reference_authority_values.hpp"
#include "reference_capture_codec_p.hpp"
#include "sqlite_application_hold_values.hpp"
#include "sqlite_selected_record_read.hpp"
#include "sqlite_reference_capture_read_p.hpp"
#include <QCryptographicHash>
#include <array>
#include <charconv>
#include <exception>
#include <tuple>
namespace subathon::server {

} // namespace subathon::server
#include "reference_authority_sql.hpp"
namespace subathon::server {
namespace {
using namespace reference_authority;
using namespace core;
const char *head_table = "subathon_reference_authority_head";
const char *binding_table = "subathon_reference_authority_bindings";
const char *event_table = "subathon_reference_authority_events";
const std::array<const char *, 3> operations{
    "reference.time-add.v1", "reference.application-read.v1", "reference.hold-read.v1"};
// One profile for admission and the later selected read, after callback minima.
SqliteHoldLimits historical_limits(const ReferenceAuthorityLimits &l) {
    SqliteHoldLimits hl;
    auto &bl = hl.references;
    bl.reference_bytes =
        qsizetype(std::min(l.reference_bytes, std::uint64_t(l.captures.reference_bytes)));
    bl.value_bytes = l.captures.document_bytes;
    bl.owned_bytes = l.captures.owned_bytes;
    bl.component_bytes =
        qsizetype(std::min(std::uint64_t(bl.component_bytes), l.permissions.component_bytes));
    bl.result_items = qsizetype(std::min(std::uint64_t(bl.result_items), l.result_items));
    hl.owned_bytes = l.captures.owned_bytes;
    hl.result_items = qsizetype(std::min(std::uint64_t(hl.result_items), l.result_items));
    return hl;
}
void preflight_request(const ReferenceAuthorityRequest &r, const ReferenceAuthorityLimits &l) {
    preflight(l, r);
    request_shape(r);
    if (r.use == ReferenceAuthorityUse::execute_time_add)
        return;
    const auto hl = historical_limits(l);
    try {
        hold_detail::validate_options(hl); // Also validates the nested bundle profile.
    } catch (const SqliteHoldInputFailure &) {
        throw ReferenceAuthorityInputFailure(F::invalid_data);
    }
    const auto ceiling = std::uint64_t(hl.references.reference_bytes);
    if (r.historical_operation->operation_scope.size() > ceiling ||
        r.historical_operation->operation_ref.size() > ceiling ||
        (r.historical_hold && r.historical_hold->size() > ceiling))
        throw ReferenceAuthorityInputFailure(F::resource_limit);
}
// The generic resolver contains producer exceptions. Preserve the original work
// failure across that boundary, then rethrow it before publishing any refusal.
// This adapter lives for one authentication call and owns no session or cache.
class MutationSessionAuthentication final : public CurrentSessionSource,
                                            public CurrentSessionClock {
  public:
    MutationSessionAuthentication(SqliteAccountSessionUnit &accounts, CurrentSessionClock &clock)
        : accounts_(accounts), clock_(clock) {}
    SessionLookup load_current(const SessionLookupRequest &request,
                               const SessionLimits &limits) override {
        try {
            auto loaded = accounts_.read_lifecycle_actor(request, limits);
            if (const auto *failure = std::get_if<AccountSessionReadFailure>(&loaded)) {
                switch (*failure) {
                case AccountSessionReadFailure::missing:
                    return SessionMissing{};
                case AccountSessionReadFailure::invalid_data:
                    return SessionSourceInvalidData{};
                case AccountSessionReadFailure::resource_limit:
                    return SessionSourceResourceLimit{};
                case AccountSessionReadFailure::unavailable:
                    return SessionSourceUnavailable{};
                }
                return SessionSourceUnavailable{};
            }
            return std::move(std::get<LifecycleCurrentSession>(loaded).current);
        } catch (const SqliteWorkFailure &) {
            writer_failure_ = std::current_exception();
            return SessionSourceUnavailable{};
        } catch (const AccountSessionInputFailure &failure) {
            return failure.code() == AccountSessionInputError::resource_limit
                       ? SessionLookup{SessionSourceResourceLimit{}}
                       : SessionLookup{SessionSourceUnavailable{}};
        }
    }
    SessionClockResolution sample_current() override {
        try {
            return clock_.sample_current();
        } catch (const SqliteWorkFailure &) {
            writer_failure_ = std::current_exception();
            return SessionSourceUnavailable{};
        }
    }
    void rethrow_writer_failure() const {
        if (writer_failure_)
            std::rethrow_exception(writer_failure_);
    }

  private:
    SqliteAccountSessionUnit &accounts_;
    CurrentSessionClock &clock_;
    std::exception_ptr writer_failure_;
};
PermissionPolicyFacts policy(const PermissionEditableState &g, std::string_view account,
                             const ReferenceAuthorityLimits &l) {
    Projection p{l.permissions.input_owned_bytes, l.permissions.input_items,
                 l.permissions.reference_bytes};
    p.component_bytes = l.permissions.component_bytes;
    project_policy(p, g, account);
    PermissionPolicyFacts out{PermissionFactsState::complete, {}, {}};
    const auto a = std::find_if(g.accounts.begin(), g.accounts.end(),
                                [&](const auto &v) { return v.account == account; });
    space(a->assigned_roles.size() <= out.assigned_roles.max_size());
    out.assigned_roles = a->assigned_roles;
    policy_entries(g, account, [&](const auto &e) {
        space(out.entries.size() < out.entries.max_size());
        out.entries.push_back(e);
    });
    return out;
}
struct Hash {
    QCryptographicHash hash{QCryptographicHash::Sha256};
    explicit Hash(std::string_view tag) { raw(tag); }
    void raw(std::string_view s) { hash.addData(QByteArrayView(s.data(), qsizetype(s.size()))); }
    void integer(std::uint64_t n, unsigned width) {
        std::array<char, 8> b{};
        for (unsigned i = 0; i < width; ++i)
            b[width - i - 1] = char((n >> (i * 8)) & 255);
        raw({b.data(), width});
    }
    void field(std::string_view s) {
        space(s.size() <= UINT32_MAX);
        integer(s.size(), 4);
        raw(s);
    }
    std::string finish(std::string_view tag) {
        auto b = hash.result();
        return std::string(tag) + std::string(b.constData(), std::size_t(b.size()));
    }
};
std::uint64_t source_size(const ReferenceAuthorityBinding &b, const ReferenceAuthorityLimits &l) {
    std::uint64_t n = 16;
    for (const auto &s :
         {std::string_view(b.origin.provider), std::string_view(b.origin.source_account),
          std::string_view(b.identifier_namespace)}) {
        space(s.size() <= UINT32_MAX);
        add(n, s.size(), std::min(l.reference_bytes, l.permissions.reference_bytes));
    }
    space(n <= std::string{}.max_size());
    return n;
}
std::string source(const ReferenceAuthorityBinding &b, const ReferenceAuthorityLimits &l) {
    const auto n = source_size(b, l);
    std::string out = "RSS1";
    out.reserve(std::size_t(n));
    for (const auto &s :
         {std::string_view(b.origin.provider), std::string_view(b.origin.source_account),
          std::string_view(b.identifier_namespace)}) {
        for (int shift = 24; shift >= 0; shift -= 8)
            out += char((s.size() >> shift) & 255);
        out.append(s);
    }
    return out;
}
PermissionRequest concrete(const ReferenceAuthorityBinding &b, unsigned use,
                           const ReferenceAuthorityLimits &l) {
    Projection projected{l.permissions.input_owned_bytes, l.permissions.input_items,
                         l.permissions.reference_bytes};
    projected(std::string_view(operations[use]), std::string_view("installation"), b.installation,
              std::string_view("timer"), b.timer, std::string_view("source"));
    projected.elements(3);
    projected.fixed(source_size(b, l));
    if (!use) {
        std::array<char, 20> spelling{};
        const auto end =
            std::to_chars(spelling.data(), spelling.data() + spelling.size(), b.requested_ms);
        space(end.ec == std::errc{} &&
              std::uint64_t(end.ptr - spelling.data()) <= l.permissions.component_bytes);
        projected.elements(1);
        projected(std::string_view("adjustment"), std::string_view("ms"));
        projected.fixed(std::uint64_t(end.ptr - spelling.data()) + 1);
    }
    PermissionRequest r{
        operations[use],
        {{"installation", b.installation}, {"timer", b.timer}, {"source", source(b, l)}},
        {}};
    if (!use)
        r.quantities.push_back({"adjustment", "ms", {std::to_string(b.requested_ms), "1"}});
    return r;
}
DelegatedPermissionGrant singleton(const PermissionRequest &r, const ReferenceAuthorityLimits &l) {
    Projection projected{l.permissions.input_owned_bytes, l.permissions.input_items,
                         l.permissions.reference_bytes};
    projected.component_bytes = l.permissions.component_bytes;
    projected(r.operation);
    projected.elements(r.resources.size());
    for (const auto &x : r.resources) {
        projected(x.slot, PermissionResourceMode::allowed_set, x.resource);
        projected.elements(1);
    }
    projected.elements(r.quantities.size());
    for (const auto &x : r.quantities)
        projected(x.slot, x.unit, PermissionQuantityMode::closed_interval, x.value, x.value);
    DelegatedPermissionGrant a;
    a.operation = r.operation;
    for (const auto &x : r.resources)
        a.resources.push_back({x.slot, PermissionResourceMode::allowed_set, {x.resource}});
    for (const auto &x : r.quantities)
        a.quantities.push_back(
            {x.slot, x.unit, PermissionQuantityMode::closed_interval, x.value, x.value});
    return a;
}
} // namespace
class SqliteReferenceAuthorityUnit::Impl {
  public:
    SqliteWorkSession session;
    ReferenceAuthorityLimits limits;
    PermissionGraphTrust trust = reference_permission_graph_trust();
    Impl(const SqliteWorkSession &s, ReferenceAuthorityLimits l) : session(s), limits(l) {}
    ResolvedAccountSession authenticate(const SessionLookupRequest &r, CurrentSessionClock &clock) {
        SqliteAccountSessionUnit accounts(session, {{}}, limits.accounts);
        MutationSessionAuthentication authentication(accounts, clock);
        auto result = resolve_current_account_session(r, true, authentication, authentication,
                                                      limits.sessions);
        authentication.rethrow_writer_failure();
        if (auto f = std::get_if<SessionFailure>(&result)) {
            switch (*f) {
            case SessionFailure::unavailable:
                fail(F::unavailable);
            case SessionFailure::invalid_stored_data:
                fail(F::invalid_data);
            case SessionFailure::resource_limit:
                fail(F::resource_limit);
            default:
                fail(F::denied);
            }
        }
        return std::get<ResolvedAccountSession>(std::move(result));
    }
    StoredPermissionGraph graph(std::string_view installation) {
        SqlitePermissionGraphUnit u(session, installation, trust, limits.graph);
        auto r = u.load();
        if (auto f = std::get_if<PermissionGraphFailure>(&r))
            fail(graph_failure(*f));
        return std::get<StoredPermissionGraph>(std::move(r));
    }
    std::uint64_t head(std::string_view i, std::uint64_t &bytes) {
        auto r = select(session, head_table, head_columns, "installation_ref=?", {blob(i)}, limits,
                        bytes);
        if (!r)
            return 0;
        data(view(*r, 0) == i);
        auto n = unsigned_value(*r, 1);
        data(n != 0);
        return n;
    }
    ReferenceAuthorityRecord record(std::string_view i, std::string_view k, bool output) {
        std::uint64_t selected = 0;
        auto h = head(i, selected);
        if (!h)
            fail(F::missing);
        auto b =
            select(session, binding_table, binding_columns,
                   "installation_ref=? AND capability_ref=?", {blob(i), blob(k)}, limits, selected);
        if (!b)
            fail(F::missing);
        data(view(*b, 0) == i && view(*b, 1) == k && (*b)[11].toLongLong() >= 0);
        auto created = unsigned_value(*b, 14);
        data(created && created <= h);
        auto initial =
            select(session, event_table, event_columns, "installation_ref=? AND revision=?",
                   {blob(i), u64(created)}, limits, selected);
        data(initial.has_value());
        // Seek latest revision using the compiled named index. Do not load/audit history.
        auto latest_meta = session.execute(
            {"SELECT CASE WHEN typeof(revision)='blob' AND length(revision)=8 THEN revision ELSE "
             "NULL END FROM main.subathon_reference_authority_events WHERE installation_ref=? AND "
             "capability_ref=? ORDER BY revision DESC LIMIT 1",
             {blob(i), blob(k)}});
        data(latest_meta.size() == 1 && !latest_meta[0][0].isNull());
        auto revbytes = latest_meta[0][0].toByteArray();
        std::optional<SqlRow> latest;
        if (revbytes == u64(created))
            latest = *initial;
        else
            latest =
                select(session, event_table, event_columns, "installation_ref=? AND revision=?",
                       {blob(i), revbytes}, limits, selected);
        data(latest.has_value());
        auto revision = unsigned_value(*latest, 2);
        data(revision >= created && revision <= h);
        for (const auto *r : {&*initial, &*latest})
            data(view(*r, 0) == i && view(*r, 1) == k);
        data((*initial)[3].toLongLong() == 0 && view(*initial, 4) == view(*b, 12));
        data(revision == created || (*latest)[3].toLongLong() != 0);
        if (output) {
            Projection p{limits.result_bytes, limits.result_items, limits.reference_bytes};
            for (int j = 0; j < 14; ++j) {
                if (j == 11)
                    p.fixed(8);
                else
                    p(view(*b, j));
            }
            p.fixed(24 + 1 + 8);
            p(view(*latest, 4), view(*latest, 5), view(*latest, 6));
        }
        ReferenceAuthorityRecord r;
        r.binding = {text(*b, 0),  text(*b, 1),          text(*b, 2),
                     text(*b, 3),  text(*b, 4),          text(*b, 5),
                     text(*b, 6),  text(*b, 7),          {text(*b, 8), text(*b, 9)},
                     text(*b, 10), (*b)[11].toLongLong()};
        r.original_author = text(*b, 12);
        r.execution_account = text(*b, 13);
        r.created_revision = created;
        r.state_revision = revision;
        r.head_revision = h;
        r.state = ReferenceAuthorityState((*latest)[3].toLongLong());
        r.actor = text(*latest, 4);
        r.session = text(*latest, 5);
        r.session_revision = text(*latest, 6);
        r.authenticated_utc_ms = (*latest)[7].toLongLong();
        return r;
    }
    bool enabled(const StoredPermissionGraph &g, std::string_view a, F absent = F::invalid_data) {
        auto it = std::find_if(g.current_accounts.begin(), g.current_accounts.end(),
                               [&](const auto &x) { return x.current.account_ref == a; });
        if (it == g.current_accounts.end())
            fail(absent);
        return it->current.application_access_enabled;
    }
    void management(const StoredPermissionGraph &g, std::string_view actor,
                    const PermissionRequest &r) {
        Projection projection{limits.permissions.input_owned_bytes, limits.permissions.input_items,
                              limits.permissions.reference_bytes};
        projection.component_bytes = limits.permissions.component_bytes;
        projection(actor, std::string_view("current"), g.catalog, g.owner);
        project_policy(projection, g.use, actor);
        projection(r);
        EffectivePermissionInput in{std::string(actor),           "current", g.catalog, g.owner,
                                    policy(g.use, actor, limits), r};
        if (evaluate_effective_permission(in, limits.permissions).data().outcome !=
            PermissionOutcome::permit)
            fail(F::denied);
    }
    void authority(const StoredPermissionGraph &g, const ReferenceAuthorityBinding &b,
                   std::string_view a, std::string_view e, unsigned use, bool author = true) {
        auto r = concrete(b, use, limits);
        auto action = singleton(r, limits);
        Projection projection{limits.permissions.input_owned_bytes, limits.permissions.input_items,
                              limits.permissions.reference_bytes};
        projection.component_bytes = limits.permissions.component_bytes;
        projection(a, std::string_view("current"), g.catalog, g.owner);
        if (author) {
            project_policy(projection, g.use, a);
            project_policy(projection, g.grant, a);
        } else {
            project_policy(projection, g.grant, a);
            projection(PermissionDelegationContext::automation_authorization, e);
        }
        projection.elements(1);
        projection(action);
        if (author) {
            if (!enabled(g, a) || !enabled(g, e))
                fail(F::denied);
            PermissionAutomationInput in{std::string(a),
                                         "current",
                                         g.catalog,
                                         g.owner,
                                         policy(g.use, a, limits),
                                         policy(g.grant, a, limits),
                                         {action}};
            auto result = revalidate_permission_automation(in, limits.permissions);
            if (result.actions[0].disposition != PermissionAutomationDisposition::authorized)
                fail(F::denied);
            management(g, e, r);
        } else {
            PermissionDelegationInput in{std::string(a),
                                         "current",
                                         g.catalog,
                                         g.owner,
                                         policy(g.grant, a, limits),
                                         PermissionDelegationContext::automation_authorization,
                                         std::string(e),
                                         {action}};
            if (evaluate_permission_delegation(in, limits.permissions).outcome !=
                PermissionOutcome::permit)
                fail(F::denied);
        }
    }
    void capacity(std::uint64_t head, std::uint64_t bytes) {
        space(head != UINT64_MAX && bytes <= limits.mutation_bytes && limits.result_bytes >= 8);
    }
    void advance(std::string_view i, std::uint64_t expected) {
        (void)session.execute({"UPDATE main.subathon_reference_authority_head SET revision=? WHERE "
                               "installation_ref=? AND revision=?",
                               {u64(expected + 1), blob(i), u64(expected)}});
        auto changed = session.execute({"SELECT changes()", {}});
        data(changed.size() == 1 && changed[0][0].toLongLong() == 1);
    }
    void event(std::string_view i, std::string_view k, std::uint64_t revision,
               ReferenceAuthorityState state, const ResolvedAccountSession &a) {
        (void)session.execute(
            {"INSERT INTO main.subathon_reference_authority_events VALUES(?,?,?,?,?,?,?,?)",
             {blob(i), blob(k), u64(revision), int(state), blob(a.account_ref), blob(a.session_ref),
              blob(a.record_revision_ref), qlonglong(a.authenticated_utc_ms)}});
    }
    std::uint64_t event_bytes(std::string_view i, std::string_view k,
                              const ResolvedAccountSession &a) {
        Projection p{limits.mutation_bytes, limits.result_items, limits.reference_bytes};
        p(i, k, a.account_ref, a.session_ref, a.record_revision_ref);
        p.fixed(17);
        return p.bytes;
    }
    ReferenceAuthorityFacts resolve(const ReferenceAuthorityRequest &);
};
SqliteReferenceAuthorityUnit::SqliteReferenceAuthorityUnit(const SqliteWorkSession &s,
                                                           ReferenceAuthorityLimits l) {
    valid_limits(l);
    impl_ = std::make_unique<Impl>(s, l);
}
SqliteReferenceAuthorityUnit::~SqliteReferenceAuthorityUnit() = default;
ReferenceAuthorityWrite SqliteReferenceAuthorityUnit::bootstrap(const SessionLookupRequest &r,
                                                                CurrentSessionClock &clock) {
    preflight(impl_->limits, r.installation_ref, std::uint64_t(0), std::uint64_t(0),
              std::uint64_t(0), std::uint64_t(0));
    return guarded<ReferenceAuthorityWrite>([&]() -> ReferenceAuthorityWrite {
        auto a = impl_->authenticate(r, clock);
        auto g = impl_->graph(r.installation_ref);
        if (g.owner.account != a.account_ref)
            fail(F::denied);
        impl_->management(g, a.account_ref, {"access.manage", {}, {}});
        std::uint64_t bytes = 0;
        if (impl_->head(r.installation_ref, bytes))
            fail(F::collision);
        impl_->capacity(0, r.installation_ref.size() + 8);
        (void)impl_->session.execute(
            {"INSERT INTO main.subathon_reference_authority_head VALUES(?,?)",
             {blob(r.installation_ref), u64(1)}});
        return ReferenceAuthorityStaged{1};
    });
}
ReferenceAuthorityWrite SqliteReferenceAuthorityUnit::enroll(const SessionLookupRequest &r,
                                                             CurrentSessionClock &clock,
                                                             std::uint64_t expected,
                                                             const ReferenceAuthorityBinding &b,
                                                             std::string_view e) {
    preflight(impl_->limits, r.installation_ref, std::uint64_t(0), std::uint64_t(0),
              std::uint64_t(0), std::uint64_t(0), expected, b, e);
    if (b.requested_ms < 0)
        throw ReferenceAuthorityInputFailure(F::invalid_data);
    return guarded<ReferenceAuthorityWrite>([&]() -> ReferenceAuthorityWrite {
        auto a = impl_->authenticate(r, clock);
        if (b.installation != a.installation_ref)
            fail(F::denied);
        auto g = impl_->graph(b.installation);
        std::uint64_t selected = 0;
        auto h = impl_->head(b.installation, selected);
        if (!h)
            fail(F::missing);
        if (h != expected)
            fail(F::stale);
        auto old = select(impl_->session, binding_table, binding_columns,
                          "installation_ref=? AND capability_ref=?",
                          {blob(b.installation), blob(b.capability)}, impl_->limits, selected);
        if (old)
            fail(F::collision);
        if (b.origin.provider != "synthetic.reference.v1")
            fail(F::unavailable);
        if (!impl_->enabled(g, e, F::missing))
            fail(F::denied);
        impl_->management(g, a.account_ref, {"overrides.edit", {{"account", std::string(e)}}, {}});
        for (unsigned n = 0; n < 3; ++n)
            impl_->authority(g, b, a.account_ref, e, n);
        Projection p{impl_->limits.mutation_bytes, impl_->limits.result_items,
                     impl_->limits.reference_bytes};
        p(b, a.account_ref, e);
        p.fixed(8);
        p(b.installation);
        p.fixed(8);
        p.fixed(impl_->event_bytes(b.installation, b.capability, a));
        impl_->capacity(h, p.bytes);
        impl_->advance(b.installation, h);
        (void)impl_->session.execute(
            {"INSERT INTO main.subathon_reference_authority_bindings "
             "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
             {blob(b.installation), blob(b.capability), blob(b.principal), blob(b.rule),
              blob(b.rule_version), blob(b.action), blob(b.action_version), blob(b.timer),
              blob(b.origin.provider), blob(b.origin.source_account), blob(b.identifier_namespace),
              qlonglong(b.requested_ms), blob(a.account_ref), blob(e), u64(h + 1)}});
        impl_->event(b.installation, b.capability, h + 1, ReferenceAuthorityState::pending, a);
        return ReferenceAuthorityStaged{h + 1};
    });
}
ReferenceAuthorityWrite SqliteReferenceAuthorityUnit::set_state(const SessionLookupRequest &r,
                                                                CurrentSessionClock &clock,
                                                                std::uint64_t expected,
                                                                std::string_view k,
                                                                ReferenceAuthorityState target) {
    preflight(impl_->limits, r.installation_ref, std::uint64_t(0), std::uint64_t(0),
              std::uint64_t(0), std::uint64_t(0), expected, k, target);
    if (target != ReferenceAuthorityState::authorized && target != ReferenceAuthorityState::revoked)
        throw ReferenceAuthorityInputFailure(F::invalid_data);
    return guarded<ReferenceAuthorityWrite>([&]() -> ReferenceAuthorityWrite {
        auto a = impl_->authenticate(r, clock);
        auto g = impl_->graph(r.installation_ref);
        std::uint64_t bytes = 0;
        auto h = impl_->head(r.installation_ref, bytes);
        if (!h)
            fail(F::missing);
        if (h != expected)
            fail(F::stale);
        auto rec = impl_->record(r.installation_ref, k, false);
        if (g.owner.account != a.account_ref)
            fail(F::denied);
        impl_->management(g, a.account_ref, {"access.manage", {}, {}});
        for (unsigned n = 0; n < 3; ++n) {
            impl_->authority(g, rec.binding, a.account_ref, rec.execution_account, n, false);
            if (target == ReferenceAuthorityState::authorized)
                impl_->authority(g, rec.binding, rec.original_author, rec.execution_account, n);
        }
        auto count = impl_->event_bytes(r.installation_ref, k, a);
        add(count, r.installation_ref.size() + 8, impl_->limits.mutation_bytes);
        impl_->capacity(h, count);
        impl_->advance(r.installation_ref, h);
        impl_->event(r.installation_ref, k, h + 1, target, a);
        return ReferenceAuthorityStaged{h + 1};
    });
}
ReferenceAuthorityRead SqliteReferenceAuthorityUnit::read(std::string_view i, std::string_view k) {
    preflight(impl_->limits, i, k);
    return guarded<ReferenceAuthorityRead>(
        [&]() -> ReferenceAuthorityRead { return impl_->record(i, k, true); });
}
} // namespace subathon::server

namespace subathon::server {
namespace {
bool same_principal(const ApplicationPrincipalBinding &a, const ApplicationPrincipalBinding &b) {
    return a.kind == b.kind && a.installation_ref == b.installation_ref &&
           a.principal_ref == b.principal_ref;
}
void match_registry(const ReferenceAuthorityRecord &rec, const ReferenceAuthorityRequest &q) {
    const auto &b = rec.binding;
    const auto &x = q.captured;
    const auto &r = x.rule;
    data(b.installation == x.installation_ref && b.installation == q.principal.installation_ref &&
         same_principal(q.principal, r.automation) && b.principal == q.principal.principal_ref &&
         b.capability == r.automation_capability_ref && b.rule == r.rule_ref &&
         b.rule_version == r.rule_version_ref && b.action == r.action_ref &&
         b.action_version == r.action_version_ref && b.timer == r.timer_ref &&
         b.origin == x.source.origin && b.identifier_namespace == x.source.identifier_namespace &&
         b.requested_ms == r.add_ms);
}
void match_execution(const ReferenceExecutionBinding &a, const ReferenceExecutionBinding &b) {
    data(a.execution_context_ref == b.execution_context_ref &&
         a.arrival_context_ref == b.arrival_context_ref &&
         a.installation_ref == b.installation_ref && a.source == b.source &&
         a.receipt_id == b.receipt_id && a.contribution_id == b.contribution_id &&
         a.plan.plan_ref == b.plan.plan_ref && a.plan.revision == b.plan.revision &&
         reference_capture_read::same_rule(a.rule, b.rule));
}
// Admit and decode the complete selected historical closure before owning or
// decoding its retained SAC1 command. Historical facts never grant authority.
void historical(const SqliteWorkSession &s, const ReferenceAuthorityRequest &q,
                const ReferenceAuthorityLimits &l) {
    if (q.use == ReferenceAuthorityUse::execute_time_add)
        return;
    const auto &key = *q.historical_operation;
    const auto hl = historical_limits(l); // Validated before any SQL by preflight_request.
    const auto &bl = hl.references;
    auto check_failure = [](selected_record_read::Failure f) {
        if (f == selected_record_read::Failure::missing)
            fail(F::missing);
        if (f == selected_record_read::Failure::resource_limit)
            fail(F::resource_limit);
        fail(F::invalid_data);
    };
    std::optional<RecordedApplicationBundle> application;
    std::optional<ApplicationHoldView> hold;
    const ApplicationEnvelope *retained_command;
    if (q.use == ReferenceAuthorityUse::disclose_application) {
        auto result = selected_record_read::read_application(s, key, bl);
        if (auto f = std::get_if<selected_record_read::Failure>(&result))
            check_failure(*f);
        application = std::move(std::get<RecordedApplicationBundle>(result));
        const auto &intent = application->intent;
        data(intent.operation.operation_scope == key.operation_scope &&
             intent.operation.operation_ref == key.operation_ref &&
             intent.receipt_id == q.captured.receipt_id &&
             intent.contribution_id == std::optional<ContributionId>{q.captured.contribution_id} &&
             intent.plan.plan_ref == q.captured.plan.plan_ref &&
             intent.plan.revision == q.captured.plan.revision);
        retained_command = &intent.choices;
    } else {
        auto result = selected_record_read::read_hold(s, *q.historical_hold, hl);
        if (auto f = std::get_if<selected_record_read::Failure>(&result))
            check_failure(*f);
        hold = std::move(std::get<ApplicationHoldView>(result));
        const auto &cause = hold->cause;
        data(cause.command.operation.operation_scope == key.operation_scope &&
             cause.command.operation.operation_ref == key.operation_ref &&
             cause.source.receipt_id == q.captured.receipt_id &&
             std::holds_alternative<ContributionId>(cause.source.subject.id) &&
             std::get<ContributionId>(cause.source.subject.id) == q.captured.contribution_id &&
             cause.plan_evidence.plan &&
             cause.plan_evidence.plan->plan_ref == q.captured.plan.plan_ref &&
             cause.plan_evidence.plan->revision == q.captured.plan.revision &&
             cause.source.arrival_context_ref == q.captured.arrival_context_ref);
        retained_command = &cause.command.intent;
    }
    ApplicationServiceLimits sl;
    sl.reference_bytes = qsizetype(l.reference_bytes);
    sl.storage_document_bytes = l.captures.document_bytes;
    sl.intermediate_owned_bytes = l.captures.owned_bytes;
    sl.intermediate_items = qsizetype(l.result_items);
    OriginalApplicationCommand command;
    try {
        command = service_detail::decode_retained_command(*retained_command, sl);
    } catch (const ApplicationServiceInputFailure &e) {
        if (e.error() == ApplicationServiceInputError::result_limit)
            fail(F::resource_limit);
        fail(F::invalid_data);
    }
    data(command.operation.operation_scope == key.operation_scope &&
         command.operation.operation_ref == key.operation_ref &&
         command.receipt_id == q.captured.receipt_id &&
         command.contribution_id == std::optional<ContributionId>{q.captured.contribution_id} &&
         command.plan.plan_ref == q.captured.plan.plan_ref &&
         command.plan.revision == q.captured.plan.revision &&
         same_principal(command.principal, q.principal) && command.choices.size() == 1);
    const auto &c = command.choices[0];
    data(c.format_ref == "subathon.reference.execution-ref.v1");
    // SRF1 is a structural pointer to the immutable execution context, never a permit.
    auto b = std::string_view(c.document.constData(), std::size_t(c.document.size()));
    data(b.size() >= 8 && b.substr(0, 4) == "SRF1");
    std::uint32_t len = 0;
    for (unsigned char v : b.substr(4, 4))
        len = (len << 8) | v;
    data(b.size() - 8 == len && b.substr(8) == q.captured.execution_context_ref);
}
} // namespace
ReferenceAuthorityFacts
SqliteReferenceAuthorityUnit::Impl::resolve(const ReferenceAuthorityRequest &q) {
    data(q.principal.installation_ref == q.captured.installation_ref &&
         q.principal.installation_ref == q.captured.rule.automation.installation_ref);
    auto rec =
        record(q.principal.installation_ref, q.captured.rule.automation_capability_ref, false);
    match_registry(rec, q);
    Projection capture_key{std::uint64_t(limits.captures.owned_bytes), 0,
                           std::uint64_t(limits.captures.reference_bytes)};
    capture_key(q.captured.installation_ref, q.captured.source);
    ReferenceCaptureKey key{q.captured.installation_ref, q.captured.source};
    try {
        const auto execution = reference_capture_read::find_execution(session, limits.captures, key);
        if (!execution)
            fail(F::missing);
        match_execution(*execution, q.captured);
    } catch (reference_capture_read::Failure failure) {
        fail(failure == reference_capture_read::Failure::resource_limit ? F::resource_limit
                                                                       : F::invalid_data);
    }
    auto g = graph(rec.binding.installation);
    if (rec.state != ReferenceAuthorityState::authorized || !enabled(g, rec.original_author) ||
        !enabled(g, rec.execution_account))
        fail(F::denied);
    auto request = concrete(rec.binding, unsigned(q.use), limits);
    auto action = singleton(request, limits);
    Hash ah("RAA1");
    ah.field(rec.binding.installation);
    ah.integer(rec.head_revision, 8);
    ah.field(rec.binding.capability);
    ah.integer(rec.created_revision, 8);
    ah.integer(rec.state_revision, 8);
    ah.integer(unsigned(rec.state), 1);
    ah.field(rec.original_author);
    ah.field(rec.execution_account);
    auto automation = ah.finish("RAA1");
    Hash ph("RAR1");
    ph.field(g.installation);
    ph.integer(g.revision, 8);
    ph.field(g.catalog.revision);
    ph.field(*g.owner.account);
    ph.field(g.current_installation.current.session_epoch_ref);
    ph.field(g.current_installation.revision_ref);
    space(g.current_accounts.size() <= UINT32_MAX);
    ph.integer(g.current_accounts.size(), 4);
    for (const auto &a : g.current_accounts) {
        ph.field(a.current.account_ref);
        ph.field(a.current.session_epoch_ref);
        ph.field(a.revision_ref);
        ph.integer(a.current.application_access_enabled, 1);
    }
    ph.field(automation);
    auto revision = ph.finish("RAR1");
    // Project the WHOLE facts, including every repeated source, policy and snapshot
    // before materializing the three expanded policies or the returned facts.
    Projection p{limits.result_bytes, limits.result_items, limits.reference_bytes};
    p(q, rec, revision, automation);
    p(rec.original_author, revision, g.catalog, g.owner);
    project_policy(p, g.use, rec.original_author);
    project_policy(p, g.grant, rec.original_author);
    p.elements(1);
    p(action);
    p(rec.execution_account, revision, g.catalog, g.owner);
    project_policy(p, g.use, rec.execution_account);
    p(request);
    Projection author_input{limits.permissions.input_owned_bytes, limits.permissions.input_items,
                            limits.permissions.reference_bytes};
    author_input.component_bytes = limits.permissions.component_bytes;
    author_input(rec.original_author, revision, g.catalog, g.owner);
    project_policy(author_input, g.use, rec.original_author);
    project_policy(author_input, g.grant, rec.original_author);
    author_input.elements(1);
    author_input(action);
    Projection execution_input{limits.permissions.input_owned_bytes, limits.permissions.input_items,
                               limits.permissions.reference_bytes};
    execution_input.component_bytes = limits.permissions.component_bytes;
    execution_input(rec.execution_account, revision, g.catalog, g.owner);
    project_policy(execution_input, g.use, rec.execution_account);
    execution_input(request);
    ReferenceAuthorityFacts out;
    out.original_author_input = {rec.original_author,
                                 revision,
                                 g.catalog,
                                 g.owner,
                                 policy(g.use, rec.original_author, limits),
                                 policy(g.grant, rec.original_author, limits),
                                 {std::move(action)}};
    out.permission_input = {rec.execution_account,
                            revision,
                            g.catalog,
                            g.owner,
                            policy(g.use, rec.execution_account, limits),
                            std::move(request)};
    auto authorized =
        revalidate_permission_automation(out.original_author_input, limits.permissions);
    if (authorized.actions[0].disposition != PermissionAutomationDisposition::authorized ||
        evaluate_effective_permission(out.permission_input, limits.permissions).data().outcome !=
            PermissionOutcome::permit)
        fail(F::denied);
    historical(session, q, limits);
    out.binding = q;
    out.registry = std::move(rec);
    out.permission_revision_ref = std::move(revision);
    out.automation_revision_ref = std::move(automation);
    return out;
}
ReferenceAuthorityResolution
SqliteReferenceAuthorityUnit::resolve(const ReferenceAuthorityRequest &r) {
    preflight_request(r, impl_->limits);
    return {guarded<std::variant<ReferenceAuthorityFacts, F>>(
        [&]() -> std::variant<ReferenceAuthorityFacts, F> { return impl_->resolve(r); })};
}
SqliteReferenceAuthoritySource::SqliteReferenceAuthoritySource(ReferenceAuthorityLimits l)
    : limits_(l) {
    valid_limits(l);
}
ReferenceAuthorityResolution
SqliteReferenceAuthoritySource::resolve(const ApplicationReferenceReadView &v,
                                        const ReferenceAuthorityRequest &r) {
    return v.resolve_reference_authority(r, limits_);
}
ReferenceAuthorityResolution
ApplicationReferenceReadView::resolve_reference_authority(const ReferenceAuthorityRequest &r,
                                                          const ReferenceAuthorityLimits &l) const {
    valid_limits(l);
    preflight_request(r, l);
    auto state = state_.lock();
    if (!state || !state->active)
        throw ApplicationReferenceViewFailure(ApplicationReferenceViewError::expired_callback);
    if (QThread::currentThread() != state->owner)
        throw ApplicationReferenceViewFailure(ApplicationReferenceViewError::wrong_thread);
    auto selected = l;
    selected.reference_bytes =
        std::min(l.reference_bytes, std::uint64_t(state->limits.reference_bytes));
    selected.captures.reference_bytes =
        std::min(l.captures.reference_bytes, state->limits.reference_bytes);
    selected.captures.document_bytes =
        std::min(l.captures.document_bytes, state->limits.document_bytes);
    selected.result_bytes =
        std::min(l.result_bytes, std::uint64_t(state->intermediate_owned_bytes));
    selected.result_items = std::min(l.result_items, std::uint64_t(state->intermediate_items));
    return SqliteReferenceAuthorityUnit(state->session, selected).resolve(r);
}
} // namespace subathon::server
