// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-002. Internal server contract, session-lifecycle-v1 §§1–8.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <subathon/core/effective_permissions.hpp>
#include <subathon/server/session_lifecycle_values.hpp>
#include <subathon/server/sqlite_writer.hpp>
#include <variant>
#include <vector>

namespace subathon::server {
// Preserve internal refusals separately from writer truth and public transport errors.
enum class LifecycleFailure : std::uint8_t {
    invalid_limits,
    resource_limit,
    invalid_input,
    authentication_required,
    fresh_authentication_required,
    not_authorized,
    stale_authentication,
    stale_session,
    selected_target_missing,
    invalid_stored_data,
    unavailable,
    expiry_not_representable
};
// Classify each inspected row at the page's execution sample.
enum class InspectedSessionState : std::uint8_t { active, revoked, expired };
// Local handoff never establishes network receipt.
enum class CredentialPublication : std::uint8_t {
    not_requested,
    suppressed,
    handed_to_emitter,
    delivery_unknown
};

// Compare against the original guarded request and current host policy.
struct LifecycleIngressBinding {
    std::string installation_ref, policy_revision_ref;
};
// Resolve the original request digest anew inside the work.
struct LifecycleActor {
    LifecycleIngressBinding ingress;
    AccountSessionDigest original_digest;
};
// Issue only on the actual accepted login's Q.
struct IssueAccountSession {
    LifecycleIngressBinding ingress;
    std::string accepted_attempt_ref;
    SessionRetention retention = SessionRetention::normal;
};
// Replace the token without extending lifetime or freshness.
struct RotateAccountSession {
    LifecycleActor actor;
};
// Unavailable in MVP. Sensitive actions after five minutes require a fresh sign-in.
struct ReauthenticateAccountSession {
    LifecycleActor actor;
    std::string accepted_attempt_ref;
    SessionRetention retention = SessionRetention::normal;
};
// Revoke exactly the requesting session.
struct LogoutAccountSession {
    LifecycleActor actor;
};
// Select one session. Permission-based ending of others' sessions is unavailable in MVP.
struct RevokeAccountSession {
    LifecycleActor actor;
    std::string target_account_ref, target_session_ref;
};
// Read one keyset page. Permission-based viewing of others' sessions is unavailable in MVP.
struct InspectAccountSessions {
    LifecycleActor actor;
    std::string target_account_ref;
    std::optional<std::string> after_session_ref;
    std::uint64_t page_size = 64;
};
// #976: the same two on the requesting account itself, which the work takes from the resolved
// actor. So no caller names an account.
struct RevokeOwnSession {
    LifecycleActor actor;
    std::string target_session_ref;
};
struct InspectOwnSessions {
    LifecycleActor actor;
    std::optional<std::string> after_session_ref;
    std::uint64_t page_size = 64;
};
// The trusted route selects the operation. A missing trusted binding fails unavailable.
using SessionLifecycleCommand =
    std::variant<IssueAccountSession, RotateAccountSession, ReauthenticateAccountSession,
                 LogoutAccountSession, RevokeAccountSession, InspectAccountSessions,
                 RevokeOwnSession, InspectOwnSessions>;

// Preflight complete values and nested profiles under §3 before copying.
struct SessionLifecycleLimits {
    std::uint64_t reference_bytes = 4096;
    std::uint64_t request_bytes = 65536;
    std::uint64_t source_bytes = 1048576;
    std::uint64_t result_bytes = 1048576;
    std::uint64_t page_rows = 64;
    SessionLimits resolution;
    subathon::core::EffectivePermissionLimits permission;
};
// Work-local projection of the login owner's reservation. Carries no verifier or authority.
struct CurrentAcceptanceFacts {
    AcceptedSessionAuthentication accepted;
    CurrentAccountFacts account;
    CurrentInstallationFacts installation;
    std::string account_revision_ref, authenticator_revision_ref;
    std::string acceptance_revision_ref, snapshot_ref;
};
// Require a nonempty revision and both durations positive even when selecting only one.
struct SessionLifetimePolicy {
    std::string revision_ref;
    std::uint64_t normal_ms = 86400000, remembered_ms = 2592000000;
};
// Report fixed source failures for translation under §2.
enum class LifecycleSourceFailure : std::uint8_t {
    missing,
    denied,
    stale,
    unavailable,
    invalid_data,
    resource_limit
};
// #1306 binds the current owner settings producer. No server-file key is added.
class SessionLifetimeSettingsV1 {
  public:
    virtual ~SessionLifetimeSettingsV1() = default;
    // Read synchronously within this work and preflight the complete policy before allocation.
    virtual std::variant<SessionLifetimePolicy, LifecycleSourceFailure>
    load_lifetime_policy(const SessionLifecycleLimits &) = 0;
};

// Return exact committed metadata only after the required handoff.
struct SessionCredentialMetadata {
    std::string installation_ref, account_ref, session_ref, record_revision_ref;
    SessionRetention retention;
    std::int64_t lifetime_started_utc_ms, authenticated_utc_ms, expires_utc_ms;
};
// Identify the single revoked row and its committed revision.
struct SessionRevocationMetadata {
    std::string installation_ref, account_ref, session_ref, record_revision_ref;
};
// Disclose only authorized metadata, including whether this is the requesting session.
struct InspectedAccountSession {
    std::string session_ref, record_revision_ref;
    InspectedSessionState state;
    bool is_requesting_session;
    std::int64_t lifetime_started_utc_ms, authenticated_utc_ms, expires_utc_ms;
};
// Return a cursor only when a validated probe proves another row.
struct SessionInspectionPage {
    std::string installation_ref, account_ref, snapshot_ref;
    std::int64_t observed_utc_ms;
    std::vector<InspectedAccountSession> sessions;
    std::optional<std::string> next_after_session_ref;
};
// Only token-free values may reach replies and audit-facing projections.
using SessionLifecycleReply =
    std::variant<SessionCredentialMetadata, SessionRevocationMetadata, SessionInspectionPage>;
// Preserve actual outcome even when publication fails or delivery is unknown.
struct SessionLifecycleCompletion {
    TransactionOutcome transaction;
    WorkError work_error;
    std::optional<LifecycleFailure> failure;
    std::optional<SessionLifecycleReply> reply;
    CredentialPublication publication;
};

// Private server port. Only the host-gated matching completion can publish (§8).
class SessionCredentialEmitter {
  public:
    virtual ~SessionCredentialEmitter() = default;
    // Borrow once synchronously after independent UTC and expiry checks. Never retain or log.
    // Only handed_to_emitter confirms handoff. Throws or invalid results mean delivery_unknown.
    virtual CredentialPublication publish(std::span<const char, 64> token_hex,
                                          const SessionCredentialMetadata &,
                                          SessionClockSample publication_time) = 0;
};

// Report thread or callback misuse without carrying input bytes.
class SessionLifecyclePreparationFailure final : public std::runtime_error {
  public:
    explicit SessionLifecyclePreparationFailure(StorageError);
    [[nodiscard]] StorageError code() const noexcept;

