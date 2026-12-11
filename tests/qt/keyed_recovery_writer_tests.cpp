// SPDX-License-Identifier: GPL-3.0-or-later
// #1252 tests stage: the separately admitted keyed recovery work allowance. Contract:
// server/src/keyed_recovery_writer_access.hpp and the C1 case table (c1-fix7-2d638978). One case
// per table row or variant, tagged with the table's name; A17, A23a, A24 and A26 run in the
// storage_035 executables (advisor 1252.14). Expected figures are the table's literals. The
// tests-stage stub refuses every keyed work, so every runtime case is red; Q1 is green by
// design (a compile-time access check). CK is a setup precondition, never red evidence.
// Table corrections 1-4 add the rows E19, N8, A18c and A30 (each in its own evidence file).
// Table correction 5 adds the row A31 (its own evidence file).
// Table correction 6 adds the rows A32, A33 and A34 (its own evidence file).
// Table correction 7 adds the rows A35 and A36 (its own evidence file).
#include "support/keyed_recovery_writer_fixture.hpp"
#include "support/sqlite_test_support.hpp"

#include "intake_recovery_writer_access.hpp"
#include "sqlite_v23_rebuild.hpp"

#include <QMap>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTemporaryDir>
#include <QUuid>
#include <algorithm>
#include <limits>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
#include <thread>
#include <tuple>
#include <vector>

using namespace keyed_recovery_fixture;
namespace sd = subathon::server::detail;
using Fixture = sd::testing::KeyedRecoveryWriterFixture;
using Inc = sd::RecoveryWorkIncrement;
using Left = sd::IntakeRecoveryRemaining;
using qt_test_support::require;
using subathon::server::testing::SqliteWriterWorkAccess;
using subathon::server::testing::WorkControlFault;

// Q1: only the friend fixture reaches the private enqueue. Each evaluation site has its own tag
// (R1252CR-3), and no friend evaluates the concept with q1_namespace_tag.
template <class A, class Tag>
concept can_enqueue = requires(Tag *site, SqliteWriter &w, Inc i, SqliteWriter::Work work,
                               SqliteWriter::WorkCompletion done) {
    A::enqueue(w, i, std::move(work), std::move(done));
};
struct q1_namespace_tag;
struct PublicLookalike {
    static StorageError enqueue(SqliteWriter &, Inc, SqliteWriter::Work,
                                SqliteWriter::WorkCompletion);
};
constexpr bool q1_a = !can_enqueue<sd::KeyedRecoveryWriterAccess, q1_namespace_tag>;
constexpr bool q1_b = can_enqueue<PublicLookalike, q1_namespace_tag>;
static_assert(q1_a, "Q1 (a): the private enqueue is inaccessible to a non-friend");
static_assert(q1_b, "Q1 (b): a public look-alike satisfies the concept");

namespace {
constexpr qsizetype M = std::numeric_limits<qsizetype>::max();
constexpr StorageLimits D{};
constexpr StorageLimits Ls{2, 4, 4096, 4096, 4, 4096};
constexpr Inc Is{3, 1000, 2, 1000}, It{1, 500, 1, 500};
// S_max: each open() limit plus its cap is exactly M (table S).
constexpr StorageLimits Smax{64,
                             9'223'372'036'854'775'611,
                             65536,
                             9'223'372'036'827'316'139,
                             9'223'372'036'854'775'709,
                             9'223'372'036'827'316'139};
constexpr StorageLimits CKLimits{64, 64, 65536, 4'194'304, 4096, 4'194'304};
constexpr auto counters_ddl = "CREATE TABLE counters(id INTEGER PRIMARY KEY, amount INTEGER)";
constexpr auto blobs_ddl = "CREATE TABLE blobs(id INTEGER PRIMARY KEY, data BLOB)";
constexpr auto ck_blob_ddl = "CREATE TABLE ck_blob(id INTEGER PRIMARY KEY, data BLOB)";
constexpr auto evidence_ddl =
    "CREATE TABLE evidence_shape(revision INTEGER, ordinal INTEGER PRIMARY KEY, kind INTEGER, "
    "installation_ref BLOB, timer_ref BLOB, lineage_ref BLOB, base_token BLOB, "
    "configuration_ref BLOB, ledger_revision INTEGER, operation_scope BLOB, operation_ref BLOB, "
    "episode_ref BLOB, schedule_id BLOB, nominal_ms INTEGER, fold_run INTEGER, "
    "member_count INTEGER, link_revision INTEGER, link_ordinal INTEGER, page_no INTEGER, "
    "format_version INTEGER, document BLOB)";

template <class Case> void run_case(Case body) {
    try {
        body();
    } catch (const std::exception &failure) {
        QFAIL(failure.what());
    }
}

// Whole-value comparison of a scalar, an enum, StorageLimits or the remaining counters.
template <class T> auto fields(const T &v) {
    if constexpr (std::is_same_v<T, StorageLimits>)
        return std::tuple{v.pending_batches,   v.statements_per_batch, v.statement_utf8_bytes,
                          v.bound_value_bytes, v.result_rows,          v.result_value_bytes};
    else if constexpr (std::is_same_v<T, Left>)
        return std::tuple{v.statements, v.bound_bytes, v.result_rows, v.result_bytes};
    else if constexpr (std::is_same_v<T, std::optional<WorkError>>)
        return std::tuple{v ? static_cast<qlonglong>(*v) : -1LL};
    else
        return std::tuple{static_cast<qlonglong>(v)};
}
template <class T> void expect(const T &actual, const T &expected, const QString &what) {
    const auto show = [](const T &v) {
        QStringList parts;
        std::apply([&](const auto &...f) { (parts.append(QString::number(qlonglong(f))), ...); },
                   fields(v));
        return "{" + parts.join(", ") + "}";
    };
    require(fields(actual) == fields(expected),
            what + ": " + show(actual) + ", expected " + show(expected));
}
void admitted(StorageError actual, StorageError expected, const QString &what) {
    expect(actual, expected, what + admission_note(actual));
}

// Integer cells: integral metatype and value; null cells: isNull(); blobs: QByteArray, whole.
bool same_cell(const QVariant &a, const QVariant &e) {
    if (e.isNull() || a.isNull())
        return e.isNull() && a.isNull();
    if (e.metaType() == QMetaType::fromType<QByteArray>())
        return a.metaType() == e.metaType() && a.toByteArray() == e.toByteArray();
    const int id = a.metaType().id();
    return (id == QMetaType::LongLong || id == QMetaType::Int || id == QMetaType::ULongLong ||
            id == QMetaType::UInt) &&
           a.toLongLong() == e.toLongLong();
}
void expect_rows(const SqlRows &a, const SqlRows &e, const QString &what) {
    expect(a.size(), e.size(), what + ": rows");
    for (qsizetype i = 0; i < e.size(); ++i) {
        expect(a[i].size(), e[i].size(), what + QString(": cells of row %1").arg(i + 1));
        for (qsizetype j = 0; j < e[i].size(); ++j)
            require(same_cell(a[i][j], e[i][j]), what + QString(": row %1 cell %2 is %3")
                                                            .arg(i + 1)
                                                            .arg(j + 1)
                                                            .arg(a[i][j].typeName()));
    }
}

// The independent committed witness, on its own connection.
class Observer final {
  public:
    explicit Observer(const QString &path) : name_(QUuid::createUuid().toString()) {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name_);
        db.setDatabaseName(path);
        require(db.open(), "Open the observer connection");
    }
    ~Observer() {
        QSqlDatabase::database(name_, false).close();
        QSqlDatabase::removeDatabase(name_);
    }
    SqlRows rows(const QString &sql) {
        QSqlQuery query(QSqlDatabase::database(name_, false));
        require(query.exec(sql), "Observer SQL: " + sql);
        SqlRows out;
        while (query.next()) {
            out.append(SqlRow{});
            for (int i = 0; i < query.record().count(); ++i)
                out.back().append(query.value(i));
        }
        return out;
    }

