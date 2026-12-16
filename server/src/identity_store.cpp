// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001b (#1401): tests-stage stub. Every producer answers unavailable and the seam binds
// nothing, so every row fails closed; the code commit replaces this file.
#include "identity_store.hpp"

namespace subathon::server::identity {
namespace {
constexpr auto unavailable = AccountSessionReadFailure::unavailable;
} // namespace

struct SqlIdentityProducers::Impl {};

SqlIdentityProducers::SqlIdentityProducers() : impl_(std::make_unique<Impl>()) {}
SqlIdentityProducers::~SqlIdentityProducers() = default;
void SqlIdentityProducers::bind(const SqliteWorkSession &,
                                std::shared_ptr<CurrentSessionClock>) noexcept {}
void SqlIdentityProducers::revoke() noexcept {}
bool SqlIdentityProducers::bound() const noexcept { return false; }
std::optional<std::int64_t> SqlIdentityProducers::stage_utc() const { return std::nullopt; }

auth::DirectoryAnswer SqlIdentityProducers::resolve(std::string_view, std::string_view) {
    return unavailable;
}
auth::PortRead<auth::PortWrite>
SqlIdentityProducers::compare_exchange_binding(const std::optional<auth::BindingFacts> &,
                                               const auth::BindingFacts &) {
    return unavailable;
}
auth::PortRead<auth::EnrollmentControl>
SqlIdentityProducers::read_enrollment_control(std::string_view, std::string_view) {
    return unavailable;
}
auth::PortRead<auth::PortWrite>
SqlIdentityProducers::compare_exchange_enrollment_control(const auth::EnrollmentControl &,
                                                          const auth::ControlTransition &) {
    return unavailable;
}
auth::PortRead<auth::AccessFacts>
SqlIdentityProducers::read_access(std::string_view, std::string_view, std::string_view) {
    return unavailable;
}
auth::PortRead<auth::PortWrite> SqlIdentityProducers::install_access(const auth::AccessAbsence &,
                                                                     const auth::InitialAccess &) {
    return unavailable;
}
auth::PortRead<auth::RecoveryControl>
SqlIdentityProducers::read_recovery_control(std::string_view, std::string_view) {
    return unavailable;
}
auth::PortRead<auth::PortWrite>
SqlIdentityProducers::compare_exchange_recovery_control(const auth::RecoveryControl &,
                                                        const auth::RecoveryTransition &) {
    return unavailable;
}
auth::PortRead<auth::PortWrite> SqlIdentityProducers::append_audit(const auth::AuditEvent &) {
    return unavailable;
}

} // namespace subathon::server::identity
