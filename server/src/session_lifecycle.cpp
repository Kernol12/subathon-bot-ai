// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-002 lifecycle service: docs/contracts/session-lifecycle-v1.md (LC) §§1–8.
#include "session_lifecycle_p.hpp"

#include <sodium.h>
#include <subathon/server/sqlite_account_sessions.hpp>

#include <QCoreApplication>
#include <QMetaType>
#include <QThread>
#include <QVariant>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <limits>
#include <new>
#include <type_traits>

namespace subathon::server {
namespace lifecycle_detail {
// The private 64-byte lowerhex bearer. Wiped on destruction; never copied (LC §3).
struct Secret final {
    std::array<char, 64> hex{};
    Secret() = default;
    Secret(const Secret &) = delete;
    Secret &operator=(const Secret &) = delete;
    ~Secret() { sodium_memzero(hex.data(), hex.size()); }
};
// The staged reply and, for credential operations only, its one secret owner.
struct Staged final {
    SessionLifecycleReply reply;
    std::shared_ptr<Secret> secret;
};
// The exact registered private writer value (LC §7). Copies share one Staged value.
struct Envelope final {
    std::uint64_t work = 0;
    std::shared_ptr<const Staged> staged;
};
} // namespace lifecycle_detail

namespace {
using lifecycle_detail::Envelope;
using lifecycle_detail::Secret;
using lifecycle_detail::Staged;
using F = LifecycleFailure;
using Source = LifecycleSourceFailure;
using Refusal = std::optional<F>;

// Thrown inside the body only, to stop at the first applicable stage failure (LC §4).
struct Refused final {
    F failure;
};
[[noreturn]] void refuse(F f) { throw Refused{f}; }

std::atomic<std::uint64_t> next_work{0};
// libsodium is initialized once at program start, as it recommends; its own setup draws are
// not candidate draws. Each candidate still checks sodium_init before use (mint below).
[[maybe_unused]] const int sodium_at_start = sodium_init();

// Budget B of LC §3: strings count their bytes, enums/bools 1, i64/u64 8, digests 32.
struct Budget {
    const SessionLifecycleLimits &limits;
    std::uint64_t total = 0;
    bool over = false;
    void add(std::uint64_t n) {
        if (n > std::numeric_limits<std::uint64_t>::max() - total)
            over = true;
        else
            total += n;
    }
    void ref(std::string_view s) {
        if (s.size() > limits.reference_bytes)
            over = true;
        add(s.size());
    }
    void refs(std::initializer_list<std::string_view> list) {
        for (auto s : list)
            ref(s);
    }
    void record(const SessionRecordFacts &r) {
        refs({r.installation_ref, r.account_ref, r.session_ref, r.installation_epoch_ref,
              r.account_epoch_ref, r.record_revision_ref});
        add(32 + 1 + 24);
    }
    void account(const CurrentAccountFacts &a) {
        refs({a.installation_ref, a.account_ref, a.session_epoch_ref});
        add(1);
    }
    void installation(const CurrentInstallationFacts &i) {
        refs({i.installation_ref, i.session_epoch_ref});
    }
    void complete(const CompleteSessionFacts &c) {
        record(c.session);
        account(c.account);
        installation(c.installation);
        ref(c.snapshot_ref);
    }
    [[nodiscard]] bool fits(std::uint64_t limit) const { return !over && total <= limit; }
};

bool valid_retention(SessionRetention r) {
    return r == SessionRetention::normal || r == SessionRetention::remembered;
}
bool valid_state(SessionRecordState s) {
    return s == SessionRecordState::active || s == SessionRecordState::revoked;
}
bool any_empty(std::initializer_list<std::string_view> list) {
    return std::any_of(list.begin(), list.end(), [](auto s) { return s.empty(); });
}
bool credential_command(const SessionLifecycleCommand &c) {
    return std::holds_alternative<IssueAccountSession>(c) ||
           std::holds_alternative<RotateAccountSession>(c) ||
           std::holds_alternative<ReauthenticateAccountSession>(c);
}

// LC §3: every lifecycle limit positive, <=SIZE_MAX and <=PTRDIFF_MAX, with checked sums.
bool valid_limits(const SessionLifecycleLimits &l) {
    constexpr auto cap = std::min<std::uint64_t>(
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()),
        static_cast<std::uint64_t>(std::numeric_limits<std::ptrdiff_t>::max()));
    for (auto v : {l.reference_bytes, l.request_bytes, l.source_bytes, l.result_bytes, l.page_rows})
        if (!v || v > cap)
            return false;
    if (l.reference_bytes > std::string{}.max_size() || l.page_rows >= cap ||
        l.page_rows + 1 > std::vector<SessionRecordFacts>{}.max_size())
        return false;
    // request + 5*source + 2*result without overflow.
    if (l.source_bytes > cap / 5 || l.result_bytes > cap / 2)
        return false;
    const auto five = l.source_bytes * 5, two = l.result_bytes * 2;
    if (five > cap - two || l.request_bytes > cap - five - two)
        return false;
    // The nested supplier profile under its own rules (session-resolution-v1).
    const auto &r = l.resolution;
    constexpr auto size_max = std::numeric_limits<std::size_t>::max();
    if (!r.reference_bytes || !r.owned_bytes || r.reference_bytes >= size_max ||
        r.reference_bytes > std::string{}.max_size() ||
        r.owned_bytes > std::min<std::uint64_t>(UINT64_MAX, size_max) / 3)
        return false;
    const auto &p = l.permission;
    for (auto v : {p.reference_bytes, p.component_bytes, p.input_items, p.input_owned_bytes,
                   p.result_items, p.result_owned_bytes})
        if (!v || v > cap)
            return false;
    return true;
}

void actor_budget(Budget &b, const LifecycleActor &a) {
    b.refs({a.ingress.installation_ref, a.ingress.policy_revision_ref});
    b.add(32);
}
// Complete request B including its variant tag (LC §3, §9 literal budgets).
Budget request_budget(const SessionLifecycleLimits &l, const SessionLifecycleCommand &c) {
    Budget b{l};
    b.add(1);
    std::visit(
        [&](const auto &v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, IssueAccountSession>) {
                b.refs({v.ingress.installation_ref, v.ingress.policy_revision_ref,
                        v.accepted_attempt_ref});
                b.add(1);
            } else if constexpr (std::is_same_v<T, ReauthenticateAccountSession>) {
                actor_budget(b, v.actor);
                b.ref(v.accepted_attempt_ref);
                b.add(1);
            } else if constexpr (std::is_same_v<T, RevokeAccountSession>) {
                actor_budget(b, v.actor);
                b.refs({v.target_account_ref, v.target_session_ref});
            } else if constexpr (std::is_same_v<T, InspectAccountSessions>) {
                actor_budget(b, v.actor);
                b.ref(v.target_account_ref);
                b.add(1);
                if (v.after_session_ref)
                    b.ref(*v.after_session_ref);
                b.add(8);
            } else if constexpr (std::is_same_v<T, RevokeOwnSession>) {
                actor_budget(b, v.actor);
                b.ref(v.target_session_ref);
            } else if constexpr (std::is_same_v<T, InspectOwnSessions>) {
                actor_budget(b, v.actor);
                b.add(1);
                if (v.after_session_ref)
                    b.ref(*v.after_session_ref);
                b.add(8);
            } else {
                actor_budget(b, v.actor);
            }
        },
        c);
    return b;
}
bool actor_shape(const LifecycleActor &a) {
    return !any_empty({a.ingress.installation_ref, a.ingress.policy_revision_ref});
}
// LC §4 stage 1 shape: invalid tag, empty required field, present-empty cursor, bad page size.
bool request_shape(const SessionLifecycleLimits &l, const SessionLifecycleCommand &c) {
    return std::visit(
        [&](const auto &v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, IssueAccountSession>) {
                return !any_empty({v.ingress.installation_ref, v.ingress.policy_revision_ref,
                                   v.accepted_attempt_ref}) &&
                       valid_retention(v.retention);
            } else if constexpr (std::is_same_v<T, ReauthenticateAccountSession>) {
                return actor_shape(v.actor) && !v.accepted_attempt_ref.empty() &&
                       valid_retention(v.retention);
            } else if constexpr (std::is_same_v<T, RevokeAccountSession>) {
                return actor_shape(v.actor) &&
                       !any_empty({v.target_account_ref, v.target_session_ref});
            } else if constexpr (std::is_same_v<T, InspectAccountSessions>) {
                return actor_shape(v.actor) && !v.target_account_ref.empty() &&
                       (!v.after_session_ref || !v.after_session_ref->empty()) && v.page_size > 0 &&
                       v.page_size <= l.page_rows;
            } else if constexpr (std::is_same_v<T, RevokeOwnSession>) {
                return actor_shape(v.actor) && !v.target_session_ref.empty();
            } else if constexpr (std::is_same_v<T, InspectOwnSessions>) {
                return actor_shape(v.actor) &&
                       (!v.after_session_ref || !v.after_session_ref->empty()) && v.page_size > 0 &&
                       v.page_size <= l.page_rows;
            } else {
                return actor_shape(v.actor);
            }
        },
        c);
}

