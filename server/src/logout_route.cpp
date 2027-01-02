// SPDX-License-Identifier: GPL-3.0-or-later
// #1463: the logout route (logout_route.hpp). One command becomes one LogoutAccountSession work
// (session-lifecycle-v1) forwarded through the command's own handle: its ports bind a unit over
// the account-session store and the Host's execution clock inside the body, and its completion
// finishes the command with the reply (http-api-login-v1 l.117-122, l.145-149).
// #976: the two routes of an account's own sign-ins take the same way.
#include "logout_route.hpp"

#include "login_body_decoder.hpp"
#include "public_reply.hpp"
#include "session_lifecycle_p.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <sodium.h>
#include <subathon/server/session_clock.hpp>

namespace subathon::server::logout_route {
namespace {
namespace pr = public_reply;
using Source = LifecycleSourceFailure;
using auth_body::BodyCause;
// http-api-own-sessions-v1 §2: the longest reference of a request or a reply, before its hex.
constexpr std::size_t reference_bytes = 256;
constexpr std::size_t reply_bytes = 65536;

// The one member of an own-session body: a reference in even lowercase hex, or null if `optional`.
// Writes its bytes into `out` and their number into `size`, 0 for null.
std::optional<BodyCause> scan_reference(std::span<const std::byte> body, std::string_view member,
                                        bool optional, std::span<char, reference_bytes> out,
                                        std::size_t &size) noexcept {
    const auth_body::MemberRule rules[]{{member, 1024, 2 * reference_bytes}};
    auth_body::MemberSlot slots[1];
    auth_body::RootShape root;
    size = 0;
    if (auto cause = auth_body::scan_body(body, rules, slots, root))
        return cause;
    const auto &slot = slots[0];
    if (!root.object || root.members != 1 || !slot.present)
        return BodyCause::invalid_primitive;
    if (optional && slot.kind == auth_body::ValueKind::null)
        return {};
    std::array<std::byte, 2 * reference_bytes> text;
    const auto hex = std::span(text).first(std::min(slot.decoded_size, text.size()));
    if (slot.kind != auth_body::ValueKind::string || hex.empty() || hex.size() % 2 ||
        !auth_body::decode_string(body.subspan(slot.token_at, slot.token_size), hex))
        return BodyCause::invalid_primitive;
    const auto digit = [&](std::size_t at) {
        const auto c = std::to_integer<char>(hex[at]);
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    for (std::size_t at = 0; at < hex.size(); at += 2) {
        if (digit(at) < 0 || digit(at + 1) < 0)
            return BodyCause::invalid_primitive;
        out[at / 2] = char(digit(at) * 16 + digit(at + 1));
    }
    size = hex.size() / 2;
    return {};
}
std::optional<BodyCause> scan_list(std::span<const std::byte> body,
                                   std::span<char, reference_bytes> out,
                                   std::size_t &size) noexcept {
    return scan_reference(body, "after_session_ref", true, out, size);
}
std::optional<BodyCause> scan_end(std::span<const std::byte> body,
                                  std::span<char, reference_bytes> out,
                                  std::size_t &size) noexcept {
    return scan_reference(body, "session_ref", false, out, size);
}
template <auto Scan> std::optional<BodyCause> check(std::span<const std::byte> body) noexcept {
    std::array<char, reference_bytes> reference;
    std::size_t size;
    return Scan(body, reference, size);
}

template <class T> LifecycleRead<T> project(AccountSessionRead<T> read) {
    if (auto *value = std::get_if<T>(&read))
        return std::move(*value);
    switch (std::get<AccountSessionReadFailure>(read)) {
    case AccountSessionReadFailure::missing:
        return Source::missing;
    case AccountSessionReadFailure::invalid_data:
        return Source::invalid_data;
    case AccountSessionReadFailure::resource_limit:
        return Source::resource_limit;
    default:
        return Source::unavailable;
    }
}

// The one execution clock of a work, which also tells the unit the time that the work has used.
class WorkClock final : public CurrentSessionClock {
  public:
    explicit WorkClock(std::shared_ptr<CurrentSessionClock> inner) : inner_(std::move(inner)) {}
    SessionClockResolution sample_current() override {
        const auto sample =
            inner_ ? inner_->sample_current() : SessionClockResolution{SessionSourceUnavailable{}};
        if (const auto *now = std::get_if<SessionClockSample>(&sample))
            used_utc_ms = now->now_utc_ms;
        return sample;
    }
    std::optional<std::int64_t> used_utc_ms;

  private:
    std::shared_ptr<CurrentSessionClock> inner_;
};

// What the unit of an own-session work needs besides the store.
struct Own {
    SqliteWorkSession session;          // for the audit row
    std::shared_ptr<WorkClock> clock;   // its time
    AccountSessionDigest digest;        // of the request
    std::shared_ptr<bool> ends_request; // set when the work ends the sign-in that asked
};

// Writer thread: the unit over the work's own session. It loads the actor by the request's
// original digest. A logout revokes exactly that session. With `own` the unit also reads the
// account's sessions, which the lifecycle selects, and a revocation writes its audit row. Every
// other unit step refuses.
class Unit final : public SessionLifecycleUnit {
  public:
    Unit(const Ports &ports, std::unique_ptr<SqliteAccountSessionUnit> store,
         std::optional<Own> own)
        : ports_(ports), store_(std::move(store)), own_(std::move(own)) {}

    LifecycleRead<std::monostate> check_ingress(const LifecycleIngressBinding &b) override {
        if (b.installation_ref != ports_.installation_ref ||
            b.policy_revision_ref != ports_.policy_revision_ref ||
            (own_ && !(ports_.current && ports_.current())))
            return Source::stale;
        return std::monostate{};
    }
    LifecycleRead<LifecycleCurrentSession> load_actor(const SessionLookupRequest &q) override {
        return project(store_->read_lifecycle_actor(q, ports_.limits.resolution));
    }
    LifecycleRead<CurrentAcceptanceFacts> load_accepted(std::string_view) override {
        return Source::unavailable;
    }
    LifecycleRead<SessionLifetimePolicy> load_lifetime_policy() override {
        return Source::unavailable;
    }
    // The revoked row keeps its session reference and gets a fresh record revision.
    LifecycleRead<LifecycleRecordIdentity>
    new_record_identity(std::optional<std::string_view> session) override {
        if (!session)
            return Source::unavailable;
        std::string revision(32, '\0');
        randombytes_buf(revision.data(), revision.size());
        return LifecycleRecordIdentity{std::string(*session), std::move(revision)};
    }
    LifecycleRead<std::monostate> check_access(const LifecycleAccessRequest &) override {
        return Source::unavailable;
    }
    LifecycleRead<CompleteSessionFacts> load_selected(std::string_view installation,
                                                      std::string_view account,
                                                      std::string_view session) override {
        if (!own_)
            return Source::unavailable;
        return project(store_->read_selected(installation, account, session));
    }
    LifecycleRead<LifecyclePageFacts> load_page(std::string_view installation,
                                                std::string_view account,
                                                const std::optional<std::string> &after,
                                                std::uint64_t page_size) override {
        if (!own_)
            return Source::unavailable;
        return project(store_->read_page(installation, account, after, page_size));
    }
    LifecycleWriteResult insert_session(const SessionRecordFacts &, SessionRetention,
                                        const AcceptedSessionAuthentication &) override {
        return LifecycleWriteResult::stale;
    }
    LifecycleWriteResult replace_session(const SessionRecordFacts &, const SessionRecordFacts &,
                                         SessionRetention,
                                         const AcceptedSessionAuthentication *) override {
        return LifecycleWriteResult::stale;
    }
    LifecycleWriteResult revoke_session(const SessionRecordFacts &expected,
                                        std::string_view revision) override {
        const auto written = store_->revoke_session(expected, revision);
        if (!own_ || written != LifecycleWriteResult::staged)
            return written;
        *own_->ends_request = expected.digest == own_->digest;
        return record(expected);
    }

  private:
    // http-api-own-sessions-v1 §3: who ended a sign-in of which account, never which one. A refusal
    // or a throw rolls the revocation back too.
    LifecycleWriteResult record(const SessionRecordFacts &ended) {
        const auto blob = [](std::string_view text) {
            return QByteArray(text.data(), qsizetype(text.size()));
        };
        const auto installation = blob(ended.installation_ref), account = blob(ended.account_ref);
        const auto last =
            own_->session
                .execute({"SELECT max(ordinal) FROM main.subathon_identity_security_audit "
                          "WHERE installation_ref=?",
                          {installation}})
                .front()[0]
                .toLongLong();
        if (!own_->clock->used_utc_ms || last == std::numeric_limits<qlonglong>::max())
            return LifecycleWriteResult::collision;
        QByteArray operation(32, '\0');
        randombytes_buf(operation.data(), std::size_t(operation.size()));
        (void)own_->session.execute({"INSERT INTO main.subathon_identity_security_audit "
                                     "VALUES(?,?,'own_session_revoked',?,?,?,NULL,?)",
                                     {installation, last + 1, operation, account, account,
                                      qlonglong(*own_->clock->used_utc_ms)}});
        return LifecycleWriteResult::staged;
    }

    const Ports &ports_;
    std::unique_ptr<SqliteAccountSessionUnit> store_;
    std::optional<Own> own_;
};

// http-api-own-sessions-v1 §2: the active rows of the page that was read, and the last row read if
// more follow. nullopt: a reference or the whole does not fit an answer.
std::optional<std::string> list_body(const SessionInspectionPage &page) {
    const auto hex = [](const std::string &reference) {
        return QByteArray::fromStdString(reference).toHex().toStdString();
    };
    const auto text = [](std::int64_t ms) { return '"' + std::to_string(ms) + '"'; };
    const auto fits = [](const std::string &reference) {
        return !reference.empty() && reference.size() <= reference_bytes;
    };
    std::string out = R"({"observed_utc_ms":)" + text(page.observed_utc_ms) + R"(,"sessions":[)";
    std::string separator;
    for (const auto &row : page.sessions) {
        if (row.state != InspectedSessionState::active)
            continue;
        if (!fits(row.session_ref))
            return {};
        out += separator + R"({"session_ref":")" + hex(row.session_ref) +
               R"(","lifetime_started_utc_ms":)" + text(row.lifetime_started_utc_ms) +
               R"(,"authenticated_utc_ms":)" + text(row.authenticated_utc_ms) +
               R"(,"expires_utc_ms":)" + text(row.expires_utc_ms) + R"(,"is_requesting_session":)" +
               (row.is_requesting_session ? "true}" : "false}");
        separator = ",";
    }
    const auto &next = page.next_after_session_ref;
    if (next && !fits(*next))
        return {};
    out += R"(],"next_after_session_ref":)" +
           (next ? '"' + hex(*next) + '"' : std::string("null")) + "}";
    return out.size() <= reply_bytes ? std::optional(std::move(out)) : std::nullopt;
}

// The reply for one completion (LG l.117-122, l.145-149). nullopt: no reply, because the Host
// withholds it after an unknown commit outcome (api_host.hpp CommandHandle::finish).
std::optional<api_negotiation::Reply> reply(const SessionLifecycleCompletion &c) {
    if (c.transaction == TransactionOutcome::outcome_unknown)
        return std::nullopt;
    if (c.transaction == TransactionOutcome::committed && c.work_error == WorkError::none &&
        !c.failure && c.reply) {
        const auto *page = std::get_if<SessionInspectionPage>(&*c.reply);
        const auto body = page ? list_body(*page) : std::optional<std::string>("{}");
        if (body && !std::holds_alternative<SessionCredentialMetadata>(*c.reply))
            return api_negotiation::Reply{200, {pr::no_store, pr::json, pr::nosniff}, *body};
    }
    if (c.failure == LifecycleFailure::authentication_required) {
        // LG l.147: the session is no longer current (BF correction 23: the challenge).
        auto out = pr::failure(401, "not_authorized");
        out.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
        return out;
    }
    // Another account's sign-in and one that does not exist look the same.
    if (c.failure == LifecycleFailure::selected_target_missing)
        return pr::failure(403, "not_authorized");
    return pr::failure(503, "unavailable");
}

// Finishes with `reply`, or without a reply for none.
void finish(api_host::CommandHandle &handle, const std::optional<api_negotiation::Reply> &reply) {
    if (reply)
        (void)handle.finish(api_host::OwnedReply{protected_route::encode_reply(*reply)});
    else
        (void)handle.finish();
}

} // namespace

