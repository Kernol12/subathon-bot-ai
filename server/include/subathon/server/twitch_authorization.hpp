// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001 (#333) slice 1: installation-owned Twitch application, broadcaster and bot grants.
// Contract r11 (PR #960 §2, merged at a4a52eaa): this header, the PR body's refusals and
// examples, docs/contracts/twitch-authorization-state-v1.md (behaviour) and
// docs/contracts/twitch-authorization-records-v1.md (persisted bytes, see
// twitch_authorization_records.hpp). The app-token lifecycle and sign-in are #965 (TWITCH-001b):
// docs/contracts/twitch-authorization-app-token-sign-in-v1.md. Its members below are additive
// declarations (965.2 C6); no slice-1 signature changes.
// #977 (owner decision DR Part 2 A) adds the console-authority overloads and constants (state §3
// "Console authority"), also additive.
// #963 (owner item DZ, corrections C1-C3; docs/contracts/twitch-management-audit-v1.md) adds
// ConsoleUnit, ManagementContext and GrantStore::stage_management, also additive.
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <subathon/server/connector_lifecycle.hpp>
#include <subathon/server/console_operator.hpp>
#include <subathon/server/session_resolution.hpp>
#include <utility>
#include <variant>
#include <vector>

namespace subathon::server {
class SqliteWorkSession;
}

namespace subathon::server::twitch {
enum class GrantRole : std::uint8_t { broadcaster = 1, bot = 2 };
enum class AuthorizationIntent : std::uint8_t { link, replace_account };
enum class GrantState : std::uint8_t {
    absent,
    healthy,
    unverified,
    uncertain,
    reauthorization_required
};
enum class ReauthorizationReason : std::uint8_t {
    rejected = 1,
    application_changed = 2,
    refresh_uncertain = 3
};
// unreadable: the stored application record fails #270 loading or TWA1 decoding; the record is
// preserved and setup and begin refuse credential_unreadable (clarification C333-UNREAD).
// unknown: no clean committed load has read the application slot yet (C333-UNLOADED).
enum class ApplicationState : std::uint8_t { absent, validated, unreadable, unknown };
// The lifetime of an attempt (state §7 step 7), by elapsed time. An unknown time expires it.
inline constexpr std::uint64_t attempt_ttl_ms = 600000;
[[nodiscard]] constexpr bool attempt_expired(std::optional<std::uint64_t> started,
                                             std::optional<std::uint64_t> now) noexcept {
    return !now || !started || *now < *started || *now - *started >= attempt_ttl_ms;
}
// #1657: a role's pending attempt as a client may see it. `none` also for one of the console.
enum class AttemptState : std::uint8_t { none, waiting, expired };
enum class Operation : std::uint8_t { configure_application, link_grant, disconnect_grant };
enum class RevokeResult : std::uint8_t {
    confirmed,
    token_invalid,
    client_unknown,
    unconfirmed,
    not_attempted
};
// D3 and D5 state no refresh-token effect of a revoke; this is the only value.
enum class RefreshTokenEffect : std::uint8_t { unconfirmed };

// Exact scope bytes, sorted by unsigned bytewise comparison, unique.
struct ScopeSet {
    std::vector<std::string> values;
};

// The initiating authenticated session, from the host's trusted
// resolve_current_account_session of the request (G-2). Internal: never logged, returned
// or sent to Twitch.
struct SessionBinding {
    std::string installation_ref;
    AccountSessionDigest digest{};
    std::string session_ref;
    std::string account_ref;
    bool operator==(const SessionBinding &) const = default; // #1657: exactly the same session
};

// missing = registered ∖ granted; a non-empty set suggests reauthorization.
struct GrantHealth {
    GrantRole role{GrantRole::broadcaster};
    GrantState state{GrantState::absent};
    std::optional<ReauthorizationReason> reason;
    std::optional<std::string> user_id;
    std::optional<std::string> login;
    ScopeSet granted;
    ScopeSet missing;
    std::uint64_t generation{0};
};

struct ApplicationGuidance {
    ApplicationState state{ApplicationState::absent};
    std::optional<std::string> client_id;
    std::optional<std::string> callback_url;
    bool store_available{false};
};

struct DisconnectReport {
    GrantHealth health;
    RevokeResult access_token{RevokeResult::not_attempted};
    RefreshTokenEffect refresh_token{RefreshTokenEffect::unconfirmed};
};

struct CallbackQuery {
    std::string raw_query;
};

// A qualifying decision names the bound session's account and session_ref, the operation
// and the role (catalog operations integrations.twitch.application.configure,
// integrations.twitch.grant.link and integrations.twitch.grant.disconnect).
struct ManagementDecision {
    Operation operation{Operation::configure_application};
    std::optional<GrantRole> role;
    std::string account_ref;
    std::string session_ref;
    std::string decision_ref;
};

// Move-only owner of secret bytes (client secret, tokens, record plaintext). The
// implementation keeps them in guarded libsodium memory and erases them on destruction.
// There are no printers.
class SecretBytes final {
  public:
    SecretBytes() noexcept;
    [[nodiscard]] static SecretBytes copy_of(std::span<const unsigned char> bytes);
    ~SecretBytes();
    SecretBytes(SecretBytes &&) noexcept;
    SecretBytes &operator=(SecretBytes &&) noexcept;
    SecretBytes(const SecretBytes &) = delete;
    SecretBytes &operator=(const SecretBytes &) = delete;
    [[nodiscard]] std::span<const unsigned char> bytes() const noexcept;