// LC §2 closed translation. `allowed` lists the method's permitted refusals mapped to `as`.
F translate(Source s, std::initializer_list<Source> allowed = {}, F as = F::unavailable) {
    switch (s) {
    case Source::unavailable:
        return F::unavailable;
    case Source::invalid_data:
        return F::invalid_stored_data;
    case Source::resource_limit:
        return F::resource_limit;
    default:
        return std::find(allowed.begin(), allowed.end(), s) != allowed.end() ? as : F::unavailable;
    }
}
template <class T>
T take(LifecycleRead<T> &&read, std::initializer_list<Source> allowed = {}, F as = F::unavailable) {
    if (auto *v = std::get_if<T>(&read))
        return std::move(*v);
    if (auto *s = std::get_if<Source>(&read))
        refuse(translate(*s, allowed, as));
    refuse(F::unavailable);
}

// Samples the bound execution clock at most once; later reads reuse that sample (LC §4).
class ExecutionClock final : public CurrentSessionClock {
  public:
    explicit ExecutionClock(std::shared_ptr<CurrentSessionClock> inner)
        : inner_(std::move(inner)) {}
    SessionClockResolution sample_current() override {
        if (!sample_)
            sample_ = inner_ ? inner_->sample_current()
                             : SessionClockResolution{SessionSourceUnavailable{}};
        return *sample_;
    }
    [[nodiscard]] std::optional<std::int64_t> now() const {
        if (!sample_)
            return std::nullopt;
        if (const auto *s = std::get_if<SessionClockSample>(&*sample_))
            return s->now_utc_ms;
        return std::nullopt;
    }

