// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 fixture successor list (advisor 776.60; contract sqlite-successor-catalog-v1 r5
// §8 B2 as corrected by K18). sqlite_successor_entries.cpp includes it in place of its
// production literals only under SUBATHON_SUCCESSOR_FIXTURE_CATALOG. For this list,
// tests/qt/rules_007/CMakeLists.txt sets it only on the rules_007 targets; #943's own list
// is server_storage_035_fixture's.
//
// Two entries (K19; revised baseline 776.79, superseding K18's v23 + 1 placement):
// - v24, `fixture-rates-v24`: a copy of the production RATES-015 entry. Its statement is the
//   reviewed test literal rates_015::statement; the drift row checks its step digest against
//   the shipped rates_v24_identity.
// - v25, fixture vN: the intended RULES-007 schema plus four test-only synthetic owner tables
//   (rule_chain_vn_ddl.hpp), appended by L2 on v24.
// Nothing here is a handwritten seal: each step digest is the shipped migration_content_sha256,
// the prefix chains the shipped v1-v23 digests and the entries, and the limits and allowance
// follow the §4/§5 rules over the compiled v1-v25 manifest. The rules_007 successor test checks the
// result against the shipped compile_successor_catalog() and against SQLite's own schema.
#include "../../rates_015/v24_statement.hpp"
#include "rule_chain_vn_ddl.hpp"

#include <QCryptographicHash>
#include <algorithm>
#include <string>
#include <subathon/server/sqlite_migrations.hpp>
#include <tuple>
#include <vector>

