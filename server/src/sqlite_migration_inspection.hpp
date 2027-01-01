// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sqlite_catalog_inspection.hpp"

#include <subathon/server/sqlite_migrations.hpp>

namespace subathon::server::program {
class UnfinishedCopy;
}

namespace subathon::server::detail {
class Connection;
struct SuccessorIdentity;

// Private STORAGE-003 Stage 1 boundaries. A pre-open candidate carries no
// maintenance authority and must be rechecked in the migration transaction.
enum class ClockPredecessor { blank, no_head, ready, active, finished };

struct ClockPreOpenWitness {
    qint32 version;
    ClockPredecessor predecessor;
    QByteArray token;
    QByteArray configuration;
    bool operator==(const ClockPreOpenWitness &) const = default;
};

struct ClockStatementLedger {
    qsizetype attempts;
    qsizetype peak_sql;
    qsizetype total_sql;
    qsizetype bindings;
    qsizetype binding_bytes;
    qsizetype rows;
    qsizetype cells;
    qsizetype result_bytes;
    bool operator==(const ClockStatementLedger &) const = default;
};

enum class ClockAdvanceRefusal { none, active, changed_basis };
struct ClockAdvanceResult {
    MigrationResult migration;
    ClockAdvanceRefusal refusal;
    // Present only for observations from the actual initial inspection/guard.
    std::optional<ClockProbeQuery> terminal_preflight_query;
    std::optional<ClockStatementLedger> attained_preflight;
};
using ClockAdvanceCompletion = std::function<void(ClockAdvanceResult)>;

[[nodiscard]] MigrationAdmission
enqueue_clock_checkpoint_advance(SqliteWriter &writer, MigrationRequest request,
                                 const ClockPreOpenWitness &witness,
                                 ClockAdvanceCompletion completion);

// Only the checkpoint binding may queue the guarded executor, after exact
// compiled-manifest and typed-witness validation.
class ClockAdvanceExecution final {
    static MigrationAdmission enqueue(SqliteWriter &writer, MigrationRequest request,
                                      ClockPreOpenWitness witness,
                                      ClockAdvanceCompletion completion);
    friend MigrationAdmission enqueue_clock_checkpoint_advance(
        SqliteWriter &, MigrationRequest, const ClockPreOpenWitness &, ClockAdvanceCompletion);
};

struct SuccessorMeterReading;
struct CompiledSuccessorCatalog;
class SuccessorAdvanceAccess;

// Runner preflight, exposed privately for the successor compilation (contract r5 §3 L3) and
// its direct row (943.9). Throws invalid_manifest; canonicalizes each projection in place. Only
// the compilation of a sealed list of another format passes that format (#738).
[[nodiscard]] QList<QByteArray> migration_preflight(MigrationRequest &request,
                                                    qint32 catalog_format = 1);

class CatalogWriterAccess final {
  public:
    // Private queue policy runs before the migration body, with the live
    // recognized protected head (22, 23 or a successor entry), or 0 outside governing mode.
    // False skips the body and delivers the default not-started work result.
    // The migration completion adapter supplies the request's refusal reason.
    using DequeueCheck = std::function<bool(qint32 governing_head)>;
    [[nodiscard]] static bool verified_v22(const SqliteWorkSession &);
    [[nodiscard]] static bool verified_v23(const SqliteWorkSession &);
    // RATES-015's exact v24 witness (#943 L5, 872.23): head 24 authenticated as the sealed
    // rates entry's ID and digest (rates_v24_identity), never a fixture identity at 24.
    [[nodiscard]] static bool verified_v24(const SqliteWorkSession &);
    // RULES-007's witness (#776 K19, 776.79, 776.84): the verified head's entry in
    // sqlite_successor_catalog() has the ID and step digest of a RULES-007 identity (the
    // production entry or rules007_fixture_vn_identity). Defined in sqlite_writer.cpp.
    [[nodiscard]] static bool verified_rules007(const SqliteWorkSession &);
    // The exact v26 witness ([65], #943 L5): the verified head's list entry carries
    // acct012_v26_identity, ACCT-012's v26 step (1046.14; sqlite-contributions-v1.md C1046-L).
    // Defined in sqlite_writer.cpp. #730's re-pin renames its own SESSION-016 witness.
    [[nodiscard]] static bool verified_v26(const SqliteWorkSession &);
    // The exact v27 witness (#943 L5): the verified head's list entry carries
    // access001a_v27_identity, ACCESS-001a's v27 step (identity-storage-v1.md). Defined in
    // sqlite_writer.cpp.
    [[nodiscard]] static bool verified_v27(const SqliteWorkSession &);
    // The exact v28 witness (#943 L5): the verified head's list entry carries
    // api882_v28_identity, API-882's v28 step (connector-intake-holds-v1.md). Defined in
    // sqlite_writer.cpp.
    [[nodiscard]] static bool verified_v28(const SqliteWorkSession &);
    // The exact v29 witness (#943 L5): the verified head's list entry carries
    // twitch963_v29_identity, #963's v29 step (twitch-management-audit-v1.md §7). Defined in
    // sqlite_writer.cpp.
    [[nodiscard]] static bool verified_v29(const SqliteWorkSession &);
    // #1470: exact v30 rule-intake custody identity (L5).
    [[nodiscard]] static bool verified_v30(const SqliteWorkSession &);
    // #484: exact v31 overlay grant identity (L5).
    [[nodiscard]] static bool verified_v31(const SqliteWorkSession &);
    [[nodiscard]] static bool verified_v32(const SqliteWorkSession &);
    [[nodiscard]] static bool verified_v33(const SqliteWorkSession &);
    [[nodiscard]] static bool verified_v34(const SqliteWorkSession &);
    [[nodiscard]] static bool verified_v35(const SqliteWorkSession &);
    [[nodiscard]] static bool verified_v36(const SqliteWorkSession &);
    [[nodiscard]] static bool verified_v37(const SqliteWorkSession &);
    [[nodiscard]] static bool verified_v38(const SqliteWorkSession &);
    // #738: the identity in SuccessorCatalog::releases that the verified head of a format-2 list
    // has exactly, else nullptr. Every such release has every relation of v38 (L5).
    [[nodiscard]] static const SuccessorIdentity *verified_release(const SqliteWorkSession &);
    // Any recognized protected head (22, 23 or a successor entry) on this session.
    [[nodiscard]] static bool governing(const SqliteWorkSession &);