  private:
    std::shared_ptr<CurrentSessionClock> inner_;
    std::optional<SessionClockResolution> sample_;
};

// Hands the already loaded actor facts to the unchanged supplier resolution (SR §3).
class LoadedActor final : public CurrentSessionSource {
  public:
    explicit LoadedActor(const CompleteSessionFacts &facts) : facts_(facts) {}
    SessionLookup load_current(const SessionLookupRequest &, const SessionLimits &) override {
        return facts_;
    }

  private:
    const CompleteSessionFacts &facts_;
};

// Full-domain checked expiry: start + positive U64 duration within i64 (LC §3).
std::optional<std::int64_t> checked_expiry(std::int64_t start, std::uint64_t duration) {
    const auto room = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) -
                      static_cast<std::uint64_t>(start);
    if (duration > room)
        return std::nullopt;
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(start) + duration);
}

// One candidate with the supplier's selected primitives and frame (SR §2, LC §3).
std::optional<F> mint(Secret &secret, AccountSessionDigest &digest) {
    struct Scratch {
        std::array<unsigned char, 32> raw{};
        std::array<unsigned char, 60> frame{};
        ~Scratch() {
            sodium_memzero(raw.data(), raw.size());
            sodium_memzero(frame.data(), frame.size());
        }
    } scratch;
    const int initialized = sodium_init();
    if (initialized != 0 && initialized != 1)
        return F::unavailable;
    randombytes_buf(scratch.raw.data(), scratch.raw.size());
    static constexpr char prefix[] = "subathon.account-session.v1";
    static_assert(sizeof(prefix) == 28);
    std::memcpy(scratch.frame.data(), prefix, sizeof(prefix));
    std::copy(scratch.raw.begin(), scratch.raw.end(), scratch.frame.begin() + sizeof(prefix));
    if (crypto_generichash(digest.data(), digest.size(), scratch.frame.data(), scratch.frame.size(),
                           nullptr, 0) != 0)
        return F::unavailable;
    static constexpr char digits[] = "0123456789abcdef";
    for (std::size_t at = 0; at < scratch.raw.size(); ++at) {
        secret.hex[at * 2] = digits[scratch.raw[at] >> 4];
        secret.hex[at * 2 + 1] = digits[scratch.raw[at] & 15];
    }
    return std::nullopt;
}

bool ordered_times(const SessionRecordFacts &r) {
    return r.lifetime_started_utc_ms <= r.authenticated_utc_ms &&
           r.authenticated_utc_ms < r.expires_utc_ms;
}
// One selected record with its linked parents, as LC §4 stage 6 validates it.
bool linked(const CompleteSessionFacts &c, std::string_view installation,
            std::string_view account) {
    const auto &r = c.session;
    return !any_empty({r.installation_ref, r.account_ref, r.session_ref, r.installation_epoch_ref,
                       r.account_epoch_ref, r.record_revision_ref, c.account.installation_ref,
                       c.account.account_ref, c.account.session_epoch_ref,
                       c.installation.installation_ref, c.installation.session_epoch_ref,
                       c.snapshot_ref}) &&
           valid_state(r.state) && ordered_times(r) && r.installation_ref == installation &&
           r.account_ref == account && c.account.installation_ref == installation &&
           c.account.account_ref == account && c.installation.installation_ref == installation;
}

// Shared by the body and its matching completion; owns every dependency reference.
struct State final {
    using Execution =
        std::pair<std::unique_ptr<SessionLifecycleUnit>, std::shared_ptr<CurrentSessionClock>>;
    std::uint64_t work;
    // The private port bindings, reached only through the service (friend of the ports).
    std::function<Execution(const SqliteWorkContext &, const SqliteWorkSession &)> bind_execution;
    std::function<std::shared_ptr<CurrentSessionClock>()> bind_publication;
    SessionLifecycleLimits limits;
    SessionLifecycleCommand command;
    SessionCredentialEmitter *emitter;
    SessionLifecycleService::Completion completion;
    Refusal failure;
    std::int64_t executed_utc_ms = 0;
    bool completed = false;
};

class Execution final {
  public:
    Execution(State &state, SessionLifecycleUnit &unit, ExecutionClock &clock)
        : st_(state), unit_(unit), clock_(clock) {}

    // Runs LC §4 stages 2–7 on the bound unit; returns the staged reply or throws Refused.
    std::shared_ptr<Staged> run() {
        std::visit([&](const auto &c) { ingress(ingress_of(c)); }, st_.command);
        return std::visit([&](const auto &c) { return operation(c); }, st_.command);
    }

