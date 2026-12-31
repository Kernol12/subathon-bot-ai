// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738: expected contents of a store after each version of the domain list, and the check of one
// authenticated head with its real rule host. The restore suites of api_009a use them on the
// shipped list (version 1) and on the domain list (versions 1 to 3). Expected values come from the
// frozen reference and the literals of domain.hpp, never from the linked list.
#include "../../support/sqlite_account_sessions_fixture.hpp"
#include "../frozen_v38_compare.hpp"
#include "../v38_entry.hpp"
#include "domain.hpp"
#include "program/writer_profile.hpp"
#include "sqlite_migration_inspection.hpp"

#include <QtTest/qtestcase.h>
#include <subathon/server/rule_chain_state.hpp>

namespace storage_035_domain {
using namespace subathon::server;
using qt_test_support::require;
namespace core = subathon::core;
namespace rules = subathon::server::rule_chain_state;

inline QString text(Sql value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

inline QStringList texts(std::span<const Sql> values) {
    QStringList out;
    for (const auto value : values)
        out << text(value);
    return out;
}

// The history rows of the first `head` versions.
inline SqlRows history(int head) {
    auto rows = frozen_v38::release_history();
    for (const auto &[version, id, digest] :
         {std::tuple{2, id_2, digest_2}, std::tuple{3, id_3, digest_3}})
        if (version <= head)
            rows.append({qlonglong(version), text(id),
                         QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size())))});
    return rows;
}

// sqlite_schema as (type, name, table, SQL or 0, SQL is NULL) in the catalog's order.
inline const QString columns = "SELECT type,name,tbl_name,coalesce(sql,0),sql IS NULL FROM ",
                     schema = columns + "sqlite_schema ORDER BY type,name",
                     schema_of = columns + "sqlite_schema WHERE tbl_name='%1' ORDER BY type,name";
inline SqlRow schema_row(const Object &o) {
    return {text(o.type), text(o.name), text(o.table_name),
            o.sql ? QVariant(text(*o.sql)) : QVariant(0), o.sql ? 0 : 1};
}
// The rows of one added table with its indexes and triggers.
inline SqlRows added(Sql table) {
    SqlRows rows;
    for (const std::span<const Object> step : {std::span<const Object>(objects_2), {objects_3}})
        for (const auto &o : step)
            if (o.table_name == table)
                rows.append(schema_row(o));
    return rows;
}
inline frozen_v38::Contents frozen() {
    return frozen_v38::read_reference(SUBATHON_FIXTURE_DIRECTORY "/frozen_v38.jsonl",
                                      text(scene_publications_v38::digest),
                                      text(scene_publications_v38::prefix));
}
inline SqlRows whole_schema(int head) {
    SqlRows rows;
    for (const auto &o : frozen().objects)
        rows.append({QString(o[0].bytes), QString(o[1].bytes), QString(o[2].bytes),
                     o[3].type == 'n' ? QVariant(0) : QVariant(QString(o[3].bytes)),
                     o[3].type == 'n' ? 1 : 0});
    for (const auto table : {a, b, c})
        if (head >= (table == a ? 2 : 3))
            rows += added(table);
    std::ranges::sort(rows, {}, [](const SqlRow &row) {
        return std::pair{row[0].toString().toUtf8(), row[1].toString().toUtf8()};
    });
    return rows;
}

// The list has exactly the versions 1 to `count`, each with the expected statements, projection and
// identity. Its step digest and its prefix are those of these literals.
inline void require_entries(const sd::SuccessorCatalog &list, int count) {
    require(list.catalog_format == 2 && list.entries.size() == std::size_t(count) && list.fresh,
            "Catalog format 2 with its versions and a fresh allowance");
    const auto rows = history(count);
    const std::array statements{frozen_v38::release_statements(frozen().objects), texts(sql_2),
                                texts(sql_3)};
    QCryptographicHash chain(QCryptographicHash::Sha256);
    for (int i = 0; i < count; ++i) {
        const auto &entry = list.entries[std::size_t(i)];
        const auto on = [i](const char *what) { return QString("Version %1: ").arg(i + 1) + what; };
        MigrationStep step{i + 1, text(entry.id), texts(entry.statements), {}};
        SqlRows objects;
        for (const auto &o : entry.projection) {
            objects.append(schema_row(o));
            step.expected_schema.append({text(o.type), text(o.name), text(o.table_name), {}});
            if (o.sql)
                step.expected_schema.last().sql = text(*o.sql);
        }
        const auto digest = rows[i][2].toByteArray();
        chain.addData(digest);
        require(entry.version == i + 1 && step.id == rows[i][1].toString() &&
                    text(entry.step_sha256_hex) == QString::fromLatin1(digest.toHex()),
                on("its identity"));
        require(step.sql == statements[std::size_t(i)], on("its ordered statements"));
        require(objects == whole_schema(i + 1), on("its full projection"));
        require(migration_content_sha256(step) == digest, on("the digest of its content"));
        require(text(entry.prefix_sha256_hex) == QString::fromLatin1(chain.result().toHex()),
                on("its prefix"));
    }
}

// Null ports: start() reads none of them (api_882/step_tests.cpp).
struct NoArrivals final : rules::ArrivalPort {
    std::vector<rules::Arrival> pending(const SqliteWorkSession &) override { return {}; }
    rules::Resolved resolve(const SqliteWorkSession &, core::ReceiptId) override { return {}; }
    std::optional<rules::RootCapture> in_force(const SqliteWorkSession &) override { return {}; }
};
struct NoActions final : rules::ActionOwner {
    core::RuleOwnerResult apply(const SqliteWorkSession &, const rules::ActionRequest &) override {
        return {};
    }
    std::vector<std::string> modifiers(const SqliteWorkSession &) override { return {}; }
    void dispatch(const std::string &) override {}
};
struct NoMilestones final : rules::MilestonePort {
    std::vector<rules::StagedGroup> stage(const SqliteWorkSession &,
                                          const rules::chain::EventBinding &) override {
        return {};
    }
    std::optional<rules::GroupState> state(const SqliteWorkSession &,
                                           const std::string &) override {
        return {};
    }
};

// The real writer opens the stopped store `db` of version `head`: it governs, it is one exact
// release, and the rule host starts only on the last version of the list.
inline void require_release(const QString &db, int head, bool last) {
    SqliteWriter writer;
    require(writer.open(db, program::production_profile.writer) == StorageError::none,
            QString("The writer opens version %1").arg(head));
    const auto on = [head](const char *what) { return QString("Version %1: ").arg(head) + what; };
    account_sessions_fixture::run(writer, [&](SqliteWorkContext context) {
        const auto session = context.begin();
        require(sd::CatalogWriterAccess::governing(session), on("the session governs"));
        require(session.execute({"SELECT version,migration_id,content_sha256 FROM "
                                 "subathon_migration_history ORDER BY version",
                                 {}}) == history(head),
                on("the exact history"));
        require(sd::CatalogWriterAccess::verified_release(session), on("the exact release"));
        session.commit();
        return QVariant(1);
    });
    NoArrivals arrivals;
    NoActions actions;
    NoMilestones milestones;
    rules::RuleChainHost host(writer, "I", {arrivals, actions, milestones});
    require(host.start() ==
                (last ? rules::ChainRefusal::none : rules::ChainRefusal::unsupported_version),
            on(last ? "the rule host starts" : "the rule host refuses an earlier version"));
}
} // namespace storage_035_domain
