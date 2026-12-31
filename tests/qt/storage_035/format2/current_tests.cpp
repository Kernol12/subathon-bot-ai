// SPDX-License-Identifier: GPL-3.0-or-later
// #738 rows C01 and C02: the shipped list, format 2 with one step, refuses the last store of format
// 1 and its own store under a format-1 header without a change
// (server_storage_035_format_current, which links production normally). Both stores are raw SQL
// from the frozen objects, the seeds and independent histories.
#include "../../access_001a/v27_entry.hpp"
#include "../../acct_012/v26_entry.hpp"
#include "../../api_882/v28_entry.hpp"
#include "../../storage_035/v38_entry.hpp"
#include "../frozen_v38_compare.hpp"
#include "format2_support.hpp"

namespace {
using namespace storage_035_format2;

// A stopped store whose WAL is checkpointed: every object and seed under `format` and `history`.
void seed(const Store &s, int format, const SqlRows &history) {
    {
        Raw raw(s.path());
        const auto objects =
            frozen_v38::read_reference(SUBATHON_FIXTURE_DIRECTORY "/frozen_v38.jsonl",
                                       text(scene_publications_v38::digest),
                                       text(scene_publications_v38::prefix), true)
                .objects;
        for (const auto &sql :
             QStringList{"PRAGMA journal_mode=WAL", "BEGIN", text(header_ddl), text(history_ddl)} +
                 frozen_v38::release_statements(objects))
            raw.run(sql);
        raw.run(QString("INSERT INTO subathon_catalog VALUES (1,%1,'subathon.sqlite-store')")
                    .arg(format));
        for (const auto &row : history)
            raw.append(row[0].toInt(), row[1].toString(), row[2].toByteArray());
        raw.run("COMMIT");
    }
    (void)s.file.seal();
}

// Refused at admission without SQL, probe or callback, and both files keep their bytes.
void require_other_format(Store &s) {
    const auto before = image(s.path());
    const auto bytes = s.file.seal();
    s.open();
    const auto log = std::make_shared<QList<Probe>>();
    refuse(s.path(), {StorageError::invalid_options, MigrationReason::unsupported_catalog_format},
           [&](auto done) { return sd::enqueue_fresh_store(s.writer, recording(log), done); });
    require(log->isEmpty(), "No probe ran");
    s3::shutdown_writer(s.writer);
    require(s.file.seal() == bytes, "The same main file, and again no WAL bytes");
    require(image(s.path()) == before, "The store equals its image before the start");
}

class CurrentFormatTests final : public QObject {
    Q_OBJECT

  private slots:
    void c01_format_1_store() {
        row([] {
            Store s;
            seed(s, 1, scene_publications_v38::history38());
            require_other_format(s);
        });
    }

    // Every history row of the shipped catalog under another format, and the same store as shipped.
    void c02_shipped_store_with_format_1() {
        row([] {
            Store s, control;
            seed(s, 1, frozen_v38::release_history());
            require_other_format(s);

            seed(control, 2, frozen_v38::release_history());
            control.open();
            s3::expect_current(fresh(control.writer, std::make_shared<QList<Probe>>()), 1, 0);
        });
    }
};
} // namespace

QTEST_GUILESS_MAIN(CurrentFormatTests)
#include "current_tests.moc"