  private:
    static const LifecycleIngressBinding &ingress_of(const IssueAccountSession &c) {
        return c.ingress;
    }
    template <class C> static const LifecycleIngressBinding &ingress_of(const C &c) {
        return c.actor.ingress;
    }
    void ingress(const LifecycleIngressBinding &binding) {
        (void)take(unit_.check_ingress(binding));
    }

    // Stage 3: one load by the original digest, then the unchanged supplier §3 order.
    LifecycleCurrentSession actor(const LifecycleActor &a) {
        auto loaded = take(unit_.load_actor({a.ingress.installation_ref, a.original_digest}),
                           {Source::missing}, F::authentication_required);
        Budget b{st_.limits};
        b.add(2);
        b.complete(loaded.current);
        if (!b.fits(st_.limits.source_bytes))
            refuse(F::resource_limit);
        if (!valid_retention(loaded.retention))
            refuse(F::invalid_stored_data);
        LoadedActor source(loaded.current);
        const auto resolved =
            resolve_current_account_session({a.ingress.installation_ref, a.original_digest}, false,
                                            source, clock_, st_.limits.resolution);
        if (const auto *failure = std::get_if<SessionFailure>(&resolved)) {
            switch (*failure) {
            case SessionFailure::missing:
            case SessionFailure::revoked:
            case SessionFailure::expired:
                refuse(F::authentication_required);
            case SessionFailure::fresh_authentication_required:
                refuse(F::fresh_authentication_required);
            case SessionFailure::invalid_stored_data:
                refuse(F::invalid_stored_data);
            case SessionFailure::resource_limit:
                refuse(F::resource_limit);
            default:
                refuse(F::unavailable);
            }
        }
        // The fixed resolved actor must fit the second result allowance (LC §3).
        const auto &r = std::get<ResolvedAccountSession>(resolved);
        Budget fixed{st_.limits};
        fixed.refs({r.installation_ref, r.account_ref, r.session_ref, r.record_revision_ref,
                    r.snapshot_ref});
        fixed.add(17);
        if (!fixed.fits(st_.limits.result_bytes))
            refuse(F::resource_limit);
        st_.executed_utc_ms = clock_.now().value_or(0);
        return loaded;
    }

    // Stage 6 identity: one candidate, validated before any projection (LC 406–408).
    LifecycleRecordIdentity identity(std::optional<std::string_view> session,
                                     std::string_view old_revision) {
        auto id = take(unit_.new_record_identity(session));
        Budget b{st_.limits};
        b.add(1);
        b.refs({id.session_ref, id.record_revision_ref});
        if (!b.fits(st_.limits.source_bytes))
            refuse(F::resource_limit);
        if (any_empty({id.session_ref, id.record_revision_ref}) ||
            (session && (id.session_ref != *session || id.record_revision_ref == old_revision)))
            refuse(F::invalid_stored_data);
        return id;
    }
    void project(Budget reply) {
        if (!reply.fits(st_.limits.result_bytes))
            refuse(F::resource_limit);
    }
    static Budget credential_reply(const SessionLifecycleLimits &l, const SessionRecordFacts &r) {
        Budget b{l};
        b.add(1);
        b.refs({r.installation_ref, r.account_ref, r.session_ref, r.record_revision_ref});
        b.add(1 + 24);
        return b;
    }
    void staged(LifecycleWriteResult w) {
        if (w == LifecycleWriteResult::stale)
            refuse(F::stale_session);
        if (w != LifecycleWriteResult::staged)
            refuse(F::unavailable);
    }
    static SessionCredentialMetadata metadata(const SessionRecordFacts &r,
                                              SessionRetention retention) {
        return {r.installation_ref,     r.account_ref,   r.session_ref,
                r.record_revision_ref,  retention,       r.lifetime_started_utc_ms,
                r.authenticated_utc_ms, r.expires_utc_ms};
    }
    std::shared_ptr<Staged> credential(const SessionRecordFacts &r, SessionRetention retention) {
        auto staged = std::make_shared<Staged>();
        staged->secret = std::move(secret_);
        staged->reply = metadata(r, retention);
        return staged;
    }
    // Generates the one candidate after projection and before staging (LC §4 stage 7).
    AccountSessionDigest candidate() {
        secret_ = std::make_shared<Secret>();
        AccountSessionDigest digest{};
        if (const auto failure = mint(*secret_, digest))
            refuse(*failure);
        return digest;
    }

