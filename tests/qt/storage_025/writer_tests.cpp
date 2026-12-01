// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) tests stage PR1: writer floor (C9), the observation rows
// (750.2), and the retained and row-reader rows. Row IDs (W1...) and anchors are
// in the PR body; "main" below means the outcome main gives today (750.7).
#include "../support/sqlite_application_hold_fixture.hpp"
#include "fixture.hpp"
#include "sqlite_guard_observation.hpp"
#include "sqlite_receipt_read.hpp"
#include "sqlite_selected_record_read.hpp"
#include <QRegularExpression>
#include <QTest>

using namespace storage_025;
using namespace subathon::core;
using namespace qt_test_support::sqlite_fixture;
namespace d = subathon::server::detail;

namespace {
QByteArray bytes(qsizetype n, char c) { return QByteArray(n, c); }

// Retained store with a configuration and a linked context; cells set per row.
std::unique_ptr<Store> retained_store() {
    auto s = std::make_unique<Store>([] { return retained_context_manifest(); });
    require(s->side->exec(
                "INSERT INTO main.subathon_retained_configurations VALUES (X'636667',X'64')") &&
                s->side->exec("INSERT INTO main.subathon_retained_contexts VALUES "
                              "(X'637478',X'63',X'636667')"),
            "seed retained rows");
    return s;
}
// Reads context "ctx"; `found`, when given, receives the returned record.
Outcome find_context(SqliteWriter &w, RetainedLimits limits = {},
                     std::optional<RetainedDocument> *found = nullptr) {
    return attempt(w, [limits, found](SqliteWorkContext c) {
        const auto s = c.begin();
        auto r = SqliteRetainedContextStore(s, limits).find({RetainedKind::arrival_context, "ctx"});
        if (found)
            *found = std::move(r);
        s.commit();
    });
}

// Receipt store with one stored receipt (id 1) and its retained references.
std::unique_ptr<Store> receipt_store() {
    auto s = std::make_unique<Store>([] { return receipt_repository_manifest(); });
    require(s->side->exec("INSERT INTO main.subathon_retained_configurations VALUES "
                          "(X'63666731',X'63')") &&
                s->side->exec("INSERT INTO main.subathon_retained_contexts VALUES "
                              "(X'63747831',X'74',X'63666731')") &&
                s->side->seed(id_blob(1), input()),
            "seed receipt rows");
    return s;
}
// Sets a facts column in the original and in its creating attempt alike.
void set_fact(Store &s, const QString &column, const QVariant &value) {
    s.set("subathon_receipts", column, value);
    s.set("subathon_receipt_attempts", column, value);
}
// Finds the stored receipt; `found`, when given, receives the returned record.
Outcome find_receipt(SqliteWriter &w, SqliteReceiptLimits limits = {},
                     std::optional<ReceiptRecord> *found = nullptr) {
    return attempt(w, [limits, found](SqliteWorkContext c) {
        SqliteReceiptRepository repository(c, limits);
        auto tx = repository.begin();
        auto r = tx->find(input().identity);
        if (found)
            *found = std::move(r);
        tx->commit();
    });
}

// Bundle store with an initial application state (document "doc").
std::unique_ptr<Store> bundle_store() {
    auto s = std::make_unique<Store>([] { return application_bundle_repository_manifest(); });
    require(s->side->exec("INSERT INTO main.subathon_retained_configurations VALUES "
                          "(X'636667',X'63')"),
            "seed configuration");
    SqliteWriter w;
    require(w.open(s->path) == StorageError::none, "open bundle store");
    const auto r = attempt(w, [](SqliteWorkContext c) {
        const auto session = c.begin();
        const ApplicationStateSnapshot state{"t", {"fmt", QByteArray("doc")}, "cfg", {}, 0, {}};
        require(SqliteApplicationBundleStore(session).retain_initial_state(state) ==
                    SqliteBundleInitialDisposition::inserted,
                "initial state inserted");
        session.commit();
    });
    require(r.caught.type.isEmpty() && r.result.error == WorkError::none, "bundle setup");
    return s;
}
Outcome read_state(SqliteWriter &w, SqliteBundleLimits limits = {}) {
    return attempt(w, [limits](SqliteWorkContext c) {
        const auto s = c.begin();
        (void)SqliteApplicationBundleStore(s, limits).read_state();
        s.commit();
    });
}
Outcome active_holds(SqliteWriter &w, SqliteHoldLimits limits = {}) {
    return attempt(w, [limits](SqliteWorkContext c) {
        const auto s = c.begin();
        (void)SqliteApplicationHoldStore(s, limits).active({{ContributionId{1}}});
        s.commit();
    });
}
// The managed-receipt retry of the stored receipt (reads receipts.cpp:256).
Outcome managed_retry(SqliteWriter &w) {
    return attempt(w, [](SqliteWorkContext c) {
        const auto s = c.begin();
        const auto yes = [](const auto &...) { return true; };
        const auto r = write_managed_receipt(s, input(), yes, yes);
        require(r.status == ManagedReceiptStatus::committed, "managed retry committed");
    });
}
bool ok(const Outcome &o) {
    return o.caught.type.isEmpty() && o.result.error == WorkError::none &&
           o.result.transaction == TransactionOutcome::committed;
}

// Main's exact cumulative result allowance for each control, measured on main
// (PR body "Measured literals": commit, command, value). C5 must keep each.
constexpr qsizetype hold_active_allowance = 31; // count triple: 8 + (8 + 7) + 8
constexpr qsizetype managed_retry_allowance = 2366;

// Observed guarded statements; the stub hook observes nothing (red today).
struct Observed {
    QList<d::ObservedGuardedStatement> statements;
    Observed() {
        d::GuardObservationAccess::observe(
            [this](const d::ObservedGuardedStatement &s) { statements.append(s); });
    }
    ~Observed() { d::GuardObservationAccess::observe({}); }
    // True when the SQL holds the C3 predicate `length(<column>)<=<N>` (or the `bytes`
    // spelling `octet_length(<column>)<=<N>`) whose whole token after `<=`, up to the
    // predicate delimiter (`)`, or THEN/END after whitespace), is exactly N in decimal.
    // So 40910, 4091e1, 4091.0, 0x0FFB and `4091 OR 1` never match 4091.
    static bool literal(const QString &sql, const QString &column, qsizetype bound) {
        const QRegularExpression predicate(
            QString("length\\(%1\\)<=([^\\s),]*)(?=\\)|\\s+(?:THEN|END)\\b)")
                .arg(QRegularExpression::escape(column)));
        for (auto it = predicate.globalMatch(sql); it.hasNext();)
            if (it.next().captured(1) == QString::number(bound))
                return true;
        return false;
    }
    // An entry for this column with this kind and SQL literal, spelled as C3 does.
    bool has(const QString &column, d::GuardKind kind, qsizetype bound) const {
        for (const auto &s : statements)
            for (const auto &e : s.entries)
                if (e.column == column && e.kind == kind && e.bound == bound &&
                    literal(s.sql, column, bound))
                    return true;
        return false;
    }
};
} // namespace

