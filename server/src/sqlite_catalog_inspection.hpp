// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QtCore/qxpfunctional.h>
#include <array>
#include <subathon/server/sqlite_migration_manifest.hpp>
#include <subathon/server/sqlite_rows.hpp>

namespace subathon::server::detail {

enum class ClockProbeQuery {
    encoding,
    schema,
    header,
    history,
    integrity,
    foreign_keys,
    legacy_guard
};

// Callers own the connection and any transaction or query metering.
using CatalogQuery = qxp::function_ref<SqlRows(ClockProbeQuery, const QString &) const>;

[[nodiscard]] qint32 inspect_store(const MigrationManifest &manifest,
                                   const QList<QByteArray> &hashes, CatalogQuery execute);
// #738: what the catalog of a store proves beside the active list. `older`: a version before the
// list's last one, or a complete history of format 1 where the list has format 2. `newer`: every
// version of the list and then a well-formed one. Everything else is `none`, also our own version.
enum class ProvedVersion { none, older, newer };
[[nodiscard]] ProvedVersion proved_version(const MigrationManifest &manifest,
                                           const QList<QByteArray> &hashes, CatalogQuery execute);
// The proof of format 1 alone: the encoding, the catalog tables, the header and a history that is
// wholly the first rows of its 38 known versions. It never looks at the application's schema.
[[nodiscard]] bool proved_format_1(CatalogQuery execute);
[[nodiscard]] QList<CatalogObject> read_catalog_schema(CatalogQuery execute);
void verify_catalog_schema(const QList<CatalogObject> &actual,
                           const QList<CatalogObject> &expected);
void verify_catalog_integrity(CatalogQuery execute);

extern const QString header_ddl;
extern const QString history_ddl;
extern const QString store_identity;

struct EncodedObject {
    CatalogObject object;
    std::array<QByteArray, 5> fields;
};

[[noreturn]] void invalid_manifest();
void add_size(qsizetype &total, qsizetype amount);
qsizetype utf8_size(const QString &text);
QByteArray strict_utf8(const QString &text);
QList<EncodedObject> encoded_objects(const QList<CatalogObject> &objects);
QList<CatalogObject> reserved_objects();
bool valid_id(const QString &id, qsizetype limit);
bool integer_value(const QVariant &value);

} // namespace subathon::server::detail
