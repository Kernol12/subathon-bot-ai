// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-025 (#750) guarded projections, PR #940 contract r4 C1-C5. A shared reader
// builds its SELECT list from typed entries {column, kind, bound}; each guarded entry
// withholds a TEXT or BLOB value above its bound inside SQLite (C3), so the value never
// enters process memory, and reports its true type and byte length in companion cells.
// The writer charges each withheld value as if fetched (C5, statement_result), so every
// outcome equals main's (750.7). Decoders take the entry, so their bound is the SQL's.
#include "sqlite_guard_observation.hpp"
#include <QMetaType>
#include <QStringList>
#include <memory>
#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server::detail {

// The guard map a guarded SqlStatement carries (C5). Cells below `main_cells` are the
// cells main projected, charged and counted as on main; later cells are companions the
// guard added, never charged or counted. Each guarded value cell names its companions.
// `existing` marks a value main's own projection already withheld (an existing guard,
// C5 750.30): its withheld value is charged as main's NULL cell, 8 B.
struct SqlGuard {
    struct Guarded {
        qsizetype value, type, length;
        bool existing{false};
    };
    qsizetype main_cells{0};
    QList<Guarded> guarded;
    qsizetype overhead_utf8_bytes{0}; // the guard's own SQL text (750.17)
    QList<ObservedGuardEntry> entries;
};

// The statement width main would account: real width minus the guard's own text (C5).
inline qsizetype accounted_utf8_bytes(const SqlStatement &statement) {
    return statement.sql.toUtf8().size() -
           (statement.guard ? statement.guard->overhead_utf8_bytes : 0);
}

} // namespace subathon::server::detail

namespace subathon::server::guarded_sql {
using Kind = detail::GuardKind;

// C2 named sources that have no configured limit field: the id and `bytes` width,
// and the milestone/financial reference bound (it replaces the 4096 literals in
// milestone_sql::bounded_ref, milestone_sql::ref_column and delivery_jobs.cpp).
inline constexpr qsizetype id_bytes = 8;
inline constexpr qsizetype reference_bytes = 4096;
// C2 r4 (750.20, 750.21): the clock checkpoint `document` bound. No configured limit
// exists; the larger schema cap (evidence documents, 262,144 B) admits every valid value.
inline constexpr qsizetype clock_document_bytes = 262144;

// One projection entry (C1): its position, the bound its SQL literal carries and the
// cells it emitted (value, typeof, length). Decoders take the entry, so a decoder of
// another kind does not compile (R750-12) and every cell it reads is the entry's own.
// In a triples projection entry `index` owns cells 3*index..3*index+2.
template <Kind K> struct Entry {
    qsizetype index{0};
    qsizetype bound{0};
    qsizetype value{0}, type{0}, length{0};
};
using Id = Entry<Kind::id>;
using Ref = Entry<Kind::ref>;
using Value = Entry<Kind::value>;
using Component = Entry<Kind::component>;
using Document = Entry<Kind::document>;
using Scalar = Entry<Kind::scalar>;
using Computed = Entry<Kind::computed>;
using Bytes = Entry<Kind::bytes>;
template <Kind K>
inline constexpr bool blob_kind = K == Kind::id || K == Kind::ref || K == Kind::value ||
                                  K == Kind::component || K == Kind::document;

// The C3 value cell: a blob-kind entry withholds TEXT and any BLOB over `bound`; a
// scalar entry withholds TEXT and BLOB; a `bytes` entry withholds only TEXT or BLOB
// over `bound`. INTEGER, REAL and NULL always pass (750.29).
inline QString value_sql(const QString &c, Kind kind, qsizetype bound) {
    if (kind == Kind::bytes) // any fixed-width cell, or TEXT/BLOB within N bytes (C3)
        return "CASE WHEN typeof(" + c + ") NOT IN('text','blob') OR octet_length(" + c +
               ")<=" + QString::number(bound) + " THEN " + c + " END";
    if (kind == Kind::scalar)
        return "CASE WHEN typeof(" + c + ") NOT IN('text','blob') THEN " + c + " END";
    return "CASE WHEN typeof(" + c + ")<>'text' AND (typeof(" + c + ")<>'blob' OR length(" + c +
           ")<=" + QString::number(bound) + ") THEN " + c + " END";
}
// The C3 length companion: bytes for a BLOB, octet_length for TEXT, never the value.
inline QString length_sql(const QString &c) {
    return "CASE WHEN typeof(" + c + ")='blob' THEN length(" + c + ") ELSE octet_length(" + c +
           ") END";
}
// The companions a decoder reads first (C4): the stored type name and the stored byte
// length, or -1 when the length cell is not an integer.
template <Kind K> bool stored_type(const SqlRow &row, Entry<K> e, const char *expected) {
    const auto &type = row[e.type];
    return type.metaType().id() == QMetaType::QString && type.toString() == expected;
}
template <Kind K> qint64 stored_length(const SqlRow &row, Entry<K> e) {
    const auto id = row[e.length].metaType().id();
    return id == QMetaType::Int || id == QMetaType::LongLong ? row[e.length].toLongLong() : -1;
}
// The reader's configured limits that feed the SQL literals (C2).
struct Bounds {
    qsizetype reference{reference_bytes};
    qsizetype value{262144};
    qsizetype component{16384};
    qsizetype document{262144};
};

// Builds one guarded SELECT list in main's own cell layout:
// - `triples()` replaces main's projection(QStringList): every entry keeps main's
//   value/typeof/length cells (companions existing on main);
// - `grouped(n)` is main's retained layout: n values, then each value's typeof and
//   length (existing companions);
// - `bare(m)` is for sites where main projected m bare cells: the guard adds each
//   entry's companions after main's cells (C1 baseline shape).
// Entries are numbered in the order they are added; each knows its cells at once.
class Projection {
  public:
    static Projection triples(Bounds bounds) { return Projection(bounds, Layout::triples, 0); }
    static Projection grouped(Bounds bounds, qsizetype entries) {
        return Projection(bounds, Layout::grouped, entries);
    }
    static Projection bare(Bounds bounds, qsizetype main_cells) {
        return Projection(bounds, Layout::bare, main_cells);
    }