  private:
    struct Storage;
    std::unique_ptr<Storage> storage_;
};

struct TokenLease {
    SecretBytes access_token;
    std::uint64_t generation{0};
    std::string user_id;
    ScopeSet scopes;
};

// Closed refusal set; precedence and mappings are PR #960 §4.
enum class Refusal : std::uint8_t {
    denied,
    resource_limit,
    invalid_input,
    callback_unconfigured,
    application_missing,
    unknown_state,
    attempt_expired,
    authorization_not_completed,
    stale_application,
    transport,
    clock_unavailable,
    provider_unclassified,
    client_mismatch,
    account_changed,
    bot_is_broadcaster,
    scope_mismatch,
    grant_unavailable,
    credential_unreadable,
    store_failed,
    // #965 (appended so earlier values keep their numbers; precedence: app-token contract §4).
    sign_in_unavailable,
    binding_mismatch
};
template <class T> using Outcome = std::variant<T, Refusal>;

// #965 app token (app-token contract §2). An app token has no role and no scopes.
enum class AppTokenState : std::uint8_t { absent, healthy, unverified, uncertain };
struct AppTokenLease {
    SecretBytes access_token;
    std::uint64_t generation{0};
};
// #965 sign-in (333.16): production always passes unavailable_until_live_check.
enum class SignInAvailability : std::uint8_t { unavailable_until_live_check, available };
// A Twitch identity verified through validate `user_id` (333.14); no grant is installed.
struct VerifiedTwitchIdentity {
    std::string user_id;
    std::string login;
};
using CallbackResult = std::variant<GrantHealth, VerifiedTwitchIdentity>;

// not_sent only when the port proves no request byte reached the transport: name
// resolution failed, connection refused or unreachable, TLS handshake failed before the
// request write. Everything else, including deadline expiry, reset or cancel after the
// first write, an over-limit reply, or any doubt, is outcome_unknown. The port never
// resends, follows redirects or reuses a connection for a POST.
enum class TransportFailure : std::uint8_t { not_sent, outcome_unknown };

struct HttpRequest {
    std::string method;
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    // A secret or token is only here or in a header value (the validate request's Authorization);
    // both are erased after the call (correction 8, R333I3-2).
    std::string form_body;
    std::chrono::milliseconds deadline{10000};
    std::size_t max_body_bytes{65536};
    std::size_t max_header_bytes{16384};
};

struct HttpResponse {
    int status{0};
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

class HttpPort {
  public:
    virtual ~HttpPort() = default;
    virtual std::variant<HttpResponse, TransportFailure> exchange(const HttpRequest &request) = 0;
};

// utc_ms drives expiry and leasing; elapsed_ms drives the attempt TTL. Either may be unknown.
class Clock {
  public:
    virtual ~Clock() = default;
    virtual std::optional<std::uint64_t> utc_ms() = 0;
    virtual std::optional<std::uint64_t> elapsed_ms() = 0;
};

// 32 random bytes per authorization attempt (the state is their base64url form).
class StateSource {
  public:
    virtual ~StateSource() = default;
    virtual std::array<unsigned char, 32> next() = 0;
};

// The #270 records (records contract "Scope and slots"); app_token is #965, appended.
enum class Slot : std::uint8_t { application, broadcaster, bot, app_token };

// A guard compares the slot's exact stored plaintext; nullopt means "missing".
struct SlotGuard {
    Slot slot{Slot::application};
    std::optional<std::span<const unsigned char>> bytes;
};
struct SlotWrite {
    Slot slot{Slot::application};
    std::span<const unsigned char> bytes;
};
// Authority for a management unit: the store resolves exactly this binding inside the
// writer unit through AuthorityPort::in_unit (state §3).
struct UnitAuthority {
    SessionBinding binding;
    Operation operation{Operation::configure_application};
    std::optional<GrantRole> role;
    bool require_fresh{false};
};
// #963 C2 (management-audit §4): the operation and role of a console unit. Authorization builds
// one only inside a console overload's call or for a console-begun attempt (state §3, §7). The
// store resolves no authority for it and records console_principal_ref and console_decision_ref.
struct ConsoleUnit {
    Operation operation{Operation::configure_application};
    std::optional<GrantRole> role;
};
// #963 C2 (management-audit §4): the typed context of a management unit. `unit` is the session
// authority the store resolves inside the unit (state §3) or a console unit; `intent` is the
// recorded intent of a link and absent otherwise. The store derives every audit reference and
// the outcome from it inside the unit; the caller supplies no reference.
struct ManagementContext {
    std::variant<UnitAuthority, ConsoleUnit> unit;
    std::optional<AuthorizationIntent> intent;
};

enum class StageResult : std::uint8_t {
    committed,
    stale,
    denied,
    not_started,
    rolled_back,
    writer_unavailable,
    writer_terminal
};
// Clarification C333-STAGE (advisor 333.30): the audit fact's decision_ref comes from the
// in-unit decision (reading R333-P3). `decision` is present exactly when a management unit
// with an authority check returns `committed`; it is absent for loads, for units without
// authority, and for every non-`committed` result. A `committed` management unit without a
// decision is a protocol-error completion and maps to `writer_terminal` (§3 matrix), because
// the service could not emit a correct audit fact.
struct StageOutcome {
    StageResult result{StageResult::writer_terminal};
    std::optional<ManagementDecision> decision;
};

struct SlotMissing {};    // #270 CredentialMissing in a clean committed unit
struct SlotUnreadable {}; // #270 load returned CredentialError for this slot
using SlotValue = std::variant<SecretBytes, SlotMissing, SlotUnreadable>;
struct LoadedSlot {
    Slot slot{Slot::application};
    SlotValue value;
};
// load_failed: the writer was busy or rolled back; writer_unavailable: the writer is
// closed; writer_terminal: WT09. Mapping: state §3.
enum class LoadFailure : std::uint8_t { load_failed, writer_unavailable, writer_terminal };
using LoadResult = std::variant<std::vector<LoadedSlot>, LoadFailure>;

// One writer unit per call (#270 load/stage_put; state §3 "Units" and "Loads").
class GrantStore {
  public:
    virtual ~GrantStore() = default;
    virtual StageOutcome stage(std::span<const SlotGuard> guards, std::span<const SlotWrite> writes,
                               const std::optional<UnitAuthority> &authority) = 0;
    virtual LoadResult load(std::span<const Slot> slots) = 0;
    // #963 C2, C3 (management-audit §4, §5): the only call that stages a management unit
    // (setup, credential change, link or replace, disconnect). It is stage()'s unit with the
    // context's authority, and it writes the unit's durable audit row in the same transaction.
    // This default has no durable audit: it admits no unit and returns not_started (C3).
    virtual StageOutcome stage_management(std::span<const SlotGuard> /*guards*/,
                                          std::span<const SlotWrite> /*writes*/,
                                          const ManagementContext & /*context*/) {
        return {StageResult::not_started, std::nullopt};
    }
};

// G-1 (#961). current(): the thread pre-check, which only avoids needless I/O.
// in_unit(): the binding check inside the writer unit: resolves exactly this session
// (require_fresh as needed), then the §10 resolver (l.348).
class AuthorityPort {
  public:
    virtual ~AuthorityPort() = default;
    virtual std::optional<ManagementDecision>
    current(const SessionBinding &, Operation, std::optional<GrantRole>, bool require_fresh) = 0;
    virtual std::optional<ManagementDecision> in_unit(const SqliteWorkSession &,
                                                      const SessionBinding &, Operation,
                                                      std::optional<GrantRole>,
                                                      bool require_fresh) = 0;
};

// TWITCH-002/003/004 end every session that uses {role, generation}. ended() is called
// synchronously on the authorization thread, also from inside lease_current and
// acquire_user_token when they observe a cutoff (V333I5-5): an observer must not call back into
// Authorization directly from ended(); it queues any such call instead.
class GrantObserver {
  public:
    virtual ~GrantObserver() = default;
    virtual void ended(GrantRole, std::uint64_t generation) = 0;
};

// #965: app-token consumers end every session that uses this generation; same threading rule
// as GrantObserver.
class AppTokenObserver {
  public:
    virtual ~AppTokenObserver() = default;
    virtual void ended(std::uint64_t generation) = 0;
};

enum class AuditOutcome : std::uint8_t {
    application_configured,
    grant_linked,
    grant_replaced,
    grant_disconnected
};
// Nonsecret facts only; principal_ref is the bound account (G-4: durable storage is #963).
struct AuditFact {
    Operation operation{Operation::configure_application};
    std::string principal_ref;
    std::string decision_ref;
    std::optional<GrantRole> role;
    AuditOutcome outcome{AuditOutcome::application_configured};
};
// #977 (state §3 "Console authority"): the fixed nonsecret references of a console unit's fact.
inline constexpr std::string_view console_principal_ref = "console-operator";
inline constexpr std::string_view console_decision_ref = "console-entitlement";
class AuditPort {
  public:
    virtual ~AuditPort() = default;
    virtual void record(const AuditFact &) = 0;
};

// Lives on one dedicated authorization thread (not the state queue or the writer).
// Callers reach it by queued calls; HTTP and commit waits run only on its thread.
class Authorization final {
  public:
    Authorization(HttpPort &, Clock &, StateSource &, GrantStore &, AuthorityPort &,
                  GrantObserver &, AuditPort &);
    // #965: adds the app-token observer and sign-in availability. The constructor above stays
    // and behaves as this one with no app-token consumer and unavailable_until_live_check.
    Authorization(HttpPort &, Clock &, StateSource &, GrantStore &, AuthorityPort &,
                  GrantObserver &, AuditPort &, AppTokenObserver &, SignInAvailability);
    ~Authorization();
    Authorization(const Authorization &) = delete;
    Authorization &operator=(const Authorization &) = delete;