  private:
    StorageError code_;
};
// Report pre-admission input, limit or allocation failure.
class SessionLifecycleInputFailure final : public std::runtime_error {
  public:
    explicit SessionLifecycleInputFailure(LifecycleFailure);
    [[nodiscard]] LifecycleFailure code() const noexcept;

  private:
    LifecycleFailure code_;
};

// Private host composition binds current sources, settings and the original request.
class SessionLifecyclePorts;
// One matched body/completion pair. Only the host binding can forward it.
class SessionLifecyclePreparedWork final {
  public:
    SessionLifecyclePreparedWork(SessionLifecyclePreparedWork &&) noexcept;
    SessionLifecyclePreparedWork &operator=(SessionLifecyclePreparedWork &&) noexcept;
    ~SessionLifecyclePreparedWork();

  private:
    friend class SessionLifecycleService;
    friend class SessionLifecyclePorts;
    struct Impl;
    explicit SessionLifecyclePreparedWork(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> impl_;
};
// Prepare on the Qt owner. Dependencies live through completion or destruction.
class SessionLifecycleService final {
  public:
    using Completion = std::function<void(SessionLifecycleCompletion)>;
    SessionLifecycleService(SessionLifecyclePorts &, SessionLifecycleLimits = {});
    // Require completion and, exactly for credential operations, the private emitter.
    [[nodiscard]] SessionLifecyclePreparedWork
    make_work(const SessionLifecycleCommand &, SessionCredentialEmitter *, Completion) const;

  private:
    SessionLifecyclePorts &ports_;
    SessionLifecycleLimits limits_;
};
} // namespace subathon::server
