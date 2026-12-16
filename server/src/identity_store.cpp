// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001b (#1401): the SQL producers of the v27 identity tables; the contract is the header.
#include "identity_store.hpp"

#include "sqlite_migration_inspection.hpp"

#include <subathon/core/enrollment_policy.hpp>

#include <array>
#include <sodium.h>
#include <stdexcept>

namespace subathon::server::identity {
namespace {
constexpr auto unavailable = AccountSessionReadFailure::unavailable;
constexpr auto invalid_data = AccountSessionReadFailure::invalid_data;
using LW = LifecycleWriteResult;

QByteArray blob(std::string_view s) { return {s.data(), qsizetype(s.size())}; }
std::string text(const QVariant &v) { return v.toByteArray().toStdString(); }

// IS D7/D8: 32 bytes of the system random source as 64 lowercase hex characters.
std::string ref64() {
    if (sodium_init() < 0)
        throw std::runtime_error("libsodium unavailable");
    std::array<std::uint8_t, 32> b{};
    randombytes_buf(b.data(), b.size());
    static constexpr char x[] = "0123456789abcdef";
    std::string out;
    for (const auto c : b) {
        out += x[c >> 4];
        out += x[c & 0xF];
    }
    return out;
}
} // namespace

// The session and clock of the body that bound the producers; empty while unbound.
struct SqlIdentityProducers::Impl {
    std::optional<SqliteWorkSession> session;
    std::shared_ptr<CurrentSessionClock> clock;
    // The bound session when it carries the v27 tables; nullptr while unbound or below v27.
    // CatalogWriterAccess throws on a stale ticket (propagated, GE G11).
    const SqliteWorkSession *v27() const {
        return session && detail::CatalogWriterAccess::verified_v27(*session) ? &*session : nullptr;
    }
};

SqlIdentityProducers::SqlIdentityProducers() : impl_(std::make_unique<Impl>()) {}
SqlIdentityProducers::~SqlIdentityProducers() = default;
void SqlIdentityProducers::bind(const SqliteWorkSession &s,
                                std::shared_ptr<CurrentSessionClock> clock) noexcept {
    impl_->session = s;
    impl_->clock = std::move(clock);
}
void SqlIdentityProducers::revoke() noexcept {
    impl_->session.reset();
    impl_->clock.reset();
}
bool SqlIdentityProducers::bound() const noexcept { return impl_->session.has_value(); }
std::optional<std::int64_t> SqlIdentityProducers::stage_utc() const {
    if (!impl_->session || !impl_->clock)
        return std::nullopt;
    const auto sample = impl_->clock->sample_current();
    const auto *s = std::get_if<SessionClockSample>(&sample);
    return s ? std::optional{s->now_utc_ms} : std::nullopt;
}

auth::DirectoryAnswer SqlIdentityProducers::resolve(std::string_view installation,
                                                    std::string_view selection) {
    if (!impl_->session)
        return unavailable;
    const auto key = core::enrollment::username_key(selection); // U1, U2 first (1401.5)
    if (!key)
        return invalid_data; // 1401.3 Q3
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    const auto rows = s->execute(
        {"SELECT account_ref,binding_ref,revision_ref FROM main.subathon_identity_directory "
         "WHERE installation_ref=? AND username_key=? AND normalization=1",
         {blob(installation), blob(*key)}});
    if (rows.isEmpty())
        return AccountSessionReadFailure::missing;
    const auto &r = rows.front();
    return auth::DirectoryEntry{text(r[0]), text(r[1]), text(r[2])};
}

auth::PortRead<auth::PortWrite>
SqlIdentityProducers::compare_exchange_binding(const std::optional<auth::BindingFacts> &expected,
                                               const auth::BindingFacts &replacement) {
    if (!impl_->session)
        return unavailable;
    const auto key = core::enrollment::username_key(replacement.original_key);
    if (!key)
        return invalid_data;
    // IE T1 names only the first binding: no rebinding image, revision or detail.
    if (expected || !replacement.revision_ref.empty() || !replacement.detail.empty())
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    const auto i = blob(replacement.installation_ref), a = blob(replacement.account_ref);
    if (!s->execute({"SELECT 1 FROM main.subathon_identity_directory WHERE installation_ref=? "
                     "AND (username_key=? OR account_ref=?) LIMIT 1",
                     {i, blob(*key), a}})
             .isEmpty())
        return auth::PortWrite{LW::collision, {}};    // IS D1: one key, one key per account
    const auto binding = ref64(), revision = ref64(); // IS D8: drawn separately
    (void)s->execute({"INSERT INTO main.subathon_identity_directory(installation_ref,"
                      "username_key,normalization,account_ref,binding_ref,revision_ref) "
                      "VALUES(?,?,1,?,?,?)",
                      {i, blob(*key), a, blob(binding), blob(revision)}});
    return auth::PortWrite{LW::staged, {}};
}

// P8-P14: ACCESS-001c (#1409).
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