    // #834 governed checkpoint owner. `metered` runs one statement on the normal
    // work path and adds its writer-metered charges to `ledger`. `refuse_closure`
    // fails the active unit through the writer's own SQL-failure path.
    [[nodiscard]] static SqlRows metered(const SqliteWorkSession &, const SqlStatement &,
                                         ClockStatementLedger &ledger);
    [[noreturn]] static void refuse_closure(const SqliteWorkSession &);
    // Fails the active unit through the writer's own resource_limit path.
    [[noreturn]] static void refuse_limit(const SqliteWorkSession &);
    // Declared for every TU so the class stays one definition, but defined only
    // in the acceptance-only W2–W4 writer variant (SUBATHON_STORAGE_003_W2_W5_
    // TEST_ACCESS); the ordinary writer object has no such symbol. They give
    // the storage error of the unit's failed statement or control and whether
    // its rollback was acknowledged, the connection a session or writer owns,
    // and whether an open writer on its owner thread has no active or queued work.
    struct Settlement {
        StorageError failure;
        bool rolled_back;
    };
    [[nodiscard]] static Settlement settlement(const SqliteWorkSession &);
    [[nodiscard]] static const void *identity(const SqliteWorkSession &);
    [[nodiscard]] static const void *identity(const SqliteWriter &);
    [[nodiscard]] static bool idle(const SqliteWriter &);