#define EXPECT(o, expected)                                                                        \
    QVERIFY2((o).caught == (expected), qPrintable("caught " + (o).caught.text()));                 \
    QCOMPARE((o).result.transaction, TransactionOutcome::rolled_back)

class Storage025WriterTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void cleanup() { d::SqliteFloorAccess::set(std::nullopt); }

    // W1 (C9): below the floor, open refuses before any file effect.
    void floorRefusesExistingStoreUnchanged() {
        const auto store = retained_store();
        store->side.reset();
        const auto before = file_sha256(store->path);
        QVERIFY(!QFile::exists(store->path + "-wal"));
        QVERIFY(!QFile::exists(store->path + "-shm"));
        d::SqliteFloorAccess::set(d::SqliteVersion{999, 0, 0});
        SqliteWriter writer;
        QCOMPARE(writer.open(store->path), StorageError::open_failed);
        QCOMPARE(file_sha256(store->path), before);
        QVERIFY(!QFile::exists(store->path + "-wal"));
        QVERIFY(!QFile::exists(store->path + "-shm"));
    }
    // W2 (C9): below the floor, open on a missing path creates no file.
    void floorRefusesMissingPathCreatesNothing() {
        QTemporaryDir dir;
        const auto missing = dir.filePath("missing.sqlite");
        d::SqliteFloorAccess::set(d::SqliteVersion{999, 0, 0});
        SqliteWriter writer;
        QCOMPARE(writer.open(missing), StorageError::open_failed);
        QVERIFY(!QFile::exists(missing));
    }
    // W3 (C9 control): after a refused open, the default floor opens; no lease kept.
    // While the refused writer is still alive, a second writer opens the same path at
    // the default floor, so the refusal kept no writer lease (C9 :422).
    void floorRefusalKeepsNoLease() {
        const auto store = retained_store();
        d::SqliteFloorAccess::set(d::SqliteVersion{999, 0, 0});
        SqliteWriter refused;
        QCOMPARE(refused.open(store->path), StorageError::open_failed);
        d::SqliteFloorAccess::set(std::nullopt);
        SqliteWriter writer;
        QCOMPARE(writer.open(store->path), StorageError::none);
    }

    // W4 (750.2, 750.10): each SQL literal equals its named configured source.
    void literalsEqualNamedSources() {
        const auto retained = retained_store();
        const auto receipts = receipt_store();
        const auto bundle = bundle_store();
        const Store holds([] { return application_hold_repository_manifest(); });
        Observed seen;
        for (const auto &[path, read] :
             std::initializer_list<std::pair<QString, std::function<Outcome(SqliteWriter &)>>>{
                 {retained->path, [](auto &w) { return find_context(w, {4093, 262141}); }},
                 {receipts->path, [](auto &w) { return find_receipt(w, {4091, 262139, 1024}); }},
                 {bundle->path, [](auto &w) { return read_state(w, {4089, 262137, 16381}); }},
                 {holds.path, [](auto &w) {
                      SqliteHoldLimits l;
                      l.references = {4087, 262135, 16379};
                      return active_holds(w, l);
                  }}}) {
            SqliteWriter w;
            QCOMPARE(w.open(path), StorageError::none);
            QVERIFY2(ok(read(w)), "healthy read");
        }
        QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
        QVERIFY(seen.has("document", d::GuardKind::document, 262141));
        QVERIFY(seen.has("configuration_ref", d::GuardKind::ref, 4093));
        QVERIFY(seen.has("receipt_id", d::GuardKind::id, 8));
        QVERIFY(seen.has("provider", d::GuardKind::ref, 4091));
        QVERIFY(seen.has("event_type", d::GuardKind::value, 262139));
        QVERIFY(seen.has("token", d::GuardKind::ref, 4089));
        QVERIFY(seen.has("document", d::GuardKind::value, 262137));
        QVERIFY(seen.has("hold_ref", d::GuardKind::ref, 4087));
    }

    // W6 (750.2 N/N+1, retained; Refusals table): at N the value returns, at N+1
    // the retained reader refuses with result_limit, as on main.
    void retainedBoundsAtNAndNPlusOne_data() {
        QTest::addColumn<QString>("column");
        QTest::addColumn<qsizetype>("size");
        QTest::addColumn<bool>("refused");
        QTest::newRow("ref-N") << "configuration_ref" << qsizetype(4096) << false;
        QTest::newRow("ref-N+1") << "configuration_ref" << qsizetype(4097) << true;
        QTest::newRow("document-N") << "document" << qsizetype(262144) << false;
        QTest::newRow("document-N+1") << "document" << qsizetype(262145) << true;
    }
    void retainedBoundsAtNAndNPlusOne() {
        QFETCH(QString, column);
        QFETCH(qsizetype, size);
        QFETCH(bool, refused);
        const auto store = retained_store();
        if (column == "configuration_ref") // The link target exists at N.
            QVERIFY(store->side->exec("INSERT INTO main.subathon_retained_configurations "
                                      "VALUES (?,X'64')",
                                      {bytes(size, 'r')}));
        store->set("subathon_retained_contexts", column, bytes(size, 'r'));
        SqliteWriter w;
        QCOMPARE(w.open(store->path), StorageError::none);
        std::optional<RetainedDocument> found;
        const auto o = find_context(w, {}, &found);
        if (refused) {
            EXPECT(o, of(RetentionError::result_limit));
        } else { // At N the seeded record returns with its boundary field intact.
            QVERIFY2(ok(o), qPrintable(o.caught.text()));
            QVERIFY(found.has_value());
            QCOMPARE(found->key.reference, std::string("ctx"));
            if (column == "configuration_ref") {
                QVERIFY(found->configuration.has_value());
                QCOMPARE(found->configuration->reference, std::string(size_t(size), 'r'));
                QCOMPARE(found->document, QByteArray("c"));
            } else {
                QCOMPARE(found->document, bytes(size, 'r'));
            }
        }
    }
    // W7 (C6): a wrong link type refuses before the oversized payload's size.
    void retainedTypeRefusalPrecedesSize() {
        const auto store = retained_store();
        store->set("subathon_retained_contexts", "document", bytes(262145, 'd'));
        store->set("subathon_retained_contexts", "configuration_ref", QString("cfg"));
        SqliteWriter w;
        QCOMPARE(w.open(store->path), StorageError::none);
        EXPECT(find_context(w), of(RetentionError::invalid_stored_data));
    }

    // W8, W16 (750.2 N/N+1 and one row per kind; Refusals table, row readers).
    void receiptBoundsAndKinds_data() {
        QTest::addColumn<QString>("column");
        QTest::addColumn<QVariant>("value");
        QTest::addColumn<int>("reason"); // -1: the read succeeds
        const int none = -1, limit = int(SqliteReceiptStorageReason::result_limit),
                  bad = int(SqliteReceiptStorageReason::invalid_stored_data);
        QTest::newRow("id-9") << "receipt_id" << QVariant(bytes(9, '\1')) << bad;
        QTest::newRow("ref-N") << "payment_opaque_id" << QVariant(bytes(4096, 'p')) << none;
        QTest::newRow("ref-N+1") << "payment_opaque_id" << QVariant(bytes(4097, 'p')) << limit;
        QTest::newRow("value-N") << "event_type" << QVariant(bytes(262144, 'e')) << none;
        QTest::newRow("value-N+1") << "event_type" << QVariant(bytes(262145, 'e')) << limit;
        QTest::newRow("scalar-text") << "schema_version" << QVariant(QString("x")) << bad;
    }
    void receiptBoundsAndKinds() {
        QFETCH(QString, column);
        QFETCH(QVariant, value);
        QFETCH(int, reason);
        const auto store = receipt_store();
        if (column == "receipt_id")
            store->set("subathon_receipts", column, value);
        else
            set_fact(*store, column, value);
        const auto before = store->side->snapshot();
        SqliteWriter w;
        QCOMPARE(w.open(store->path), StorageError::none);
        std::optional<ReceiptRecord> found;
        const auto o = find_receipt(w, {}, &found);
        if (reason < 0) { // At N the seeded receipt returns with its boundary field intact.
            QVERIFY2(ok(o), qPrintable(o.caught.text()));
            QVERIFY(found.has_value());
            QCOMPARE(found->id.value, std::uint64_t(1));
            const auto &facts = found->original_facts;
            const auto boundary = value.toByteArray();
            if (column == "payment_opaque_id") {
                QVERIFY(facts.payment_reference.has_value());
                QCOMPARE(facts.payment_reference->opaque_id, opaque(boundary));
            } else {
                QCOMPARE(facts.event_type, opaque(boundary));
            }
        } else {
            EXPECT(o, of(SqliteReceiptStorageReason(reason)));
        }
        QCOMPARE(store->side->snapshot(), before);
    }

    // W10 (750.7 example): TEXT larger than the remaining allowance in a bundle
    // BLOB column is result_limit, as on main.
    void bundleTextOverAllowanceIsResultLimit() {
        const auto store = bundle_store();
        store->set_text("subathon_app_states", "document", bytes(1048577, 'a'));
        SqliteWriter w;
        QCOMPARE(w.open(store->path), StorageError::none);
        EXPECT(read_state(w), of(SqliteBundleStorageReason::result_limit));
    }
    // W11 (750.7 example): an oversized id above the remaining allowance is
    // result_limit; 9 bytes within it is invalid_stored_data (W8 id-9).
    void oversizedIdOverAllowanceIsResultLimit() {
        const auto store = receipt_store();
        store->set("subathon_receipts", "receipt_id", bytes(2097152, '\1'));
        SqliteWriter w;
        QCOMPARE(w.open(store->path), StorageError::none);
        EXPECT(find_receipt(w), of(SqliteReceiptStorageReason::result_limit));
    }

    // W12 (C1 baseline shape, holds.cpp:260): at main's exact allowance the read
    // succeeds and one byte less is result_limit, so the charge equals main's.
    void holdCountTripleKeepsMainCharge() {
        const Store store([] { return application_hold_repository_manifest(); });
        {
            SqliteWriter w;
            QCOMPARE(w.open(store.path, allowance(hold_active_allowance - 1)), StorageError::none);
            EXPECT(active_holds(w), of(SqliteHoldStorageReason::result_limit));
        }
        SqliteWriter w;
        QCOMPARE(w.open(store.path, allowance(hold_active_allowance)), StorageError::none);
        QVERIFY(ok(active_holds(w)));
    }
    // W13 (C1 baseline shape, receipts.cpp:256): as W12 for the managed retry.
    void receiptOrdinalTypeofKeepsMainCharge() {
        const auto store = receipt_store();
        {
            SqliteWriter w;
            QCOMPARE(w.open(store->path, allowance(managed_retry_allowance - 1)),
                     StorageError::none);
            EXPECT(managed_retry(w), of(SqliteReceiptStorageReason::result_limit));
        }
        SqliteWriter w;
        QCOMPARE(w.open(store->path, allowance(managed_retry_allowance)), StorageError::none);
        QVERIFY(ok(managed_retry(w)));
    }

    // W15 (Over-allowance :515, C5 :381): a selected payload within the selected limits but
    // above the remaining writer value allowance. The original SqliteWorkFailure(result_limit)
    // escapes the selected reader unchanged, never translated to a local Failure.
    void selectedReadOverAllowanceEscapesOriginalFailure_data() {
        QTest::addColumn<bool>("hold");
        QTest::addColumn<QString>("poison");
        QTest::newRow("application-result-document")
            << false
            << "UPDATE subathon_app_results SET document=zeroblob(200000) WHERE "
               "operation_scope=X'616c706861'";
        QTest::newRow("hold-cause-observation")
            << true
            << "UPDATE subathon_hold_cause_observations SET document=zeroblob(200000) WHERE "
               "hold_ref=X'685061757365'";
    }
    void selectedReadOverAllowanceEscapesOriginalFailure() {
        QFETCH(bool, hold);
        QFETCH(QString, poison);
        QTemporaryDir dir;
        const auto path = dir.filePath("selected.sqlite");
        {
            SqliteWriter setup;
            QCOMPARE(setup.open(path, original_claim_fixture::limits()), StorageError::none);
            const auto seeded = attempt(setup, [hold](SqliteWorkContext c) {
                const auto s = c.begin();
                if (hold)
                    application_hold_fixture::Data().populate(s, "pending");
                else
                    original_claim_fixture::Data().populate(s);
                s.commit();
            });
            QVERIFY2(ok(seeded), qPrintable(seeded.caught.text()));
        }
        // The selected read at a 131072 B writer allowance, ending as the work ends.
        const auto read = [&](bool &local) {
            SqliteWriter w;
            auto limits = original_claim_fixture::limits(); // statement/row limits of the fixture
            limits.result_value_bytes = 131072;
            require(w.open(path, limits) == StorageError::none, "open selected");
            return attempt(w, [hold, &local](SqliteWorkContext c) {
                const auto s = c.begin();
                local = hold ? std::holds_alternative<selected_record_read::Failure>(
                                   selected_record_read::read_hold(s, "hPause", {}))
                             : std::holds_alternative<selected_record_read::Failure>(
                                   selected_record_read::read_application(s, {"alpha", "A"}, {}));
                s.commit();
            });
        };
        bool local = true;
        const auto healthy = read(local); // Precondition: the closure fits the allowance.
        QVERIFY2(ok(healthy) && !local, qPrintable(healthy.caught.text()));
        // 200000 B is within value_bytes 262144 and owned_bytes 1048576 (the selected
        // limits) and above the remaining 131072 B writer value allowance.
        Side side(path);
        QVERIFY(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                side.exec(poison));
        const auto before = side.snapshot();
        local = false; // Stays false when the read throws instead of returning.
        const auto o = read(local);
        QVERIFY2(!local, "an exceeded writer allowance is never a local Failure");
        EXPECT(o, of(WorkError::result_limit));
        QCOMPARE(o.result.error, WorkError::result_limit);
        QCOMPARE(side.snapshot(), before);
    }

    // W14 (C10): invalid UTF-8 TEXT in a bundle BLOB column at the allowance edge
    // (octet_length <= remaining < main's U+FFFD charge) is refused either way,
    // with no mutation.
    void invalidUtf8TextAtEdgeIsRefusedUnchanged() {
        const auto store = bundle_store();
        store->set_text("subathon_app_states", "document", bytes(300000, '\xff'));
        const auto before = store->side->snapshot();
        SqliteWriter w;
        QCOMPARE(w.open(store->path, allowance(600000)), StorageError::none);
        const auto o = read_state(w);
        QVERIFY2(o.caught == of(SqliteBundleStorageReason::result_limit) ||
                     o.caught == of(SqliteBundleStorageReason::invalid_stored_data),
                 qPrintable(o.caught.text()));
        QCOMPARE(o.result.transaction, TransactionOutcome::rolled_back);
        QCOMPARE(store->side->snapshot(), before);
    }
};

QTEST_GUILESS_MAIN(Storage025WriterTests)
#include "writer_tests.moc"
