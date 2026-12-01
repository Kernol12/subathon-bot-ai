// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR2d: R18, the clock follow through a staged bundle
// (credential-removal-sql-v1.md r2 l.223 with R18-C1/R18-R2; D7, D9; advisors 730.30, 730.32). Its
// own translation unit, so STORAGE-003's W2–W4 fixture stays apart from the others. The store is
// E12's shape (W1's clock checkpoint and evidence at v22, then the private v23 rebuild; R18-R2,
// preconditions asserted before the advance) on STORAGE-003's W2–W4 seed, whose fixed fact ports
// (w2_w4_fixture.hpp) drive one real non-financial S/Q application through the shipped
// OriginalApplicationService and SqliteApplicationBundleStore::stage. It is brought to 23, 24 or 25
// with the #730 list's own entries and advanced to the list's last entry; the v25 baseline is the
// list's v25, not advanced.
// - fixture26 (intended red): the same S/Q application commits `applied` on the fresh path at 26
//   and at 25; it appends exactly one subathon_clock_evidence root row and moves the
//   subathon_clock_checkpoint slot; every other clock row is unchanged; and every stored row
//   (rowid first) except the catalog history and v26's two new relations equals v25's. Red today:
//   routed_successor does not yet hold verified_v26 (D7), so stage refuses the unit at 26 at its
//   first routed check, the financial history class (R18-C1), before the clock follow.
// - fixture27 and fixture26other (over-acceptance controls): where v26 must not route, the same
//   application is refused at its first routed check, the financial history class (R18-C1):
//   rolled back, work_exception, no response, after the fresh port path; the stopped main file
//   and WAL stay byte-identical (l.203).
#include "../storage_003/w2_w4_fixture.hpp"
#include "fake_ops02_update_hold.hpp"
#include "sqlite_v23_rebuild.hpp"
#include "v26_entry.hpp"

#include <QCryptographicHash>
#include <QTest>
#include <subathon/server/application_service.hpp>
#include <subathon/server/receipt_intake.hpp>

