// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-002 (#262) T2 rig: the ACCESS-008 rig (real store, writer, host, crypto and login
// owner) with a test LifecycleUnitSource playing composition (262.11, 262.12). The host owns the
// Q-bound ports; this source gives it one unit per work and maps settlement to settle_mint.
// Expected values come from the contracts and the case table, never from the owner or host.
#pragma once
#include "../../access_008/support.hpp"
#include "session_lifecycle_p.hpp"

#include <subathon/server/sqlite_account_sessions.hpp>

namespace session002 {
using namespace access008;
using Source = subathon::server::LifecycleSourceFailure;
using Write = subathon::server::LifecycleWriteResult;
using Result = subathon::server::SessionLifecycleCompletion;
using Meta = subathon::server::SessionCredentialMetadata;
using Clock = std::shared_ptr<CurrentSessionClock>;
using Reserve = std::variant<ll::ReservedLogin, Category>;

// The full current facts of account A read in the work's own session (LA l.443-446).
inline CompleteLocalCredentialFacts current_in(const SqliteWorkSession &s) {
    const auto q = [&](const char *sql) { return s.execute({QString::fromLatin1(sql), {}}); };
    const auto a = q("SELECT account_ref,application_access_enabled,session_epoch_ref,revision_ref "
                     "FROM subathon_accounts WHERE account_ref=X'41'");
    const auto i = q("SELECT installation_ref,session_epoch_ref,revision_ref FROM "
                     "subathon_account_installation");
    const auto c = q("SELECT revision_ref,encoded_verifier FROM subathon_local_credentials WHERE "
                     "account_ref=X'41'");
    require(a.size() == 1 && i.size() == 1 && c.size() == 1, "In-work current facts of A");
    const auto key = text(a[0][0]), inst = text(i[0][0]);
    return {{inst, {key, text(c[0][0]), text(c[0][1])}},
            {{inst, key, text(a[0][2]), a[0][1].toInt() == 1}, text(a[0][3])},
            {{inst, text(i[0][1])}, text(i[0][2])},
            // LC l.32 nonempty references; LC l.610-612 base actor's synthetic snapshot `p`.
            "p"};
}
// Counts every UTC sample the owner takes through the host's execution clock (LA l.411-413).
struct Counted final : CurrentSessionClock {
    Clock inner;
    int calls = 0;
    explicit Counted(Clock c) : inner(std::move(c)) {}
    SessionClockResolution sample_current() override {
        ++calls;
        return inner ? inner->sample_current() : SessionClockResolution{SessionSourceUnavailable{}};
    }
};
struct Composition;
struct Unit final : SessionLifecycleUnit {
    Composition &c;
    SqliteWorkSession s;
    SqliteAccountSessionUnit store;
    std::shared_ptr<Counted> clock;
    auth::LifecycleWorkIdentity id;
    ll::AcceptedLogin *login = nullptr;
    std::optional<ll::ReservedLogin> held;
    Unit(Composition &comp, const SqliteWorkSession &session, AccountSessionReadScope scope,
         Clock execution, auth::LifecycleWorkIdentity identity)
        : c(comp), s(session), store(s, scope),
          clock(std::make_shared<Counted>(std::move(execution))), id(identity) {}
    LifecycleRead<std::monostate> check_ingress(const LifecycleIngressBinding &) override {
        return std::monostate{};
    }
    LifecycleRead<LifecycleCurrentSession> load_actor(const SessionLookupRequest &) override {
        return Source::unavailable;
    }
    LifecycleRead<CurrentAcceptanceFacts> load_accepted(std::string_view attempt) override;
    LifecycleRead<SessionLifetimePolicy> load_lifetime_policy() override {
        return SessionLifetimePolicy{"P"};
    }
    LifecycleRead<LifecycleRecordIdentity>
    new_record_identity(std::optional<std::string_view>) override {
        return LifecycleRecordIdentity{"S" + std::to_string(id.work),
                                       "R" + std::to_string(id.work)};
    }
    LifecycleRead<std::monostate> check_access(const LifecycleAccessRequest &) override {
        return Source::unavailable;
    }
    LifecycleRead<CompleteSessionFacts> load_selected(std::string_view, std::string_view,
                                                      std::string_view) override {
        return Source::unavailable;
    }
    LifecycleRead<LifecyclePageFacts> load_page(std::string_view, std::string_view,
                                                const std::optional<std::string> &,
                                                std::uint64_t) override {
        return Source::unavailable;
    }
    Write insert_session(const SessionRecordFacts &r, SessionRetention t,
                         const AcceptedSessionAuthentication &a) override;
    Write replace_session(const SessionRecordFacts &, const SessionRecordFacts &, SessionRetention,
                          const AcceptedSessionAuthentication *) override {
        return Write::stale;
    }
    Write revoke_session(const SessionRecordFacts &, std::string_view) override {
        return Write::stale;
    }
};
// Test composition: logins by Q correlation (or by attempt, `by_attempt`), the owner to ask
// (switchable for the restart row) and every observation the rows read.
struct Composition final : auth::LifecycleUnitSource {
    std::vector<ll::AcceptedLogin> *logins = nullptr;
    ll::LocalLoginOwner *owner = nullptr;
    std::map<std::uint64_t, std::size_t> requests; // LifecycleBinding::request -> login index
    bool by_attempt = false;
    SessionLifecycleLimits limits;
    std::function<void(Unit &)> after_reserve, before_mutation, after_insert;
    int units = 0, samples = 0, writes = 0;
    std::vector<Reserve> reserved;
    std::vector<std::optional<Category>> revalidated;
    std::map<std::uint64_t, ll::MintReservation> reservations; // work -> reservation
    std::vector<std::pair<std::uint64_t, TransactionOutcome>> settles;
    std::unique_ptr<SessionLifecycleUnit>
    bind_unit(const SqliteWorkContext &, const SqliteWorkSession &s, const SessionLifecycleLimits &,
              Clock execution, const auth::LifecycleWorkIdentity &id) override {
        AccountSessionReadScope scope{};
        scope.read_scope_ref.fill(std::uint8_t(++units));
        return std::make_unique<Unit>(*this, s, scope, std::move(execution), id);
    }
    void settle(const auth::LifecycleWorkIdentity &id,
                const SqliteWorkResult &w) noexcept override {
        settles.emplace_back(id.work, w.transaction);
        if (const auto f = reservations.find(id.work); f != reservations.end())
            owner->settle_mint(f->second, w);
    }
    ll::AcceptedLogin *find(const auth::LifecycleWorkIdentity &id, std::string_view attempt) {
        if (by_attempt) {
            for (auto &l : *logins)
                if (same_token(l.attempt_ref(), attempt))
                    return &l;
            return nullptr;
        }
        const auto f = requests.find(id.request);
        return f == requests.end() ? nullptr : &logins->at(f->second);
    }
};
inline LifecycleRead<CurrentAcceptanceFacts> Unit::load_accepted(std::string_view attempt) {
    login = c.find(id, attempt);
    if (!login)
        return Source::missing;
    auto got = c.owner->reserve_mint(*login, id.work, attempt, current_in(s), *clock, c.limits);
    c.samples += clock->calls;
    c.reserved.push_back(got);
    if (const auto *r = std::get_if<ll::ReservedLogin>(&got)) {
        held = *r;
        c.reservations[id.work] = r->reservation;
        if (c.after_reserve)
            c.after_reserve(*this);
        return r->facts;
    }
    return std::get<Category>(got) == Category::unavailable ? Source::unavailable : Source::stale;
}
inline Write Unit::insert_session(const SessionRecordFacts &r, SessionRetention t,
                                  const AcceptedSessionAuthentication &a) {
    if (c.before_mutation)
        c.before_mutation(*this);
    const auto again = c.owner->revalidate_mint(*login, *held, current_in(s));
    c.revalidated.push_back(again);
    if (again)
        return Write::stale;
    ++c.writes;
    const auto w = store.insert_session(r, t, a);
    if (c.after_insert)
        c.after_insert(*this);
    return w;
}
// The private emitter: counts, keeps the last token only for the no-leak scan, answers `mode`.
struct Emitter final : SessionCredentialEmitter {
    CredentialPublication mode = CredentialPublication::handed_to_emitter;
    bool fail = false;
    int calls = 0;
    std::string token;
    std::optional<Meta> sent;
    CredentialPublication publish(std::span<const char, 64> t, const Meta &m,
                                  SessionClockSample) override {
        ++calls;
        token.assign(t.data(), t.size());
        sent = m;
        if (fail)
            throw std::runtime_error("Emitter lost");
        return mode;
    }
};
} // namespace session002