  private:
    QString name_;
};

// One case's store: a fresh directory with work.sqlite; the observer creates the tables first.
struct Store {
    QTemporaryDir dir;
    QString path{dir.filePath("work.sqlite")};
    Observer observer{path};
    SqliteWriter writer;
    explicit Store(const QStringList &ddl = {counters_ddl}) {
        for (const auto &sql : ddl)
            (void)observer.rows(sql);
    }
    void open(const StorageLimits &limits) {
        admitted(writer.open(path, limits), StorageError::none, "Setup: open()");
    }
    SqlRows table(const QString &name) {
        return observer.rows("SELECT * FROM " + name + " ORDER BY rowid");
    }
};

// The table's statements (section "Body rule").
SqlStatement W(qint64 k) {
    return {QString("INSERT INTO counters(id, amount) VALUES (%1, %2)").arg(k).arg(10 * k), {}};
}
const SqlStatement Z{"SELECT 1 WHERE 0", {}};
SqlStatement B(qsizetype n) { return {"SELECT 1 WHERE 0 AND ? IS NOT NULL", {QByteArray(n, 'x')}}; }
SqlStatement R(qsizetype n) { return {QString("SELECT zeroblob(%1)").arg(n), {}}; }
SqlStatement K(qsizetype k) {
    return {QString("WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM c WHERE x < "
                    "%1) SELECT x FROM c")
                .arg(k),
            {}};
}
SqlStatement P(qsizetype w) { return {"SELECT 1 WHERE 0" + QString(w - 16, ' '), {}}; }
QList<SqlStatement> with_z(QList<SqlStatement> head, qsizetype z) {
    return head + QList<SqlStatement>(z, Z);
}
SqlRow counter(qint64 k) { return {k, 10 * k}; } // the committed row of W(k)
// Expected result sets (V1252T-3): K(k) returns 1..k; R(n) and a zeroblob(n) readback return one
// n-byte zero blob per row; a projection of n nulls returns one row of n null cells.
SqlRows ints(qint64 k) {
    SqlRows out;
    for (qint64 x = 1; x <= k; ++x)
        out.append(SqlRow{x});
    return out;
}
SqlRows zeros(qsizetype n, qsizetype rows = 1) {
    return SqlRows(rows, SqlRow{QByteArray(n, '\0')});
}
SqlRows nulls(qsizetype n) { return {SqlRow(n)}; }
using Sets = QList<std::pair<int, SqlRows>>; // (step, the complete result set of that step)
// E13: the bound speculative write; E14d/e and CK12: one INSERT of n tuples, then the scan.
const SqlStatement bound_put{"INSERT INTO counters(id, amount) VALUES (?, ?)",
                             {qint64(1), qint64(10)}};
SqlStatement tuples(int n) {
    QStringList values;
    for (int k = 1; k <= n; ++k)
        values.append(QString("(%1, %2)").arg(k).arg(10 * k));
    return {"INSERT INTO counters(id, amount) VALUES " + values.join(", "), {}};
}
const SqlStatement scan{"SELECT amount FROM counters", {}};
// E14 and CK10: stored blobs and their readbacks.
SqlStatement blob_put(const QString &table, int id, int n) {
    return {QString("INSERT INTO %1(id, data) VALUES (%2, zeroblob(%3))").arg(table).arg(id).arg(n),
            {}};
}
SqlStatement blob_get(const QString &table, int id) {
    return {QString("SELECT data FROM %1 WHERE id = %2").arg(table).arg(id), {}};
}
// E15-E17 and CK4/CK5: n placeholders bound to null QVariants, or n NULL literals.
SqlStatement placeholders(int n) {
    return {"SELECT " + QStringList(n, "?").join(","), QList<QVariant>(n, QVariant())};
}
SqlStatement null_literals(int n) { return {"SELECT " + QStringList(n, "NULL").join(","), {}}; }

// C10's envelope (fixture "C10"): row k in column order, page rows k <= 97, episode k = 98.
SqlRow envelope_row(qint64 k) {
    const QByteArray ref(4096, 'r');
    const QVariant null, one(qint64(1));
    const bool episode = k == 98;
    return {one,
            k,
            qint64(episode ? 1 : 7),
            ref,
            ref,
            ref,
            ref,
            ref,
            qint64(0),
            null,
            null,
            episode ? QVariant(ref) : null,
            null,
            null,
            null,
            null,
            episode ? null : one,
            episode ? null : QVariant(k - 1),
            episode ? null : QVariant(k),
            one,
            QByteArray(k == 97 ? 4100 : 262144, 'd')};
}
SqlStatement insert(qint64 k) {
    return {"INSERT INTO evidence_shape VALUES (" + QStringList(21, "?").join(",") + ")",
            envelope_row(k)};
}
SqlStatement readback(qint64 k) {
    return {QString("SELECT * FROM evidence_shape WHERE ordinal = %1").arg(k), {}};
}
const SqlStatement d_rows{"WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM c WHERE "
                          "x < 1024) SELECT zeroblob(1016) FROM c",
                          {}};

// One work's observations: calls, the throwing step, outcome, readers and named marks.
struct Run {
    int body{0}, done{0}, step{0};
    std::optional<WorkError> thrown;
    QString failure; // a test assertion that failed inside the body
    SqliteWorkResult result;
    std::optional<StorageLimits> limits;
    std::optional<Left> left;
    QList<Left> marks;
    QMap<int, SqlRows> sets; // each successful execute's returned rows, by step (V1252T-3)
    QList<int> preflights;   // the steps that were preflight_result() calls
};
using RunPtr = std::shared_ptr<Run>;
using Body = std::function<void(const SqliteWorkSession &, Run &)>;
RunPtr fresh() { return std::make_shared<Run>(); }

SqlRows exec(const SqliteWorkSession &s, Run &r, const SqlStatement &statement) {
    ++r.step;
    auto rows = s.execute(statement);
    r.sets.insert(r.step, rows); // kept, so seq() bodies and C10/C11 can assert them
    return rows;
}
void preflight(const SqliteWorkSession &s, Run &r, qsizetype rows, qsizetype bytes) {
    ++r.step;
    r.preflights.append(r.step);
    s.preflight_result(rows, bytes);
}
Left remaining(const SqliteWorkSession &s) { return sd::IntakeRecoveryWriterAccess::remaining(s); }
void mark(const SqliteWorkSession &s, Run &r) { r.marks.append(remaining(s)); }
Body seq(QList<SqlStatement> list) {
    return [list](const SqliteWorkSession &s, Run &r) {
        for (const auto &statement : list)
            (void)exec(s, r, statement);
    };
}
// FIFO (writer-transactions-v1 l.68, V1252T-1): the later admitted work's body first checks that
// the earlier admitted work's completion has run, then runs `body`.
Body after(RunPtr first, Body body) {
    return [first, body](const SqliteWorkSession &s, Run &r) {
        require(first->done == 1, "FIFO: the earlier admitted work completed before this body");
        body(s, r);
    };
}

// The shared work: begin(), the readers, the body, commit(), QVariant(1).
SqliteWriter::Work work(RunPtr r, Body body) {
    return [r, body](SqliteWorkContext context) {
        ++r->body;
        const auto session = context.begin();
        r->limits = sd::IntakeRecoveryWriterAccess::limits(session);
        r->left = remaining(session);
        try {
            body(session, *r);
        } catch (const SqliteWorkFailure &failure) {
            r->thrown = failure.error();
            throw;
        } catch (const std::exception &failure) {
            r->failure = failure.what();
            throw;
        }
        session.commit();
        return QVariant(1);
    };
}
SqliteWriter::WorkCompletion done(RunPtr r) {
    return [r](SqliteWorkResult result) {
        ++r->done;
        r->result = std::move(result);
    };
}
StorageError recover(SqliteWriter &w, Inc i, const RunPtr &r, Body body) {
    return Fixture::enqueue(w, i, work(r, std::move(body)), done(r));
}
StorageError ordinary(SqliteWriter &w, const RunPtr &r, Body body) {
    return w.enqueue_work(work(r, std::move(body)), done(r));
}
void wait(const QList<RunPtr> &runs) {
    require(QTest::qWaitFor(
                [&runs] { return std::ranges::all_of(runs, [](auto &r) { return r->done > 0; }); },
                120000),
            "Every admitted work completes");
}