    [[nodiscard]] ApplicationGuidance guidance(const ConnectorSetupContext &) const;
    // Clarification C333-CB (advisor 333.30): the callback URL is read from this context on
    // each call, never retained from an earlier guidance() call.
    Outcome<ApplicationGuidance> submit_application(const SessionBinding &,
                                                    std::string_view client_id,
                                                    std::span<const unsigned char> secret,
                                                    const ConnectorSetupContext &);
    // Returns the authorize URL for the system browser.
    Outcome<std::string> begin_authorization(const SessionBinding &, GrantRole, AuthorizationIntent,
                                             const ConnectorSetupContext &);
    // Uses the attempt's recorded binding.
    Outcome<GrantHealth> complete_callback(const CallbackQuery &);
    // #1657 (state §7 "Completion with a caller"): only for an attempt that exactly this session
    // began. Any other attempt is unknown_state and is not used up.
    Outcome<GrantHealth> complete_callback(const SessionBinding &caller, const CallbackQuery &);
    // Reads the elapsed time, and asks neither the authority, the store nor Twitch.
    [[nodiscard]] AttemptState attempt(GrantRole) const;
    // Clarification C333-REG (advisor 333.29): a role's registered scopes are the union over
    // consumers; each consumer's call replaces that consumer's own set.
    void register_required_scopes(GrantRole, std::string_view consumer, ScopeSet scopes);
    Outcome<TokenLease> acquire_user_token(GrantRole, const ScopeSet &required);
    [[nodiscard]] bool lease_current(GrantRole, std::uint64_t generation) const;
    // A consumer got HTTP 401 for this generation.
    void report_rejected(GrantRole, std::uint64_t generation);
    // start: load and classify (state §5). maintain: hourly validation, margin refresh,
    // expiry and held units; at most one flow per role per turn.
    void start();
    void maintain();
    Outcome<DisconnectReport> disconnect(const SessionBinding &, GrantRole);
    [[nodiscard]] GrantHealth health(GrantRole) const;
    // The API-005 projection (PR #960 §3).
    [[nodiscard]] ConnectorReport report(GrantRole) const;

