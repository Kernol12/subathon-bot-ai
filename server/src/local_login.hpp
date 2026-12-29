// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-008 (#585): the local-login owner of the sign_in purpose, docs/contracts/
// local-login-authority-v1.md (LA) §§2-7 on the API-013 auth host (api_host_auth.hpp, H:), with
// advisor decision 585.2 (Q1-Q9). Server-private: #1306 composes it, #262 integrates the accepted
// login (LA09-LA14) and #973 carries the refusal set onto the wire unchanged.
// - Composition registers ONE owner as AuthPorts::dispatchers[sign_in] (Q8: reauthentication
//   stays unregistered) and passes every admitted sign_in Q to start(). stage_kinds() is the
//   compiled list of the six StageKind values (RC20).
// - Pipeline (LA §7): initial_read -> worker verify_password -> accept_verified -> worker
//   propose_password_upgrade, whose source reads and checks are the upgrade_read,
//   upgrade_check_before and upgrade_check_after stages -> save_upgrade when a replacement is
//   ready -> end_password_work -> AcceptedHandoff. A refusal decided off the writer is published
//   from a refusal stage: accept_verified with a "not verified" payload (Q1).
// - Replies (RC13, Q2): only finish_auth(refusal) with the one member of the refusal set, from
//   the completion of an installation-comparing stage; never success (LA l.392-393). Every other
//   end cancels Q with no reply (`unavailable`). The internal categories stay separate.
// - Threads: every member runs on the Qt owner (the writer owner of the auth host). Only the
//   owner's private worker thread runs the password primitives and its PasswordLoginSource,
//   which waits for one bridge cell at a time with a bounded wake (LA §3, Q5).
#pragma once
#include "api_host_auth.hpp"
#include <subathon/server/session_lifecycle.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace subathon::server::local_login {
namespace auth = api_host::auth;
namespace testing {
class LocalLoginAccess; // test-only inspection and pause points, defined in test targets
}

// RC13, Q2: the fixed nonsecret refusal set. Its ONE member, for denied and for stale with
// unchanged installation facts, is the http-api-v1 CommonFailure code `not_authorized`
// (l.105-106). No other reply bytes exist in this owner.
inline constexpr std::string_view refusal_bytes = "not_authorized";

// LA §8 internal categories. Observable in tests only; never part of a reply.
enum class Category : std::uint8_t {
    denied,
    stale,
    resource_refusal,
    unavailable,
    invalid_source,
    cancelled
};

// Engineering limits (LA §3, §5). Tests may only reduce them; `hashing` comes from composition
// (585.2 scope item 8), so tests can lower the desired cost.
struct LoginOptions {
    PasswordHashingOptions hashing;
    std::size_t slot_count = 64;         // LA l.196 registry slots
    std::uint64_t deadline_ms = 30000;   // LA l.293 pipeline resource deadline (Q5)
    std::int64_t freshness_ms = 300000;  // LA l.415 inclusive UTC age
    std::uint64_t retention_ms = 300000; // LA l.417 elapsed retention cutoff
    std::chrono::milliseconds wake{20}; // bounded wake: worker cell waits, owner status checks (Q5)
};

enum class Validity : std::uint8_t { live, invalidated, poisoned };
enum class Mint : std::uint8_t { available, reserved, consumed };

class LocalLoginOwner;
// Q3: one accepted login whose password work has ended, with its original Q. Move-only; only
// the owner makes one. Its request association is what with_accepted() checks (LA09).
class AcceptedLogin final {
  public:
    AcceptedLogin(AcceptedLogin &&) noexcept;
    AcceptedLogin &operator=(AcceptedLogin &&) noexcept;
    ~AcceptedLogin();
    AcceptedLogin(const AcceptedLogin &) = delete;
    AcceptedLogin &operator=(const AcceptedLogin &) = delete;
    auth::AuthRequestHandle &request() noexcept;
    std::string_view attempt_ref() const noexcept; // nonsecret correlation only (LA l.165)

  private:
    friend class LocalLoginOwner;
    struct Binding;
    AcceptedLogin(auth::AuthRequestHandle, std::shared_ptr<const Binding>, std::string attempt);
    std::optional<auth::AuthRequestHandle> request_;
    std::shared_ptr<const Binding> binding_;
    std::string attempt_;
};
// Q3: the private success handoff port. take() runs once on the Qt owner for each acceptance
// still eligible after its password work ended. With no port registered, Q ends with no reply.
class AcceptedHandoff {
  public:
    virtual ~AcceptedHandoff() = default;
    virtual void take(AcceptedLogin) = 0;
};
// LA §5 (Q4): one mint reservation of one accepted login for one work identity.
struct MintReservation {
    std::size_t slot = 0;
    std::uint64_t generation = 0, work = 0;
};
// Private projection for this work only. The verifier remains with the login owner.
struct ReservedLogin {
    MintReservation reservation;
    CurrentAcceptanceFacts facts;
    SessionClockSample execution;
};

