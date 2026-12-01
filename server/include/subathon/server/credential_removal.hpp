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
#include <string>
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

// Redacted refusal categories. Each names its contract source.
enum class CredentialRemovalRefusal : std::uint8_t {
    not_implemented,       // Test-first stub sentinel only; never a contract result.
    unsupported_version,   // Head outside verified_v26 (sql l.117-120).
    invalid_input,         // Bad or foreign scope (logic l.14; sql l.125-129).
    denied,                // No complete current grant (logic l.17-26).
    renewal_required,      // Age outside [0, 300000) ms, future or unknown (logic l.30-33).
    stale,                 // Selected row changed or missing (logic l.58-60).
    conflict,              // Same intent ID, different canonical command (logic l.134-136).
    absent,                // Redacted absence at prepare (logic example l.171).
    ineligible,            // Record not eligible for the action (logic l.64-73).
    resource_limit,        // Over-bound or unbounded stored value (logic l.50-55).
    compatibility,         // Recognizable envelope, unknown version (logic l.74-76).
    unavailable,           // Key, crypto or issuance (logic l.68-69; sql l.92).
    invalid_retained_data, // Broken receipt closure (logic l.126; sql l.137, l.147).
    uncertain              // Writer outcome not yet resolved (logic l.98-100, l.141-142).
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

// Trusted composition dependency, never decoded from a request: the catalog operations
// for the two distinct granular grants (logic l.25-26) and the resource slots their
// request binds from the exact connector scope (logic l.20-21).
struct CredentialRemovalPermissionBinding {
    std::string remove_operation;
    std::string reset_operation;
    std::string installation_slot;
    std::string connector_slot;
};

// The sources of one serialized writer turn (logic l.28-31). All are borrowed for the
// call and must read the same active caller-owned work.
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
// (sql l.88-104); destroying it is process loss. Every call re-resolves the principal,
// the grant and freshness inside the given turn. SqliteWorkFailure propagates unchanged.
class CredentialRemovalOwner final {
  public:
    CredentialRemovalOwner(CredentialRemovalRandomness &randomness,
                           const CredentialProvisionResult &key, const PermissionGraphTrust &trust,
                           CredentialRemovalPermissionBinding binding);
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