    Id id(const QString &column) { return make<Kind::id>(column, id_bytes); }
    Ref ref(const QString &column) { return make<Kind::ref>(column, bounds_.reference); }
    Value value(const QString &column) { return make<Kind::value>(column, bounds_.value); }
    Component component(const QString &column) {
        return make<Kind::component>(column, bounds_.component);
    }
    Document document(const QString &column) {
        return make<Kind::document>(column, bounds_.document);
    }
    Scalar scalar(const QString &column) { return make<Kind::scalar>(column, -1); }
    // A cell whose decoder takes any storage class as bytes (`toByteArray()`), C1 `bytes`.
    Bytes bytes(const QString &column, qsizetype width = id_bytes) {
        return make<Kind::bytes>(column, width);
    }
    // Bare sites only: main projected `c,typeof(c)`; the typeof cell is an existing one.
    Scalar scalar_with_typeof(const QString &column) {
        Q_ASSERT(layout_ == Layout::bare);
        return make<Kind::scalar>(column, -1, true);
    }
    // Existing guards (C5 750.30, advisor 750.49 Q2), bare sites only. Main projected
    // `main_text`, a guard over `column` that already withheld some values (milestone
    // `ref_column`, or a CASE that returns a BLOB only within its bound). A G site uses
    // the C3 spelling of the entry's kind; the writer charges a withheld value as main's
    // NULL cell (8 B) instead of its stored length, and the main-equivalent width counts
    // `main_text`. Every value the C3 spelling returns and main's guard did not (INTEGER,
    // REAL, a 0-byte BLOB) costs 8 B, as main's NULL did.
    Ref existing_ref(const QString &column, const QString &main_text) {
        return make<Kind::ref>(column, bounds_.reference, false, main_text);
    }
    Document existing_document(const QString &column, const QString &main_text) {
        return make<Kind::document>(column, bounds_.document, false, main_text);
    }
    // A P site keeps `main_text` itself as the value cell (750.49 Q2) and gains the
    // companions of the stored `column`, so a presence decision reads its typeof (C4, C7).
    Ref kept_ref(const QString &column, const QString &main_text) {
        return make<Kind::ref>(column, bounds_.reference, false, main_text, true);
    }
    // C3 conditional entry: main projected `main_text`, `CASE WHEN <predicate> THEN c END`.
    // The predicate is evaluated once, as the column `predicate` of the MATERIALIZED
    // common table expression select_materialized builds over main's FROM clause (SQLite
    // flattens a plain derived table, V750I2c-1). Value, typeof and
    // length are emitted under it, so a false predicate reads typeof 'null' (absent, 8 B,
    // as main's NULL) and a true one with a withheld cell reads its stored type (C4).
    Scalar conditional_scalar(const QString &column, const QString &predicate,
                              const QString &main_text) {
        auto entry = make<Kind::scalar>(column, -1);
        items_.last().main_value = main_text;
        items_.last().predicate = predicate;
        return entry;
    }
    // An expression SQLite computes (count, coalesce, CASE, ...); emitted as is (C3).
    Computed computed(const QString &expression) {
        Q_ASSERT(layout_ != Layout::grouped);
        return make<Kind::computed>(expression, -1);
    }
    // Grouped sites only: a constant cell with main's own companion text (for example
    // the configuration row's NULL link, `NULL`, `'null'`, `NULL`).
    Computed literal(const QString &value, const QString &type, const QString &length) {
        Q_ASSERT(layout_ == Layout::grouped);
        auto entry = make<Kind::computed>(value, -1);
        items_.last().texts = {value, type, length};
        return entry;
    }
    qsizetype size() const { return items_.size(); }
    // Each entry's column or expression, in order, from entry `from` on.
    QStringList columns(qsizetype from = 0) const {
        QStringList out;
        for (qsizetype i = from; i < items_.size(); ++i)
            out.append(items_[i].column);
        return out;
    }