// KW (no error): {committed, none}, value 1. OW: the step-th step threw `error`, {rolled_back,
// error}, no value. A queued work's completion ran once; an idle work has none.
void outcome(const Run &r, const QString &who, std::optional<WorkError> error = {}, int step = 0,
             bool queued = true) {
    const auto w = who + (r.failure.isEmpty() ? QString() : " [body: " + r.failure + "]");
    expect(r.body, 1, w + ": body calls");
    expect(r.done, queued ? 1 : 0, w + ": completion calls");
    expect(r.thrown, error, w + ": error thrown by a statement");
    if (error)
        expect(r.step, step, w + ": the step that threw");
    expect(r.result.transaction,
           error ? TransactionOutcome::rolled_back : TransactionOutcome::committed,
           w + ": transaction outcome");
    expect(r.result.error, error.value_or(WorkError::none), w + ": work error");
    expect(r.result.value.has_value(), !error, w + ": value present");
    if (!error)
        expect(r.result.value->toInt(), 1, w + ": value");
    if (!error) // the whole value: metatype int, not only toInt() (V1252T-2)
        require(r.result.value->metaType() == QMetaType::fromType<int>(),
                w + ": value metatype is " + r.result.value->typeName() + ", expected int");
}
// V1252T2-1: each successful execute, except the steps in `rows` (sets checked with their rows),
// returned a recorded, empty result set: W, Z, B, P and the INSERTs return no row (body rule).
// The successful steps run up to the last one, less a throwing step and preflight steps.
void empty_sets(const Run &r, const QString &who, const QList<int> &rows = {}) {
    for (int step = 1; step <= r.step - (r.thrown ? 1 : 0); ++step) {
        if (rows.contains(step) || r.preflights.contains(step))
            continue;
        require(r.sets.contains(step), who + QString(": step %1 recorded no result set").arg(step));
        expect_rows(r.sets.value(step), {}, who + QString(": result set of step %1").arg(step));
    }
}

// CK (table "CK"): each check's statements, returned rows, charge delta and scratch writes.
struct Check {
    QString shape;
    QList<SqlStatement> statements;
    QList<SqlRows> returned;
    Left charge;
    QList<std::pair<QString, qint64>> writes;
};
const Check &check(int n) {
    static const std::vector<Check> checks = [] {
        const auto one = [](const QVariant &v, int rows = 1) { return SqlRows(rows, SqlRow{v}); };
        SqlRows counting, amounts;
        for (qint64 x = 1; x <= 1123; ++x)
            counting.append(SqlRow{x});
        for (qint64 x = 1; x <= 7; ++x)
            amounts.append(SqlRow{10 * x});
        return std::vector<Check>{
            {"B(1,048,569)", {B(1048569)}, {{}}, {1, 1'048'577, 0, 0}, {}},
            {"R(1,048,568)",
             {R(1048568)},
             {one(QByteArray(1048568, '\0'))},
             {1, 0, 1, 1'048'576},
             {}},
            {"P(65,536)", {P(65536)}, {{}}, {1, 0, 0, 0}, {}},
            {"637 null placeholders", {placeholders(637)}, {{SqlRow(637)}}, {1, 5096, 1, 5096}, {}},
            {"638 NULL literals", {null_literals(638)}, {{SqlRow(638)}}, {1, 0, 1, 5104}, {}},
            {"K(1,123)", {K(1123)}, {counting}, {1, 0, 1123, 8984}, {}},
            {"C10 D-part recursion",
             {d_rows},
             {one(QByteArray(1016, '\0'), 1024)},
             {1, 0, 1024, 1'048'576},
             {}},
            {"C10 page row k = 1 and readback",
             {insert(1), readback(1)},
             {{}, {envelope_row(1)}},
             {2, 282'792, 1, 282'792},
             {{"evidence_shape", 1}}},
            {"C10 episode row k = 98 and readback",
             {insert(98), readback(98)},
             {{}, {envelope_row(98)}},
             {2, 286'888, 1, 286'888},
             {{"evidence_shape", 98}}},
            {"E14b stored-BLOB readbacks on ck_blob",
             {blob_put("ck_blob", 1, 2540), blob_put("ck_blob", 2, 2541), blob_get("ck_blob", 1),
              blob_get("ck_blob", 2)},
             {{}, {}, one(QByteArray(2540, '\0')), one(QByteArray(2541, '\0'))},
             {4, 0, 2, 5097},
             {{"ck_blob", 1}, {"ck_blob", 2}}},
            {"E13 bound INSERT", {bound_put}, {{}}, {1, 16, 0, 0}, {{"counters", 1}}},
            {"E14e 7-tuple INSERT and scan",
             {tuples(7), scan},
             {{}, amounts},
             {2, 0, 7, 56},
             {{"counters", 1},
              {"counters", 2},
              {"counters", 3},
              {"counters", 4},
              {"counters", 5},
              {"counters", 6},
              {"counters", 7}}},
            {"P(4,096)", {P(4096)}, {{}}, {1, 0, 0, 0}, {}}};
    }();
    return checks[static_cast<std::size_t>(n - 1)];
}

// Runs the listed checks, in CK order, as one ordinary work on CK's own store. Any failure is
// a setup failure of the dependent row (carry 4), never a skip and never red evidence.
void capability(const QList<int> &checks) {
    if (checks.isEmpty())
        return;
    try {
        Store ck({ck_blob_ddl, evidence_ddl, counters_ddl});
        ck.open(CKLimits);
        const auto r = fresh();
        admitted(ordinary(ck.writer, r,
                          [checks](const SqliteWorkSession &s, Run &run) {
                              for (const int n : checks) {
                                  const auto &c = check(n);
                                  const auto name = QString("CK%1 (%2)").arg(n).arg(c.shape);
                                  const auto before = remaining(s);
                                  for (qsizetype i = 0; i < c.statements.size(); ++i)
                                      expect_rows(exec(s, run, c.statements[i]), c.returned[i],
                                                  name + QString(" statement %1").arg(i + 1));
                                  const auto after = remaining(s);
                                  expect(Left{before.statements - after.statements,
                                              before.bound_bytes - after.bound_bytes,
                                              before.result_rows - after.result_rows,
                                              before.result_bytes - after.result_bytes},
                                         c.charge, name + " charge");
                              }
                          }),
                 StorageError::none, "CK admission");
        wait({r});
        outcome(*r, "CK work");
        for (const QString table : {"evidence_shape", "ck_blob", "counters"}) {
            SqlRows keys;
            for (const int n : checks)
                for (const auto &[t, key] : check(n).writes)
                    if (t == table)
                        keys.append(SqlRow{key});
            expect_rows(ck.observer.rows("SELECT rowid FROM " + table + " ORDER BY rowid"), keys,
                        "CK scratch keys in " + table);
        }
    } catch (const std::exception &failure) {
        throw std::runtime_error(
            std::string("Setup failure: driver capability check (not red evidence): ") +
            failure.what());
    }
}

