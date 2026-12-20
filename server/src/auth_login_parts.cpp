// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B: the production LoginIssue (auth_login_parts.hpp). One accepted
// login becomes one IssueAccountSession work on its own original Q once Q's password borrows
// drained; the unit reads the current facts in the work's own session through the store port
// and asks the login owner for the mint reservation (LA §5), as the #262 test composition does.
#include "auth_login_parts.hpp"

#include <QObject>
#include <QTimer>
#include <map>
#include <mutex>
#include <utility>

namespace subathon::server::auth_login {
namespace {
namespace ll = local_login;
namespace auth = api_host::auth;
using Source = LifecycleSourceFailure;
using Key = std::pair<std::uint64_t, std::uint64_t>; // LifecycleWorkIdentity request, work

// Q's borrows may still drain after the owner turn that ended its password work (R:243): the
// binding is retried on later turns while Q is live, within Q's 12 s lease.
constexpr int retry_ms = 5;
constexpr int retry_limit = 2400;
} // namespace

struct LoginIssue::Impl {
    class Unit;
    struct Entry {
        std::shared_ptr<ll::AcceptedLogin> login;
        std::shared_ptr<SessionCredentialEmitter> emitter;
        std::unique_ptr<SessionLifecycleService> service;
    };
    std::weak_ptr<ll::LocalLoginOwner> owner;
    ClaimEmitter claim;
    IssuePorts ports;
    // Qt owner: the one-entry slot, the emitter start_original claimed for the original it
    // started; the next take() empties it, the next start_original replaces it (1280.30).
    std::shared_ptr<SessionCredentialEmitter> pending;
    QObject context; // Qt owner: the receiver of retries and deferred releases
    // Guards `live`, `reservations` and `scopes`: the Qt owner writes the entries, the writer
    // thread reads them while it binds units and records reservations.
    std::mutex mutex;
    std::map<std::uint64_t, std::shared_ptr<Entry>> live; // by LifecycleBinding::request
    std::map<Key, ll::MintReservation> reservations;
    std::uint64_t scopes = 0;
    std::vector<SessionLifecycleCompletion> done; // Qt owner

    void start(std::shared_ptr<ll::AcceptedLogin> login,
               std::shared_ptr<SessionCredentialEmitter> emitter, int attempt);
    // Qt owner: one claim; a missing or throwing claim gives no emitter.
    std::shared_ptr<SessionCredentialEmitter> claim_once() {
        try {
            return claim ? claim() : nullptr;
        } catch (...) {
            return nullptr;
        }
    }
    // Qt owner, inside the work's completion: records it and releases the entry on a later
    // turn (the service is still running its completion here); Q ends with it.
    void finish(std::uint64_t request, SessionLifecycleCompletion completion) {
        done.push_back(std::move(completion));
        std::shared_ptr<Entry> ended;
        {
            std::lock_guard lock(mutex);
            if (const auto f = live.find(request); f != live.end()) {
                ended = std::move(f->second);
                live.erase(f);
            }
        }
        if (ended)
            QMetaObject::invokeMethod(&context, [ended] {}, Qt::QueuedConnection);
    }
};

// Writer thread: one issue work's unit over its own session.
class LoginIssue::Impl::Unit final : public SessionLifecycleUnit {
  public:
    Unit(Impl &issue, std::shared_ptr<ll::AcceptedLogin> login,
         std::unique_ptr<SqliteAccountSessionUnit> store, const SqliteWorkSession &session,
         std::shared_ptr<CurrentSessionClock> clock, SessionLifecycleLimits limits,
         auth::LifecycleWorkIdentity id)
        : issue_(issue), login_(std::move(login)), store_(std::move(store)), session_(session),
          clock_(std::move(clock)), limits_(limits), id_(id) {}

