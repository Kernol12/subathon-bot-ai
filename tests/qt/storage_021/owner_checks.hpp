// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "donor_pins.hpp"
#include "v23_inspection_fixture.hpp"

#include <QTest>

// Independent v23 literals and owner/stopped-store checks shared by the
// controls, negative and bounds suites.
namespace storage_003_fixture {

// Literals from the independently checked 609.9 step and projection witness.
inline constexpr auto v23_id = "exact-valuation-plan-revisions-rebuild-and-snapshots-v1";
inline constexpr auto v23_digest =
    "236e900671482ea7b73162b45c78b9bd576f46cdf20191414748bc7e4632de28";
inline constexpr auto v23_prefix =
    "cbadf8cc4def9035e315c94af7174f87e4abba3dfca4e7970523e0e1ca7376d9";

inline SqlRows read_stopped(const DisposableFile &file, const QString &sql, qsizetype max_rows) {
    SqliteReader reader;
    require(reader.open(file.path()) == StorageError::none, "Open independent read-only reader");
    const auto result = reader.read({sql, {}}, max_rows);
    require(result.error == StorageError::none, "Read independent physical evidence");
    return result.rows;
}

inline SqlRows history23() {
    auto rows = expected_history(22);
    rows.append(
        SqlRow{integer(23), QString::fromLatin1(v23_id), blob(QByteArray::fromHex(v23_digest))});
    return rows;
}

inline void shutdown_writer(SqliteWriter &writer) {
    const auto stopped = std::make_shared<bool>(false);
    require(writer.shutdown([stopped] { *stopped = true; }) == StorageError::none &&
                QTest::qWaitFor([stopped] { return *stopped; }, 10000),
            "Writer closes before stopped-store inspection");
}

inline void authenticate_stopped_v23(const DisposableFile &file, int expected_revisions = 128) {
    expect_rows(read_stopped(file, select_history, 24), history23(),
                "Complete ordered typed v23 history on a stopped store");
    expect_rows(read_stopped(file, "SELECT count(*) FROM subathon_plan_revisions", 1),
                {{integer(expected_revisions)}}, "Exact plan revision count on stopped store");
}

inline void expect_v23_inspection(const DisposableFile &file, MigrationReason expected) {
    using subathon::server::detail::V23PreOpenObservation;
    const auto before = file.seal();
    const auto path = file.path();
    const auto inspected = subathon::server::detail::testing::V23InspectionFixture::inspect(path);
    require(file.seal() == before && !QFileInfo::exists(path + "-journal"),
            "Private v23 inspection leaves the stopped database unchanged");
    if (const auto *reason = std::get_if<MigrationReason>(&inspected)) {
        require(expected != MigrationReason::none && *reason == expected,
                QString("Private v23 inspection reason %1, expected %2")
                    .arg(static_cast<int>(*reason))
                    .arg(static_cast<int>(expected)));
    } else {
        const auto &observation = std::get<V23PreOpenObservation>(inspected);
        require(expected == MigrationReason::none && observation.version == 23 &&
                    observation.prefix == QByteArray::fromHex(v23_prefix) &&
                    observation.projection_objects == 294,
                "Private inspection returns the exact v23 identity only for the authentic store");
    }
}

inline QByteArray cancelled_main_bytes(const QString &path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "Open disposable main file for byte comparison");
    auto bytes = file.readAll();
    require(file.error() == QFileDevice::NoError && bytes.size() == file.size() &&
                bytes.size() >= 100,
            "Read the complete disposable main file and SQLite header");
    require(bytes.sliced(18, 2) == QByteArray::fromHex("0202"),
            "SQLite header read and write versions are both WAL");
    // The WAL/DELETE round trip may update the change counter, version-valid-for
    // number and SQLite library version. Compare all other bytes exactly.
    bytes.replace(24, 4, QByteArray(4, '\0'));
    bytes.replace(92, 8, QByteArray(8, '\0'));
    return bytes;
}

// Runs read-only PRAGMAs on the owner's connection and returns one row set each.
inline QList<SqlRows> owner_pragmas(SqliteWriter &writer, const WriteBatch &pragmas) {
    auto observed = std::make_shared<std::optional<WriteResult>>();
    require(writer.enqueue(pragmas, [observed](auto result) { *observed = std::move(result); }) ==
                StorageError::none,
            "Owner admits read-only PRAGMA checks");
    require(QTest::qWaitFor([observed] { return observed->has_value(); }, 10000),
            "Owner delivers PRAGMA values");
    const auto &result = observed->value();
    require(result.error == StorageError::none && result.rows.size() == pragmas.size(),
            "Owner completed every PRAGMA check");
    return result.rows;
}

// The owner admits only four diagnostic PRAGMAs, so TEMP and spill are read
// through SQLite's pragma table-valued functions on the same connection.
inline const WriteBatch settings_reads{{"SELECT * FROM pragma_temp_store", {}},
                                       {"SELECT * FROM pragma_cache_spill('main')", {}}};

// The owner's TEMP and spill settings. Read before a run; the restored owner
// must report the same values afterwards.
inline QList<SqlRows> owner_settings(SqliteWriter &writer) {
    auto rows = owner_pragmas(writer, settings_reads);
    require(rows[0].size() == 1 && rows[1].size() == 1, "Owner reports one TEMP and one spill row");
    return rows;
}

inline void require_restored_owner(SqliteWriter &writer, const QList<SqlRows> &settings) {
    const auto rows =
        owner_pragmas(writer, WriteBatch{{"PRAGMA journal_mode", {}}, {"PRAGMA foreign_keys", {}}} +
                                  settings_reads);
    expect_rows(rows[0], {{QString("wal")}}, "Restored owner journal_mode");
    expect_rows(rows[1], {{integer(1)}}, "Restored owner foreign_keys");
    expect_rows(rows[2], settings.value(0), "Restored owner temp_store equals its pre-run value");
    expect_rows(rows[3], settings.value(1), "Restored owner cache_spill equals its pre-run value");
}

// A quarantined owner admits no further statement on its retired connection.
inline void require_retired(SqliteWriter &writer) {
    require(writer.enqueue({{"PRAGMA foreign_keys", {}}}, [](auto) {}) == StorageError::not_open,
            "The owner retired its connection before delivery");
}

} // namespace storage_003_fixture