// Sections of the meter rows: open() limits, I, and the readers right after begin().
struct Section {
    StorageLimits limits;
    Inc inc;
    StorageLimits readers;
    Left left;
};
constexpr Section sec_c{D,
                        caps,
                        {64, 260, 65536, 28'508'244, 1122, 28'508'244},
                        {260, 28'508'244, 1122, 28'508'244}}; // A1 and C: D with I = caps
constexpr Section sec_a10{Ls, {0, 0, 0, 0}, Ls, {4, 4096, 4, 4096}};
constexpr Section sec_e{Ls, Is, {2, 7, 4096, 5096, 6, 5096}, {7, 5096, 6, 5096}};
constexpr Section sec_s{Smax, caps, {64, M, 65536, M, M, M}, {M, M, M, M}};
// E19 (table correction 1): bound 1,000 != result 500, so each increment reaches its own counter.
constexpr Section sec_e19{Ls, {1, 1000, 2, 500}, {2, 5, 4096, 5096, 6, 4596}, {5, 5096, 6, 4596}};
// A30 (table correction 4): zero fields beside a positive one are admitted, each on its own.
constexpr Section sec_a30{Ls, {1, 0, 0, 0}, {2, 5, 4096, 4096, 4, 4096}, {5, 4096, 4, 4096}};
// A31 (table correction 5): statements 0 beside positive bound, rows and result is admitted.
constexpr Section sec_a31{Ls, {0, 1000, 2, 500}, {2, 4, 4096, 5096, 6, 4596}, {4, 5096, 6, 4596}};
// A32 (table correction 6): rows 0 and result 0 beside a positive bound are admitted.
constexpr Section sec_a32{Ls, {1, 1000, 0, 0}, {2, 5, 4096, 5096, 4, 4096}, {5, 5096, 4, 4096}};
// A33 (table correction 6): bound 0 and result 0 beside positive rows are admitted.
constexpr Section sec_a33{Ls, {1, 0, 2, 0}, {2, 5, 4096, 4096, 6, 4096}, {5, 4096, 6, 4096}};
// A34 (table correction 6): bound 0 and rows 0 beside a positive result are admitted.
constexpr Section sec_a34{Ls, {1, 0, 0, 500}, {2, 5, 4096, 4096, 4, 4596}, {5, 4096, 4, 4596}};

// A meter row: one keyed recovery work; KW when `error` is empty, otherwise OW at `step`.
struct Meter {
    const char *tag;
    Section section;
    QList<int> ck;
    Body body;
    std::optional<WorkError> error;
    int step;
    QString table;
    SqlRows rows; // the observer's complete committed rows of `table`
    Sets sets{};  // the named result sets of successful steps (V1252T-3)
};
const std::vector<Meter> &meter_cases() {
    static const std::vector<Meter> cases = [] {
        const auto rl = WorkError::resource_limit, xl = WorkError::result_limit;
        const std::optional<WorkError> kw;
        const SqlRows one{counter(1)}, none;
        const QString c = "counters", b = "blobs";
        const auto e14 = [](int second) {
            return QList<SqlStatement>{blob_put("blobs", 1, 2540), blob_put("blobs", 2, second),
                                       blob_get("blobs", 1), blob_get("blobs", 2)};
        };
        const auto pre = [](qsizetype rows, qsizetype bytes) -> Body {
            return [rows, bytes](const SqliteWorkSession &s, Run &r) {
                (void)exec(s, r, W(1));
                preflight(s, r, rows, bytes);
            };
        };
        const auto blobs = [](int n, int size) {
            return SqlRows(n, SqlRow{QByteArray(size, '\0')});
        };
        auto two_blobs = blobs(2, 2540);
        two_blobs[0].prepend(qint64(1));
        two_blobs[1].prepend(qint64(2));
        SqlRows six;
        for (qint64 k = 1; k <= 6; ++k)
            six.append(counter(k));
        const auto amounts = [](qint64 n) { // E14d: the scan's amounts 10..10n, as CK12
            SqlRows out;
            for (qint64 k = 1; k <= n; ++k)
                out.append(SqlRow{10 * k});
            return out;
        };
        const QList<SqlStatement> big_b(27, B(1048568)), big_r(27, R(1048568));
        Sets big_sets; // C7/C8: the 27 R(1,048,568) at steps 2-28
        for (int step = 2; step <= 28; ++step)
            big_sets.append({step, zeros(1048568)});
        const auto twice = [](const SqlRows &rows) { return Sets{{2, rows}, {3, rows}}; };
        const Sets readbacks{{3, zeros(2540)}, {4, zeros(2540)}}; // E14a/c: both readbacks
        return std::vector<Meter>{
            {"A1", sec_c, {}, seq({W(1)}), kw, 0, c, one},
            {"A10a", sec_a10, {}, seq(with_z({W(1)}, 3)), kw, 0, c, one},
            {"A10b", sec_a10, {}, seq(with_z({W(1)}, 4)), rl, 5, c, none},
            {"E1", sec_e, {}, seq(with_z({W(1)}, 6)), kw, 0, c, one},
            {"E2", sec_e, {}, seq(with_z({W(1)}, 7)), rl, 8, c, none},
            {"E3", sec_e, {1}, seq({W(1), B(2540), B(2540)}), kw, 0, c, one},
            {"E4", sec_e, {1}, seq({W(1), B(2540), B(2541)}), rl, 3, c, none},
            {"E5", sec_e, {6}, seq({W(1), K(3), K(3)}), kw, 0, c, one, twice(ints(3))},
            {"E6", sec_e, {6}, seq({W(1), K(3), K(4)}), xl, 3, c, none, {{2, ints(3)}}},
            {"E7", sec_e, {2}, seq({W(1), R(2540), R(2540)}), kw, 0, c, one, twice(zeros(2540))},
            {"E8", sec_e, {2}, seq({W(1), R(2540), R(2541)}), xl, 3, c, none, {{2, zeros(2540)}}},
            {"E9", sec_e, {13}, seq({W(1), P(4096)}), kw, 0, c, one},
            {"E10", sec_e, {}, seq({W(1), P(4097)}), rl, 2, c, none},
            {"E11", sec_e, {}, pre(6, 5096), kw, 0, c, one},
            {"E12a", sec_e, {}, pre(7, 0), xl, 2, c, none},
            {"E12b", sec_e, {}, pre(0, 5097), xl, 2, c, none},
            {"E13a", sec_e, {1, 11}, seq({bound_put, B(5072)}), kw, 0, c, one},
            {"E13b", sec_e, {11}, seq({bound_put, B(5073)}), rl, 2, c, none},
            {"E14a", sec_e, {10}, seq(with_z(e14(2540), 3)), kw, 0, b, two_blobs, readbacks},
            {"E14b", sec_e, {10}, seq(e14(2541)), xl, 4, b, none, {{3, zeros(2540)}}},
            {"E14c",
             sec_e,
             {10},
             seq(with_z(e14(2540), 3) + QList{blob_get("blobs", 1)}),
             rl,
             8,
             b,
             none,
             readbacks},
            {"E14d", sec_e, {12}, seq({tuples(6), scan}), kw, 0, c, six, {{2, amounts(6)}}},
            {"E14e", sec_e, {12}, seq({tuples(7), scan}), xl, 2, c, none},
            {"E15", sec_e, {4}, seq({W(1), placeholders(637)}), kw, 0, c, one, {{2, nulls(637)}}},
            {"E16", sec_e, {}, seq({W(1), placeholders(638)}), rl, 2, c, none},
            {"E17a", sec_e, {5}, seq({W(1), null_literals(637)}), kw, 0, c, one, {{2, nulls(637)}}},
            {"E17b", sec_e, {5}, seq({W(1), null_literals(638)}), xl, 2, c, none},
            {"E19", sec_e19, {}, seq({W(1)}), kw, 0, c, one},
            {"A30", sec_a30, {}, seq({W(1)}), kw, 0, c, one},
            {"A31", sec_a31, {}, seq({W(1)}), kw, 0, c, one},
            {"A32", sec_a32, {}, seq({W(1)}), kw, 0, c, one},
            {"A33", sec_a33, {}, seq({W(1)}), kw, 0, c, one},
            {"A34", sec_a34, {}, seq({W(1)}), kw, 0, c, one},
            {"C1", sec_c, {}, seq(with_z({W(1)}, 259)), kw, 0, c, one},
            {"C2", sec_c, {}, seq(with_z({W(1)}, 260)), rl, 261, c, none},
            {"C3", sec_c, {1}, seq(QList{W(1)} + big_b + QList{B(196684)}), kw, 0, c, one},
            {"C4", sec_c, {1}, seq(QList{W(1)} + big_b + QList{B(196685)}), rl, 29, c, none},
            {"C5", sec_c, {6}, seq({W(1), K(1122)}), kw, 0, c, one, {{2, ints(1122)}}},
            {"C6", sec_c, {6}, seq({W(1), K(1123)}), xl, 2, c, none},
            {"C7",
             sec_c,
             {2},
             seq(QList{W(1)} + big_r + QList{R(196684)}),
             kw,
             0,
             c,
             one,
             big_sets + Sets{{29, zeros(196684)}}},
            {"C8",
             sec_c,
             {2},
             seq(QList{W(1)} + big_r + QList{R(196685)}),
             xl,
             29,
             c,
             none,
             big_sets},
            {"C9a", sec_c, {3}, seq({W(1), P(65536)}), kw, 0, c, one},
            {"C9b", sec_c, {}, seq({W(1), P(65537)}), rl, 2, c, none},
            {"S1", sec_s, {}, seq({W(1)}), kw, 0, c, one}};
    }();
    return cases;
}