    std::shared_ptr<Staged> operation(const IssueAccountSession &c) {
        // Stage 4: the actual accepted login, its links, revisions and freshness.
        auto facts =
            take(unit_.load_accepted(c.accepted_attempt_ref),
                 {Source::missing, Source::denied, Source::stale}, F::stale_authentication);
        const auto &a = facts.accepted;
        Budget b{st_.limits};
        b.add(1);
        b.refs({a.installation_ref, a.account_ref, a.attempt_ref, a.installation_epoch_ref,
                a.account_epoch_ref, a.account_revision_ref, a.authenticator_revision_ref,
                a.acceptance_revision_ref});
        b.add(1 + 8);
        b.account(facts.account);
        b.installation(facts.installation);
        b.refs({facts.account_revision_ref, facts.authenticator_revision_ref,
                facts.acceptance_revision_ref, facts.snapshot_ref});
        if (!b.fits(st_.limits.source_bytes))
            refuse(F::resource_limit);
        if ((a.method != AcceptedSignInMethod::local_password &&
             a.method != AcceptedSignInMethod::verified_twitch) ||
            any_empty({a.installation_ref, a.account_ref, a.attempt_ref, a.installation_epoch_ref,
                       a.account_epoch_ref, a.account_revision_ref, a.authenticator_revision_ref,
                       a.acceptance_revision_ref, facts.account.installation_ref,
                       facts.account.account_ref, facts.account.session_epoch_ref,
                       facts.installation.installation_ref, facts.installation.session_epoch_ref,
                       facts.account_revision_ref, facts.authenticator_revision_ref,
                       facts.acceptance_revision_ref, facts.snapshot_ref}) ||
            facts.account.installation_ref != a.installation_ref ||
            facts.account.account_ref != a.account_ref ||
            facts.installation.installation_ref != a.installation_ref)
            refuse(F::invalid_stored_data);
        // Verified Twitch has no implemented provider owner (LC 271–273).
        if (a.method != AcceptedSignInMethod::local_password)
            refuse(F::unavailable);
        if (a.installation_ref != c.ingress.installation_ref ||
            a.attempt_ref != c.accepted_attempt_ref || !facts.account.application_access_enabled ||
            a.installation_epoch_ref != facts.installation.session_epoch_ref ||
            a.account_epoch_ref != facts.account.session_epoch_ref ||
            a.account_revision_ref != facts.account_revision_ref ||
            a.authenticator_revision_ref != facts.authenticator_revision_ref ||
            a.acceptance_revision_ref != facts.acceptance_revision_ref)
            refuse(F::stale_authentication);
        // One execution sample; ordered full-domain age, inclusive 300000 ms (LC §3).
        (void)clock_.sample_current();
        const auto now = clock_.now();
        if (!now || *now < a.accepted_utc_ms)
            refuse(F::unavailable);
        if (static_cast<std::uint64_t>(*now) - static_cast<std::uint64_t>(a.accepted_utc_ms) >
            300000)
            refuse(F::stale_authentication);
        st_.executed_utc_ms = *now;
        // Stage 6: complete current lifetime policy and the checked chosen expiry.
        const auto policy = take(unit_.load_lifetime_policy());
        Budget p{st_.limits};
        p.add(1 + 16);
        p.ref(policy.revision_ref);
        if (!p.fits(st_.limits.source_bytes))
            refuse(F::resource_limit);
        if (policy.revision_ref.empty() || !policy.normal_ms || !policy.remembered_ms)
            refuse(F::invalid_stored_data);
        const auto expires =
            checked_expiry(*now, c.retention == SessionRetention::remembered ? policy.remembered_ms
                                                                             : policy.normal_ms);
        if (!expires)
            refuse(F::expiry_not_representable);
        const auto id = identity(std::nullopt, {});
        SessionRecordFacts record{a.installation_ref,
                                  a.account_ref,
                                  id.session_ref,
                                  facts.installation.session_epoch_ref,
                                  facts.account.session_epoch_ref,
                                  id.record_revision_ref,
                                  {},
                                  SessionRecordState::active,
                                  *now,
                                  *now,
                                  *expires};
        Budget proposed{st_.limits};
        proposed.record(record);
        if (!proposed.fits(st_.limits.source_bytes))
            refuse(F::resource_limit);
        project(credential_reply(st_.limits, record));
        record.digest = candidate();
        // The original acceptance stays as accepted (LC 429–434); the store rechecks fences.
        staged(unit_.insert_session(record, c.retention, a));
        return credential(record, c.retention);
    }

    std::shared_ptr<Staged> operation(const RotateAccountSession &c) {
        const auto loaded = actor(c.actor);
        const auto &old = loaded.current.session;
        const auto id = identity(old.session_ref, old.record_revision_ref);
        auto replacement = old;
        replacement.record_revision_ref = id.record_revision_ref;
        Budget proposed{st_.limits};
        proposed.record(replacement);
        if (!proposed.fits(st_.limits.source_bytes))
            refuse(F::resource_limit);
        project(credential_reply(st_.limits, replacement));
        replacement.digest = candidate();
        staged(unit_.replace_session(old, replacement, loaded.retention, nullptr));
        return credential(replacement, loaded.retention);
    }

    // Q3 is after the MVP (DY = A): fresh-sign-in renewal stays visibly unavailable.
    std::shared_ptr<Staged> operation(const ReauthenticateAccountSession &) {
        refuse(F::unavailable);
    }

    std::shared_ptr<Staged> revoke(const SessionRecordFacts &target) {
        if (target.state == SessionRecordState::revoked) {
            auto staged = std::make_shared<Staged>();
            staged->reply =
                SessionRevocationMetadata{target.installation_ref, target.account_ref,
                                          target.session_ref, target.record_revision_ref};
            return staged;
        }
        const auto id = identity(target.session_ref, target.record_revision_ref);
        Budget reply{st_.limits};
        reply.add(1);
        reply.refs({target.installation_ref, target.account_ref, target.session_ref,
                    id.record_revision_ref});
        project(reply);
        staged(unit_.revoke_session(target, id.record_revision_ref));
        auto staged = std::make_shared<Staged>();
        staged->reply = SessionRevocationMetadata{target.installation_ref, target.account_ref,
                                                  target.session_ref, id.record_revision_ref};
        return staged;
    }

