// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) C1, the C9 functional check on the runner's own Qt SQLite
// plugin: the floor, the C3 companions and the typed refusals of a guarded
// retained read of a 64 MiB TEXT and a 64 MiB BLOB document, store unchanged.
#include "fixture.hpp"
#include <QTest>

using namespace storage_025;

namespace {
constexpr qsizetype mib64 = 67108864;
// C3 spelling of a `document` entry with document_bytes N = 262144.
const QString companions =
    "SELECT CASE WHEN typeof(document)<>'text' AND (typeof(document)<>'blob' OR "
    "length(document)<=262144) THEN document END, typeof(document), CASE WHEN "
    "typeof(document)='blob' THEN length(document) ELSE octet_length(document) END "
    "FROM main.subathon_retained_configurations WHERE reference=X'%1'";
Outcome find(SqliteWriter &w, const std::string &ref) {
    return attempt(w, [ref](SqliteWorkContext c) {
        const auto s = c.begin();
        (void)SqliteRetainedContextStore(s).find({RetainedKind::configuration, ref});
        s.commit();
    });
}
} // namespace

class Storage025LargeValueTests final : public QObject {
    Q_OBJECT
  private slots:
    void guardedLargeDocumentsRefuseTypedOnThisPlugin() {
        Store store([] { return retained_context_manifest(); });
        QVERIFY(store.side->exec("INSERT INTO main.subathon_retained_configurations VALUES "
                                 "(X'74',printf('%.*c',67108864,'x'))"));
        QVERIFY(store.side->exec("INSERT INTO main.subathon_retained_configurations VALUES "
                                 "(X'62',zeroblob(67108864))"));
        const auto version = store.side->scalar("SELECT sqlite_version()").toString();
        qInfo("SQLite version of this Qt plugin: %s", qPrintable(version));
        const auto parts = version.split('.');
        QVERIFY(parts.size() >= 2);
        QVERIFY(parts[0].toInt() > 3 || (parts[0].toInt() == 3 && parts[1].toInt() >= 43));
        for (const auto &[hex, type] : {std::pair{"74", "text"}, std::pair{"62", "blob"}}) {
            const auto rows = store.side->rows(companions.arg(hex));
            QCOMPARE(rows.size(), 1);
            QVERIFY(rows[0][0].isNull());
            QCOMPARE(rows[0][1].toString(), QString(type));
            QCOMPARE(rows[0][2].toLongLong(), mib64);
        }
        const auto before = file_sha256(store.path);
        {
            SqliteWriter w;
            QCOMPARE(w.open(store.path, allowance(qsizetype(1) << 27)), StorageError::none);
            auto o = find(w, "t");
            QVERIFY2(o.caught == of(RetentionError::invalid_stored_data),
                     qPrintable(o.caught.text()));
            o = find(w, "b");
            QVERIFY2(o.caught == of(RetentionError::result_limit), qPrintable(o.caught.text()));
        }
        {
            SqliteWriter w;
            QCOMPARE(w.open(store.path), StorageError::none);
            const auto o = find(w, "b");
            QVERIFY2(o.caught == of(WorkError::result_limit), qPrintable(o.caught.text()));
            QCOMPARE(o.result.transaction, TransactionOutcome::rolled_back);
        }
        QCOMPARE(file_sha256(store.path), before);
    }
};

QTEST_GUILESS_MAIN(Storage025LargeValueTests)
#include "large_value_tests.moc"