    // "SELECT <guarded list> <tail>" with its guard map. `tail` starts at FROM, or is
    // empty for a SELECT without FROM.
    SqlStatement select(const QString &tail, QList<QVariant> bindings = {}) const {
        const auto built = build();
        // A conditional entry needs select_materialized, which defines its predicate
        // column (C750I2c-3).
        Q_ASSERT(built.predicate.isEmpty());
        const auto spaced = [](const QString &t) { return t.isEmpty() ? t : " " + t; };
        QStringList cells;
        for (qsizetype i = 0; i < built.cells.size(); ++i)
            cells.append(conditional(built, i, built.cells[i]));
        return finish(built, "SELECT " + cells.join(',') + spaced(tail), spaced(tail),
                      std::move(bindings));
    }
    // For a projection with conditional entries (C3): every cell and the predicate are
    // evaluated once, inside `WITH l AS MATERIALIZED (SELECT <cells> AS c0..,
    // <predicate> AS <m> <main_tail>) SELECT <cells under m> FROM l`. SQLite does not
    // flatten a MATERIALIZED CTE, so the predicate is evaluated once (V750I2c-1), and the
    // temporary table holds only the guarded cells, never a raw stored value (V750I2c-3).
    // `main_tail` is main's own FROM-to-end text; the CTE and FROM l are guard overhead.
    SqlStatement select_materialized(const QString &main_tail, const QString &predicate,
                                     QList<QVariant> bindings) const {
        const auto built = build();
        Q_ASSERT(!built.predicate.isEmpty());
        QStringList inner, outer;
        for (qsizetype i = 0; i < built.cells.size(); ++i) {
            const auto name = "c" + QString::number(i);
            inner.append(built.cells[i] + " AS " + name);
            outer.append(conditional(built, i, name));
        }
        const QString sql = "WITH l AS MATERIALIZED (SELECT " + inner.join(',') + "," + predicate +
                            " AS " + built.predicate + " " + main_tail + ") SELECT " +
                            outer.join(',') + " FROM l";
        return finish(built, sql, " " + main_tail, std::move(bindings));
    }

