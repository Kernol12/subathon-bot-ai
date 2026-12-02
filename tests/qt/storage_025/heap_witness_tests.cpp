// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) M1, the C9 memory witness (750.15). `PRAGMA hard_heap_limit`
// is process-wide, so this executable holds only this case. Under a 32 MiB heap
// limit an unguarded read of a 64 MiB BLOB fails with SQLite error 7 (control);
// the guarded retained read must still finish with its typed refusal.
#include "fixture.hpp"
#include <QSqlError>
#include <QTest>

using namespace storage_025;

namespace {
// The native SQLite error of a plain, unguarded read of the 64 MiB value.
QString unguarded_error(const QString &path) {
    QString native;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "unguarded");
        db.setDatabaseName(path);
        require(db.open(), "open the unguarded connection");
        QSqlQuery query(db);
        if (!query.exec("SELECT document FROM main.subathon_retained_configurations "
                        "WHERE reference=X'62'") ||
            !query.next() || query.lastError().isValid())
            native = query.lastError().nativeErrorCode();
        else
            native = "read " + QString::number(query.value(0).toByteArray().size());
    }
    QSqlDatabase::removeDatabase("unguarded");
    return native;
}
} // namespace

class Storage025HeapWitnessTests final : public QObject {
    Q_OBJECT
  private slots:
    void guardedReadFitsUnderHeapLimit() {
        Store store([] { return retained_context_manifest(); });
        QVERIFY(store.side->exec("INSERT INTO main.subathon_retained_configurations VALUES "
                                 "(X'62',zeroblob(67108864))"));
        QVERIFY(store.side->exec("PRAGMA hard_heap_limit=33554432"));
        QCOMPARE(unguarded_error(store.path), QString("7"));
        SqliteWriter w;
        QCOMPARE(w.open(store.path, allowance(qsizetype(1) << 27)), StorageError::none);
        const auto o = attempt(w, [](SqliteWorkContext c) {
            const auto s = c.begin();
            (void)SqliteRetainedContextStore(s).find({RetainedKind::configuration, "b"});
            s.commit();
        });
        // A no-op: SQLite only lowers hard_heap_limit. Harmless here, because this
        // executable holds only this case.
        QVERIFY(store.side->exec("PRAGMA hard_heap_limit=0"));
        QVERIFY2(o.caught == of(RetentionError::result_limit), qPrintable(o.caught.text()));
    }
};

QTEST_GUILESS_MAIN(Storage025HeapWitnessTests)
#include "heap_witness_tests.moc"
