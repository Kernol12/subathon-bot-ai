// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QList>
#include <QString>
#include <functional>
#include <optional>

// STORAGE-025 (#750) private test-only hooks: contract C9 (floor override) and the
// tests-stage clarification T1 (advisor 750.38, statement observation). No product
// code calls them, and both are inert while unset. They carry no site key.
namespace subathon::server::detail {

// The C1 kind of one guard entry; `conditional` entries report their inner kind.
// `computed` entries (count, coalesce, CASE, ...) are emitted as is (C3).
enum class GuardKind { id, ref, value, component, document, scalar, bytes, computed };
struct ObservedGuardEntry {
    QString column; // The entry's SQL expression, for example `document` or `count(*)`.
    GuardKind kind{GuardKind::ref};
    std::optional<qsizetype> bound; // The SQL literal N; none for `scalar` and `computed`.
    // A kept entry (750.49 Q3, 750.51; R750I2b-1): main's own guard text stays the value
    // cell and only the stored column's companions are added. `kind` and `bound` describe
    // that existing guard, and its SQL carries no C3 literal for this column.
    bool kept{false};
};
// One executed statement that carries a guard map: its SQL, its actual UTF-8
// width and the main-equivalent width the writer accounts (C5, 750.17).
struct ObservedGuardedStatement {
    QString sql;
    qsizetype real_utf8_bytes{0};
    qsizetype accounted_utf8_bytes{0};
    QList<ObservedGuardEntry> entries;
};
class GuardObservationAccess final {
  public:
    // Called on the writer thread once per guarded statement, before it runs.
    // An empty function stops observing.
    using Observer = std::function<void(const ObservedGuardedStatement &)>;
    static void observe(Observer observer);
};

// C9: SqliteWriter::open refuses with open_failed below this floor. nullopt
// restores the product floor 3.43.0.
struct SqliteVersion {
    int major{0}, minor{0}, patch{0};
};
class SqliteFloorAccess final {
  public:
    static void set(std::optional<SqliteVersion> floor);
};

} // namespace subathon::server::detail
