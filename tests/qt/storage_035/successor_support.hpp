// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Shared STORAGE-035 (#943) support: the testing friend, owned variant lists, the L7
// shipped-list gate (E01 here, E37 in the fixture executable) and the §10 refusal oracle.
#include "../storage_003/protected_predecessor_fixture.hpp"
#include "owner_checks.hpp"
#include "sqlite_successor_catalog.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <algorithm>
#include <functional>
#include <memory>
#include <span>
#include <tuple>
#include <vector>

namespace subathon::server::detail::testing {
// Forwards to the private real admission (§2); tests reach it only through here.
class SuccessorAdvanceFixture final {
  public:
    static MigrationAdmission enqueue(SqliteWriter &writer, V23Cancellation cancel,
                                      SqliteMigrationRunner::Completion completion,
                                      std::function<void(SuccessorMeterReading)> reading = {},
                                      std::function<void()> after_commit = {}) {
        return SuccessorAdvanceAccess::enqueue(writer, std::move(cancel), std::move(completion),
                                               std::move(reading), std::move(after_commit));
    }
    // #1304 §8a: the fresh-store entry with the same testing hooks.
    static MigrationAdmission enqueue_fresh(SqliteWriter &writer, V23Cancellation cancel,
                                            SqliteMigrationRunner::Completion completion,
                                            std::function<void(SuccessorMeterReading)> reading = {},
                                            std::function<void()> after_commit = {}) {
        return SuccessorAdvanceAccess::enqueue_fresh(writer, std::move(cancel),
                                                     std::move(completion), std::move(reading),
                                                     std::move(after_commit));
    }
    static std::array<qsizetype, 5> recognition_charge(const SqliteWriter &writer) {
        return SuccessorAdvanceAccess::recognition_charge(writer);
    }
};
} // namespace subathon::server::detail::testing

namespace storage_035_fixture {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;
using namespace subathon::server;
using qt_test_support::require;
using Fixture = sd::testing::SuccessorAdvanceFixture;

// Runs one example row; an assertion or work failure fails only that row.
template <class Body> void row(Body body) {
    try {
        body();
    } catch (const std::exception &failure) {
        QFAIL(failure.what());
    }
}

inline QString stub_note(MigrationReason reason) {
    return reason == MigrationReason::feature_not_implemented ? " (tests-stage stub)" : "";
}

inline void expect_admission(MigrationAdmission actual, MigrationAdmission expected) {
    const bool stub = actual.error == StorageError::feature_not_implemented;
    require(actual.error == expected.error && actual.reason == expected.reason,
            QString::asprintf("Admission error/reason %d/%d, expected %d/%d%s", int(actual.error),
                              int(actual.reason), int(expected.error), int(expected.reason),
                              stub ? " (tests-stage stub: successor admission)" : ""));
}

inline const sd::SuccessorCatalog &production() { return sd::sqlite_successor_catalog(); }

// 943.7: the stub's sentinel entry; a real or fixture list never holds this ID.
inline void require_not_stub(const sd::SuccessorCatalog &list) {
    for (const auto &entry : list.entries)
        require(entry.id != "stub-not-implemented",
                "sqlite_successor_catalog() returned the tests-stage stub sentinel");
}

// Main file digest and WAL bytes of a store that may have an open writer.
inline std::pair<QByteArray, QByteArray> file_state(const QString &path) {
    const auto read = [](const QString &name) {
        QFile file(name);
        if (!file.exists())
            return QByteArray{};
        require(file.open(QIODevice::ReadOnly), "Open a disposable store file");
        return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256);
    };
    return {read(path), read(path + "-wal")};
}

// §10: an admission refusal runs no SQL and calls no completion. The count of completions goes back
// to the caller, who can look at it again after the shutdown of the writer.
template <class Admit>
std::shared_ptr<const int> refuse(const QString &path, MigrationAdmission expected, Admit admit) {
    const auto before = file_state(path);
    const auto calls = std::make_shared<int>(0);
    expect_admission(admit([calls](MigrationResult) { ++*calls; }), expected);
    QCoreApplication::processEvents();
    require(*calls == 0, "An admission refusal calls no completion");
    require(file_state(path) == before,
            "An admission refusal leaves the main file and WAL unchanged");
    return calls;
}

