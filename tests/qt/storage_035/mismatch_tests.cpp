// SPDX-License-Identifier: GPL-3.0-or-later
#include "format2/domain_advance.hpp"
#include "format2/format2_support.hpp"

using namespace storage_035_format2;

class Storage035MismatchTests final : public QObject {
    Q_OBJECT

  private slots:
    void e42_final_schema_mismatch_rolls_back() {
        row([] {
            const auto &list = sd::sqlite_successor_catalog();
            require(list.catalog_format == 2 && list.entries.size() == 2 &&
                        list.entries[1].id == fixture_a_id,
                    "The mismatch executable selected its list of two steps");
            require_literal_digests(list);
            storage_035_domain::require_seals({{2, 22, 6, 1'713}, {14, 187, 22, 5'346}},
                                              {18, 187, 13, 2'696});
            Store s;
            s.seed(1);
            s.open();
            require(head(s.writer) == 1, "Authenticated at version 1");
            const auto before = file_state(s.path());
            const auto log = std::make_shared<QList<Probe>>();
            s3::expect_migration_rollback(advance(s.writer, {}, {recording(log)}),
                                          MigrationReason::schema_mismatch);
            require(*log == only_begin + QList<Probe>{{At::before_statement, 2, 1},
                                                      {At::before_history, 2, 1}},
                    "The statement and the append ran, and only the final inspection refuses");
            require(file_state(s.path()) == before, "Main file and WAL unchanged");
            require(head(s.writer) == 1, "Other rollback keeps the writer open at version 1");
            s3::expect_rows(history(s.writer),
                            {{s3::integer(1), text(steps[0].id),
                              s3::blob(QByteArray::fromHex(literal(steps[0].step_sha256_hex)))}},
                            "No second history row survived");
            s3::shutdown_writer(s.writer);
        });
    }
};

QTEST_GUILESS_MAIN(Storage035MismatchTests)
#include "mismatch_tests.moc"