namespace {
#if SESSION_016_FIXTURE_V27
[[maybe_unused]] constexpr const char *control_where = "at head 27";
#else
[[maybe_unused]] constexpr const char *control_where = "under another identity at 26";
#endif
using namespace storage_003_w2_w4;
namespace s35 = storage_035_fixture;
using Row = std::pair<QString, std::function<void()>>;
using D = ApplicationServiceDisposition;
using Transaction = TransactionOutcome;

template <typename Body> void commit_unit(const DisposableFile &file, const char *unit, Body body) {
    SqliteWriter writer;
    require(writer.open(file.path(), unit_writer_limits) == StorageError::none,
            QString("%1: writer opens the authentic v22 store").arg(unit));
    const auto result = qt_test_support::run_work(writer, body, timeout_ms);
    require(result.transaction == Transaction::committed && result.error == WorkError::none,
            QString("%1: acknowledged COMMIT").arg(unit));
}

// STORAGE-003's frozen W2–W4 seed (w2_w4_probe_tests.cpp:30-75): a blank v22 store, the SAS1
// initial unit, then the context and receipt, contribution and plan units by their shipped owners.
void seed(const DisposableFile &file) {
    file.create_blank();
    {
        const auto witness = candidate(file, {0, detail::ClockPredecessor::blank, {}, {}});
        SqliteWriter migrator;
        require(migrator.open(file.path(), profile(blank_advance)) == StorageError::none,
                "Migration writer opens the blank disposable file");
        expect_guarded_v22_advance(migrator, compiled_successor(), witness);
    }
    commit_unit(file, "Initial SAS1 unit", [](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        const auto staged = detail::stage_clock_checkpoint_initial(
            session, configuration, initial_state, initial_checkpoint);
        const auto *disposition = std::get_if<SqliteBundleInitialDisposition>(&staged);
        require(disposition && *disposition == SqliteBundleInitialDisposition::inserted,
                "Initial owner stages K, A, J root, slot and head");
        session.commit();
        return 1;
    });
    commit_unit(file, "Context and receipt unit", [](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        require(SqliteRetainedContextStore(session, context_limits).retain(arrival_context) ==
                    RetainDisposition::inserted,
                "Arrival context X is staged");
        SqliteReceiptRepository receipts(adopt_active_receipt_session, session, receipt_limits);
        require(ReceiptIntake(receipts).ingest(receipt_input).receipt_id == receipt_id,
                "The receipt owner creates receipt 1");
        return 1;
    });
    commit_unit(file, "Contribution unit", [](SqliteWorkContext context) -> QVariant {
        SqliteContributionRepository contributions(context, contribution_limits);
        require(ContributionEvidenceService(contributions).observe(support).contribution_id ==
                    contribution_id,
                "The contribution owner creates contribution 0");
        return 1;
    });
    commit_unit(file, "Plan unit", [](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        require(SqliteApplicationPlanStore(session, plan_limits).retain_initial("F", captured) ==
                    SqlitePlanInitialDisposition::inserted,
                "Plan F revision 1 is staged");
        session.commit();
        return 1;
    });
}

// E12's borrowed preconditions (R18-R2), asserted while each store is built, before the list's
// entries and the advance (V730P2D-1): at v22, W1's checkpoint slot (one row) and at least one
// clock evidence root row (ordinal 0, kind 0); after the private rebuild, head 23 with the same
// checkpoint and evidence rows. Empty when they hold.
QStringList clock_lineage(const DisposableFile &file, qint64 head, SqlRows *clock) {
    QStringList failures;
    const auto top = read_stopped(file, "SELECT max(version) FROM subathon_migration_history", 1);
    const auto slot = read_stopped(file, "SELECT rowid,* FROM subathon_clock_checkpoint", 4);
    const auto roots = read_stopped(
        file, "SELECT count(*) FROM subathon_clock_evidence WHERE ordinal=0 AND kind=0", 1);
    if (top.front().front().toLongLong() != head)
        failures << QString("the store is not at v%1").arg(head);
    if (slot.size() != 1 || roots.front().front().toLongLong() < 1)
        failures
            << QString("at v%1 W1's checkpoint slot or evidence root row is missing").arg(head);
    auto rows =
        slot + read_stopped(file, "SELECT rowid,* FROM subathon_clock_evidence ORDER BY 1", 64);
    if (clock->isEmpty())
        *clock = rows;
    else if (rows != *clock)
        failures << "the v23 rebuild changed W1's clock rows";
    return failures;
}

// The seeded store through the private v23 rebuild, then to `head` with the list's own entries
// outside the writer, and (with `advance`) to the list's last entry. Built once each.
const DisposableFile &store(int head, bool advance) {
    static std::map<std::pair<int, bool>, DisposableFile> cache;
    const auto [it, fresh] = cache.try_emplace({head, advance});
    auto &file = it->second;
    if (fresh) {
        seed(file);
        SqlRows clock;
        auto held = clock_lineage(file, 22, &clock);
        auto inspected = detail::inspect_v22_pre_open(file.path(), setup_profile);
        require(std::holds_alternative<detail::V22PreOpenWitness>(inspected),
                "SETUP: the seeded v22 store authenticates");
        {
            SqliteWriter writer;
            require(writer.open(file.path(), setup_profile) == StorageError::none,
                    "SETUP: open for the v23 rebuild");
            expect_current(collect_migration<MigrationResult>([&](auto done) {
                               return detail::enqueue_v23_rebuild(
                                   std::get<detail::V22PreOpenWitness>(inspected),
                                   detail::testing::FakeOps02UpdateHoldIssuer::issue(),
                                   detail::V23RebuildAccess::acquire(writer), {}, {},
                                   std::move(done));
                           }),
                           23, 1);
            shutdown_writer(writer);
        }
        held << clock_lineage(file, 23, &clock);
        if (!held.isEmpty()) {
            cache.erase(it); // never reuse a store whose preconditions failed
            require(false, "E12's preconditions (R18-R2): " + held.join(" | "));
        }
        const auto &list = s35::production();
        for (const auto &e : list.entries)
            if (e.version <= head)
                session_016_v26::apply_step(file, e.statements, e.version, e.id, e.step_sha256_hex);
        if (advance) {
            const auto top = list.entries.back().version;
            SqliteWriter writer;
            require(writer.open(file.path(), setup_profile) == StorageError::none,
                    "SETUP: open for the advance");
            expect_current(s35::advance(writer), top, top - head);
            shutdown_writer(writer);
        }
    }
    return file;
}

struct Outcome {
    ApplicationServiceCompletion completion;
    Ports::Trace trace;
};
// One real S/Q service attempt on its own writer with the service limits
// (w2_w4_probe_tests.cpp:82-98).
Outcome attempt(const DisposableFile &file) {
    SqliteWriter writer;
    require(writer.open(file.path(), service_writer_limits) == StorageError::none,
            "Service writer opens the store");
    Ports facts;
    auto ports = facts.ports();
    OriginalApplicationService service(writer, ports);
    std::optional<ApplicationServiceCompletion> done;
    require(
        service.enqueue(command, [&done](ApplicationServiceCompletion c) { done = std::move(c); })
                .error == StorageError::none,
        "The writer admits the service work");
    require(QTest::qWaitFor([&done] { return done.has_value(); }, timeout_ms),
            "The service work completes");
    shutdown_writer(writer);
    return {std::move(*done), facts.trace()};
}
QString seen(const Outcome &o) {
    const auto &c = o.completion;
    QStringList trace;
    for (const auto &port : o.trace)
        trace << QString::fromStdString(port);
    QString failure = "none";
    if (c.failure) {
        const auto *bundle = std::get_if<SqliteBundleStorageReason>(&c.failure->reason);
        failure = QString("source %1 reason %2/%3")
                      .arg(int(c.failure->source))
                      .arg(c.failure->reason.index())
                      .arg(bundle ? int(*bundle) : -1);
    }
    return QString("transaction %1, work error %2, failure %3, response %4, ports [%5]")
        .arg(int(c.transaction))
        .arg(int(c.work_error))
        .arg(failure)
        .arg(c.response ? int(c.response->disposition) : -1)
        .arg(trace.join(","));
}

// Every stored row of every table (rowid first where the table has one), by table name.
std::map<QString, SqlRows> rows(const DisposableFile &file) {
    std::map<QString, SqlRows> out;
    for (const auto &table :
         read_stopped(file,
                      "SELECT name,instr(upper(sql),'WITHOUT ROWID')=0 FROM sqlite_schema "
                      "WHERE type='table' AND name NOT LIKE 'sqlite_%'",
                      512))
        out[table[0].toString()] =
            read_stopped(file,
                         QString("SELECT %1 FROM \"%2\" ORDER BY 1")
                             .arg(table[1].toBool() ? "rowid,*" : "*", table[0].toString()),
                         4096);
    return out;
}

// R18 from `base`: the same S/Q application at 26 and on the v25 baseline.
[[maybe_unused]] void r18(int base) {
    DisposableFile at26, v25;
    store(base, true).copy_to(at26);
    store(25, false).copy_to(v25);
    const auto before = rows(at26);
    const auto root_count = [](const DisposableFile &f) {
        return read_stopped(
                   f, "SELECT count(*) FROM subathon_clock_evidence WHERE ordinal=0 AND kind=0", 1)
            .front()
            .front()
            .toLongLong();
    };
    const auto roots_before = root_count(at26);
    // The v25 baseline first, on its own copy (T730P2D-3): the run shows it commits on this seed.
    const auto baseline = attempt(v25);
    require(baseline.trace == fresh_path && baseline.completion.response &&
                baseline.completion.response->disposition == D::applied,
            "The S/Q application commits `applied` at v25 on the fresh path, got " +
                seen(baseline));
    const auto applied = attempt(at26);
    require(applied.trace == fresh_path && applied.completion.response &&
                applied.completion.response->disposition == D::applied,
            "The S/Q application commits `applied` at 26 on the fresh path, got " + seen(applied));
    QStringList failures;
    auto after = rows(at26), expected = rows(v25);
    // Exactly one new clock evidence root row (ordinal 0, kind 0); every earlier one unchanged.
    const auto &evidence = after.at("subathon_clock_evidence");
    SqlRows added;
    for (const auto &row : evidence)
        if (!before.at("subathon_clock_evidence").contains(row))
            added.append(row);
    if (added.size() != 1 || evidence.size() != before.at("subathon_clock_evidence").size() + 1 ||
        root_count(at26) != roots_before + 1)
        failures << QString("the clock evidence gained %1 rows, not exactly one root row")
                        .arg(added.size());
    if (after.at("subathon_clock_checkpoint") == before.at("subathon_clock_checkpoint"))
        failures << "the clock checkpoint slot did not move";
    for (const auto &[table, stored] : before)
        if (table.startsWith("subathon_clock_") && table != "subathon_clock_evidence" &&
            table != "subathon_clock_checkpoint" && after.at(table) != stored)
            failures << table + " changed";
    // Every stored row equals the v25 baseline's, apart from the catalog history and v26's tables.
    for (const auto *skip : {"subathon_migration_history", "subathon_credential_removal_intents",
                             "subathon_credential_removal_audit"})
        after.erase(skip);
    expected.erase("subathon_migration_history");
    for (const auto &[table, stored] : expected)
        if (!after.contains(table) || after.at(table) != stored)
            failures << table + " differs from the v25 baseline";
    require(failures.isEmpty(), failures.join(" | "));
}

// The stopped main file's digest and its WAL bytes.
std::pair<QByteArray, QByteArray> stopped_state(const DisposableFile &file) {
    QFile main(file.path()), wal(file.path() + "-wal");
    require(main.open(QIODevice::ReadOnly), "Read the stopped main file");
    return {QCryptographicHash::hash(main.readAll(), QCryptographicHash::Sha256),
            wal.open(QIODevice::ReadOnly) ? wal.readAll() : QByteArray{}};
}
// Over-acceptance control: where v26 must not route, the same application is refused at its first
// routed check, the financial history class (R18-C1), after the fresh port path, and the stopped
// file is unchanged (l.203).
[[maybe_unused]] void r18_refused() {
    const auto top = s35::production().entries.back().version;
    DisposableFile file;
    store(23, true).copy_to(file);
    const auto before = stopped_state(file);
    const auto refused = attempt(file);
    const auto &c = refused.completion;
    // R18-C1: the first routed check, the financial history class, refuses the unit.
    require(refused.trace == fresh_path && c.transaction == TransactionOutcome::rolled_back &&
                c.work_error == WorkError::work_exception && !c.response && c.failure &&
                c.failure->source == ApplicationServiceFailureSource::bundle &&
                c.failure->reason ==
                    ApplicationServiceFailureReason{SqliteBundleStorageReason::invalid_stored_data},
            QString("At head %1 the financial history class refuses the unit (bundle "
                    "invalid_stored_data): rolled back, work_exception, no response, after the "
                    "fresh port path, got ")
                    .arg(top) +
                seen(refused));
    require(stopped_state(file) == before,
            "The refused application leaves the stopped main file and WAL byte-identical");
}
} // namespace

namespace session_016 {
// The PR2d rows of this build (catalog_host_tests.cpp runs them).
std::vector<Row> pr2d_rows() {
    std::vector<Row> rows;
#if SESSION_016_FIXTURE_V27 || SESSION_016_FIXTURE_OTHER_V26
    rows.emplace_back(
        QString("R18 clock follow routing off %1 (over-acceptance control)").arg(control_where),
        [] { r18_refused(); });
#else
    for (const int base : {23, 24, 25})
        rows.emplace_back(QString("R18 clock follow from v%1").arg(base), [base] { r18(base); });
#endif
    return rows;
}
} // namespace session_016