// Admits a successor advance through the testing friend and waits for delivery.
// `inside` runs inside the completion, while the fence lives (F2); its failure is rethrown
// after delivery, because a completion must not throw into the writer.
struct AdvanceHooks {
    sd::V23Cancellation cancel{};
    std::function<void(const MigrationResult &)> inside{};
    std::function<void()> after_commit{};
};
inline MigrationResult advance(SqliteWriter &writer,
                               std::function<void(sd::SuccessorMeterReading)> reading = {},
                               AdvanceHooks hooks = {}) {
    const auto result = std::make_shared<std::optional<MigrationResult>>();
    const auto failure = std::make_shared<std::exception_ptr>();
    const auto done = [result, failure, inside = std::move(hooks.inside)](MigrationResult value) {
        try {
            if (inside)
                inside(value);
        } catch (...) {
            *failure = std::current_exception();
        }
        *result = std::move(value);
    };
    expect_admission(Fixture::enqueue(writer, std::move(hooks.cancel), done, std::move(reading),
                                      std::move(hooks.after_commit)),
                     {});
    require(QTest::qWaitFor([result] { return result->has_value(); }, 10000),
            "The successor advance delivers its completion");
    if (*failure)
        std::rethrow_exception(*failure);
    return std::move(result->value());
}

// Runs one committed session on the writer; admission proves that no fence remains.
template <class Body> void in_session(SqliteWriter &writer, Body body) {
    s3::expect_commit(qt_test_support::run_work(
        writer,
        [&body](auto context) {
            const auto session = context.begin();
            body(session);
            session.commit();
            return QVariant(1);
        },
        10000));
}

// The writer's recognized head: 22 and 23 by their witnesses. L5 adds no witness for an entry
// head, so above 23 it is the authenticated history's last version (L6) on a writer that admits
// work and is governing: a DDL batch is refused before any SQL. A wrong internal head (A3) is
// covered by E13 and E14, so head() is not the only check of the writer's head. A governing store
// of catalog format 2 has the last version of its own list, from 1 (#738).
inline qint32 head(SqliteWriter &writer) {
    qint32 head = -1;
    in_session(writer, [&head](const auto &s) {
        head = sd::CatalogWriterAccess::verified_v23(s)   ? 23
               : sd::CatalogWriterAccess::verified_v22(s) ? 22
                                                          : 0;
        if (head == 0 && !s.execute({"SELECT 1 FROM main.sqlite_schema WHERE "
                                     "name='subathon_migration_history'",
                                     {}})
                              .isEmpty()) {
            const auto last =
                s.execute({"SELECT max(version) FROM main.subathon_migration_history", {}});
            const auto format = s.execute({"SELECT catalog_format FROM main.subathon_catalog", {}});
            if (last.front().front().toLongLong() > 23 ||
                (format.front().front().toLongLong() == 2 && sd::CatalogWriterAccess::governing(s)))
                head = static_cast<qint32>(last.front().front().toLongLong());
        }
    });
    if (head > 0 && head != 22 && head != 23)
        require(writer.enqueue({{"CREATE TABLE fixture_governing_probe(v INTEGER)", {}}},
                               [](auto) {}) == StorageError::invalid_batch,
                "An entry head is governing: the writer refuses DDL before any SQL");
    return head;
}

inline SqlRows history(SqliteWriter &writer) {
    SqlRows rows;
    in_session(writer, [&rows](const auto &s) { rows = s.execute({s3::select_history, {}}); });
    return rows;
}

inline QByteArray literal(std::string_view t) { return QByteArray(t.data(), qsizetype(t.size())); }
inline QString text(std::string_view t) { return QString::fromUtf8(t.data(), qsizetype(t.size())); }

// A sealed step or entry as a MigrationStep: statements and projection as stored.
inline MigrationStep to_step(const sd::V23StepData &data) {
    MigrationStep step{data.version, text(data.id), {}, {}};
    for (const auto statement : data.statements)
        step.sql.append(text(statement));
    for (const auto &o : data.projection)
        step.expected_schema.append({text(o.type), text(o.name), text(o.table_name),
                                     o.sql ? std::optional{text(*o.sql)} : std::nullopt});
    return step;
}

inline bool canonical_less(const sd::V23SchemaObject &a, const sd::V23SchemaObject &b) {
    const auto key = [](const sd::V23SchemaObject &o) {
        return std::tuple{o.type, o.name, o.table_name, std::string_view(o.sql ? "1" : "0"),
                          o.sql.value_or(std::string_view{})};
    };
    return key(a) < key(b);
}

// One entry of a variant list. Strings refer to literals; each projection is every earlier and this
// entry's objects (L1), in format 1 on top of the sealed v23 projection.
struct EntrySpec {
    int version;
    std::string_view id;
    std::vector<std::string_view> statements;
    std::vector<sd::V23SchemaObject> added;
    std::string_view digest, prefix;
};

