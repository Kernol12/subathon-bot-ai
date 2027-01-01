// SPDX-License-Identifier: GPL-3.0-or-later
#include "w1_heads.hpp"

using namespace storage_035_fixture;

class Storage035MismatchTests final : public QObject {
    Q_OBJECT

  private slots:
    void e42_final_schema_mismatch_rolls_back() {
        row([] {
            const auto &list = sd::sqlite_successor_catalog();
            require(list.entries.size() == 1 && list.entries.front().id == "fixture-successor-a-v1",
                    "The mismatch executable selected its v24 fixture");
            require_literal_digests(list);
            shipped_list_gate(list, list.sealed);

            s3::DisposableFile file;
            build_empty_v22(file);
            rebuild_v23(file);
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open the v23 store");
            require(head(writer) == 23, "Authenticated at v23");
            const auto before = file_state(file.path());
            s3::expect_migration_rollback(advance(writer), MigrationReason::schema_mismatch);
            require(file_state(file.path()) == before, "Main file and WAL unchanged");
            require(head(writer) == 23, "Other rollback keeps the writer open at v23");
            s3::expect_rows(history(writer), s3::history23(), "No v24 history row survived");
            s3::shutdown_writer(writer);
        });
    }
};

QTEST_GUILESS_MAIN(Storage035MismatchTests)
#include "mismatch_original.moc"