namespace subathon::server::detail {
namespace {
namespace r7 = rules_007_successor;

struct Rules007Fixture {
    std::vector<std::string_view> rates_statements;
    std::vector<V23SchemaObject> rates_projection;
    std::vector<std::string_view> statements;
    std::vector<std::string> names; // autoindex names; reserved, so views stay valid
    std::vector<V23SchemaObject> projection;
    std::array<std::string, 2> digest_hex;
    std::array<std::string, 2> prefix_hex;
    std::array<SuccessorEntry, 2> entries{};
    SuccessorCatalog catalog{};
};

QString fixture_text(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

qsizetype fixture_utf8(const QString &value) { return value.toUtf8().size(); }

// The canonical projection order (L4).
void canonical(std::vector<V23SchemaObject> &projection) {
    std::ranges::sort(projection, {}, [](const V23SchemaObject &o) {
        return std::tuple{o.type, o.name, o.table_name, o.sql.has_value(),
                          o.sql.value_or(std::string_view{})};
    });
}

MigrationStep fixture_step(int version, std::string_view id,
                           const std::vector<std::string_view> &statements,
                           const std::vector<V23SchemaObject> &projection) {
    MigrationStep step{version, fixture_text(id), {}, {}};
    for (const auto sql : statements)
        step.sql.append(fixture_text(sql));
    for (const auto &o : projection)
        step.expected_schema.append({fixture_text(o.type), fixture_text(o.name),
                                     fixture_text(o.table_name),
                                     o.sql ? std::optional{fixture_text(*o.sql)} : std::nullopt});
    return step;
}

// §4: limits computed from the compiled manifest v1..vN.
MigrationLimits fixture_limits(const MigrationManifest &manifest) {
    MigrationLimits limits{manifest.steps.size(), 0, 0, 0};
    for (const auto &step : manifest.steps) {
        limits.id_bytes = std::max(limits.id_bytes, fixture_utf8(step.id));
        limits.schema_objects = std::max(limits.schema_objects, step.expected_schema.size());
        for (const auto &sql : step.sql)
            limits.manifest_utf8_bytes += fixture_utf8(sql);
        for (const auto &o : step.expected_schema)
            limits.manifest_utf8_bytes += fixture_utf8(o.type) + fixture_utf8(o.name) +
                                          fixture_utf8(o.table_name) +
                                          (o.sql ? fixture_utf8(*o.sql) : 0);
    }
    return limits;
}

// §5: the maximum over admitted heads h of one inspection at h, each entry above h
// (statements, one schema read, one append), then one inspection at N. The inspection width
// is the shipped schema query's 187 bytes (§5, E01).
SuccessorAllowance fixture_allowance(const MigrationManifest &manifest, qint32 first_head) {
    const auto n = static_cast<qint32>(manifest.steps.size());
    const auto step = [&](qint32 v) -> const MigrationStep & { return manifest.steps[v - 1]; };
    const auto schema_bytes = [&](qint32 v) {
        qsizetype bytes = 0;
        for (const auto &o : step(v).expected_schema)
            bytes += 112 + 2 * (fixture_utf8(o.type) + fixture_utf8(o.name) +
                                fixture_utf8(o.table_name) + (o.sql ? fixture_utf8(*o.sql) : 0));
        return bytes;
    };
    const auto inspection_bytes = [&](qint32 h) {
        qsizetype bytes = 13 + schema_bytes(h) + 116 + 10;
        for (qint32 v = 1; v <= h; ++v)
            bytes += 103 + 2 * fixture_utf8(step(v).id);
        return bytes;
    };
    SuccessorAllowance allowance{0, 187, 0, 0};
    for (qint32 v = first_head + 1; v <= n; ++v) {
        for (const auto &sql : step(v).sql)
            allowance.statement_utf8_bytes =
                std::max(allowance.statement_utf8_bytes, fixture_utf8(sql));
        auto id = step(v).id;
        id.replace(u'\'', QStringLiteral("''"));
        const QString append = QStringLiteral("INSERT INTO main.subathon_migration_history"
                                              "(version,migration_id,content_sha256) VALUES (") +
                               QString::number(v) + QStringLiteral(",'") + id +
                               QStringLiteral("',X'") + QString(64, u'0') + QStringLiteral("')");
        allowance.statement_utf8_bytes =
            std::max(allowance.statement_utf8_bytes, fixture_utf8(append));
    }
    for (qint32 h = first_head; h <= n; ++h) {
        const auto projection = [&](qint32 v) { return step(v).expected_schema.size(); };
        qsizetype statements = 12;
        qsizetype rows = (projection(h) + h + 3) + (projection(n) + n + 3);
        qsizetype bytes = inspection_bytes(h) + inspection_bytes(n);
        for (qint32 v = h + 1; v <= n; ++v) {
            statements += step(v).sql.size() + 2;
            rows += projection(v);
            bytes += schema_bytes(v);
        }
        allowance.statements = std::max(allowance.statements, statements);
        allowance.result_rows = std::max(allowance.result_rows, rows);
        allowance.result_value_bytes = std::max(allowance.result_value_bytes, bytes);
    }
    return allowance;
}

// Fills `f` in place: the entry and the catalog view f's own storage, so `f` never moves.
void fill_rules_007_fixture(Rules007Fixture &f) {
    // v24: the sealed v23 projection plus the rate table and its two autoindexes, as SQLite
    // records them (the leaf's v24_objects shape).
    const auto base = sqlite_v23_step_data().projection;
    f.rates_statements = {rates_015::statement};
    f.rates_projection.assign(base.begin(), base.end());
    f.rates_projection.push_back(
        {"table", rates_015::table, rates_015::table, rates_015::statement});
    f.names.reserve(64);
    for (int k = 1; k <= 2; ++k) {
        f.names.push_back("sqlite_autoindex_" + std::string(rates_015::table) + "_" +
                          std::to_string(k));
        f.rates_projection.push_back({"index", f.names.back(), rates_015::table, std::nullopt});
    }
    canonical(f.rates_projection);

    f.statements.assign(r7::vn_statements.begin(), r7::vn_statements.end());
    f.statements.insert(f.statements.end(), r7::synthetic_statements.begin(),
                        r7::synthetic_statements.end());

    // Projection: the full v24 projection plus every vN object, in canonical order.
    f.projection = f.rates_projection;
    std::size_t table = 0, index = 0;
    for (const auto sql : f.statements) {
        if (sql.starts_with("CREATE TABLE")) {
            const auto &t = r7::vn_tables.at(table++);
            f.projection.push_back({"table", t.name, t.name, sql});
            for (int k = 1; k <= t.autoindexes; ++k) {
                f.names.push_back("sqlite_autoindex_" + std::string(t.name) + "_" +
                                  std::to_string(k));
                f.projection.push_back({"index", f.names.back(), t.name, std::nullopt});
            }
        } else {
            const auto &i = r7::vn_indexes.at(index++);
            f.projection.push_back({"index", i.name, i.table, sql});
        }
    }
    canonical(f.projection);

    // L2: v24 after the highest shipped version (v23), then vN at v25 on it.
    const auto &compiled = std::get<CompiledV23>(compiled_v23());
    const auto first_head = static_cast<qint32>(compiled.manifest.steps.size());
    const std::array steps{
        fixture_step(first_head + 1, r7::rates_copy_id, f.rates_statements, f.rates_projection),
        fixture_step(first_head + 2, r7::vn_id, f.statements, f.projection)};
    QCryptographicHash prefix(QCryptographicHash::Sha256);
    for (const auto &hash : compiled.hashes)
        prefix.addData(hash);
    auto manifest = compiled.manifest;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto digest = migration_content_sha256(steps[i]);
        prefix.addData(digest);
        f.digest_hex[i] = digest.toHex().toStdString();
        f.prefix_hex[i] = prefix.result().toHex().toStdString();
        manifest.steps.append(steps[i]);
        manifest.supported_starting_versions.append(steps[i].version);
    }
    f.entries[0] = {steps[0].version,   r7::rates_copy_id, f.rates_statements,
                    f.rates_projection, f.digest_hex[0],   f.prefix_hex[0]};
    f.entries[1] = {steps[1].version, r7::vn_id,       f.statements,
                    f.projection,     f.digest_hex[1], f.prefix_hex[1]};
    f.catalog = {f.entries, {fixture_limits(manifest), fixture_allowance(manifest, first_head)}};
}

const SuccessorCatalog &fixture_successor_catalog() noexcept {
    static Rules007Fixture fixture;
    static const bool built = (fill_rules_007_fixture(fixture), true);
    static_cast<void>(built);
    return fixture.catalog;
}

} // namespace
} // namespace subathon::server::detail
