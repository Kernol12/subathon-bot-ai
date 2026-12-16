// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001b (#1401, Part 1 under advisor decisions 1401.3 and 1401.5): the SQL producers of
// the v27 identity tables (docs/contracts/identity-storage-v1.md, cited IS) behind the API-013
// and API-014 ports. This header and the PR's case table are the task's contract (1401.3 Q4).
// - Seam (GE G9, G11; 1387.1 S1 = A; 1401.3 Q2): the host binds the producers to its stage's own
//   writer session and stage clock for one body and revokes them before F5 and COMMIT
//   (auth::WriterSessionSeam). Any call while unbound answers `unavailable` before any storage
//   access (GE G11). A test may bind them to its own writer session through the same interface.
// - P6 `resolve` (GE P6; identity-enrollment-v1.md U1, U2, U5): U1 and U2 run first on the
//   selection (core::enrollment::username_key), before the v27 gate and any lookup (1401.5). A
//   refused selection answers `invalid_data`, never `missing` (1401.3 Q3); at M1 the consumer
//   then refuses (U6). Otherwise one indexed read of T1 by (installation, folded key,
//   normalization 1) answers the stored {account, binding, revision}, or `missing`.
// - Below v27 (1401.3; the 1046.15 Q1 pattern): on a session whose verified head is not the v27
//   entry (CatalogWriterAccess::verified_v27), every producer answers `unavailable` and runs no
//   SQL; the five tables may be absent there.
// - P7 `compare_exchange_binding` (GE P7; IE T1; IS D1, D8): insert on proven absence only. The
//   host fills the installation, the original key and the reserved account (GE G9). The stored
//   key is U2's folded bytes, normalization 1; binding_ref and revision_ref are generated (IS D8).
//   A key U1 refuses: `invalid_data`. A key already present, or an account that already has a
//   key: `collision`, no write. A passed `expected` image, or a non-empty revision or detail:
//   `unavailable`, no write (IE T1 names no rebinding transition).
// - P8-P14 answer `unavailable` until #1409 (ACCESS-001c). There, permission reads use
//   reference_permission_graph_trust(), the trust of the production readers
//   (reference_intake.cpp, rule_action_authority.cpp).
// Storage exceptions propagate unchanged (GE G11: no catch turns a SQL failure into absence).
// Server-private, library subathon_identity_enrollment; #1306 composes it into AuthHost.
#pragma once
#include "api_host_auth.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace subathon::server::identity {
namespace auth = api_host::auth;

class SqlIdentityProducers final : public auth::DirectoryPort,
                                   public auth::GuardedProducers,
                                   public auth::WriterSessionSeam {
  public:
    SqlIdentityProducers();
    ~SqlIdentityProducers() override;
    SqlIdentityProducers(const SqlIdentityProducers &) = delete;
    SqlIdentityProducers &operator=(const SqlIdentityProducers &) = delete;

    void bind(const SqliteWorkSession &, std::shared_ptr<CurrentSessionClock>) noexcept override;
    void revoke() noexcept override;
    // Whether a body has them bound now, and that body's stage UTC (#1409's P14 stamps T5 with
    // it); nullopt while unbound or when the clock is unavailable. Observable for tests.
    bool bound() const noexcept;
    std::optional<std::int64_t> stage_utc() const;

    auth::DirectoryAnswer resolve(std::string_view installation,
                                  std::string_view selection) override; // P6
    auth::PortRead<auth::PortWrite>
    compare_exchange_binding(const std::optional<auth::BindingFacts> &expected,
                             const auth::BindingFacts &replacement) override; // P7
    auth::PortRead<auth::EnrollmentControl>
    read_enrollment_control(std::string_view installation, std::string_view selection) override;
    auth::PortRead<auth::PortWrite>
    compare_exchange_enrollment_control(const auth::EnrollmentControl &,
                                        const auth::ControlTransition &) override;
    auth::PortRead<auth::AccessFacts> read_access(std::string_view installation,
                                                  std::string_view target,
                                                  std::string_view actor) override;
    auth::PortRead<auth::PortWrite> install_access(const auth::AccessAbsence &,
                                                   const auth::InitialAccess &) override;
    auth::PortRead<auth::RecoveryControl>
    read_recovery_control(std::string_view installation, std::string_view selection) override;
    auth::PortRead<auth::PortWrite>
    compare_exchange_recovery_control(const auth::RecoveryControl &,
                                      const auth::RecoveryTransition &) override;
    auth::PortRead<auth::PortWrite> append_audit(const auth::AuditEvent &) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace subathon::server::identity