    std::shared_ptr<Staged> operation(const LogoutAccountSession &c) {
        const auto loaded = actor(c.actor);
        return revoke(loaded.current.session);
    }

    // Stage 5: authority before any selected lookup. Q5 (permission-based access to other
    // accounts) is after the MVP (DY = A) and stays visibly unavailable.
    void self_only(const LifecycleCurrentSession &actor, std::string_view target_account) {
        if (target_account != actor.current.session.account_ref)
            refuse(F::unavailable);
    }

    std::shared_ptr<Staged> operation(const RevokeAccountSession &c) {
        const auto loaded = actor(c.actor);
        self_only(loaded, c.target_account_ref);
        return revoke_selected(loaded, c.target_session_ref);
    }
    std::shared_ptr<Staged> operation(const RevokeOwnSession &c) {
        return revoke_selected(actor(c.actor), c.target_session_ref);
    }
    // The selected session of the actor's own account, in the actor's installation.
    std::shared_ptr<Staged> revoke_selected(const LifecycleCurrentSession &loaded,
                                            const std::string &target_session) {
        const auto &installation = loaded.current.session.installation_ref;
        const auto &account = loaded.current.session.account_ref;
        auto selected = take(unit_.load_selected(installation, account, target_session),
                             {Source::missing}, F::selected_target_missing);
        Budget b{st_.limits};
        b.add(1);
        b.complete(selected);
        if (!b.fits(st_.limits.source_bytes))
            refuse(F::resource_limit);
        if (!linked(selected, installation, account) ||
            selected.session.session_ref != target_session)
            refuse(F::invalid_stored_data);
        return revoke(selected.session);
    }

    std::shared_ptr<Staged> operation(const InspectAccountSessions &c) {
        const auto loaded = actor(c.actor);
        self_only(loaded, c.target_account_ref);
        return inspect(loaded, c.after_session_ref, c.page_size);
    }
    std::shared_ptr<Staged> operation(const InspectOwnSessions &c) {
        return inspect(actor(c.actor), c.after_session_ref, c.page_size);
    }
    // One page of the actor's own account, in the actor's installation.
    std::shared_ptr<Staged> inspect(const LifecycleCurrentSession &loaded,
                                    const std::optional<std::string> &after,
                                    std::uint64_t page_size) {
        const auto &self = loaded.current.session;
        const auto &installation = self.installation_ref;
        const auto &account = self.account_ref;
        auto page = take(unit_.load_page(installation, account, after, page_size),
                         {Source::missing}, F::selected_target_missing);
        Budget b{st_.limits};
        b.add(1);
        b.account(page.account);
        b.installation(page.installation);
        b.ref(page.snapshot_ref);
        for (const auto &r : page.sessions)
            b.record(r);
        if (!b.fits(st_.limits.source_bytes))
            refuse(F::resource_limit);
        // Validate the complete page, probe included, before classifying any row (LC §6).
        if (page.sessions.size() > page_size + 1 ||
            any_empty({page.account.installation_ref, page.account.account_ref,
                       page.account.session_epoch_ref, page.installation.installation_ref,
                       page.installation.session_epoch_ref, page.snapshot_ref}) ||
            page.account.installation_ref != installation || page.account.account_ref != account ||
            page.installation.installation_ref != installation)
            refuse(F::invalid_stored_data);
        const std::string *previous = after ? &*after : nullptr;
        for (const auto &r : page.sessions) {
            if (any_empty({r.installation_ref, r.account_ref, r.session_ref,
                           r.installation_epoch_ref, r.account_epoch_ref, r.record_revision_ref}) ||
                !valid_state(r.state) || !ordered_times(r) || r.installation_ref != installation ||
                r.account_ref != account || (previous && !(*previous < r.session_ref)))
                refuse(F::invalid_stored_data);
            previous = &r.session_ref;
        }
        const auto shown = std::min<std::size_t>(page.sessions.size(), page_size);
        const bool more = page.sessions.size() > page_size;
        Budget reply{st_.limits};
        reply.add(1);
        reply.refs({installation, account, page.snapshot_ref});
        reply.add(8);
        for (std::size_t i = 0; i < shown; ++i) {
            reply.refs({page.sessions[i].session_ref, page.sessions[i].record_revision_ref});
            reply.add(2 + 24);
        }
        reply.add(1);
        if (more)
            reply.ref(page.sessions[shown - 1].session_ref);
        project(reply);
        const auto now = st_.executed_utc_ms;
        SessionInspectionPage out{installation, account, page.snapshot_ref, now, {}, {}};
        out.sessions.reserve(shown);
        for (std::size_t i = 0; i < shown; ++i) {
            const auto &r = page.sessions[i];
            auto state = InspectedSessionState::active;
            if (r.state == SessionRecordState::revoked ||
                !page.account.application_access_enabled ||
                r.account_epoch_ref != page.account.session_epoch_ref ||
                r.installation_epoch_ref != page.installation.session_epoch_ref)
                state = InspectedSessionState::revoked;
            else if (now >= r.expires_utc_ms)
                state = InspectedSessionState::expired;
            else if (now < r.authenticated_utc_ms || now < r.lifetime_started_utc_ms)
                refuse(F::unavailable);
            out.sessions.push_back(
                {r.session_ref, r.record_revision_ref, state,
                 r.installation_ref == self.installation_ref && r.session_ref == self.session_ref,
                 r.lifetime_started_utc_ms, r.authenticated_utc_ms, r.expires_utc_ms});
        }
        if (more)
            out.next_after_session_ref = out.sessions.back().session_ref;
        auto staged = std::make_shared<Staged>();
        staged->reply = std::move(out);
        return staged;
    }

