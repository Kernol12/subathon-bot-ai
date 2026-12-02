// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-025 (#750) shared fixture: a disposable store installed by a product
// manifest, a side connection that writes corrupt cells with CHECKs ignored, and
// typed outcome capture. Expected outcomes come from the PR #940 contract tables.
#include "../support/sqlite_intake_fixture.hpp"
#include "../support/sqlite_typed_work_fixture.hpp"
#include "sqlite_guard_observation.hpp"
#include <QCryptographicHash>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <functional>
#include <memory>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <subathon/server/sqlite_application_holds.hpp>
#include <subathon/server/sqlite_application_plans.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

namespace storage_025 {
using namespace subathon::server;
using qt_test_support::require;
using Side = qt_test_support::sqlite_fixture::ReceiptFixture;

// The exception type and code a work body raised; empty when it returned.
struct Caught {
    QString type;
    int code{-1};
    bool operator==(const Caught &) const = default;
    QString text() const { return type.isEmpty() ? "none" : type + ":" + QString::number(code); }
};
inline Caught of(RetentionError e) { return {"RetentionFailure", int(e)}; }
inline Caught of(SqliteReceiptStorageReason e) { return {"SqliteReceiptStorageFailure", int(e)}; }
inline Caught of(SqliteBundleStorageReason e) { return {"SqliteBundleStorageFailure", int(e)}; }
inline Caught of(SqliteHoldStorageReason e) { return {"SqliteHoldStorageFailure", int(e)}; }
inline Caught of(WorkError e) { return {"SqliteWorkFailure", int(e)}; }
inline Caught of(SqlitePlanInputError e) { return {"SqlitePlanInputFailure", int(e)}; }

struct Outcome {
    Caught caught;
    SqliteWorkResult result;
};
// Runs one unit of work and records the typed exception it raised, if any.
inline Outcome attempt(SqliteWriter &writer, std::function<void(SqliteWorkContext)> body) {
    auto caught = std::make_shared<Caught>();
    const auto record = [caught](Caught c) { *caught = std::move(c); };
    auto result = qt_test_support::run_work(
        writer,
        [body = std::move(body), record](SqliteWorkContext work) -> QVariant {
            try {
                body(work);
                return 1;
            } catch (const RetentionFailure &e) {
                record(of(e.error()));
                throw;
            } catch (const SqliteReceiptStorageFailure &e) {
                record(of(e.reason()));
                throw;
            } catch (const SqliteBundleStorageFailure &e) {
                record(of(e.reason()));
                throw;
            } catch (const SqliteHoldStorageFailure &e) {
                record(of(e.reason()));
                throw;
            } catch (const SqliteWorkFailure &e) {
                record(of(e.error()));
                throw;
            } catch (const SqlitePlanInputFailure &e) {
                record(of(e.error()));
                throw;
            } catch (const std::exception &e) {
                record({QString::fromUtf8(e.what()), -1});
                throw;
            }
        },
        30000);
    return {*caught, std::move(result)};
}

// A disposable store at `path`, installed by one product manifest (setup only).
class Store {
  public:
    explicit Store(std::function<MigrationManifest()> manifest, const QString &name = "s.sqlite") {
        require(directory_.isValid(), "temporary directory");
        path = directory_.filePath(name);
        StorageLimits ample;
        ample.result_value_bytes = 1 << 28;
        ample.statements_per_batch = 4096;
        ample.statement_utf8_bytes = 1 << 20;
        ample.result_rows = 1 << 20;
        SqliteWriter writer;
        require(writer.open(path, ample) == StorageError::none, "open for install");
        MigrationRequest request;
        request.mode = MigrationMode::advance;
        request.manifest = manifest();
        auto result = std::make_shared<std::optional<MigrationResult>>();
        require(SqliteMigrationRunner::enqueue(
                    writer, std::move(request),
                    [result](auto r) {
                        *result = std::move(r);
                    }).error == StorageError::none,
                "install admitted");
        require(QTest::qWaitFor([result] { return result->has_value(); }, 30000), "install done");
        require((*result)->reason == MigrationReason::none,
                "install reason " + std::to_string(int((*result)->reason)));
        side = std::make_unique<Side>(path);
        require(side->open() && side->exec("PRAGMA ignore_check_constraints=ON"),
                "side connection with CHECKs ignored");
    }
    // Writes one stored cell exactly as given; the bound value keeps its storage class.
    void set(const QString &table, const QString &column, const QVariant &value,
             const QString &where = "1") {
        require(
            side->exec("UPDATE main." + table + " SET " + column + "=? WHERE " + where, {value}),
            "side update");
    }
    // Writes a TEXT cell holding exactly these octets, valid UTF-8 or not.
    void set_text(const QString &table, const QString &column, const QByteArray &octets,
                  const QString &where = "1") {
        require(side->exec("UPDATE main." + table + " SET " + column + "=CAST(? AS TEXT) WHERE " +
                               where,
                           {octets}),
                "side text update");
    }
    QString path;
    std::unique_ptr<Side> side;