// Refusal rows (A, S2-S6): the state before the probe, the probe and its expected refusal.
enum class Setup {
    open,
    never_opened,
    shutdown,            // shutdown(c) in the probe's owner turn (A13a)
    stopped,             // the shutdown completion ran before the probe (A13b)
    reserved,            // a live v23 reservation and A14's negative control
    reserved_shutdown,   // A23b
    full,                // A18a-1: ordinary W(1), then recovery W(2) with I_s, in one turn
    full_recovery_first, // A18a-2
    full_shutdown        // A27
};
enum class Probe { body, no_work, no_completion };
struct Refusal {
    const char *tag;
    Setup setup;
    StorageLimits limits;
    Inc inc;
    Probe probe;
    bool foreign;
    StorageError expected;
};
const std::vector<Refusal> &refusal_cases() {
    using S = Setup;
    using P = Probe;
    constexpr auto inv = StorageError::invalid_work, wt = StorageError::wrong_thread,
                   sh = StorageError::shutting_down, no = StorageError::not_open,
                   bu = StorageError::busy, qf = StorageError::queue_full;
    constexpr Inc i197{197, 27'459'668, 98, 27'459'668};
    constexpr qsizetype st = 9'223'372'036'854'775'611, by = 9'223'372'036'827'316'139,
                        rw = 9'223'372'036'854'775'709;
    static const std::vector<Refusal> cases{
        {"A2", S::open, D, i197, P::body, false, inv},
        {"A3", S::open, D, {196, 27'459'669, 98, 27'459'668}, P::body, false, inv},
        {"A4", S::open, D, {196, 27'459'668, 99, 27'459'668}, P::body, false, inv},
        {"A5", S::open, D, {196, 27'459'668, 98, 27'459'669}, P::body, false, inv},
        {"A6", S::open, D, {-1, 0, 0, 0}, P::body, false, inv},
        {"A7", S::open, D, {0, -1, 0, 0}, P::body, false, inv},
        {"A8", S::open, D, {0, 0, -1, 0}, P::body, false, inv},
        {"A9", S::open, D, {0, 0, 0, -1}, P::body, false, inv},
        {"A11", S::open, D, caps, P::body, true, wt},
        {"A12", S::never_opened, D, caps, P::body, false, no},
        {"A13a", S::shutdown, D, caps, P::body, false, sh},
        {"A13b", S::stopped, D, caps, P::body, false, sh},
        {"A14", S::reserved, D, caps, P::body, false, bu},
        {"A15", S::open, D, caps, P::no_work, false, inv},
        {"A16", S::open, D, caps, P::no_completion, false, inv},
        {"A18a-1", S::full, Ls, Is, P::body, false, qf},
        {"A18a-2", S::full_recovery_first, Ls, Is, P::body, false, qf},
        {"A19", S::open, D, i197, P::body, true, wt},
        {"A20", S::shutdown, D, i197, P::body, false, sh},
        {"A21a", S::full, Ls, i197, P::body, false, inv},
        {"A21b", S::full, Ls, {-1, 0, 0, 0}, P::body, false, inv},
        {"A21c", S::full, Ls, caps, P::no_work, false, inv},
        {"A21d", S::full, {2, st + 1, 65536, by, rw, by}, caps, P::body, false, inv},
        {"A22a", S::reserved, D, caps, P::body, true, wt},
        {"A22b", S::shutdown, D, caps, P::body, true, wt},
        {"A22c", S::never_opened, D, caps, P::body, true, wt},
        {"A22d", S::open, D, caps, P::no_work, true, wt},
        {"A22e", S::full, Ls, caps, P::body, true, wt},
        {"A23b", S::reserved_shutdown, D, caps, P::body, false, sh},
        {"A25a", S::reserved, D, i197, P::body, false, bu},
        {"A25b", S::reserved, D, caps, P::no_work, false, bu},
        {"A27", S::full_shutdown, Ls, caps, P::body, false, sh},
        {"A28a", S::never_opened, D, i197, P::body, false, no},
        {"A28b", S::never_opened, D, caps, P::no_work, false, no},
        {"A28c", S::never_opened, D, {0, -1, 0, 0}, P::body, false, no},
        {"S2", S::open, {64, st + 1, 65536, by + 1, rw + 1, by + 1}, caps, P::body, false, inv},
        {"S3", S::open, {64, st + 1, 65536, by, rw, by}, caps, P::body, false, inv},
        {"S4", S::open, {64, st, 65536, by + 1, rw, by}, caps, P::body, false, inv},
        {"S5", S::open, {64, st, 65536, by, rw + 1, by}, caps, P::body, false, inv},
        {"S6", S::open, {64, st, 65536, by, rw, by + 1}, caps, P::body, false, inv}};
    return cases;
}

// N's follower probes: open() limits L_s, or recovery with I_t (exact / one over).
QList<SqlStatement> follower(int dim, bool with_it, bool over) {
    switch (dim) {
    case 0:
        return with_z({W(2)}, with_it ? (over ? 5 : 4) : (over ? 4 : 3));
    case 1:
        return {W(2), B(with_it ? (over ? 4589 : 4588) : (over ? 4089 : 4088))};
    case 2:
        return {W(2), K(with_it ? (over ? 6 : 5) : (over ? 5 : 4))};
    default:
        return {W(2), R(with_it ? (over ? 4589 : 4588) : (over ? 4089 : 4088))};
    }
}
} // namespace

class KeyedRecoveryWriterTests final : public QObject {
    Q_OBJECT