    State &st_;
    SessionLifecycleUnit &unit_;
    ExecutionClock &clock_;
    std::shared_ptr<Secret> secret_;
};

F stored_failure(AccountSessionReadFailure f) {
    switch (f) {
    case AccountSessionReadFailure::invalid_data:
        return F::invalid_stored_data;
    case AccountSessionReadFailure::resource_limit:
        return F::resource_limit;
    default:
        return F::unavailable;
    }
}

// The prepared body: one begin, one bound unit, one commit or rollback (LC §7).
QVariant body(const std::shared_ptr<State> &st, const SqliteWorkContext &context) {
    const auto session = context.begin();
    std::shared_ptr<Staged> result;
    Refusal refused;
    {
        std::unique_ptr<SessionLifecycleUnit> unit;
        std::shared_ptr<CurrentSessionClock> clock;
        try {
            std::tie(unit, clock) = st->bind_execution(context, session);
            if (!unit)
                refuse(F::unavailable);
            ExecutionClock execution(std::move(clock));
            result = Execution(*st, *unit, execution).run();
        } catch (const Refused &r) {
            refused = r.failure;
        } catch (const SqliteWorkFailure &) {
            throw;
        } catch (const AccountSessionStorageFailure &e) {
            refused = stored_failure(e.code());
        } catch (const AccountSessionInputFailure &e) {
            refused = e.code() == AccountSessionInputError::resource_limit ? F::resource_limit
                                                                           : F::unavailable;
        } catch (...) {
            // Allocation and unclassified exceptions; actual writer errors kept their truth.
            refused = F::unavailable;
        }
        // The unit and execution clock are released here, before the terminal control.
    }
    if (refused) {
        st->failure = refused;
        session.rollback();
        return {};
    }
    session.commit();
    return QVariant::fromValue(Envelope{st->work, std::move(result)});
}

// Only committed + none + the exact matching envelope proceeds (LC §7 table).
std::shared_ptr<const Staged> matching(const State &st, const std::optional<QVariant> &value) {
    if (!value || value->metaType() != QMetaType::fromType<Envelope>())
        return {};
    const auto &envelope = *static_cast<const Envelope *>(value->constData());
    if (envelope.work != st.work || !envelope.staged)
        return {};
    const auto &reply = envelope.staged->reply;
    const bool kind = std::visit(
        [&](const auto &c) {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, InspectAccountSessions> ||
                          std::is_same_v<T, InspectOwnSessions>)
                return std::holds_alternative<SessionInspectionPage>(reply);
            else if constexpr (std::is_same_v<T, LogoutAccountSession> ||
                               std::is_same_v<T, RevokeAccountSession> ||
                               std::is_same_v<T, RevokeOwnSession>)
                return std::holds_alternative<SessionRevocationMetadata>(reply);
            else
                return std::holds_alternative<SessionCredentialMetadata>(reply);
        },
        st.command);
    const bool secret = bool(envelope.staged->secret) == credential_command(st.command);
    return kind && secret ? envelope.staged : nullptr;
}

// LC §8: one independent publication sample, then at most one synchronous emission.
void publish(State &st, const Staged &staged, SessionLifecycleCompletion &out) {
    const auto &meta = std::get<SessionCredentialMetadata>(staged.reply);
    auto &secret = *staged.secret;
    struct Wipe {
        Secret &s;
        ~Wipe() { sodium_memzero(s.hex.data(), s.hex.size()); }
    } wipe{secret};
    std::shared_ptr<CurrentSessionClock> clock;
    try {
        clock = st.bind_publication();
    } catch (...) {
    }
    if (!clock) {
        out.failure = F::unavailable;
        return;
    }
    SessionClockResolution sample = SessionSourceUnavailable{};
    try {
        sample = clock->sample_current();
    } catch (...) {
    }
    const auto *now = std::get_if<SessionClockSample>(&sample);
    if (!now || now->now_utc_ms < meta.authenticated_utc_ms ||
        now->now_utc_ms < meta.lifetime_started_utc_ms || now->now_utc_ms < st.executed_utc_ms ||
        now->now_utc_ms >= meta.expires_utc_ms) {
        out.failure = F::unavailable;
        return;
    }
    auto handed = CredentialPublication::delivery_unknown;
    try {
        handed = st.emitter->publish(std::span<const char, 64>(secret.hex), meta, *now);
    } catch (...) {
        handed = CredentialPublication::delivery_unknown;
    }
    if (handed != CredentialPublication::handed_to_emitter) {
        out.publication = CredentialPublication::delivery_unknown;
        out.failure = F::unavailable;
        return;
    }
    out.publication = handed;
    out.failure.reset();
    out.reply = meta;
}