protected_post::PostRoute route() {
    return {std::string(target), false, &auth_body::check_logout_body};
}
std::vector<protected_post::PostRoute> own_routes() {
    return {{std::string(list_target), false, &check<scan_list>},
            {std::string(end_target), false, &check<scan_end>}};
}

namespace {
// The dispatcher's state, shared with its operations.
struct Shared {
    std::uint32_t route = 0;
    Ports ports;
    bool own = false; // list, then end, from `route` on
    bool takes(std::uint32_t r) const { return r == route || (own && r == route + 1); }
    std::atomic<std::uint64_t> scopes{0}; // writer thread: the read scope ordinal per unit
};
// One command: its handle, its service and the ports the service binds through. The
// work's completion keeps it alive until the command finishes.
class Operation final : public SessionLifecyclePorts {
  public:
    Operation(std::shared_ptr<Shared> impl, api_host::CommandHandle handle,
              const AccountSessionDigest &digest)
        : impl_(std::move(impl)), handle_(std::move(handle)), digest_(digest),
          service_(*this, impl_->ports.limits) {}
    api_host::CommandHandle &handle() { return handle_; }
    const SessionLifecycleService &service() const { return service_; }
    std::pair<SqliteWriter::Work, SqliteWriter::WorkCompletion>
    take(SessionLifecyclePreparedWork prepared) {
        return take_work(std::move(prepared));
    }
    // Qt owner, when the work is complete.
    void complete(const SessionLifecycleCompletion &c) {
        const auto &ports = impl_->ports;
        // First, because it must happen also when nobody gets the answer.
        if (*ends_request_ && ports.ended &&
            (c.transaction == TransactionOutcome::committed ||
             c.transaction == TransactionOutcome::outcome_unknown))
            ports.ended(digest_);
        const bool page = c.reply && std::holds_alternative<SessionInspectionPage>(*c.reply);
        finish(handle_, page && !ports.current() ? pr::failure(503, "unavailable") : reply(c));
    }

