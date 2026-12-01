// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007: PR 2a helpers shared by C21 and C36, moved unchanged from chain_state_tests.cpp
// (776.86).
// Tests PR 2a (776.68): #941 readers R1, R2, R4, R5 and R6 at fixture vN, the above-vN
// companion (776.66b), C21's four write paths (§3.3 (a)) and C36 (V776T-6, 776.50, 776.51).
// Defined after PR 1's cases, whose lines stay put (PR 2b shifts these). Expected values from
// rule-chain-state-v1.md §3.3/§3.4/§7, the #941 inventory as rate-sync-publication-v1.md
// l.141-146 states it, and sqlite-successor-catalog-v1.md §7.
#include "reserved_origin_paths.hpp"
#include "sqlite_clock_checkpoint.hpp"
#include "sqlite_receipt_read.hpp"

#include <QCryptographicHash>
#include <map>
#include <set>
#include <subathon/server/streamelements_astro.hpp>

namespace {
namespace s3 = storage_003_fixture;
constexpr auto reserved = "subathon.internal";

// Main file and WAL bytes, read as c15CatalogControls reads them ("no mutation").
inline QByteArray store_bytes(const QString &path) {
    QFile file(path), wal(path + "-wal");
    require(file.open(QIODevice::ReadOnly), "Read the store file");
    return file.readAll() + (wal.open(QIODevice::ReadOnly) ? wal.readAll() : QByteArray());
}
// A stopped copy of the vN store, with `sql` (if any) applied outside the writer.
inline QString stopped_copy(Scenario &s, const char *suffix, const QString &sql = {}) {
    const auto path = s.path() + suffix;
    s.copy_store(s.path(), path);
    if (!sql.isEmpty()) {
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "rules007_pr2a");
            db.setDatabaseName(path);
            QSqlQuery query(db);
            require(db.open() && query.exec(sql) && query.numRowsAffected() == 1, "Alter the copy");
        }
        QSqlDatabase::removeDatabase("rules007_pr2a");
    }
    return path;
}
// The real successor admission (#943 §7) on a writer opened on `path`: it must refuse with
// `expected`, run no completion and leave the main file and WAL unchanged.
inline bool successor_refuses(const QString &path, MigrationAdmission expected) {
    SqliteWriter writer;
    require(writer.open(path, {}) == StorageError::none, "Open the altered copy");
    const auto before = store_bytes(path);
    const auto calls = std::make_shared<int>(0);
    const auto admitted = sqlite_detail::testing::SuccessorAdvanceFixture::enqueue(
        writer, {}, [calls](MigrationResult) { ++*calls; });
    QCoreApplication::processEvents();
    return admitted.error == expected.error && admitted.reason == expected.reason && *calls == 0 &&
           store_bytes(path) == before;
}
// 776.50: lowercase hex SHA-256 of each tuple field as a u32 big-endian length plus its bytes,
// in the order (namespace, root_ref, event_ref or unit_ref), derived here without the codec.
inline std::string internal_opaque(std::string_view ns, std::string_view root,
                                   std::string_view child) {
    QByteArray input;
    for (const auto field : {ns, root, child}) {
        const auto size = quint32(field.size());
        for (int shift = 24; shift >= 0; shift -= 8)
            input.append(char((size >> shift) & 0xff));
        input.append(field.data(), qsizetype(field.size()));
    }
    return QCryptographicHash::hash(input, QCryptographicHash::Sha256).toHex().toStdString();
}
// The stored identity of a receipt row.
inline core::ReceiptIdentity stored_identity(Scenario &s, core::ReceiptId id) {
    core::ReceiptIdentity identity;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto rows = ctx.begin().execute(
                {"SELECT CAST(provider AS TEXT),CAST(source_account AS TEXT),CAST("
                 "identifier_namespace AS TEXT),CAST(opaque_id AS TEXT) FROM subathon_receipts "
                 "WHERE receipt_id=?",
                 {encode_receipt_uint64(id.value)}});
            if (rows.size() == 1)
                identity = {
                    {rows[0][0].toString().toStdString(), rows[0][1].toString().toStdString()},
                    rows[0][2].toString().toStdString(),
                    rows[0][3].toString().toStdString()};
            return QVariant(1);
        },
        10000);
    return identity;
}
inline core::ReceiptIdentity internal(std::string_view ns, const std::string &root,
                                      const std::string &child) {
    return {{reserved, "I"}, std::string(ns), internal_opaque(ns, root, child)};
}
} // namespace