    // #1871, only for snapshot::check: a private copy of the image of a stopped store, with exactly
    // `bytes` bytes. It is opened read-write, because SQLite checks the CHECK rules only on a
    // writable connection (1871.4). After a separate in-memory probe and a successful open, we call
    // `opened` once before image SQL. SQLite may read the header at open. The caller isolates the
    // folder. A false return stops inspection. Otherwise we verify `query_only` to block SQL writes
    // before inspection. Then this verifies the catalog as SqliteWriter::open does and lends `body`
    // one session in a deferred transaction that always rolls back. `none`: the head is the newest
    // of this program and `body` returned true. `unsupported_version`: another version.
    [[nodiscard]] static MigrationReason
    check_image(const QString &path, qint64 bytes, StorageLimits limits,
                const std::function<bool()> &opened,
                const std::function<bool(Connection &, const SqliteWorkSession &)> &body);

  private:
    friend class MigrationExecution;
    static MigrationAdmission enqueue(SqliteWriter &, MigrationMode, bool governing_allowed,
                                      SqliteWriter::Work, SqliteWriter::WorkCompletion,
                                      DequeueCheck);
    static void verified_advance(const SqliteWorkSession &);

    // Successor advance (contract r5 §6-§8). The precheck is §7 steps 1-4; the caller runs the
    // compile check (step 5) in the same owner-thread call, then enqueue_successor runs steps
    // 6-8 and pushes one fenced pending entry whose session uses `session` as its allowance.
    static MigrationAdmission successor_precheck(SqliteWriter &);
    // A `fresh` meter (#1304 §8a FS2) admits recognized head 0 or the compiled head N instead of
    // {23} plus the entries, and refuses every other head with feature_not_implemented. Head 0
    // uses `fresh` as its allowance (FS6); head N verifies only under `session` (§5).
    static MigrationAdmission enqueue_successor(SqliteWriter &, StorageLimits session,
                                                SqliteWriter::Work, SqliteWriter::WorkCompletion,
                                                std::optional<StorageLimits> fresh = {});
    // Only on a session the writer created for a successor pending entry; else protocol_error.
    static qint32 successor_head(const SqliteWorkSession &);
    static void successor_drift(const SqliteWorkSession &);
    static void successor_applied(const SqliteWorkSession &);
    static SuccessorMeterReading successor_reading(const SqliteWorkSession &);
};

// Only the testing friend's admission and the private step on an unfinished copy
// (storage-008-upgrade-v1) may queue the successor run (§2, §7).
class SuccessorAdvanceExecution final {
    // `compiled` is called once, after §7 steps 1-4; null means the list does not compile.
    static MigrationAdmission enqueue(SqliteWriter &writer,
                                      const CompiledSuccessorCatalog *(*compiled)(),
                                      std::function<bool(const MigrationProgress &)> cancel,
                                      std::function<void(MigrationResult)> completion,
                                      std::function<void(SuccessorMeterReading)> at_before_commit,
                                      std::function<void()> after_commit);
    // #1304 §8a: the fresh-store run under the same guard, metered by the fresh allowance.
    static MigrationAdmission
    enqueue_fresh(SqliteWriter &writer, const CompiledSuccessorCatalog *(*compiled)(),
                  std::function<bool(const MigrationProgress &)> cancel,
                  std::function<void(MigrationResult)> completion,
                  std::function<void(SuccessorMeterReading)> at_before_commit,
                  std::function<void()> after_commit);
    friend class SuccessorAdvanceAccess;
    friend class program::UnfinishedCopy;
    friend MigrationAdmission enqueue_fresh_store(SqliteWriter &,
                                                  std::function<bool(const MigrationProgress &)>,
                                                  SqliteMigrationRunner::Completion);
};

inline constexpr qint32 clock_predecessor_version = 21;
using ClockInspectionQuery = std::function<SqlRows(ClockProbeQuery, const QString &)>;

// Inspect the shipped catalog using the same ordered queries and validation as
// the writer. The caller owns the connection, transaction and statement meter.
[[nodiscard]] qint32 inspect_clock_predecessor_catalog(MigrationManifest manifest,
                                                      const ClockInspectionQuery &execute);

// The version must come from a successful inspection on the same transaction.
[[nodiscard]] ClockPreOpenWitness read_clock_predecessor(qint32 version,
                                                        const ClockInspectionQuery &execute);

} // namespace subathon::server::detail
