// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Private successor catalog seam, docs/contracts/sqlite-successor-catalog-v1.md
// (r5) §2. The tests stage declares it; STORAGE-035 (#943) defines it in
// sqlite_successor_entries.cpp (the literals leaf) and sqlite_successor_catalog.cpp.

#include "sqlite_v23_rebuild.hpp"
#include "v23_executor/step_data.hpp"

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <variant>

namespace subathon::server::detail {
// One additive entry: {version, id, statements, projection, step digest, prefix}.
using SuccessorEntry = V23StepData;
// The advance session's private meter. It replaces the open() StorageLimits for that one session.
struct SuccessorAllowance {
    qsizetype statements, statement_utf8_bytes, result_rows, result_value_bytes;
};
struct SealedSuccessorLimits {
    MigrationLimits migration;
    SuccessorAllowance allowance;
};
struct SuccessorIdentity; // Below.
struct SuccessorCatalog {
    std::span<const SuccessorEntry> entries;
    SealedSuccessorLimits sealed;
    // §8a FS6: the sealed fresh-store allowance (the 609.16 empty-store profile). A list without
    // one, such as a test fixture list, compiles as before and refuses the fresh entry.
    std::optional<SuccessorAllowance> fresh{};
    // #738: 1 continues the sealed v1-v23; 2 starts at version 1. The shipped list has format 2.
    qint32 catalog_format{1};
    // #738: every version of format 2 that has the relations of release 1, by its exact identity in
    // static storage. verified_release accepts only these. Empty: this list has no release.
    std::span<const SuccessorIdentity> releases{};
};
// The identity a per-head witness binds (L5, 872.23): an entry's version, literal ID and step
// digest. Each production entry's task adds its constant below; the leaf builds the entry
// from it and the writer's witness compares the authenticated list's entry with it, so a
// fixture or forged identity at the same version is not that head.
struct SuccessorIdentity {
    int version;
    std::string_view id;
    std::string_view step_sha256_hex;
};
// #738: release 1 of catalog format 2, the whole schema of v38 in one step.
inline constexpr SuccessorIdentity release_v1_identity{
    1, "release-bootstrap-v1", "45248f907e42e94f6dec4028281cd6a2447246171b37647ef25537e0fda2ca17"};
// RATES-015 (#872): docs/contracts/rate-sync-publication-v1.md "The v24 step entry".
inline constexpr SuccessorIdentity rates_v24_identity{
    24, "rate-sync-publications-v1",
    "add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a"};
// RULES-007 (#776): the v25 entry, docs/contracts/rule-chain-state-v1.md §3 (776.81).
inline constexpr SuccessorIdentity rules007_v25_identity{
    25, "rule-chain-state-v1", "4a39e8ae24b81f7615ba91e151fb6f28d152a2e24bec192491de92ded6e2edf2"};
// ACCT-012 (#1046): the v26 entry, docs/contracts/sqlite-contributions-v1.md C1046-L (1046.14).
inline constexpr SuccessorIdentity acct012_v26_identity{
    26, "contribution-settlement-admission-v1",
    "2a7009e5e3c586d44c409550d6c756455dae75d8eedd8501d6e0edb5dcbe3d9a"};
// ACCESS-001a (#1387): the v27 entry, docs/contracts/identity-storage-v1.md (1387.1).
inline constexpr SuccessorIdentity access001a_v27_identity{
    27, "identity-enrollment-storage-v1",
    "1dc0fef2b6428899c71bfa37d56135b22858591fb18581cb300bde62e851e61e"};
// API-882 (#882): the v28 entry, docs/contracts/connector-intake-holds-v1.md §4 (CD-3, 882.6).
inline constexpr SuccessorIdentity api882_v28_identity{
    28, "connector-intake-holds-v1",
    "37393d14150f9891ec0418a2af4301499e0b6be9139cabe2a63dfa36191976f4"};
// TWITCH management audit (#963): the v29 entry, docs/contracts/twitch-management-audit-v1.md §7
// (Correction C4, 963.6).
inline constexpr SuccessorIdentity twitch963_v29_identity{
    29, "twitch-management-audit-v1",
    "4e1a959ba1c7e9f2105d4e6a2c0ece79e862fa89729f7675e1ff572af497ec4d"};
// #1470: custody of rule intake for #1466.
inline constexpr SuccessorIdentity rule_intake_v30_identity{
    30, "rule-intake-custody-v1",
    "1a3336d1d6dbf373319fb95d323f3837a3a0fa89ccdeee5db07549f40cf9dcad"};
inline constexpr SuccessorIdentity overlay_v31_identity{
    31, "overlay-grants-v1", "28f12036a1a5f6050007aa2f71423205e7323407365eb6a0b69730b7fee45a4a"};
inline constexpr SuccessorIdentity scene_v32_identity{
    32, "scene-drafts-v1", "1c6938eb118e9a451555e276850ae52c6b8b818ce467054fb1245ac5956273c9"};
inline constexpr SuccessorIdentity history_v33_identity{
    33, "historical-display-v1",
    "14089ebb1f6769fae537bee5b739c39b1042eb7029066e5cd2954667a9836fe3"};
inline constexpr SuccessorIdentity rate_state_v34_identity{
    34, "rate-sync-state-v1", "60fb4fa4e5f8e10c9ccb16eb6f360c5ee83b442deacad4c0d422e96c2e72782a"};
inline constexpr SuccessorIdentity setup_sections_v35_identity{
    35, "setup-sections-v1", "9a2649f51477c164dae0c4feb879608e10a21e8edeb38b9ab97dd9e23edb8ffd"};
inline constexpr SuccessorIdentity restore_review_v36_identity{
    36, "restore-review-v1", "4ad6add516325518ea47012a59927e4cdcfefda342d4ab7655cb8ce1fe29be7b"};
inline constexpr SuccessorIdentity timer_adjustments_v37_identity{
    37, "timer-adjustments-v1", "8ee1a8bfe2abbf95074d6a2167ff299c70dd6973320cd3381df63ca7cab2cf9c"};
inline constexpr SuccessorIdentity scene_publications_v38_identity{
    38, "scene-publications-v1",
    "54a78ca9ee5c48689e60e3e14f45882b4d46a7b5d9264da213daa781fdd24c7b"};
// SESSION-016 (#730): the v26 entry, docs/contracts/credential-removal-sql-v1.md r2 (D3, D6).
// Declared by the tests stage; the implementation defines it here as a sealed literal and builds
// the leaf entry from it. Until then only the SESSION-016 test stub defines it.
extern const SuccessorIdentity credential_removal_v26_identity;
// SESSION-016 (#730, correction 03, 730.17): the #730 fixture v26 identity, accepted by
// verified_v26 beside the production one (the K19 pattern below). It can never match in a
// production build, which refuses `fixture-` IDs (K14, E36). Declared by the tests stage.
extern const SuccessorIdentity credential_removal_fixture_v26_identity;
// RULES-007 (#776, K19, 776.84, 776.87): the rules_007 fixture vN identity. It can never match
// in a production build, because check_successor_literals() refuses `fixture-` IDs there (K14,
// E36). Its digest only checks the seal that the fixture list derives in code (K18); the
// rules_007 successor fixture's drift row keeps them equal.
inline constexpr SuccessorIdentity rules007_fixture_vn_identity{
    25, "fixture-rule-chain-state-v1",
    "23025f12ccc2e148a47949a1e8e76710aabf5d4900f721d56450b7d5c8b2bbf6"};

// Sealed literals only (sqlite_successor_entries.cpp). A step appends one entry and re-seals
// `sealed`.
[[nodiscard]] const SuccessorCatalog &sqlite_successor_catalog() noexcept;
// Defined in sqlite_successor_entries.cpp next to the literals (L4); compile runs it first.
[[nodiscard]] bool check_successor_literals(const SuccessorCatalog &) noexcept;

struct CompiledSuccessorCatalog {
    MigrationManifest manifest;   // v1..vN with every statement and projection (canonical order)
    QList<QByteArray> hashes;     // recomputed step digests, equal to the sealed literals
    MigrationLimits limits;       // computed, equal to sealed.migration
    SuccessorAllowance allowance; // computed, equal to sealed.allowance, within the caps
    std::optional<SuccessorAllowance> fresh{}; // §8a FS6: computed, equal to the fresh seal
};
// Pure. Tests call it with variant lists (E02–E05).
[[nodiscard]] std::variant<CompiledSuccessorCatalog, MigrationReason>
compile_successor_catalog(const SuccessorCatalog &);
// compile_successor_catalog(sqlite_successor_catalog()), once at first use, like compiled_v23().
[[nodiscard]] const std::variant<CompiledSuccessorCatalog, MigrationReason> &
compiled_successor_catalog();

// Production entry: {invalid_options, resource_limit} before any other check, fence or SQL.
[[nodiscard]] MigrationAdmission enqueue_successor_advance(SqliteWriter &, V23Cancellation,
                                                           SqliteMigrationRunner::Completion);
// §8a: a proven-empty store (head 0) to the compiled head N in one writer transaction, without
// an OPS-02 hold; verify-only at N. Every other head refuses (FS2, FS4).
[[nodiscard]] MigrationAdmission enqueue_fresh_store(SqliteWriter &, V23Cancellation,
                                                     SqliteMigrationRunner::Completion);
// Remaining session counters, read like IntakeRecoveryWriterAccess::remaining, plus the session
// width.
struct SuccessorMeterReading {
    qsizetype statements, bindings, rows, values, statement_utf8_bytes;
};
namespace testing {
class SuccessorAdvanceFixture;
}
class SuccessorAdvanceAccess final { // the admission of the tests, with their hooks
    static MigrationAdmission
    enqueue(SqliteWriter &, V23Cancellation, SqliteMigrationRunner::Completion,
            std::function<void(SuccessorMeterReading)> at_before_commit = {},
            std::function<void()> after_commit = {}); // throws → E39
    // §8a FS1: enqueue_fresh_store with the testing hooks of A6.
    static MigrationAdmission
    enqueue_fresh(SqliteWriter &, V23Cancellation, SqliteMigrationRunner::Completion,
                  std::function<void(SuccessorMeterReading)> at_before_commit = {},
                  std::function<void()> after_commit = {});
    // Consumed {attempts, sql bytes, rows, cells, value bytes} of the writer's last open()
    // recognition.
    static std::array<qsizetype, 5> recognition_charge(const SqliteWriter &);
    friend class testing::SuccessorAdvanceFixture;
};
} // namespace subathon::server::detail