// Test-only views (LocalLoginAccess). Nothing here is a reply or an authority.
struct AcceptanceView {
    std::string attempt_ref, acceptance_revision_ref, credential_revision, verifier;
    std::int64_t accepted_utc_ms = 0;
    Validity validity = Validity::live;
    Mint mint = Mint::available;
};
struct AttemptView {
    std::size_t slot = 0;
    std::uint64_t generation = 0;
    std::vector<auth::StageKind> stages; // posted stages, in order
    std::vector<Category> categories;    // internal decisions, in order
    unsigned refusals = 0;               // finish_auth(refusal) calls the host accepted
    bool verified = false;               // the worker's native verify returned verified
    bool native_held = false;            // the worker waits at the hold_native pause point
    std::optional<AcceptanceView> accepted;
    std::optional<PasswordUpgradeOutcome> upgrade;
    bool done = false; // the pipeline ended (Q ended or handed off) and the worker returned
};

class LocalLoginOwner final : public auth::AuthStageDispatcher {
  public:
    explicit LocalLoginOwner(LoginOptions = {});
    ~LocalLoginOwner() override; // shutdown(), then joins the worker once it has returned
    LocalLoginOwner(const LocalLoginOwner &) = delete;
    LocalLoginOwner &operator=(const LocalLoginOwner &) = delete;

    // LA try_admit/start (l.125-126) after AuthHost::try_begin_auth admitted Q: takes Q into one
    // registry slot and posts initial_read. nullopt: started. A done, unreserved acceptance
    // whose elapsed age reached retention_ms by Q's sample is retired for it (LA l.201-203).
    // A full registry refuses resource_refusal before any stage, with no eviction (LA24); a job
    // or elapsed failure is unavailable. Either refusal cancels Q with no reply.
    std::optional<Category> start(auth::AuthRequestHandle);
    void set_handoff(std::shared_ptr<AcceptedHandoff>);
    // LA cancel/shutdown (l.132): ends every live Q, also one after its handoff (#1877), abandons
    // the bridge cell, admits nothing new. Qt owner only.
    void shutdown();

    // LA l.153, §5 (Q4): reserves `login` for `work` after membership, request liveness, the
    // attempt, the full current facts against its lineage, access, UTC freshness and elapsed
    // retention. `current` and both times come from the caller's own current stage (#262).
    std::variant<MintReservation, Category>
    with_accepted(AcceptedLogin &login, std::uint64_t work, std::string_view attempt_ref,
                  const CompleteLocalCredentialFacts &current, std::optional<std::int64_t> utc_ms,
                  std::optional<std::uint64_t> elapsed_ns);
    // Lifecycle only. Check the active work on login's original Q and full lineage before
    // sampling its clock and elapsed time. Reserve once and project within both owners' limits.
    std::variant<ReservedLogin, Category>
    reserve_mint(AcceptedLogin &login, std::uint64_t work, std::string_view attempt_ref,
                 const CompleteLocalCredentialFacts &current, CurrentSessionClock &clock,
                 const SessionLifecycleLimits &limits);
    // At mutation, repeat checks for that reservation with fresh facts and the same execution UTC.
    std::optional<Category> revalidate_mint(AcceptedLogin &, const ReservedLogin &,
                                            const CompleteLocalCredentialFacts &current);
    // Settle once even if completion is withheld. Commit consumes, unknown poisons. Invalidate
    // on known noncommit unless current, fresh eligibility on live Q is proved. Ignore foreign
    // or stale reservations. Only explicit redispatch on surviving Q can try again.
    void settle_mint(const MintReservation &, const SqliteWorkResult &);

    // AuthStageDispatcher (H:164-175).
    std::optional<api_host::OwnedReply> execute(auth::AuthExecution &, auth::StageView) override;
    void settle(const auth::AuthSettlementView &) noexcept override;
    void complete(auth::AuthCompletion &, const auth::StageResultView &) override;
    std::span<const auth::StageKind> stage_kinds() const noexcept override;

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
    // The one place an AcceptedLogin is made (its constructor is private to this friend).
    static AcceptedLogin make_login(auth::AuthRequestHandle, std::weak_ptr<void> owner,
                                    std::size_t slot, std::uint64_t generation,
                                    std::string attempt);
    // Test-only reach, private and called only by LocalLoginAccess (test targets): the views,
    // and pause points that hold a stage post or the worker's first native call until release().
    struct Pause {
        std::function<bool(auth::StageKind)> hold_post;
        std::function<void(auth::StageKind)> posted;
        bool hold_native = false;
    };
    std::vector<AttemptView> observe() const;
    void pause(Pause);
    void release();
    friend class testing::LocalLoginAccess;
};
} // namespace subathon::server::local_login