  private:
    enum class Layout { triples, grouped, bare };
    // Each cell's text before any conditional predicate, main's cell texts, and for each
    // cell its conditional role (0 none, 1 value, 2 typeof, 3 length) under `predicate`.
    struct Built {
        QStringList cells, main_cells;
        QList<int> roles;
        QString predicate;
        std::shared_ptr<detail::SqlGuard> guard;
    };
    static QString conditional(const Built &built, qsizetype i, const QString &cell) {
        const auto &m = built.predicate;
        switch (built.roles[i]) {
        case 1:
        case 3:
            return "CASE WHEN " + m + " THEN " + cell + " END";
        case 2:
            return "CASE WHEN " + m + " THEN " + cell + " ELSE 'null' END";
        default:
            return cell;
        }
    }
    // Records the main-equivalent width: real width minus main's "SELECT <cells><tail>".
    static SqlStatement finish(const Built &built, const QString &sql, const QString &main_tail,
                               QList<QVariant> bindings) {
        built.guard->overhead_utf8_bytes =
            sql.toUtf8().size() -
            ("SELECT " + built.main_cells.join(',') + main_tail).toUtf8().size();
        return {sql, std::move(bindings), built.guard};
    }
    Built build() const {
        const qsizetype main_count = layout_ == Layout::bare ? declared_ : 3 * items_.size();
        Q_ASSERT(layout_ != Layout::grouped || items_.size() == declared_);
        Q_ASSERT(layout_ != Layout::bare || cursor_ == declared_);
        Built built{QStringList(next_added_),
                    QStringList(main_count),
                    QList<int>(next_added_, 0),
                    {},
                    std::make_shared<detail::SqlGuard>()};
        auto &guard = built.guard;
        for (const auto &item : items_) {
            const auto &c = item.column;
            guard->entries.append(
                {c, item.kind, item.bound < 0 ? std::nullopt : std::optional<qsizetype>(item.bound),
                 item.kept});
            const bool guarded = item.kind != Kind::computed;
            const QString value =
                guarded && !item.kept ? value_sql(c, item.kind, item.bound) : item.texts[0];
            const QString type = guarded ? "typeof(" + c + ")" : item.texts[1];
            const QString length = guarded ? length_sql(c) : item.texts[2];
            const QString main_length = guarded ? "length(" + c + ")" : item.texts[2];
            if (!item.predicate.isEmpty()) {
                Q_ASSERT(built.predicate.isEmpty() || built.predicate == item.predicate);
                built.predicate = item.predicate;
                built.roles[item.value] = 1;
                built.roles[item.type] = 2;
                built.roles[item.length] = 3;
            }
            built.cells[item.value] = value;
            built.main_cells[item.value] = !guarded                     ? item.texts[0]
                                           : !item.main_value.isEmpty() ? item.main_value
                                                                        : c;
            if (item.length >= 0) { // computed bare cells have no companions
                built.cells[item.type] = type;
                built.cells[item.length] = length;
                if (item.type < main_count)
                    built.main_cells[item.type] = type;
                if (item.length < main_count)
                    built.main_cells[item.length] = main_length;
            }
            if (guarded)
                guard->guarded.append({item.value, item.type, item.length, item.existing});
        }
        guard->main_cells = main_count;
        return built;
    }
    struct Item {
        QString column;
        Kind kind;
        qsizetype bound;
        qsizetype value, type, length;
        QStringList texts; // computed cells: main's own value, typeof and length text
        bool existing{false}; // main_value is main's existing guard over the column
        bool kept{false};     // main_value is also the value cell (a P site, :1416)
        QString main_value;   // main's text for the value cell, when not the bare column
        QString predicate;    // a conditional entry's predicate column (C3)
    };
    Projection(Bounds bounds, Layout layout, qsizetype declared)
        : bounds_(bounds), layout_(layout), declared_(declared),
          next_added_(layout == Layout::bare      ? declared
                      : layout == Layout::grouped ? 3 * declared
                                                  : 0) {}
    template <Kind K>
    Entry<K> make(const QString &column, qsizetype bound, bool existing_typeof = false,
                  const QString &main_text = {}, bool kept = false) {
        Q_ASSERT(main_text.isEmpty() || layout_ == Layout::bare);
        const qsizetype i = items_.size();
        qsizetype value = 0, type = -1, length = -1;
        switch (layout_) {
        case Layout::triples:
            value = 3 * i, type = value + 1, length = value + 2;
            next_added_ = value + 3;
            break;
        case Layout::grouped:
            value = i, type = declared_ + 2 * i, length = type + 1;
            break;
        case Layout::bare:
            value = cursor_++;
            if (K != Kind::computed) {
                type = existing_typeof ? cursor_++ : next_added_++;
                length = next_added_++;
            }
            break;
        }
        // A computed cell is emitted as is; in triples main also had its typeof and length.
        items_.append({column,
                       K,
                       bound,
                       value,
                       type,
                       length,
                       {main_text.isEmpty() ? column : main_text, "typeof(" + column + ")",
                        "length(" + column + ")"},
                       !main_text.isEmpty(),
                       kept,
                       main_text,
                       {}});
        return {i, bound < 0 ? 0 : bound, value, type, length};
    }
    Bounds bounds_;
    Layout layout_;
    qsizetype declared_;
    qsizetype next_added_;
    qsizetype cursor_{0};
    QList<Item> items_;
};

// R750I1-6: an entry builder must add exactly the reader's column list, in its order,
// because rows decoded through the entries may come from other projections of that
// list (for example receipt_observation_columns() in the intake recovery). Debug
// builds only: call it through GUARDED_SQL_EXPECT_COLUMNS, which a release build
// (QT_NO_DEBUG) expands to nothing, so no list is built there (R750I2a-1).
#ifndef QT_NO_DEBUG
inline void expect_columns(const Projection &p, qsizetype from, const QStringList &list,
                           const QString &prefix = {}) {
    QStringList want;
    for (const auto &column : list)
        want.append(prefix + column);
    Q_ASSERT_X(p.columns(from) == want, "guarded_sql::expect_columns",
               "entry builder order differs from its column list");
}
#endif

} // namespace subathon::server::guarded_sql

#ifndef QT_NO_DEBUG
#define GUARDED_SQL_EXPECT_COLUMNS(...) ::subathon::server::guarded_sql::expect_columns(__VA_ARGS__)
#else
#define GUARDED_SQL_EXPECT_COLUMNS(...) static_cast<void>(0)
#endif