  private slots:
    void initTestCase() {
        QVERIFY(QSqlDatabase::isDriverAvailable("QSQLITE"));
        qt_test_support::fail_on_sql_warnings();
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // The 13 CK checks, each alone (the setup precondition the dependent rows run first).
    void capability_checks_data() {
        QTest::addColumn<int>("n");
        for (int n = 1; n <= 13; ++n)
            QTest::addRow("CK%d", n) << n;
    }
    void capability_checks() {
        QFETCH(int, n);
        run_case([n] { capability({n}); });
    }

    // A1, A10, A30, E1-E17, E19, C1-C9 and S1: one keyed recovery work, KW or OW.
    // A31 (table correction 5) is a meter row as well.
    // A32, A33 and A34 (table correction 6) are meter rows as well.
    void meter_data() {
        QTest::addColumn<int>("index");
        for (std::size_t i = 0; i < meter_cases().size(); ++i)
            QTest::newRow(meter_cases()[i].tag) << int(i);
    }
    void meter() {
        QFETCH(int, index);
        run_case([index] {
            const auto &c = meter_cases()[static_cast<std::size_t>(index)];
            capability(c.ck);
            Store s(c.table == "blobs" ? QStringList{counters_ddl, blobs_ddl}
                                       : QStringList{counters_ddl});
            s.open(c.section.limits);
            const auto r = fresh();
            admitted(recover(s.writer, c.section.inc, r, c.body), StorageError::none,
                     "Keyed recovery admission");
            wait({r});
            outcome(*r, "Keyed recovery work", c.error, c.step);
            require(r->limits && r->left, "The readers ran right after begin()");
            expect(*r->limits, c.section.readers, "limits(session)");
            expect(*r->left, c.section.left, "remaining(session)");
            expect_rows(s.table(c.table), c.rows, c.table + " for the observer");
            for (const auto &[step, rows] : c.sets)
                expect_rows(r->sets.value(step), rows, QString("Result set of step %1").arg(step));
            QList<int> named; // V1252T2-1: every other successful step returned an empty set
            for (const auto &set : c.sets)
                named.append(set.first);
            empty_sets(*r, "Keyed recovery work", named);
        });
    }

    // C10 (the v22 envelope with D spent first) and C11 (one more bound byte).
    void envelope_data() {
        QTest::addColumn<bool>("over");
        QTest::newRow("C10") << false;
        QTest::newRow("C11") << true;
    }
    void envelope() {
        QFETCH(bool, over);
        run_case([over] {
            capability(over ? QList<int>{1, 7, 8} : QList<int>{1, 7, 8, 9});
            Store s({counters_ddl, evidence_ddl});
            s.open(D);
            const auto r = fresh();
            const qsizetype d_operand = over ? 1048569 : 1048568;
            admitted(recover(s.writer, caps, r,
                             [d_operand, over](const SqliteWorkSession &w, Run &run) {
                                 (void)exec(w, run, B(d_operand));
                                 (void)exec(w, run, d_rows);
                                 for (int i = 0; i < 62; ++i)
                                     (void)exec(w, run, Z);
                                 mark(w, run);
                                 for (qint64 k = 1; k <= 98; ++k) {
                                     if (k == 98 && over) // C11: before the failing call
                                         mark(w, run);
                                     (void)exec(w, run, insert(k));
                                     if (k == 98)
                                         mark(w, run);
                                     expect_rows(exec(w, run, readback(k)), {envelope_row(k)},
                                                 QString("Readback of row %1").arg(k));
                                 }
                                 mark(w, run);
                             }),
                     StorageError::none, "Keyed recovery admission");
            wait({r});
            SqlRows rows;
            // The D part's recursion: 1,024 rows of one 1,016-byte zero blob (V1252T-3).
            expect_rows(r->sets.value(2), zeros(1016, 1024), "D-part recursion result set");
            if (over) {
                outcome(*r, "C11 work", WorkError::resource_limit, 259);
                require(r->marks.size() == 2, "C11 read remaining(session) twice");
                // B(1,048,569) takes one bound byte of the envelope; the 97 page rows then leave
                // 2 / 286,887 / 1 / 286,888 before the episode INSERT.
                expect(r->marks[0], Left{196, 27'459'667, 98, 27'459'668}, "After the D part");
                expect(r->marks[1], Left{2, 286'887, 1, 286'888}, "Before the episode INSERT");
            } else {
                outcome(*r, "C10 work");
                require(r->marks.size() == 3, "C10 read remaining(session) three times");
                // C10: after the D part the envelope's 196 / 27,459,668 / 98 / 27,459,668 remain.
                expect(r->marks[0], Left{196, 27'459'668, 98, 27'459'668}, "After the D part");
                expect(r->marks[1], Left{1, 0, 1, 286'888}, "After the episode INSERT");
                expect(r->marks[2], Left{0, 0, 0, 0}, "After the final readback");
                for (qint64 k = 1; k <= 98; ++k)
                    rows.append(envelope_row(k));
            }
            // V1252T2-1: only the D part (step 2) and the readbacks (steps 64 + 2k) return rows.
            QList<int> named{2};
            for (int k = 1; k <= 98; ++k)
                named.append(64 + 2 * k);
            empty_sets(*r, over ? "C11 work" : "C10 work", named);
            expect_rows(s.table("evidence_shape"), rows, "evidence_shape for the observer");
        });
    }

    // A2-A9, A11-A16, A18a, A19-A22, A23b, A25, A27, A28 and S2-S6, with RW.
    void refusals_data() {
        QTest::addColumn<int>("index");
        for (std::size_t i = 0; i < refusal_cases().size(); ++i)
            QTest::newRow(refusal_cases()[i].tag) << int(i);
    }
    void refusals() {
        QFETCH(int, index);
        run_case([index] {
            const auto &c = refusal_cases()[static_cast<std::size_t>(index)];
            using S = Setup;
            const bool full = c.setup == S::full || c.setup == S::full_recovery_first ||
                              c.setup == S::full_shutdown;
            const bool stops = c.setup == S::shutdown || c.setup == S::stopped ||
                               c.setup == S::reserved_shutdown || c.setup == S::full_shutdown;
            Store s;
            QList<RunPtr> setup;
            SqlRows writes;
            const auto control = fresh();
            const auto stopped = std::make_shared<int>(0);
            if (c.setup != S::never_opened)
                s.open(c.limits);
            if (full) {
                const auto o = fresh(), r = fresh();
                // V1252T-1: the work admitted second runs after the first one's completion.
                const bool keyed_first = c.setup == S::full_recovery_first;
                if (c.setup == S::full_recovery_first)
                    admitted(recover(s.writer, Is, r, seq({W(2)})), StorageError::none,
                             "Setup: keyed recovery W(2) with I_s");
                admitted(ordinary(s.writer, o, keyed_first ? after(r, seq({W(1)})) : seq({W(1)})),
                         StorageError::none, "Setup: ordinary W(1)");
                if (c.setup != S::full_recovery_first)
                    admitted(recover(s.writer, Is, r, after(o, seq({W(2)}))), StorageError::none,
                             "Setup: keyed recovery W(2) with I_s");
                setup = {o, r};
                writes = {counter(1), counter(2)};
            }
            sd::V23StoppedWriterLease lease;
            if (c.setup == S::reserved || c.setup == S::reserved_shutdown) {
                lease = sd::V23RebuildAccess::acquire(s.writer);
                admitted(ordinary(s.writer, control, seq({Z})), StorageError::busy,
                         "Negative control: ordinary work under the v23 reservation");
            }
            if (stops)
                admitted(s.writer.shutdown([stopped] { ++*stopped; }), StorageError::none,
                         "Setup: shutdown(c)");
            if (c.setup == S::stopped)
                require(QTest::qWaitFor([stopped] { return *stopped == 1; }, 10000),
                        "Setup: the shutdown completion ran before the probe");
            const auto p = fresh(), q = fresh();
            const auto admit = [&] {
                return Fixture::enqueue(
                    s.writer, c.inc,
                    c.probe == Probe::no_work ? SqliteWriter::Work{} : work(p, seq({W(901)})),
                    c.probe == Probe::no_completion ? SqliteWriter::WorkCompletion{} : done(p));
            };
            auto error = StorageError::none;
            if (c.foreign) {
                std::thread thread([&] { error = admit(); });
                thread.join();
            } else {
                error = admit();
            }
            admitted(error, c.expected, "Keyed recovery probe");
            if (c.expected == StorageError::queue_full) // A18a: then an ordinary probe W(902)
                admitted(ordinary(s.writer, q, seq({W(902)})), StorageError::queue_full,
                         "Ordinary probe W(902)");
            wait(setup);
            if (stops)
                require(QTest::qWaitFor([stopped] { return *stopped > 0; }, 10000),
                        "The shutdown completion runs");
            QCoreApplication::processEvents();
            expect(*stopped, stops ? 1 : 0, "Shutdown completion calls");
            for (const auto &r : setup)
                outcome(*r, "Admitted setup work");
            for (const auto &r : setup) // V1252T2-1
                empty_sets(*r, "Admitted setup work");
            for (const auto &r : {control, p, q}) {
                expect(r->body, 0, "Refused body calls");
                expect(r->done, 0, "Refused completion calls");
            }
            expect_rows(s.table("counters"), writes, "counters: setup writes only");
        });
    }

    // A18b: the pending check counts the active work. -1: O1 active and O2 queued fill
    // pending 2; -2 (control): only O1, so the recovery call is admitted.
    void a18b_active_counts_data() {
        QTest::addColumn<bool>("control");
        QTest::newRow("A18b-1") << false;
        QTest::newRow("A18b-2") << true;
    }
    void a18b_active_counts() {
        QFETCH(bool, control);
        run_case([control] {
            Store s;
            s.open(Ls);
            auto &writer = s.writer;
            const auto o1 = fresh(), o2 = fresh(), p = fresh();
            const auto error = std::make_shared<std::optional<StorageError>>();
            const qint64 id = control ? 3 : 901;
            admitted(ordinary(writer, o1,
                              [&writer, o1, p, error, id](const SqliteWorkSession &w, Run &r) {
                                  (void)exec(w, r, W(1));
                                  // V1252T-1: an admitted W(3) runs after O1's completion.
                                  *error = Fixture::enqueue(
                                      writer, Is, work(p, after(o1, seq({W(id)}))), done(p));
                              }),
                     StorageError::none, "Setup: ordinary O1");
            if (!control)
                admitted(ordinary(writer, o2, seq({W(2)})), StorageError::none,
                         "Setup: ordinary O2");
            wait({o1});
            require(error->has_value(), "The keyed recovery call ran inside O1's body");
            admitted(**error, control ? StorageError::none : StorageError::queue_full,
                     "Keyed recovery call inside O1's body");
            wait({control ? p : o2});
            QCoreApplication::processEvents();
            outcome(*o1, "O1");
            outcome(control ? *p : *o2, control ? "Keyed recovery W(3)" : "O2");
            empty_sets(*o1, "O1"); // V1252T2-1
            empty_sets(control ? *p : *o2, control ? "Keyed recovery W(3)" : "O2");
            if (!control) {
                expect(p->body, 0, "Refused body calls");
                expect(p->done, 0, "Refused completion calls");
            }
            expect_rows(s.table("counters"), {counter(1), counter(control ? 3 : 2)}, "counters");
        });
    }

    // A18c (table correction 3): the capacity counts a legacy batch. D with pending 1 holds a
    // literal W(1) batch, so the keyed probe W(901) (I = caps) before dispatch is queue_full.
    void a18c_legacy_batch_counts() {
        run_case([] {
            Store s;
            auto limits = D;
            limits.pending_batches = 1;
            s.open(limits);
            const auto batches = std::make_shared<QList<WriteResult>>();
            admitted(s.writer.enqueue({W(1)}, [batches](WriteResult r) { batches->append(r); }),
                     StorageError::none, "Setup: legacy batch W(1)");
            const auto p = fresh();
            admitted(recover(s.writer, caps, p, seq({W(901)})), StorageError::queue_full,
                     "Keyed recovery probe W(901)");
            require(QTest::qWaitFor([batches] { return !batches->isEmpty(); }, 10000),
                    "The batch completion runs");
            QCoreApplication::processEvents();
            expect(batches->size(), qsizetype(1), "Batch completion calls");
            expect(batches->front().error, StorageError::none, "Batch error");
            expect(batches->front().rows.size(), qsizetype(1), "Batch result sets");
            expect_rows(batches->front().rows.front(), {}, "W(1)'s result set");
            expect(p->body, 0, "Refused body calls");
            expect(p->done, 0, "Refused completion calls");
            expect_rows(s.table("counters"), {counter(1)}, "counters: only id 1");
        });
    }

    // A35 and A36 (table correction 7): legacy batches and keyed work share one FIFO in admission
    // order. On L_s, a literal W(1) batch and a keyed W(2) with I_s are admitted in one owner
    // turn: A35 the batch first, A36 the keyed work first.
    void a35_a36_batch_and_keyed_fifo_data() {
        QTest::addColumn<bool>("keyed_first");
        QTest::newRow("A35") << false;
        QTest::newRow("A36") << true;
    }
    void a35_a36_batch_and_keyed_fifo() {
        QFETCH(bool, keyed_first);
        run_case([keyed_first] {
            Store s;
            s.open(Ls);
            const auto r = fresh();
            const auto batches = std::make_shared<QList<WriteResult>>();
            const auto keyed_done = std::make_shared<int>(-1); // r->done when the batch completes
            const auto batch = [&s, r, batches, keyed_done] {
                admitted(s.writer.enqueue({W(1)},
                                          [r, batches, keyed_done](WriteResult w) {
                                              *keyed_done = r->done;
                                              batches->append(w);
                                          }),
                         StorageError::none, "Legacy batch W(1)");
            };
            if (!keyed_first)
                batch();
            // The keyed body first checks the batch deliveries so far: A35 one, A36 none.
            const Body body = [batches, keyed_first](const SqliteWorkSession &w, Run &run) {
                require(batches->size() == (keyed_first ? 0 : 1),
                        "FIFO: the batch deliveries before the keyed body");
                seq({W(2)})(w, run);
            };
            admitted(recover(s.writer, Is, r, body), StorageError::none, "Keyed W(2) with I_s");
            if (keyed_first)
                batch();
            wait({r});
            require(QTest::qWaitFor([batches] { return !batches->isEmpty(); }, 10000),
                    "The batch completion runs");
            QCoreApplication::processEvents();
            expect(batches->size(), qsizetype(1), "Batch completion calls");
            expect(batches->front().error, StorageError::none, "Batch error");
            expect(batches->front().rows.size(), qsizetype(1), "Batch result sets");
            expect_rows(batches->front().rows.front(), {}, "W(1)'s result set");
            expect(*keyed_done, keyed_first ? 1 : 0, "FIFO: keyed completions before the batch's");
            outcome(*r, "Keyed W(2)");
            require(r->limits && r->left, "The readers ran right after begin()");
            expect(*r->limits, StorageLimits{2, 7, 4096, 5096, 6, 5096}, "W(2) limits(session)");
            expect(*r->left, Left{7, 5096, 6, 5096}, "W(2) remaining(session)");
            empty_sets(*r, "Keyed W(2)");
            expect_rows(s.table("counters"), {counter(1), counter(2)}, "counters: ids 1 and 2");
        });
    }

    // N8 (table correction 2): two keyed works outstanding at once, W(1) with I_s and W(2) with
    // I_t, admitted in one owner turn on L_s; each keeps the limits captured on its admission.
    void n8_two_pending_keyed_works() {
        run_case([] {
            Store s;
            s.open(Ls);
            const auto first = fresh(), second = fresh();
            admitted(recover(s.writer, Is, first, seq({W(1)})), StorageError::none,
                     "Keyed W(1) with I_s");
            admitted(recover(s.writer, It, second, after(first, seq({W(2)}))), StorageError::none,
                     "Keyed W(2) with I_t");
            wait({first, second});
            outcome(*first, "Keyed W(1)");
            outcome(*second, "Keyed W(2)");
            require(first->limits && first->left && second->limits && second->left,
                    "The readers ran right after begin()");
            expect(*first->limits, StorageLimits{2, 7, 4096, 5096, 6, 5096},
                   "W(1) limits(session)");
            expect(*first->left, Left{7, 5096, 6, 5096}, "W(1) remaining(session)");
            expect(*second->limits, StorageLimits{2, 5, 4096, 4596, 5, 4596},
                   "W(2) limits(session)");
            expect(*second->left, Left{5, 4596, 5, 4596}, "W(2) remaining(session)");
            empty_sets(*first, "Keyed W(1)"); // V1252T2-1
            empty_sets(*second, "Keyed W(2)");
            expect_rows(s.table("counters"), {counter(1), counter(2)}, "counters");
        });
    }

    // E18: an unconfirmed rollback of a keyed recovery overage fail-closes the writer.
    void e18_unconfirmed_rollback_data() {
        QTest::addColumn<bool>("rows");
        QTest::newRow("E18a") << false;
        QTest::newRow("E18b") << true;
    }
    void e18_unconfirmed_rollback() {
        QFETCH(bool, rows);
        run_case([rows] {
            capability(rows ? QList<int>{6} : QList<int>{});
            Store s;
            s.open(Ls);
            admitted(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                         s.writer, WorkControlFault::lose_next_rollback_ack),
                     StorageError::none, "Setup: lose the next rollback acknowledgement");
            const auto r = fresh(), p = fresh(), q = fresh();
            admitted(
                recover(s.writer, Is, r, seq(rows ? QList{W(1), K(3), K(4)} : with_z({W(1)}, 7))),
                StorageError::none, "Keyed recovery admission");
            wait({r});
            expect(r->body, 1, "Body calls");
            expect(r->done, 1, "Completion calls");
            expect(r->thrown, std::optional{WorkError::uncertain_outcome}, "Error thrown");
            expect(r->step, rows ? 3 : 8, "The overage step");
            expect(r->result.transaction, TransactionOutcome::outcome_unknown, "Outcome");
            expect(r->result.error, WorkError::uncertain_outcome, "Work error");
            expect(r->result.value.has_value(), false, "Value present");
            if (rows) // E18b's K(3) at step 2 succeeded before the overage (V1252T-3)
                expect_rows(r->sets.value(2), ints(3), "K(3) result set");
            empty_sets(*r, "Keyed recovery work", rows ? QList<int>{2} : QList<int>{}); // V1252T2-1
            admitted(recover(s.writer, Is, p, seq({W(901)})), StorageError::shutting_down,
                     "Keyed recovery probe after the fail-close");
            admitted(ordinary(s.writer, q, seq({W(902)})), StorageError::shutting_down,
                     "Ordinary probe after the fail-close");
            QCoreApplication::processEvents();
            for (const auto &x : {p, q}) {
                expect(x->body, 0, "Refused body calls");
                expect(x->done, 0, "Refused completion calls");
            }
            expect_rows(s.table("counters"), {}, "counters: nothing committed");
        });
    }

    // N1-N7: the allowance lives only in its own work. N1-N6: predecessor P_c or P_f, then a
    // follower on the same writer; N7: an ordinary over probe runs before a keyed U_s work.
    void no_leak_data() {
        QTest::addColumn<int>("n");
        QTest::addColumn<int>("dim");
        QTest::addColumn<bool>("over");
        const char *dims[] = {"statements", "bound", "rows", "result"};
        for (int n = 1; n <= 7; ++n)
            for (int d = 0; d < 4; ++d)
                for (const bool over : {false, true})
                    if (n < 7 || over)
                        QTest::addRow("N%d/%s/%s", n, dims[d], over ? "over" : "exact")
                            << n << d << over;
    }
    void no_leak() {
        QFETCH(int, n);
        QFETCH(int, dim);
        QFETCH(bool, over);
        run_case([n, dim, over] {
            capability({1, 2, 6});
            Store s;
            s.open(Ls);
            const auto u_s = with_z({W(1), B(5088), R(5048), K(5)}, 3);
            const bool complete = n <= 3, idle = n == 2 || n == 5, with_it = n == 3 || n == 6;
            const auto pre = fresh(), next = fresh();
            const auto error = dim < 2 ? WorkError::resource_limit : WorkError::result_limit;
            const int step = dim == 0 ? (with_it ? 6 : 5) : 2;
            // U_s's R(5,048) at step 3 and K(5) at step 4 (V1252T-3).
            const auto u_s_sets = [](const Run &r) {
                expect_rows(r.sets.value(3), zeros(5048), "U_s R(5,048) result set");
                expect_rows(r.sets.value(4), ints(5), "U_s K(5) result set");
                empty_sets(r, "U_s", {3, 4}); // V1252T2-1: steps 1, 2 and 5-7
            };
            if (n == 7) {
                admitted(ordinary(s.writer, next, seq(follower(dim, false, true))),
                         StorageError::none, "Ordinary work admission");
                // V1252T-1: U_s runs only after the ordinary work admitted first has completed.
                admitted(recover(s.writer, Is, pre, after(next, seq(u_s))), StorageError::none,
                         "Keyed recovery admission");
                wait({next, pre});
                outcome(*next, "Ordinary over probe", error, step);
                expect(*next->limits, Ls, "Ordinary limits(session)");
                empty_sets(*next, "Ordinary over probe"); // V1252T2-1
                outcome(*pre, "Keyed U_s work");
                u_s_sets(*pre);
                expect_rows(s.table("counters"), {counter(1)}, "counters");
                return;
            }
            admitted(recover(s.writer, Is, pre,
                             [u_s, complete](const SqliteWorkSession &w, Run &r) {
                                 seq(u_s)(w, r);
                                 if (complete)
                                     mark(w, r);
                                 else
                                     (void)exec(w, r, Z);
                             }),
                     StorageError::none, "Predecessor admission");
            wait({pre});
            if (complete) {
                outcome(*pre, "P_c");
                require(pre->marks.size() == 1, "P_c read remaining(session) before commit");
                expect(pre->marks[0], Left{0, 0, 0, 0}, "P_c remaining before commit");
            } else {
                outcome(*pre, "P_f", WorkError::resource_limit, 8);
            }
            u_s_sets(*pre);
            const SqlRows before = complete ? SqlRows{counter(1)} : SqlRows{};
            expect_rows(s.table("counters"), before, "counters after the predecessor");
            const auto body = seq(follower(dim, with_it, over));
            if (idle) {
                next->result = s.writer.run_idle_owner_work(work(next, body));
            } else {
                admitted(with_it ? recover(s.writer, It, next, body)
                                 : ordinary(s.writer, next, body),
                         StorageError::none, "Follower admission");
                wait({next});
            }
            outcome(*next, "Follower", over ? std::optional{error} : std::nullopt, step, !idle);
            empty_sets(*next, "Follower", !over && dim >= 2 ? QList<int>{2} : QList<int>{});
            expect(*next->limits, with_it ? StorageLimits{2, 5, 4096, 4596, 5, 4596} : Ls,
                   "Follower limits(session)");
            if (!over && dim >= 2) // an exact K or R follower's result set (V1252T-3)
                expect_rows(next->sets.value(2),
                            dim == 2 ? ints(with_it ? 5 : 4) : zeros(with_it ? 4588 : 4088),
                            "Follower result set");
            expect_rows(s.table("counters"), over ? before : before + SqlRows{counter(2)},
                        "counters after the follower");
        });
    }

    // Q1: green by design. The assertions above are compile-time; (c) is the fixture header.
    void q1_only_the_fixture_reaches_enqueue() {
        QVERIFY(q1_a);
        QVERIFY(q1_b);
    }
};

QTEST_GUILESS_MAIN(KeyedRecoveryWriterTests)
#include "keyed_recovery_writer_tests.moc"