    LifecycleRead<std::monostate> check_ingress(const LifecycleIngressBinding &b) override {
        if (b.installation_ref != issue_.ports.installation_ref)
            return Source::stale;
        return std::monostate{};
    }
    LifecycleRead<LifecycleCurrentSession> load_actor(const SessionLookupRequest &) override {
        return Source::unavailable;
    }
    LifecycleRead<CurrentAcceptanceFacts> load_accepted(std::string_view attempt) override {
        const auto owner = issue_.owner.lock();
        if (!owner || !clock_)
            return Source::unavailable;
        const auto current = current_facts();
        if (!current)
            return Source::unavailable;
        auto got = owner->reserve_mint(*login_, id_.work, attempt, *current, *clock_, limits_);
        if (const auto *r = std::get_if<ll::ReservedLogin>(&got)) {
            {
                std::lock_guard lock(issue_.mutex);
                issue_.reservations[{id_.request, id_.work}] = r->reservation;
            }
            held_ = *r;
            return r->facts;
        }
        return std::get<ll::Category>(got) == ll::Category::unavailable ? Source::unavailable
                                                                        : Source::stale;
    }
    LifecycleRead<SessionLifetimePolicy> load_lifetime_policy() override {
        if (issue_.ports.lifetime_policy_ref.empty())
            return Source::unavailable;
        return SessionLifetimePolicy{issue_.ports.lifetime_policy_ref};
    }
    LifecycleRead<LifecycleRecordIdentity>
    new_record_identity(std::optional<std::string_view>) override {
        std::optional<LifecycleRecordIdentity> identity;
        try {
            if (issue_.ports.record_identity)
                identity = issue_.ports.record_identity(id_);
        } catch (...) {
        }
        if (!identity)
            return Source::unavailable;
        return *identity;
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
    // LA l.443-446: the same reservation is revalidated against fresh facts before the insert.
    LifecycleWriteResult insert_session(const SessionRecordFacts &r, SessionRetention t,
                                        const AcceptedSessionAuthentication &a) override {
        const auto owner = issue_.owner.lock();
        const auto current = held_ ? current_facts() : std::nullopt;
        if (!owner || !current || owner->revalidate_mint(*login_, *held_, *current))
            return LifecycleWriteResult::stale;
        return store_->insert_session(r, t, a);
    }
    LifecycleWriteResult replace_session(const SessionRecordFacts &, const SessionRecordFacts &,
                                         SessionRetention,
                                         const AcceptedSessionAuthentication *) override {
        return LifecycleWriteResult::stale;
    }
    LifecycleWriteResult revoke_session(const SessionRecordFacts &, std::string_view) override {
        return LifecycleWriteResult::stale;
    }

  private:
    // The full current facts of the installation's one local credential, read in this work's
    // session (LA l.443-446). The login owner compares them with the accepted lineage, so a
    // wrong account can only refuse. An installation with more than one local credential needs
    // the accepted account's key from composition (follow-up): unavailable until then.
    std::optional<CompleteLocalCredentialFacts> current_facts() {
        const auto &installation = issue_.ports.installation_ref;
        const auto rows = session_.execute(
            {QStringLiteral("SELECT account_ref FROM main.subathon_local_credentials WHERE "
                            "installation_ref=? LIMIT 2"),
             {QVariant(QByteArray(installation.data(), qsizetype(installation.size())))}});
        if (rows.size() != 1 || rows[0].empty())
            return std::nullopt;
        const auto key = rows[0][0].toByteArray();
        auto read = store_->read_local_credential(
            installation, std::string_view(key.constData(), std::size_t(key.size())));
        auto *facts = std::get_if<CompleteLocalCredentialFacts>(&read);
        if (!facts)
            return std::nullopt;
        return std::move(*facts);
    }

    Impl &issue_;
    std::shared_ptr<ll::AcceptedLogin> login_;
    std::unique_ptr<SqliteAccountSessionUnit> store_;
    SqliteWorkSession session_;
    std::shared_ptr<CurrentSessionClock> clock_;
    SessionLifecycleLimits limits_;
    auth::LifecycleWorkIdentity id_;
    std::optional<ll::ReservedLogin> held_;
};

// Qt owner: Q's lifecycle binding once its borrows drained, then the one issue work with
// `emitter`, the one take() chose for this original; retries keep it and never claim. Without
// a binding, an emitter or an admitted work the login drops here and Q ends with no reply.
void LoginIssue::Impl::start(std::shared_ptr<ll::AcceptedLogin> login,
                             std::shared_ptr<SessionCredentialEmitter> emitter, int attempt) {
    auto &q = login->request();
    auto bound = q.lifecycle_binding();
    auto *binding = std::get_if<auth::LifecycleBinding>(&bound);
    if (!binding) {
        if (q.status().state == auth::RequestState::live && attempt < retry_limit)
            QTimer::singleShot(retry_ms, &context, [this, login, emitter, attempt] {
                start(login, emitter, attempt + 1);
            });
        return;
    }
    if (!emitter || !binding->ports)
        return;
    const auto request = binding->request;
    auto entry = std::make_shared<Entry>(
        Entry{login, emitter, std::make_unique<SessionLifecycleService>(*binding->ports)});
    const IssueAccountSession command{{ports.installation_ref, ports.lifetime_policy_ref},
                                      std::string(login->attempt_ref()),
                                      SessionRetention::normal};
    auto work = entry->service->make_work(
        command, emitter.get(),
        [this, request](SessionLifecycleCompletion c) { finish(request, std::move(c)); });
    {
        std::lock_guard lock(mutex);
        live[request] = entry;
    }
    if (!std::holds_alternative<std::uint64_t>(q.try_lifecycle(std::move(work)))) {
        std::lock_guard lock(mutex);
        live.erase(request);
    }
}

LoginIssue::LoginIssue(std::weak_ptr<local_login::LocalLoginOwner> owner, ClaimEmitter claim,
                       IssuePorts ports)
    : impl_(std::make_unique<Impl>()) {
    impl_->owner = std::move(owner);
    impl_->claim = std::move(claim);
    impl_->ports = std::move(ports);
}
LoginIssue::~LoginIssue() = default;

void LoginIssue::start_original(api_host::auth::AuthRequestHandle q) {
    // A fresh claim per original, inside the bridge's starter call, replaces the slot.
    impl_->pending = impl_->claim_once();
    const auto owner = impl_->owner.lock();
    if (!owner || owner->start(std::move(q)))
        impl_->pending = {}; // not started: Q ends with no reply, its emitter goes too
}

void LoginIssue::take(local_login::AcceptedLogin login) {
    // The slot empties on every take(); without a kept emitter, the fallback claim.
    auto emitter = std::exchange(impl_->pending, {});
    if (!emitter)
        emitter = impl_->claim_once();
    impl_->start(std::make_shared<local_login::AcceptedLogin>(std::move(login)), std::move(emitter),
                 0);
}

std::unique_ptr<SessionLifecycleUnit>
LoginIssue::bind_unit(const SqliteWorkContext &, const SqliteWorkSession &session,
                      const SessionLifecycleLimits &limits,
                      std::shared_ptr<CurrentSessionClock> execution,
                      const api_host::auth::LifecycleWorkIdentity &id) {
    std::shared_ptr<local_login::AcceptedLogin> login;
    AccountSessionReadScope scope{};
    {
        std::lock_guard lock(impl_->mutex);
        const auto f = impl_->live.find(id.request);
        if (f == impl_->live.end())
            return nullptr;
        login = f->second->login;
        // A fresh read scope per unit: the unit ordinal in the first eight bytes.
        auto ordinal = ++impl_->scopes;
        for (std::size_t i = 0; i < 8; ++i, ordinal >>= 8)
            scope.read_scope_ref[i] = std::uint8_t(ordinal & 0xff);
    }
    if (!impl_->ports.store)
        return nullptr;
    auto store = impl_->ports.store(session, scope);
    if (!store)
        return nullptr;
    return std::make_unique<Impl::Unit>(*impl_, std::move(login), std::move(store), session,
                                        std::move(execution), limits, id);
}

void LoginIssue::settle(const api_host::auth::LifecycleWorkIdentity &id,
                        const SqliteWorkResult &result) noexcept {
    std::optional<local_login::MintReservation> reservation;
    {
        std::lock_guard lock(impl_->mutex);
        if (const auto f = impl_->reservations.find({id.request, id.work});
            f != impl_->reservations.end()) {
            reservation = f->second;
            impl_->reservations.erase(f);
        }
    }
    if (const auto owner = impl_->owner.lock(); owner && reservation)
        owner->settle_mint(*reservation, result);
}

std::vector<SessionLifecycleCompletion> LoginIssue::completions() const { return impl_->done; }

} // namespace subathon::server::auth_login
