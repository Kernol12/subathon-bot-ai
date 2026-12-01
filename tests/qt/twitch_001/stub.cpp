// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 tests stage only: fail-closed definitions for the declarations, linked into the
// twitch_001 test targets and never into a production target. Nothing here implements a
// specified behaviour, so every intended-red row fails at its own assertion, not at compile,
// link or abort. The implementation stage deletes this file.
// - Authorization refuses every call with Refusal::invalid_input (no example row expects it),
//   never leases, calls no port and reports nothing as known.
// - The codec refuses every value and encodes nothing.
// - The writer-outcome seam answers `committed` with records: a fail-closed writer_terminal
//   would satisfy the terminal rows without an implementation.
// - SecretBytes has a minimal working (unguarded) store so the fakes can hold values; no row
//   tests its memory protection.
#include <subathon/server/detail/twitch_store_outcome.hpp>
#include <subathon/server/twitch_authorization_records.hpp>
#include <vector>

namespace subathon::server::twitch {
struct SecretBytes::Storage {
    std::vector<unsigned char> bytes;
};
SecretBytes::SecretBytes() noexcept = default;
SecretBytes SecretBytes::copy_of(std::span<const unsigned char> bytes) {
    SecretBytes out;
    out.storage_ = std::make_unique<Storage>(Storage{{bytes.begin(), bytes.end()}});
    return out;
}
SecretBytes::~SecretBytes() = default;
SecretBytes::SecretBytes(SecretBytes &&) noexcept = default;
SecretBytes &SecretBytes::operator=(SecretBytes &&) noexcept = default;
std::span<const unsigned char> SecretBytes::bytes() const noexcept {
    return storage_ ? std::span<const unsigned char>(storage_->bytes)
                    : std::span<const unsigned char>{};
}

struct Authorization::State {};
Authorization::Authorization(HttpPort &, Clock &, StateSource &, GrantStore &, AuthorityPort &,
                             GrantObserver &, AuditPort &)
    : state_(std::make_unique<State>()) {}
Authorization::~Authorization() = default;
ApplicationGuidance Authorization::guidance(const ConnectorSetupContext &) const { return {}; }
Outcome<ApplicationGuidance> Authorization::submit_application(const SessionBinding &,
                                                               std::string_view,
                                                               std::span<const unsigned char>,
                                                               const ConnectorSetupContext &) {
    return Refusal::invalid_input;
}
Outcome<std::string> Authorization::begin_authorization(const SessionBinding &, GrantRole,
                                                        AuthorizationIntent,
                                                        const ConnectorSetupContext &) {
    return Refusal::invalid_input;
}
Outcome<GrantHealth> Authorization::complete_callback(const CallbackQuery &) {
    return Refusal::invalid_input;
}
void Authorization::register_required_scopes(GrantRole, std::string_view, ScopeSet) {}
Outcome<TokenLease> Authorization::acquire_user_token(GrantRole, const ScopeSet &) {
    return Refusal::invalid_input;
}
bool Authorization::lease_current(GrantRole, std::uint64_t) const { return false; }
void Authorization::report_rejected(GrantRole, std::uint64_t) {}
void Authorization::start() {}
void Authorization::maintain() {}
Outcome<DisconnectReport> Authorization::disconnect(const SessionBinding &, GrantRole) {
    return Refusal::invalid_input;
}
GrantHealth Authorization::health(GrantRole role) const {
    GrantHealth out;
    out.role = role;
    return out;
}
ConnectorReport Authorization::report(GrantRole) const { return {}; }

DecodedRecord decode_record(Slot, std::span<const unsigned char>) { return RecordUnreadable{}; }
SecretBytes encode_record(const ApplicationRecord &) { return {}; }
SecretBytes encode_record(const GrantRecord &) { return {}; }

namespace detail {
StoreOutcome classify_completion(const SqliteWorkResult &, UnitLogical) noexcept {
    return {StageResult::committed, std::nullopt, false};
}
StoreOutcome classify_admission_refusal(StorageError) noexcept {
    return {StageResult::committed, std::nullopt, false};
}
} // namespace detail
} // namespace subathon::server::twitch