  private:
    QTemporaryDir directory_;
};

inline QByteArray file_sha256(const QString &path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "read store file");
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256);
}
inline StorageLimits allowance(qsizetype result_value_bytes) {
    StorageLimits limits;
    limits.result_value_bytes = result_value_bytes;
    return limits;
}
// Observed guarded statements; the stub hook observes nothing (red today).
struct Observed {
    QList<detail::ObservedGuardedStatement> statements;
    Observed() {
        detail::GuardObservationAccess::observe(
            [this](const detail::ObservedGuardedStatement &s) { statements.append(s); });
    }
    ~Observed() { detail::GuardObservationAccess::observe({}); }
    // True when the SQL holds the C3 predicate `length(<column>)<=<N>` (or the `bytes`
    // spelling `octet_length(<column>)<=<N>`) whose whole token after `<=`, up to the
    // predicate delimiter (`)`, or THEN/END after whitespace), is exactly N in decimal.
    // So 40910, 4091e1, 4091.0, 0x0FFB and `4091 OR 1` never match 4091. The function
    // name starts at a name boundary, so `custom_length(<column>)` never matches (V1098-2).
    static bool literal(const QString &sql, const QString &column, qsizetype bound) {
        const QRegularExpression predicate(
            QString("(?<![A-Za-z0-9_$])(?:octet_)?length\\(%1\\)<=([^\\s),]*)"
                    "(?=\\)|\\s+(?:THEN|END)\\b)")
                .arg(QRegularExpression::escape(column)));
        for (auto it = predicate.globalMatch(sql); it.hasNext();)
            if (it.next().captured(1) == QString::number(bound))
                return true;
        return false;
    }
    // W5 (750.17, 750.38): the first observed statement whose real width is not its SQL's
    // UTF-8 size, exceeds its accounted (main-equivalent) width by more than the static guard
    // bound of 10,245 B, or exceeds 65,536 B; empty when every statement keeps the bounds.
    QString width_violation() const {
        for (const auto &s : statements)
            if (s.real_utf8_bytes != s.sql.toUtf8().size() ||
                s.real_utf8_bytes > s.accounted_utf8_bytes + 10245 || s.real_utf8_bytes > 65536)
                return QString("real %1, accounted %2: %3")
                    .arg(s.real_utf8_bytes)
                    .arg(s.accounted_utf8_bytes)
                    .arg(s.sql.left(160));
        return {};
    }
    // W5: one designated site, by main's whole FROM-to-end `tail` (which must end the SQL and
    // start at a token boundary, as clock_tests.cpp `at_end`) and, where statements share a
    // tail, by one of its entries: `column` with `kind` (a computed entry has no bound, C1).
    struct Site {
        QString tail, column;
        detail::GuardKind kind{detail::GuardKind::computed};
    };
    bool ran(const Site &site) const {
        for (const auto &s : statements) {
            const auto start = s.sql.size() - site.tail.size();
            if (!s.sql.endsWith(site.tail) || (start > 0 && !s.sql[start - 1].isSpace()))
                continue;
            if (site.column.isEmpty())
                return true;
            for (const auto &e : s.entries)
                if (e.column == site.column && e.kind == site.kind &&
                    (site.kind != detail::GuardKind::computed || !e.bound))
                    return true;
        }
        return false;
    }
    // An entry for this column with this kind and SQL literal, spelled as C3 does.
    bool has(const QString &column, detail::GuardKind kind, qsizetype bound) const {
        for (const auto &s : statements)
            for (const auto &e : s.entries)
                if (e.column == column && e.kind == kind && e.bound == bound &&
                    literal(s.sql, column, bound))
                    return true;
        return false;
    }
};

} // namespace storage_025
