// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR3: test-only fail-closed stub of credential_removal.hpp.
// Every body returns the not_implemented sentinel, which no row expects; nothing throws,
// aborts, reads or writes. Never linked into production; the implementation replaces it.
#include <subathon/server/credential_removal.hpp>

namespace subathon::server {
struct CredentialRemovalOwner::State {};

std::optional<std::array<std::uint8_t, 16>> SodiumCredentialRemovalRandomness::draw_epoch() {
    return std::nullopt;
}

CredentialRemovalOwner::CredentialRemovalOwner(CredentialRemovalRandomness &,
                                               const CredentialProvisionResult &,
                                               const PermissionGraphTrust &,
                                               CredentialRemovalPermissionBinding) {}
CredentialRemovalOwner::~CredentialRemovalOwner() = default;

CredentialRemovalPrepareResult CredentialRemovalOwner::prepare(const CredentialRemovalTurn &,
                                                               CredentialRemovalAction,
                                                               const CredentialScope &) {
    return CredentialRemovalRefusal::not_implemented;
}
CredentialRemovalApplyResult CredentialRemovalOwner::apply(const CredentialRemovalTurn &,
                                                           const CredentialRemovalCommand &) {
    return CredentialRemovalRefusal::not_implemented;
}
CredentialRemovalCompletion CredentialRemovalOwner::finish(const CredentialRemovalRef &,
                                                           const SqliteWorkResult &) {
    return CredentialRemovalCompletion::not_implemented;
}
CredentialRemovalReadbackResult CredentialRemovalOwner::readback(const CredentialRemovalTurn &,
                                                                 const CredentialRemovalCommand &) {
    return CredentialRemovalRefusal::not_implemented;
}
} // namespace subathon::server