    // --- #965 app token (app-token contract §§2-3) ---
    // Declares a need (as C333-REG); no I/O. Without a consumer the slot is only loaded (N1).
    void register_app_token_consumer(std::string_view consumer);
    Outcome<AppTokenLease> acquire_app_token();
    [[nodiscard]] bool app_token_current(std::uint64_t generation) const;
    // A consumer got HTTP 401 for this app-token generation.
    void report_app_token_rejected(std::uint64_t generation);
    [[nodiscard]] AppTokenState app_token_state() const;

    // --- #965 optional sign-in (app-token contract §4) ---
    [[nodiscard]] SignInAvailability sign_in_availability() const;
    // Returns the authorize URL; the binding is the browser binding (G-2 cookie), 1-64 bytes.
    Outcome<std::string> begin_sign_in(std::span<const unsigned char> browser_binding,
                                       const ConnectorSetupContext &);
    // Completes a grant or a sign-in attempt, chosen by the `state` parameter. The one-argument
    // complete_callback above sees grant attempts only: a sign-in state there is unknown_state.
    Outcome<CallbackResult>
    complete_callback(const CallbackQuery &,
                      std::optional<std::span<const unsigned char>> browser_binding);

    // --- #977 console authority (state §3 "Console authority", §4, §7; owner DR Part 2 A) ---
    // As the SessionBinding overloads above, with the invocation's ConsoleOperator as the
    // authority: no AuthorityPort call and no freshness, never denied; the unit is staged
    // without a UnitAuthority and its audit fact names console_principal_ref.
    Outcome<ApplicationGuidance> submit_application(const ConsoleOperator &,
                                                    std::string_view client_id,
                                                    std::span<const unsigned char> secret,
                                                    const ConnectorSetupContext &);
    // The broadcaster role only (#1303 cuts the bot grant). The one-argument complete_callback
    // completes this attempt under its recorded console authority (state §7).
    Outcome<std::string> begin_authorization(const ConsoleOperator &, AuthorizationIntent,
                                             const ConnectorSetupContext &);

  private:
    // Both one-shot forms of complete_callback; without `caller` every attempt may be completed.
    Outcome<GrantHealth> complete(const CallbackQuery &, const SessionBinding *caller);
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace subathon::server::twitch
