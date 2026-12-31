// SPDX-License-Identifier: GPL-3.0-or-later
// #738 rows C01 and C02: the shipped list, format 1 with the steps 24 to 38, refuses a store of
// format 2 without a change (server_storage_035_format_current, which links production normally).
#include "../frozen_v38_compare.hpp"
#include "format2_support.hpp"

namespace {
using namespace storage_035_format2;

void require_shipped_list() {
    const auto &list = production();
    require(list.catalog_format == 1 && list.entries.size() == 15, "Format 1 and fifteen steps");
    for (int i = 0; i < 15; ++i)
        require(list.entries[std::size_t(i)].version == 24 + i, "The steps 24 to 38 in order");
}

// Rows of the stored reference as quote() spells them.
QStringList spelled(const frozen_v38::Rows &rows) {
    QStringList out;
    for (const auto &row : rows) {
        QStringList cells;
        for (const auto &cell : row)
            cells << (cell.type == 'n'   ? QString("NULL")
                      : cell.type == 'b' ? "X'" + QString(cell.bytes.toHex().toUpper()) + '\''
                      : cell.type == 't' ? Raw::quoted(QString::fromUtf8(cell.bytes))
                                         : QString::fromUtf8(cell.bytes));
        out << cells.join(',');
    }
    return out;
}

class CurrentFormatTests final : public QObject {
    Q_OBJECT

  private slots:
    // Its first history row is not that of the shipped catalog, so the store opens at head 0. The
    // fresh entry then finds the header.
    void c01_format_2_store() {
        row([] {
            require_shipped_list();
            Store s;
            s.seed(3);
            const auto before = s.file.seal();
            s.open();
            in_session(s.writer, [](const auto &session) {
                require(!sd::CatalogWriterAccess::governing(session), "Recognized at head 0");
            });
            const auto log = std::make_shared<QList<Probe>>();
            s3::expect_migration_rollback(fresh(s.writer, log),
                                          MigrationReason::unsupported_catalog_format);
            require(*log == only_begin, "Only before_begin ran");
            require_closed_unstopped(s.writer);
            require(s.file.seal() == before, "The same main file, and again no WAL bytes");
            require_image(s.path(), 3);
        });
    }

    // Every history row of the shipped catalog under another format: recognition itself refuses.
    void c02_shipped_store_with_format_2() {
        row([] {
            require_shipped_list();
            const auto &last = production().entries.back();
            const auto reference = frozen_v38::read_reference(
                SUBATHON_FIXTURE_DIRECTORY "/frozen_v38.jsonl", text(last.step_sha256_hex),
                text(last.prefix_sha256_hex));
            Store s;
            for (const int applied : {38, 0}) {
                s.open();
                s3::expect_current(fresh(s.writer, std::make_shared<QList<Probe>>()), 38, applied);
            }
            s3::shutdown_writer(s.writer);
            const auto stored = image(s.path());
            auto objects = spelled(reference.objects), schema = stored.at("schema");
            objects.sort();
            schema.sort();
            require(schema == objects &&
                        stored.at("table subathon_catalog") == spelled(reference.header) &&
                        stored.at("table subathon_migration_history") == spelled(reference.history),
                    "The frozen schema, header and history of version 38");

            Raw(s.path()).run("UPDATE subathon_catalog SET catalog_format=2");
            SqliteWriter writer;
            require(writer.open(s.path(), s3::setup_profile) == StorageError::none, "Reopen");
            const auto log = std::make_shared<QList<Probe>>();
            refuse(
                s.path(),
                {StorageError::invalid_options, MigrationReason::unsupported_catalog_format},
                [&](auto done) { return sd::enqueue_fresh_store(writer, recording(log), done); });
            require(log->isEmpty(), "No probe ran");
        });
    }
};
} // namespace

QTEST_GUILESS_MAIN(CurrentFormatTests)
#include "current_tests.moc"