  private:
    // Writer thread, inside the body after begin: the unit on the work's own session with a
    // fresh read scope, and the Host's execution clock for this body.
    std::pair<std::unique_ptr<SessionLifecycleUnit>, std::shared_ptr<CurrentSessionClock>>
    bind_execution(const SqliteWorkContext &context, const SqliteWorkSession &session,
                   const SessionLifecycleLimits &) override {
        const auto &ports = impl_->ports;
        if (!ports.clock || !ports.store)
            return {};
        AccountSessionReadScope scope{};
        auto ordinal = ++impl_->scopes;
        for (std::size_t i = 0; i < 8; ++i, ordinal >>= 8)
            scope.read_scope_ref[i] = std::uint8_t(ordinal & 0xff);
        auto store = ports.store(session, scope);
        if (!store)
            return {};
        auto clock = std::make_shared<WorkClock>(ports.clock->bind(context));
        std::optional<Own> own;
        if (impl_->own)
            own.emplace(Own{session, clock, digest_, ends_request_});
        return {std::make_unique<Unit>(ports, std::move(store), std::move(own)), clock};
    }
    // None of these works publishes a credential.
    std::shared_ptr<CurrentSessionClock> bind_publication() override { return nullptr; }

    std::shared_ptr<Shared> impl_;
    api_host::CommandHandle handle_;
    const AccountSessionDigest digest_;
    const std::shared_ptr<bool> ends_request_ = std::make_shared<bool>(false);
    SessionLifecycleService service_; // after impl_: it binds through this object's ports
};
} // namespace