void complete(State &st, SqliteWorkResult result) {
    if (std::exchange(st.completed, true))
        return;
    const bool credential = credential_command(st.command);
    SessionLifecycleCompletion out{result.transaction, result.error, st.failure, std::nullopt,
                                   credential ? CredentialPublication::suppressed
                                              : CredentialPublication::not_requested};
    if (result.transaction == TransactionOutcome::committed && result.error == WorkError::none) {
        const auto staged = matching(st, result.value);
        result.value.reset();
        if (!staged)
            out.failure = F::unavailable;
        else if (credential)
            publish(st, *staged, out);
        else {
            out.failure.reset();
            out.reply = staged->reply;
        }
    }
    result.value.reset();
    auto completion = std::move(st.completion);
    completion(std::move(out));
}

bool owner_thread() {
    // The service has no owner member of its own; it prepares on the application's Qt
    // command/state thread, which owns the writer and the host.
    const auto *app = QCoreApplication::instance();
    return app && QThread::currentThread() == app->thread();
}
} // namespace

SessionLifecyclePreparationFailure::SessionLifecyclePreparationFailure(StorageError code)
    : std::runtime_error("Session preparation failed"), code_(code) {}
StorageError SessionLifecyclePreparationFailure::code() const noexcept { return code_; }

SessionLifecycleInputFailure::SessionLifecycleInputFailure(LifecycleFailure code)
    : std::runtime_error("Session input refused"), code_(code) {}
LifecycleFailure SessionLifecycleInputFailure::code() const noexcept { return code_; }

struct SessionLifecyclePreparedWork::Impl {
    SqliteWriter::Work body;
    SqliteWriter::WorkCompletion completion;
    const SessionLifecyclePorts *ports = nullptr; // the binding the pair was made on
};
SessionLifecyclePreparedWork::SessionLifecyclePreparedWork(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
SessionLifecyclePreparedWork::SessionLifecyclePreparedWork(
    SessionLifecyclePreparedWork &&) noexcept = default;
SessionLifecyclePreparedWork &
SessionLifecyclePreparedWork::operator=(SessionLifecyclePreparedWork &&) noexcept = default;
SessionLifecyclePreparedWork::~SessionLifecyclePreparedWork() = default;

SessionLifecycleService::SessionLifecycleService(SessionLifecyclePorts &ports,
                                                 SessionLifecycleLimits limits)
    : ports_(ports), limits_(limits) {}

// LC §1 and §4 stage 1: owner, callback and emitter checks, limits, request size and shape,
// all before any port, SQL or admission. The matched pair goes only to the host binding.
SessionLifecyclePreparedWork
SessionLifecycleService::make_work(const SessionLifecycleCommand &command,
                                   SessionCredentialEmitter *emitter, Completion completion) const {
    if (!owner_thread())
        throw SessionLifecyclePreparationFailure(StorageError::wrong_thread);
    if (!completion || command.valueless_by_exception() ||
        (emitter != nullptr) != credential_command(command))
        throw SessionLifecyclePreparationFailure(StorageError::invalid_work);
    if (!valid_limits(limits_))
        throw SessionLifecycleInputFailure(LifecycleFailure::invalid_limits);
    if (!request_budget(limits_, command).fits(limits_.request_bytes))
        throw SessionLifecycleInputFailure(LifecycleFailure::resource_limit);
    if (!request_shape(limits_, command))
        throw SessionLifecycleInputFailure(LifecycleFailure::invalid_input);
    try {
        auto &ports = ports_;
        const auto limits = limits_;
        auto state = std::make_shared<State>(State{
            ++next_work,
            [&ports, limits](const SqliteWorkContext &context, const SqliteWorkSession &session) {
                return ports.bind_execution(context, session, limits);
            },
            [&ports] { return ports.bind_publication(); }, limits_, command, emitter,
            std::move(completion), std::nullopt, 0, false});
        auto impl = std::make_unique<SessionLifecyclePreparedWork::Impl>();
        impl->ports = &ports_;
        impl->body = [state](SqliteWorkContext context) { return body(state, context); };
        impl->completion = [state](SqliteWorkResult result) {
            complete(*state, std::move(result));
        };
        return SessionLifecyclePreparedWork(std::move(impl));
    } catch (const std::bad_alloc &) {
        throw SessionLifecycleInputFailure(LifecycleFailure::unavailable);
    }
}

// The matching host consumes the pair once for its real writer (LC 129–136); a pair made on
// another binding comes back empty (H: refused unavailable).
std::pair<SqliteWriter::Work, SqliteWriter::WorkCompletion>
SessionLifecyclePorts::take_work(SessionLifecyclePreparedWork prepared) {
    if (!prepared.impl_ || prepared.impl_->ports != this)
        return {};
    auto impl = std::move(prepared.impl_);
    return {std::move(impl->body), std::move(impl->completion)};
}
} // namespace subathon::server
