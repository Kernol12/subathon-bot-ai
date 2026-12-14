// SPDX-License-Identifier: GPL-3.0-or-later
// Successor catalog compilation and entry points, docs/contracts/sqlite-successor-catalog-v1.md
// (r5) §3-§7. The sealed literals live in the leaf sqlite_successor_entries.cpp.
#include "sqlite_successor_catalog.hpp"

#include "sqlite_catalog_inspection.hpp"
#include "sqlite_migration_inspection.hpp"

#include <QCryptographicHash>
#include <algorithm>

namespace subathon::server::detail {
namespace {

// 943.1 caps: four times the default StorageLimits counts and value bytes, and the default
// width. No writer maximum is lower (§5).
constexpr SuccessorAllowance caps{256, 65536, 4096, 4'194'304};

// §5 read costs charged by consume_value: 8 bytes per value plus its UTF-8 or blob payload.
constexpr qsizetype encoding_row = 13, header_row = 116, integrity_row = 10;
constexpr qsizetype schema_row = 112, history_row = 103;
// A successful inspection: encoding, schema, header, history, integrity, foreign keys.
constexpr qsizetype inspection_statements = 6;

QString text(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

QByteArray raw_digest(std::string_view hex) {
    return QByteArray::fromHex(QByteArray(hex.data(), static_cast<qsizetype>(hex.size())));
}

MigrationStep entry_step(const SuccessorEntry &entry) {
    MigrationStep step{entry.version, text(entry.id), {}, {}};
    for (const auto statement : entry.statements)
        step.sql.append(text(statement));
    for (const auto &o : entry.projection)
        step.expected_schema.append({text(o.type), text(o.name), text(o.table_name),
                                     o.sql ? std::optional{text(*o.sql)} : std::nullopt});
    return step;
}

// A4's rendered append text; its width is what the session charges (V943-1, V943-6).
qsizetype append_width(const MigrationStep &step) {
    auto id = step.id;
    id.replace(u'\'', QStringLiteral("''"));
    const QString sql = QStringLiteral("INSERT INTO main.subathon_migration_history"
                                       "(version,migration_id,content_sha256) VALUES (") +
                        QString::number(step.version) + QStringLiteral(",'") + id +
                        QStringLiteral("',X'") + QString(64, u'0') + QStringLiteral("')");
    return utf8_size(sql);
}

// The widest inspection query, measured from the shipped query texts: a recorded inspection
// of a minimal valid head-1 store (step 1's projection, the header row and one history row)
// runs all six queries of a successful inspection: encoding, schema, header, history,
// integrity and foreign keys (§5). The schema query is the widest; E01 pins 187.
qsizetype inspection_width(const MigrationManifest &manifest, const QList<QByteArray> &hashes) {
    const auto blob = [](const QString &value) { return QVariant(value.toUtf8()); };
    const auto &first = manifest.steps.front();
    qsizetype width = 0;
    const auto record = [&](ClockProbeQuery kind, const QString &sql) -> SqlRows {
        width = std::max(width, utf8_size(sql));
        switch (kind) {
        case ClockProbeQuery::encoding:
            return {{QString("UTF-8")}};
        case ClockProbeQuery::schema: {
            SqlRows rows;
            for (const auto &o : first.expected_schema)
                rows.append({o.type, o.name, o.table_name, o.sql ? QVariant(*o.sql) : QVariant(),
                             QString("text"), QString("text"), QString("text"),
                             QString(o.sql ? "text" : "null"), blob(o.type), blob(o.name),
                             blob(o.table_name), o.sql ? blob(*o.sql) : QVariant()});
            return rows;
        }
        case ClockProbeQuery::header:
            return {{qlonglong{1}, qlonglong{1}, store_identity, QString("integer"),
                     QString("integer"), QString("text"), blob(store_identity)}};
        case ClockProbeQuery::history:
            return {{qlonglong{first.version}, first.id, hashes.front(), QString("integer"),
                     QString("text"), QString("blob"), blob(first.id)}};
        case ClockProbeQuery::integrity:
            return {{QString("ok")}};
        default:
            return {};
        }
    };
    if (inspect_store(manifest, hashes, record) != first.version)
        invalid_manifest();
    return width;
}

MigrationLimits limits_of(const MigrationManifest &manifest) {
    MigrationLimits limits{manifest.steps.size(), 0, 0, 0};
    for (const auto &step : manifest.steps) {
        limits.id_bytes = std::max(limits.id_bytes, utf8_size(step.id));
        limits.schema_objects = std::max(limits.schema_objects, step.expected_schema.size());
        for (const auto &sql : step.sql)
            add_size(limits.manifest_utf8_bytes, utf8_size(sql));
        for (const auto &o : step.expected_schema) {
            add_size(limits.manifest_utf8_bytes, utf8_size(o.type));
            add_size(limits.manifest_utf8_bytes, utf8_size(o.name));
            add_size(limits.manifest_utf8_bytes, utf8_size(o.table_name));
            if (o.sql)
                add_size(limits.manifest_utf8_bytes, utf8_size(*o.sql));
        }
    }
    return limits;
}

// §5: each field is the maximum over admitted heads h ({23} plus each entry) of the charge of
// the runner's read schedule: one inspection at h, each entry above h (statements, one schema
// read, one append), then one inspection at N.
SuccessorAllowance allowance_of(const MigrationManifest &manifest, const QList<QByteArray> &hashes,
                                qint32 first_head) {
    const auto n = static_cast<qint32>(manifest.steps.size());
    const auto step = [&](qint32 v) -> const MigrationStep & { return manifest.steps[v - 1]; };
    const auto projection = [&](qint32 v) { return step(v).expected_schema.size(); };
    const auto schema_bytes = [&](qint32 v) {
        qsizetype bytes = 0;
        for (const auto &o : step(v).expected_schema)
            add_size(bytes,
                     schema_row + 2 * (utf8_size(o.type) + utf8_size(o.name) +
                                       utf8_size(o.table_name) + (o.sql ? utf8_size(*o.sql) : 0)));
        return bytes;
    };
    const auto inspection_bytes = [&](qint32 h) {
        qsizetype bytes = encoding_row + schema_bytes(h) + header_row + integrity_row;
        for (qint32 v = 1; v <= h; ++v)
            add_size(bytes, history_row + 2 * utf8_size(step(v).id));
        return bytes;
    };

    SuccessorAllowance allowance{0, inspection_width(manifest, hashes), 0, 0};
    for (qint32 v = first_head + 1; v <= n; ++v) {
        for (const auto &sql : step(v).sql)
            allowance.statement_utf8_bytes =
                std::max(allowance.statement_utf8_bytes, utf8_size(sql));
        allowance.statement_utf8_bytes =
            std::max(allowance.statement_utf8_bytes, append_width(step(v)));
    }
    const auto final_bytes = inspection_bytes(n);
    for (qint32 h = first_head; h <= n; ++h) {
        qsizetype statements = 2 * inspection_statements;
        qsizetype rows = (projection(h) + h + 3) + (projection(n) + n + 3);
        qsizetype bytes = inspection_bytes(h) + final_bytes;
        for (qint32 v = h + 1; v <= n; ++v) {
            statements += step(v).sql.size() + 2;
            rows += projection(v);
            add_size(bytes, schema_bytes(v));
        }
        allowance.statements = std::max(allowance.statements, statements);
        allowance.result_rows = std::max(allowance.result_rows, rows);
        allowance.result_value_bytes = std::max(allowance.result_value_bytes, bytes);
    }
    return allowance;
}

// §8a FS6: the fresh-store session from head 0. An empty-store inspection (encoding, schema,
// integrity, foreign keys: the encoding and integrity rows), bootstrap (two DDL statements and
// the bound header row), every statement of v1-vN, one append per version and the final
// inspection at N. The width covers every statement, every append and the inspection queries;
// bootstrap's three statements (at most 131 bytes) are shorter than the 187-byte schema query.
SuccessorAllowance fresh_of(const MigrationManifest &manifest, const QList<QByteArray> &hashes) {
    const auto n = static_cast<qint32>(manifest.steps.size());
    const auto &last = manifest.steps.back();
    SuccessorAllowance fresh{4 + 3 + inspection_statements, inspection_width(manifest, hashes),
                             2 + (last.expected_schema.size() + n + 3),
                             encoding_row + integrity_row + encoding_row + header_row +
                                 integrity_row};
    for (const auto &step : manifest.steps) {
        add_size(fresh.statements, step.sql.size() + 1);
        for (const auto &sql : step.sql)
            fresh.statement_utf8_bytes = std::max(fresh.statement_utf8_bytes, utf8_size(sql));
        fresh.statement_utf8_bytes = std::max(fresh.statement_utf8_bytes, append_width(step));
        add_size(fresh.result_value_bytes, history_row + 2 * utf8_size(step.id));
    }
    for (const auto &o : last.expected_schema)
        add_size(fresh.result_value_bytes,
                 schema_row + 2 * (utf8_size(o.type) + utf8_size(o.name) + utf8_size(o.table_name) +
                                   (o.sql ? utf8_size(*o.sql) : 0)));
    return fresh;
}

bool same(const MigrationLimits &a, const MigrationLimits &b) {
    return a.versions == b.versions && a.id_bytes == b.id_bytes &&
           a.schema_objects == b.schema_objects && a.manifest_utf8_bytes == b.manifest_utf8_bytes;
}
bool same(const SuccessorAllowance &a, const SuccessorAllowance &b) {
    return a.statements == b.statements && a.statement_utf8_bytes == b.statement_utf8_bytes &&
           a.result_rows == b.result_rows && a.result_value_bytes == b.result_value_bytes;
}
bool within_caps(const SuccessorAllowance &a) {
    return a.statements <= caps.statements && a.statement_utf8_bytes <= caps.statement_utf8_bytes &&
           a.result_rows <= caps.result_rows && a.result_value_bytes <= caps.result_value_bytes;
}

const CompiledSuccessorCatalog *compiled_or_null() {
    return std::get_if<CompiledSuccessorCatalog>(&compiled_successor_catalog());
}

} // namespace

// L3/L4: literal check, then v1-v23 from compile_v23(), then each entry's recomputed digest
// and running prefix against its literals, then the computed limits and allowance against
// the seal and the caps, and finally runner preflight. Any failure refuses invalid_manifest.
std::variant<CompiledSuccessorCatalog, MigrationReason>
compile_successor_catalog(const SuccessorCatalog &list) {
    constexpr auto refused = MigrationReason::invalid_manifest;
    try {
        if (!check_successor_literals(list))
            return refused;
        const auto *v23 = std::get_if<CompiledV23>(&compiled_v23());
        if (!v23)
            return refused;
        CompiledSuccessorCatalog out{v23->manifest, v23->hashes, {}, {}};
        const auto first_head = static_cast<qint32>(out.manifest.steps.size());
        QCryptographicHash prefix(QCryptographicHash::Sha256);
        for (const auto &hash : out.hashes)
            prefix.addData(hash);
        for (const auto &entry : list.entries) {
            auto step = entry_step(entry);
            const auto digest = migration_content_sha256(step);
            prefix.addData(digest);
            if (digest != raw_digest(entry.step_sha256_hex) ||
                prefix.result() != raw_digest(entry.prefix_sha256_hex))
                return refused;
            const auto ordered = encoded_objects(step.expected_schema);
            step.expected_schema.clear();
            for (const auto &o : ordered)
                step.expected_schema.append(o.object);
            out.manifest.steps.append(std::move(step));
            out.manifest.supported_starting_versions.append(entry.version);
            out.hashes.append(digest);
        }
        out.limits = limits_of(out.manifest);
        out.allowance = allowance_of(out.manifest, out.hashes, first_head);
        if (!same(out.limits, list.sealed.migration) ||
            !same(out.allowance, list.sealed.allowance) || !within_caps(out.allowance))
            return refused;
        // §8a FS6: a sealed fresh allowance is recomputed and compared like `sealed`. A list
        // without one compiles as before, and its fresh entry refuses invalid_manifest.
        if (list.fresh) {
            out.fresh = fresh_of(out.manifest, out.hashes);
            if (!same(*out.fresh, *list.fresh) || !within_caps(*out.fresh))
                return refused;
        }
        MigrationRequest request{MigrationMode::inspect, out.manifest, out.limits, {}};
        if (migration_preflight(request) != out.hashes)
            return refused;
        return out;
    } catch (const MigrationFailure &) {
        return refused;
    }
}

const std::variant<CompiledSuccessorCatalog, MigrationReason> &compiled_successor_catalog() {
    static const auto compiled = compile_successor_catalog(sqlite_successor_catalog());
    return compiled;
}

// C2: refuses until the 609.16 ceilings are reviewed and #855 issues OPS-02 holds.
MigrationAdmission enqueue_successor_advance(SqliteWriter &, V23Cancellation,
                                             SqliteMigrationRunner::Completion) {
    return {StorageError::invalid_options, MigrationReason::resource_limit};
}

// §8a FS1: the production fresh-store entry, without an OPS-02 hold (S6).
MigrationAdmission enqueue_fresh_store(SqliteWriter &writer, V23Cancellation cancel,
                                       SqliteMigrationRunner::Completion completion) {
    return SuccessorAdvanceExecution::enqueue_fresh(writer, &compiled_or_null, std::move(cancel),
                                                    std::move(completion), {}, {});
}

MigrationAdmission
SuccessorAdvanceAccess::enqueue_fresh(SqliteWriter &writer, V23Cancellation cancel,
                                      SqliteMigrationRunner::Completion completion,
                                      std::function<void(SuccessorMeterReading)> at_before_commit,
                                      std::function<void()> after_commit) {
    return SuccessorAdvanceExecution::enqueue_fresh(
        writer, &compiled_or_null, std::move(cancel), std::move(completion),
        std::move(at_before_commit), std::move(after_commit));
}

MigrationAdmission
SuccessorAdvanceAccess::enqueue(SqliteWriter &writer, V23Cancellation cancel,
                                SqliteMigrationRunner::Completion completion,
                                std::function<void(SuccessorMeterReading)> at_before_commit,
                                std::function<void()> after_commit) {
    return SuccessorAdvanceExecution::enqueue(writer, &compiled_or_null, std::move(cancel),
                                              std::move(completion), std::move(at_before_commit),
                                              std::move(after_commit));
}

} // namespace subathon::server::detail
