// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): the M4 setup-code issuer and the M1 initial-owner pipeline over the
// API-014 guarded host, docs/contracts/identity-enrollment-v1.md (cited IE). The port facts
// below are IE §3's executable form (N5): #1387's SQL producers fill and read the same
// encodings. Server-private, library subathon_identity_enrollment.
#pragma once
#include "api_host_auth.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <subathon/core/enrollment_codes.hpp>
#include <variant>
#include <vector>

namespace subathon::server::identity {
namespace auth = api_host::auth;
using Code = core::enrollment::Code;
using Digest = std::array<std::uint8_t, 32>;

// IE V2: unkeyed BLAKE2b-256 over the 26 folded ASCII bytes of a code.
Digest code_digest(const Code &code);
// IE V1/V3: one code from 26 bytes of the system random source.
Code random_code();
// GE P15 (#1401; advisor 1387.1 S2, 1401.3 Q4): the real candidate-key producer. Each call
// draws 32 bytes from the system random source and yields them as 64 lowercase hex characters,
// within the 256-byte account-reference bound (identity-storage-v1.md D7). It makes no storage,
// network or worker call and never redraws. A key that names an existing account is refused by
// P3's insert and P7's CAS in the final transaction, failing closed (GE ER37). No production
// composition binds it yet (#1306; GE G2 interim: production M1/M2 admission is unavailable).
std::shared_ptr<auth::CandidateKeyPort> random_candidate_keys();

// IE O3: the facts of a P8 EnrollmentControl (its `detail`).
struct CurrentCode {
    Digest digest{};
    std::int64_t issued_utc_ms = 0, expires_utc_ms = 0;
    friend bool operator==(const CurrentCode &, const CurrentCode &) = default;
};
struct ControlFacts {
    bool owner_exists = false; // IE O1, derived by the producer
    bool closed = false;       // T2 bootstrap state
    std::optional<CurrentCode> code;
    friend bool operator==(const ControlFacts &, const ControlFacts &) = default;
};
// IE O4: the named P9 transitions (a ControlTransition's `detail`).
struct IssueCode {
    CurrentCode code;
    friend bool operator==(const IssueCode &, const IssueCode &) = default;
};
struct ConsumeAndClose {
    Digest digest{};
    friend bool operator==(const ConsumeAndClose &, const ConsumeAndClose &) = default;
};
using ControlChange = std::variant<IssueCode, ConsumeAndClose>;
// IE O5, T3/T4: P12's recovery facts and P13's initial set (generation 1, eight codes).
struct RecoveryFacts {
    bool set_present = false;
    friend bool operator==(const RecoveryFacts &, const RecoveryFacts &) = default;
};
struct RecoveryEntry {
    std::string selector, verifier;
    friend bool operator==(const RecoveryEntry &, const RecoveryEntry &) = default;
};
struct InitialSet {
    std::vector<RecoveryEntry> codes;
    friend bool operator==(const InitialSet &, const InitialSet &) = default;
};
// IE O5 P11 and T5 categories: the `detail` of InitialAccess and AuditEvent.
inline constexpr std::string_view protected_owner = "protected_owner";
inline constexpr std::string_view setup_code_issued = "setup_code_issued";
inline constexpr std::string_view initial_owner_enrolled = "initial_owner_enrolled";

std::string encode(const ControlFacts &);
std::optional<ControlFacts> decode_control(std::string_view);
std::string encode(const ControlChange &);
std::optional<ControlChange> decode_change(std::string_view);
std::string encode(const RecoveryFacts &);
std::optional<RecoveryFacts> decode_recovery(std::string_view);
std::string encode(const InitialSet &);
std::optional<InitialSet> decode_set(std::string_view);

// IE §5 U3, U5 (owner decision DM): M1 reaches the password rule only through this seam;
// #1387's producers apply the username rule (U1, U2) themselves. nullopt is unavailable.
class EnrollmentPolicy {
  public:
    virtual ~EnrollmentPolicy() = default;
    virtual std::optional<bool> accepts_password(std::span<const std::byte> password) = 0;
};
// The production binding: applies U3 (core::enrollment::password_acceptable).
std::shared_ptr<EnrollmentPolicy> owner_policy();

// IE E5 (245.1 Q3): M1's secret output port. reserve() before any candidate; deliver() the
// eight codes (8 x 26 symbols) once after a normal commit; release() at every end.
class SecretOutput {
  public:
    virtual ~SecretOutput() = default;
    virtual bool reserve() = 0;
    virtual void deliver(std::span<const char> codes) = 0;
    virtual void release() = 0;
};
// The production binding until #1280 binds the real one: reserve() refuses.
std::shared_ptr<SecretOutput> unavailable_output();

// IE E3: the expensive password primitive (GE L1). nullopt is a failed call (GE L9).
class PasswordWork {
  public:
    virtual ~PasswordWork() = default;
    virtual std::optional<std::string> create(std::span<const std::byte> secret) = 0;
};
// create_password_hash with its default profile.
std::shared_ptr<PasswordWork> argon2id_work();

// IE §6: the compiled M4 dispatcher (issue_setup). Its originals come from the console adapter
// (IE §8), one at a time (C4); the generated code lives in a guarded buffer until the sink
// takes it or discard() wipes it.
class SetupIssuer final : public auth::GuardedStageDispatcher {
  public:
    SetupIssuer();
    ~SetupIssuer() override;
    SetupIssuer(const SetupIssuer &) = delete;
    SetupIssuer &operator=(const SetupIssuer &) = delete;
    std::optional<api_host::OwnedReply> execute(auth::EnrollmentExecution &,
                                                auth::GuardedStageView) override;
    void settle(const auth::GuardedSettlementView &) override;
    void complete(auth::GuardedCompletion &, const auth::GuardedResultView &) override;
    // Wipes a code that no sink took (IE I4, I5).
    void discard() noexcept;
    // Whether a generated code is still held (IE I4, I5; observable for tests).
    bool holds_code() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// IE §7: the M1 pipeline (initial_owner): the dispatcher plus the driver of one admitted
// original at a time. #1280's route hands it the admitted handle; #1306 composes the seams.
class InitialOwner final : public auth::GuardedStageDispatcher {
  public:
    struct Seams {
        std::shared_ptr<EnrollmentPolicy> policy = owner_policy();
        std::shared_ptr<SecretOutput> output = unavailable_output();
        std::shared_ptr<PasswordWork> work = argon2id_work();
    };
    explicit InitialOwner(Seams);
    ~InitialOwner() override;
    InitialOwner(const InitialOwner &) = delete;
    InitialOwner &operator=(const InitialOwner &) = delete;
    // Drives one admitted initial_owner original to its end. Answers false (and ends it) when
    // another original is still being driven.
    bool start(auth::AuthRequestHandle);
    // Whether an original is still being driven (its handle held).
    bool running() const noexcept;
    std::optional<api_host::OwnedReply> execute(auth::EnrollmentExecution &,
                                                auth::GuardedStageView) override;
    void settle(const auth::GuardedSettlementView &) override;
    void complete(auth::GuardedCompletion &, const auth::GuardedResultView &) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace subathon::server::identity