struct Dispatcher::Impl final : Shared {};

Dispatcher::Dispatcher(std::uint32_t route, Ports ports, bool own)
    : impl_(std::make_shared<Impl>()) {
    impl_->route = route;
    impl_->own = own;
    impl_->ports = std::move(ports);
}

Dispatcher::~Dispatcher() = default;

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    const auto input = protected_post::decode_input(view.bytes);
    return input && impl_->takes(input->command.route);
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    const auto unavailable = pr::failure(503, "unavailable");
    std::shared_ptr<Operation> operation;
    try {
        const auto input = view.route == api_host::RouteId::protected_route
                               ? protected_post::decode_input(view.bytes)
                               : std::nullopt;
        if (!input || !impl_->takes(input->command.route))
            return (void)handle.finish(); // not this route's command: no reply
        const auto &lookup = input->command.lookup;
        const LifecycleActor actor{{lookup.installation_ref, impl_->ports.policy_revision_ref},
                                   lookup.digest};
        SessionLifecycleCommand command = LogoutAccountSession{actor};
        if (impl_->own) {
            const bool list = input->command.route == impl_->route;
            std::array<char, reference_bytes> bytes;
            std::size_t size;
            // The transport has checked the same body.
            if ((list ? scan_list : scan_end)(input->body, bytes, size))
                return (void)handle.finish();
            std::string reference(bytes.data(), size);
            if (!list)
                command = RevokeOwnSession{actor, std::move(reference)};
            else if (size)
                command = InspectOwnSessions{actor, std::move(reference)};
            else
                command = InspectOwnSessions{actor, {}};
        }
        operation = std::make_shared<Operation>(impl_, std::move(handle), lookup.digest);
        auto [work, completion] = operation->take(operation->service().make_work(
            command, nullptr,
            [operation](SessionLifecycleCompletion c) { operation->complete(c); }));
        // A refused forward ends the command; the Host then replies or closes (api_host.hpp).
        (void)operation->handle().forward(std::move(work), std::move(completion));
    } catch (...) {
        // The work could not be prepared (limits, thread or allocation): 503.
        finish(operation ? operation->handle() : handle, unavailable);
    }
}

} // namespace subathon::server::logout_route
