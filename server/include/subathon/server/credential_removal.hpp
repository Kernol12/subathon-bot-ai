// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) provider credential removal and exceptional reset.
// Logical boundary: docs/contracts/credential-removal-logic-v1.md (logic).
// Physical boundary: docs/contracts/credential-removal-sql-v1.md (sql).
// Tests-stage declarations only; the implementation defines every body in server/src.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <subathon/server/credential_storage.hpp>
#include <subathon/server/session_resolution.hpp>
#include <subathon/server/sqlite_permission_graph.hpp>
#include <variant>

namespace subathon::server {
class SqliteWorkSession;
struct SqliteWorkResult;

// Stored action values (sql l.57, l.137): 0 remove, 1 recovery reset.
enum class CredentialRemovalAction : std::uint8_t { remove = 0, reset = 1 };

// One owner-issued reference: a domain byte (01 intent, 02 selection, 03 confirmation),
// 16 process-epoch bytes and an 8-byte big-endian positive counter (sql l.88-92).
using CredentialRemovalRef = std::array<std::uint8_t, 25>;

// Redacted refusal categories. Each names its contract source; corrections 05 to 11
// (credential-removal-repin-v26-corrections.md) map the logic contract's unnamed refusals.
// Check order (corrections 08.2, 09): 1 version gate, then the caller's own command bytes:
// bounds, then shape, of every scope field and command reference, the action value (0 or 1)
// and, for apply and readback, action vs confirmation presence (no state read; 09.2);
// 2 session and freshness; 3 graph and enrolled trust; 4 slot domains; 5 grant. Authority
// has passed only after step 5. 6 state checks, per operation (09.3, 09.5, 10.1-10.3):
//   prepare: scope installation only;
//   apply: 1 retained row looked up by the command's own (installation, intent): a
//     decodable field that differs -> conflict; else a field needed for the comparison
//     that cannot be decoded -> invalid_retained_data; else exact (action, scope,
//     principal, selection and confirmation all equal) -> closure verified -> receipt,
//     or a failed closure -> invalid_retained_data (logic l.181);
//     2 foreign installation; 3 live or suspended intent, different command -> conflict;
//     4 suspended handle with the exact command -> uncertain; 5 no live handle, or one not
//     issued to the current session and authentication -> stale; otherwise (live,
//     unsuspended, exact, this session and authentication) continue to step 7;
//   readback (retained rows and the suspended state only): 1 as apply's item 1, 2 foreign
//     installation, 3 suspended intent, different command -> conflict, 4 suspended handle
//     -> uncertain, otherwise NoReceipt.
// 7 selection and classification, including the key state (08.3). Nothing before selection
// reads a credential row. A suspended handle is never met by a production turn: after an
// uncertain outcome the owner is discarded with the failed writer (correction 11), and
// 09.5's uncertain is observable only through the synthetic finish() seam.
enum class CredentialRemovalRefusal : std::uint8_t {
    not_implemented,     // Test-first stub sentinel only; never a contract result.
    unsupported_version, // Head outside verified_v26 (sql l.117-120).
    invalid_input,       // Step 1: an empty or malformed scope field or command reference
                         // (logic l.14; storage-v1 l.159-170; domain byte or counter, sql
                         // l.88-92, l.130-131; 08.2); an action other than 0 or 1 (sql l.57)
                         // or, for apply and readback, an action that disagrees with the
                         // confirmation's presence (sql l.66-67) (09.2).
                         // Step 6: a foreign scope installation (sql l.125-129).
    denied,              // No complete current grant (logic l.17-26), or any other evaluator
                         // error at step 5 (08.1); a provider/connector slot value that loads
                         // but is out of domain, in either channel, at step 4 (graph §6; 05.7
                         // as narrowed by 06.1); session revoked, epoch mismatch, no current
                         // session or expired (06.2).
    renewal_required,    // Owner rule, not the resolver's: age outside [0, 300000) ms, a future
                         // authentication or no trusted clock sample (logic l.28-33; 730.37 item 1).
    stale,               // Apply only. Selected row changed or missing (logic l.58-60), or the
                         // handle no longer denotes a live held selection for this session and
                         // authentication: no live handle for the intent, or one not issued to
                         // the current session and authentication (logic l.45-47, example l.177;
                         // 05.4-05.6; 08.4; step 6 item 5, 09.1, 09.5, 10.3).
    conflict,            // Same installation and intent ID, different canonical command, retained
                         // or live, any operation that reads them; before stale. Including a
                         // wrong confirmation and a broken-closure or suspended intent, and a
                         // retained row with any decodable field that differs, even if another
                         // field cannot be decoded (logic l.134-136, example l.180; 05.3; 09.1
                         // item 3; 09.5; 09.6; 10.1; 10.2).
    absent,              // Redacted absence, prepare only and only after authority (logic l.171;
                         // reset target, 05.2). Apply reports stale; readback NoReceipt.
    ineligible,          // Record not eligible for the action (logic l.64-73): unreadable record
                         // for remove (05.1), healthy record for reset (05.2).
    resource_limit,      // Every resource source: a caller scope field over its bound at step 1
                         // (storage-v1 l.159-170; 08.2); a session resource_limit at step 2
                         // (06.2); a graph value over the load limits or a graph load
                         // resource_limit at step 3 (06.1, 07.1); evaluator input_limit,
                         // result_limit, allocation_failure or bad_alloc at step 5 (08.1); an
                         // over-bound or unbounded stored value at step 7 (logic l.50-55).
    compatibility,       // Recognizable envelope, unknown version (logic l.74-76).
    unavailable,         // Key, crypto or issuance (logic l.68-69; sql l.92); a key failure is
                         // reported only at step 7, after authority (logic l.33; 08.3); a
                         // permission trust that is not the enrolled permission-credentials-v1
                         // digest; session unavailable or invalid_stored_data (06.2); unstorable
                         // or invalid stored graph data (06.1); graph load missing, unavailable
                         // or invalid_data (07.1); evaluator facts_unavailable (08.1).
    invalid_retained_data, // Broken receipt closure (logic l.126; sql l.137, l.147): exact
                           // command only; or, for the command's own (installation, intent)
                           // row, a field needed for the comparison cannot be decoded and no
                           // decodable field differs, so equality cannot be determined; step 6
                           // item 1 (sql l.131-132; 09.6 as narrowed by 10.2).
    uncertain              // Writer outcome not yet resolved (logic l.98-100, l.141-142): step 6
                           // for apply and readback, the exact command's handle suspended
                           // (sql l.98-99; logic l.174; 09.5).
};

// Injected process randomness (sql l.88: libsodium randombytes). The owner draws one
// 16-byte epoch before its first issuance; no value means issuance refuses unavailable.
class CredentialRemovalRandomness {
  public:
    virtual ~CredentialRemovalRandomness() = default;
    virtual std::optional<std::array<std::uint8_t, 16>> draw_epoch() = 0;
};
// The production source: sodium_init, then randombytes_buf.
class SodiumCredentialRemovalRandomness final : public CredentialRemovalRandomness {
  public:
    std::optional<std::array<std::uint8_t, 16>> draw_epoch() override;
};

// The permission binding is fixed by revision permission-credentials-v1 (graph §6), not
// injected: remove uses credentials.remove.v1 and reset credentials.recovery-reset.v1
// (logic l.25-26), each over slots provider (the scope's one-byte provider tag) and
// connector (the exact connector instance ref). Installation, subject and secret slot are
// not permission resources (graph §6; sql l.125-129).
inline constexpr std::string_view credential_remove_operation = "credentials.remove.v1";
inline constexpr std::string_view credential_reset_operation = "credentials.recovery-reset.v1";

// The sources of one serialized writer turn (logic l.28-31). All are borrowed for the
// call and must read the same active caller-owned work. The owner reads the session
// through check_current_session (session_resolution.hpp), the resolver's own bounds,
// consistency, revocation and epoch checks, then samples the clock once and applies its
// own freshness rule. It never calls the resolver for freshness (730.37 item 1).
// Step 2 mapping, in the shipped session order (correction 06.2; 730.39, as rates at
// sqlite_rate_overrides.cpp:239-246): session resource_limit -> resource_limit;
// unavailable or invalid_stored_data -> unavailable; revoked, epoch mismatch or no current
// session (every other session failure) -> denied; then one clock sample: now >= expires
// -> denied (before freshness, session-resolution-v1 step 6); then the owner's freshness
// rule -> renewal_required. A SqliteWorkFailure from the session source propagates
// unchanged; any other exception from the helper is reported unavailable.
// Graph load seam (step 3): the owner opens SqlitePermissionGraphUnit on turn.work for
// the session's installation_ref (the request's, checked equal by the helper), with the
// borrowed trust and the owner's graph limits, and calls load().
// Graph-failure mapping at step 3, before authority, disclosing nothing (correction 07.1;
// 730.42; as rates at sqlite_rate_overrides.cpp:247-248): PermissionGraphFailure
// resource_limit -> resource_limit; missing, unavailable and invalid_data -> unavailable.
// Step-5 evaluator mapping, exactly as rates' rate_result (correction 08.1;
// sqlite_rate_overrides.cpp:1289-1302): EffectivePermissionError input_limit, result_limit,
// allocation_failure and std::bad_alloc -> resource_limit; facts_unavailable -> unavailable;
// every other EffectivePermissionError -> denied. The evaluator never sees an out-of-bound
// or malformed scope: those refuse at step 1 (08.2).
struct CredentialRemovalTurn {
    const SqliteWorkSession &work;
    CurrentSessionSource &sessions; // Authoritative session record, e.g. SqliteAccountSessionUnit.
    CurrentSessionClock &clock;     // Trusted execution clock bound to this work.
    const SessionLookupRequest &principal; // The signed-in session of this request.
};

struct CredentialRemovalPrepared {
    CredentialRemovalRef intent;
    CredentialRemovalRef selection;
    std::optional<CredentialRemovalRef> confirmation; // Reset only (logic l.34-35).
};
// One canonical command. The scope is borrowed for the call.
struct CredentialRemovalCommand {
    CredentialRemovalAction action;
    CredentialScope scope;
    CredentialRemovalRef intent;
    CredentialRemovalRef selection;
    std::optional<CredentialRemovalRef> confirmation;
};
// A retained accepted outcome (logic l.121-123): never credential data or handles.
struct CredentialRemovalReceipt {
    CredentialRemovalAction disposition;
    std::int64_t accepted_utc_ms;
};
struct CredentialRemovalStaged {};    // Deletion, intent and audit staged; not success.
struct CredentialRemovalNoReceipt {}; // Resolved readback found no accepted receipt.
enum class CredentialRemovalCompletion : std::uint8_t {
    not_implemented, // Test-first stub sentinel only.
    committed,
    rolled_back,
    uncertain
};

using CredentialRemovalPrepareResult =
    std::variant<CredentialRemovalPrepared, CredentialRemovalRefusal>;
using CredentialRemovalApplyResult =
    std::variant<CredentialRemovalStaged, CredentialRemovalReceipt, CredentialRemovalRefusal>;
using CredentialRemovalReadbackResult =
    std::variant<CredentialRemovalReceipt, CredentialRemovalNoReceipt, CredentialRemovalRefusal>;

// The serialized owner. It holds the process epoch, the counter and the live handle map
// (sql l.88-104); destroying it is process loss. Composition invariant (correction 11;
// owner HH = A, 730.50; api-host-lifecycle-boundary-v1 l.128-129, l.235, l.263): after an
// uncertain outcome this owner is discarded with the failed writer; a new owner and writer
// exist only after a process restart or a validated recovery. The writer alone does not
// enforce it (sqlite_writer.cpp l.1358-1363); PR3b tests the refusal. Every call
// re-resolves the principal, the grant and freshness inside the given turn.
// SqliteWorkFailure propagates unchanged.
// The trust is borrowed for the owner's lifetime. Each call compares the SHA-256 of its
// canonical encoding and the stored graph's catalog against the enrolled
// permission-credentials-v1 entry, as rates do; any mismatch refuses unavailable.
// Constructor change (730.38 Q3): the former fourth parameter, the injected
// CredentialRemovalPermissionBinding, is removed; the operations and slots are the
// compiled constants above, checked through the enrolled trust.
// The provisioned key is borrowed and must outlive the owner (730.39 R730H-5, choice ii):
// existing callers hold a live CredentialKey and lend it by const reference, as
// CredentialRepository does (credential_storage.hpp:93, :100) and SqliteGrantStore
// (detail/twitch_sqlite_grant_store.hpp:30; twitch_sqlite_grant_store.cpp:108). Every
// rvalue of the key or the trust, const or not, alone or together, is refused at compile
// time: the eight deleted overloads below cover each rvalue combination (Codex V730P3A-1).
// graph_limits are the limits of the step-3 graph load (default PermissionGraphLimits;
// raised limits let an over-4096-byte slot value load and reach step 4, correction 06.1).
// Production uses the default PermissionGraphLimits. The parameter exists only for that
// limit seam (730.41), following SqlitePermissionGraphUnit's trailing PermissionGraphLimits
// with its deleted temporary-trust overload (sqlite_permission_graph.hpp:118-121).
// The supplied limits apply to every step-3 graph load and projection; no step-3
// projection uses default bounds (Codex V730P3A-3).
class CredentialRemovalOwner final {
  public:
    CredentialRemovalOwner(CredentialRemovalRandomness &randomness,
                           const CredentialProvisionResult &key, const PermissionGraphTrust &trust,
                           PermissionGraphLimits graph_limits = {});
    // Key rvalue with a borrowed trust.
    CredentialRemovalOwner(CredentialRemovalRandomness &, CredentialProvisionResult &&,
                           const PermissionGraphTrust &, PermissionGraphLimits = {}) = delete;
    CredentialRemovalOwner(CredentialRemovalRandomness &, const CredentialProvisionResult &&,
                           const PermissionGraphTrust &, PermissionGraphLimits = {}) = delete;
    // Trust rvalue with a borrowed key.
    CredentialRemovalOwner(CredentialRemovalRandomness &, const CredentialProvisionResult &,
                           PermissionGraphTrust &&, PermissionGraphLimits = {}) = delete;
    CredentialRemovalOwner(CredentialRemovalRandomness &, const CredentialProvisionResult &,
                           const PermissionGraphTrust &&, PermissionGraphLimits = {}) = delete;
    // Both rvalues, const and non-const in every mix.
    CredentialRemovalOwner(CredentialRemovalRandomness &, CredentialProvisionResult &&,
                           PermissionGraphTrust &&, PermissionGraphLimits = {}) = delete;
    CredentialRemovalOwner(CredentialRemovalRandomness &, const CredentialProvisionResult &&,
                           const PermissionGraphTrust &&, PermissionGraphLimits = {}) = delete;
    CredentialRemovalOwner(CredentialRemovalRandomness &, CredentialProvisionResult &&,
                           const PermissionGraphTrust &&, PermissionGraphLimits = {}) = delete;
    CredentialRemovalOwner(CredentialRemovalRandomness &, const CredentialProvisionResult &&,
                           PermissionGraphTrust &&, PermissionGraphLimits = {}) = delete;
    ~CredentialRemovalOwner();
    CredentialRemovalOwner(const CredentialRemovalOwner &) = delete;
    CredentialRemovalOwner &operator=(const CredentialRemovalOwner &) = delete;

    // Read-only eligibility and issuance; no durable write (logic l.39-48; sql l.95).
    [[nodiscard]] CredentialRemovalPrepareResult prepare(const CredentialRemovalTurn &turn,
                                                         CredentialRemovalAction action,
                                                         const CredentialScope &scope);
    // Fresh admission stages the exact deletion, intent and audit in the turn's work;
    // an exact retained command returns its receipt with no write (logic l.131-136).
    [[nodiscard]] CredentialRemovalApplyResult apply(const CredentialRemovalTurn &turn,
                                                     const CredentialRemovalCommand &command);
    // Consumes, keeps or suspends the live handle from the writer completion (sql l.98-100).
    // A synthetic uncertain completion here is the owner-level test seam for suspended
    // handles (V730P3A-18); it is neither a writer fail-close test nor a recovery test.
    [[nodiscard]] CredentialRemovalCompletion finish(const CredentialRemovalRef &intent,
                                                     const SqliteWorkResult &completion);
    // Fresh authorized readback of the retained intent; never acts (logic l.99-100, l.127-129).
    [[nodiscard]] CredentialRemovalReadbackResult readback(const CredentialRemovalTurn &turn,
                                                           const CredentialRemovalCommand &command);

  private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace subathon::server
