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
//   entry, v28, v29, v30, v31, v32, v33, v34, v35, v36, v37 or v38 (verified_v27, verified_v28,
//   verified_v29, verified_v30, verified_v31, verified_v32, verified_v33, verified_v34,
//   verified_v35, verified_v36, verified_v37, verified_v38) or release 1 (verified_release),
//   every producer answers `unavailable` and runs no
//   SQL; the tables may be absent.
// - P7 `compare_exchange_binding` (GE P7; IE T1; IS D1, D8): insert on proven absence only. The
//   host fills the installation, the original key and the reserved account (GE G9). The stored
//   key is U2's folded bytes, normalization 1; binding_ref and revision_ref are generated (IS D8).
//   A key U1 refuses: `invalid_data`. A key already present, or an account that already has a
//   key: `collision`, no write. A passed `expected` image, or a non-empty revision or detail:
//   `unavailable`, no write (IE T1 names no rebinding transition).
// ACCESS-001c (#1409, Part 2 under 1401.3 and 1409.1): P8-P14 for issue_setup (M4) and
// initial_owner (M1), the purposes they serve (IS S2). Facts and transitions use the encodings of
// identity_enrollment.hpp (IE N5). The default producer uses reference_permission_graph_trust() for
// permission reads and writes. Outcomes: `stale` when the expected image or the presented code is
// not current; `collision` when an owner, a set or a selector already exists; `unavailable` when
// unbound, below v27, or for an input the producer does not name. A refusal writes nothing. Input
// checks run before the v27 gate and any SQL.
// - P8 `read_enrollment_control` (GE P8; IE O1, O3; 245.1 Q9): load() and one read of T2, in the
//   bound transaction. Owner exists <=> the head is present or T2 is closed; no owner <=> load()
//   answers `missing` and T2 is absent or open. Any other load() failure is returned as the same
//   typed failure, never "no owner". Answer: {installation, the T2 revision ("" while T2 is
//   absent), encode(ControlFacts)}. T2 is one record per installation; the selection adds nothing.
//   For issue_setup, P8 loads under the combined catalog and only on a catalog revision mismatch
//   loads once more under the reference catalog in the same transaction. The default producer loads
//   once. Every other failure keeps its type.
// - P9 `compare_exchange_enrollment_control` (GE P9; IE O4, T2): the detail must decode to an O4
//   change (else `unavailable`), and `expected` must equal the current P8 image of the transition's
//   installation exactly (else `stale`). An owner exists: `collision`. `issue` writes T2 open with
//   the new code, replacing any current one; `consume_and_close` needs the current code's digest
//   (else `stale`) and writes T2 closed with no code. Each write draws a new T2 revision (IS D9).
//   T2 stores no account: the target and actor are the host's G9 keys.
// - P10 `read_access`, M1 only (1401.3 Q1 (a); GE P10, ER37): for a target n and no actor, when
//   load() answers `missing` (no head, so n has no role): {installation, n, "0", "",
//   AccessAbsence{installation, n, "0"}}, "0" being the absent head's revision. A present head, an
//   actor or an empty target: `unavailable`; another load() failure is returned typed. M4 never
//   reads P10 (IE I1), and no other purpose binds these producers.
// - P11 `install_access` (GE P11; IE O5): the detail must be `protected_owner` (else
//   `unavailable`) and `expected` must be {installation, account, "0"} (else `stale`). Then
//   bootstrap(account, use, grant), both graphs listing every current account of the installation
//   with no role or entry (the store requires the full roster); its answer is returned, so a head
//   already present is `collision`. Its typed source failures are returned as read failures.
// - P12 `read_recovery_control` (GE P12; IE O5): whether the installation holds any T3 set (M1
//   writes the first one): {installation, "", "", encode(RecoveryFacts)}.
// - P13 `compare_exchange_recovery_control` (GE P13, L6; IE O5, V4): the detail must decode to
//   exactly 8 codes, for a target and with no actor (else `unavailable`); `expected` must equal the
//   current P12 image (else `stale`). A set present, or two codes with one selector: `collision`,
//   no row. Otherwise one T3 row (generation 1, a new revision, IS D9) and 8 T4 rows (generation 1,
//   status 0). A T4 selector needs no lookup: T4 rows need a T3 set, and the installation has none.
// - P14 `append_audit` (GE P14; IE T5; 1401.3 Q2 (a)): the detail is the category,
//   `setup_code_issued` with no target or `initial_owner_enrolled` with one; no owner or inviter
//   (T5 has no column for them); the bound stage clock answers a UTC. Otherwise `unavailable`. The
//   row (IS D9, D10): the installation's next ordinal, the bound execution's one operation
//   reference, the actor, target and subject as passed (empty: NULL) and the stage UTC.
// Storage exceptions propagate unchanged (GE G11: no catch turns a SQL failure into absence).
// Server-private, library subathon_identity_enrollment; #1306 composes it into AuthHost.
#pragma once
#include "api_host_auth.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace subathon::server {
struct PermissionGraphTrust;
}

namespace subathon::server::identity {
namespace auth = api_host::auth;

class SqlIdentityProducers final : public auth::DirectoryPort,
                                   public auth::GuardedProducers,
                                   public auth::WriterSessionSeam {
  public:
    SqlIdentityProducers();
    // For issue_setup only. P8 loads under the combined catalog. Only when the stored catalog has
    // another revision does it load once more under the reference catalog, which the store keeps
    // until the owner's first sign-in. Every other failure keeps its type. This profile cannot
    // bootstrap.
    explicit SqlIdentityProducers(const PermissionGraphTrust &deployed);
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