class VariantList final {
  public:
    // `reorder`, when given, edits the last entry's built projection (943.8's swapped pair).
    // Format 2 (#738) starts from no objects and may carry a fresh seal.
    VariantList(std::vector<EntrySpec> specs, sd::SealedSuccessorLimits sealed,
                std::function<void(std::vector<sd::V23SchemaObject> &)> reorder = {},
                qint32 format = 1, std::optional<sd::SuccessorAllowance> fresh = {})
        : specs_(std::move(specs)) {
        std::vector<sd::V23SchemaObject> current;
        if (format == 1) {
            const auto base = sd::sqlite_v23_step_data().projection;
            current.assign(base.begin(), base.end());
        }
        projections_.reserve(specs_.size());
        for (const auto &spec : specs_) { // reserved: each entry's span stays valid
            current.insert(current.end(), spec.added.begin(), spec.added.end());
            std::ranges::sort(current, canonical_less);
            auto &projection = projections_.emplace_back(current);
            if (reorder && &spec == &specs_.back())
                reorder(projection);
            entries_.push_back(
                {spec.version, spec.id, spec.statements, projection, spec.digest, spec.prefix});
        }
        catalog = {entries_, sealed, fresh, format};
    }
    VariantList(const VariantList &) = delete;
    VariantList &operator=(const VariantList &) = delete;

    sd::SuccessorCatalog catalog;

  private:
    std::vector<EntrySpec> specs_;
    std::vector<std::vector<sd::V23SchemaObject>> projections_;
    std::vector<sd::SuccessorEntry> entries_;
};

// 943.6 pattern, passing on main: each entry hashes to its literal through the shipped payload.
inline void require_literal_digests(const sd::SuccessorCatalog &list) {
    for (const auto &entry : list.entries)
        require(migration_content_sha256(to_step(entry)).toHex() == literal(entry.step_sha256_hex),
                QString("Variant entry v%1 hashes to its literal digest").arg(entry.version));
}

inline bool same(const MigrationLimits &a, const MigrationLimits &b) {
    return a.versions == b.versions && a.id_bytes == b.id_bytes &&
           a.schema_objects == b.schema_objects && a.manifest_utf8_bytes == b.manifest_utf8_bytes;
}
inline bool same(const sd::SuccessorAllowance &a, const sd::SuccessorAllowance &b) {
    return a.statements == b.statements && a.statement_utf8_bytes == b.statement_utf8_bytes &&
           a.result_rows == b.result_rows && a.result_value_bytes == b.result_value_bytes;
}

// L7 shipped-list gate: the list compiles, every recomputed digest and prefix equals
// its literal, and every sealed value equals the computed value and the independently
// derived expectation. The caps are 943.1's.
// `cached`, when given, is checked in place of a direct compilation (E01's first-use result).
inline void shipped_list_gate(
    const sd::SuccessorCatalog &list, const sd::SealedSuccessorLimits &expected,
    const std::variant<sd::CompiledSuccessorCatalog, MigrationReason> *cached = nullptr) {
    const auto outcome = cached ? *cached : sd::compile_successor_catalog(list);
    if (const auto *reason = std::get_if<MigrationReason>(&outcome))
        require(false, QString("compile_successor_catalog refused the list, reason %1%2")
                           .arg(static_cast<int>(*reason))
                           .arg(stub_note(*reason)));
    const auto &compiled = std::get<sd::CompiledSuccessorCatalog>(outcome);
    const auto n = expected.migration.versions, base = qsizetype(list.catalog_format == 1 ? 23 : 0);
    const auto &steps = compiled.manifest.steps;
    require(steps.size() == n && compiled.hashes.size() == n &&
                static_cast<qsizetype>(list.entries.size()) == n - base &&
                compiled.manifest.supported_starting_versions.size() == n + 1,
            "The compiled manifest holds v1..vN");
    QCryptographicHash prefix(QCryptographicHash::Sha256);
    for (qsizetype i = 0; i < n; ++i) {
        const auto digest = migration_content_sha256(steps[i]);
        const auto *entry = i >= base ? &list.entries[static_cast<std::size_t>(i - base)] : nullptr;
        const QByteArray sealed = entry    ? literal(entry->step_sha256_hex)
                                  : i < 22 ? QByteArray(s3::step_digests[i])
                                           : QByteArray(s3::v23_digest);
        require(steps[i].version == i + 1 && digest == compiled.hashes[i] &&
                    digest.toHex() == sealed,
                QString("Step %1 recomputes to its sealed digest").arg(i + 1));
        prefix.addData(digest);
        if (entry)
            require(prefix.result().toHex() == literal(entry->prefix_sha256_hex),
                    QString("Entry %1 prefix equals its literal").arg(i + 1));
    }
    require(same(compiled.limits, list.sealed.migration) &&
                same(compiled.limits, expected.migration),
            "Computed MigrationLimits equal the sealed and the derived values");
    require(same(compiled.allowance, list.sealed.allowance) &&
                same(compiled.allowance, expected.allowance),
            "Computed allowance equals the sealed and the derived values");
    const auto &a = compiled.allowance;
    require(a.statements <= 256 && a.statement_utf8_bytes <= 65536 && a.result_rows <= 4096 &&
                a.result_value_bytes <= 4'194'304,
            "The allowance is within the 943.1 caps");
}

} // namespace storage_035_fixture
