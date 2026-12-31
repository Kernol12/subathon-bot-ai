// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738. The stored reference of a fresh v38 store: the strict reader of
// tests/fixtures/frozen_v38.jsonl and its three separate comparisons (objects, seeds, header with
// history). Each names every difference by its place, never by a count or a hash. The objects and
// the seeds of this file are never changed by the merging; the header and the history are replaced
// only in the reviewed pull request that switches the format.
#include "../support/sqlite_test_support.hpp"

#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>
#include <algorithm>
#include <map>
#include <tuple>
#include <vector>

namespace frozen_v38 {
using qt_test_support::require;

// The merged revision that wrote the store, and the hash of the stored file.
inline constexpr auto source_commit = "0c49fac53553c987b616b80c275be4490571561f";
inline constexpr auto file_sha256 =
    "b5f182107e97037b85074b87a2f813bafd47cbcf763920ed5b10300e6652d87f";

// One SQLite value: its storage class, 'n' (NULL), 'i' (decimal text), 't' or 'b', and its bytes.
// The order is the catalog's: NULL before text, then unsigned bytes.
struct Cell {
    char type{'n'};
    QByteArray bytes;
    auto operator<=>(const Cell &) const = default;
};
using Row = std::vector<Cell>;
using Rows = std::vector<Row>;

struct Contents {
    Rows objects;                      // type, name, tbl_name, sql, in catalog order
    std::map<QByteArray, Rows> tables; // application tables; the file lists only the seeds
    Rows header, history;
    bool operator==(const Contents &) const = default;
};

// Two unequal values: text by its first differing byte, everything else in full.
inline QString difference(const Cell &actual, const Cell &expected) {
    if (actual.type == 't' && expected.type == 't') {
        const auto at =
            std::ranges::mismatch(actual.bytes, expected.bytes).in1 - actual.bytes.begin();
        return QString(" differs at byte %1: found %2, expected %3")
            .arg(QString::number(at), QDebug::toString(actual.bytes.mid(at, 12)),
                 QDebug::toString(expected.bytes.mid(at, 12)));
    }
    const auto show = [](const Cell &cell) {
        const auto bytes = cell.type == 'b' ? cell.bytes.toHex() : cell.bytes;
        return cell.type == 'n' ? QStringLiteral("NULL")
                                : QChar(cell.type) + QString::fromUtf8(' ' + bytes);
    };
    return ": found " + show(actual) + ", expected " + show(expected);
}

// Comparison 1: every object by type and name, then its table and its exact SQL.
inline QStringList compare_objects(const Contents &actual, const Contents &expected) {
    QStringList out;
    const auto key = [](const Row &o) { return std::tie(o[0], o[1]); };
    const auto label = [](const Row &o) {
        return QString::fromUtf8(o[0].bytes + ' ' + o[1].bytes);
    };
    const auto alone = [&](const Row &o, const char *what) {
        out << label(o) + (o[3].type == 'n' ? " (sql NULL)" : " (with sql)") + what;
    };
    auto a = actual.objects.begin(), e = expected.objects.begin();
    const auto a_end = actual.objects.end(), e_end = expected.objects.end();
    while (a != a_end || e != e_end) {
        if (e == e_end || (a != a_end && key(*a) < key(*e))) {
            alone(*a++, " is not in the reference");
        } else if (a == a_end || key(*e) < key(*a)) {
            alone(*e++, " is missing");
        } else {
            if ((*a)[2] != (*e)[2])
                out << label(*e) + ": tbl_name" + difference((*a)[2], (*e)[2]);
            if ((*a)[3] != (*e)[3])
                out << label(*e) + ": sql" + difference((*a)[3], (*e)[3]);
            ++a, ++e;
        }
    }
    return out;
}

// Rows by position and every column by storage class and bytes; `where` ends before the number.
inline QStringList compare_rows(const QString &where, const Rows &actual, const Rows &expected,
                                const QStringList &columns = {}) {
    QStringList out;
    for (std::size_t r = 0; r < std::max(actual.size(), expected.size()); ++r) {
        const auto row = where + QString::number(r + 1);
        if (r >= actual.size() || r >= expected.size()) {
            out << row + (r >= actual.size() ? " is missing" : " is not in the reference");
            continue;
        }
        require(actual[r].size() == expected[r].size(), row + ": column count");
        for (std::size_t c = 0; c < expected[r].size(); ++c)
            if (actual[r][c] != expected[r][c])
                out << QString("%1 column %2 %3")
                               .arg(row)
                               .arg(c + 1)
                               .arg(columns.value(qsizetype(c)))
                               .trimmed() +
                           difference(actual[r][c], expected[r][c]);
    }
    return out;
}

// Comparison 2: the stored seeds; every other application table is empty.
inline QStringList compare_seeds(const Contents &actual, const Contents &expected) {
    QStringList out;
    auto seeds = expected.tables;
    for (const auto &[name, rows] : actual.tables) {
        out += compare_rows("seed " + QString::fromUtf8(name) + " row ", rows, seeds[name]);
        seeds.erase(name);
    }
    for (const auto &[name, rows] : seeds)
        out << "seed table " + QString::fromUtf8(name) + " is missing";
    return out;
}

// Comparison 3: the catalog header and the history, whose row number is its version.
inline QStringList compare_catalog(const Contents &actual, const Contents &expected) {
    return compare_rows("header row ", actual.header, expected.header,
                        {"singleton", "catalog_format", "store_identity"}) +
           compare_rows("history version ", actual.history, expected.history,
                        {"version", "migration_id", "content_sha256"});
}

// Reads the stored file, never writes it: pinned bytes, one canonical JSON array per LF line, and
// one meta record, 408 objects, one header, 38 history rows and four seeds in this order.
inline Contents read_reference(const QString &path, const QString &digest, const QString &prefix) {
    QFile file(path);
    require(!path.isEmpty() && file.open(QIODevice::ReadOnly), "Open the stored reference");
    const auto bytes = file.readAll();
    require(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() == file_sha256,
            "The stored reference has its pinned hash");
    const auto lines = bytes.chopped(1).split('\n');
    require(bytes.endsWith('\n') && lines.size() == 452, "452 records, each ended by LF");
    Contents out;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto record = QJsonDocument::fromJson(lines[i]).array();
        const auto tag = record.first().toString();
        require(QJsonDocument(record).toJson(QJsonDocument::Compact) == lines[i] &&
                    tag == (i == 0     ? "frozen-store"
                            : i <= 408 ? "object"
                            : i == 409 ? "header"
                            : i <= 447 ? "history"
                                       : "seed"),
                QString("Record %1 is canonical and in its place").arg(i + 1));
        if (i == 0) {
            require(record == QJsonArray{tag, 1, 38, source_commit, digest, prefix},
                    "Format 1, version 38, its commit, step digest and prefix");
            continue;
        }
        Row row;
        for (auto c = record.begin() + 1; c != record.end(); ++c) {
            // A tagged value; the names and the SQL of an object are plain text.
            const auto pair = c->isString() ? QJsonArray{"t", *c} : c->toArray();
            const auto type = pair.at(0).toString();
            const auto text = pair.at(1).toString().toUtf8();
            require(c->isNull() ||
                        (pair.size() == 2 && (type == "i" || type == "t" || type == "b")),
                    QString("Record %1 holds known values").arg(i + 1));
            row.push_back(c->isNull() ? Cell{}
                                      : Cell{type.at(0).toLatin1(),
                                             type == "b" ? QByteArray::fromHex(text) : text});
        }
        require(row.size() == (tag == "object" ? 4u : 3u) || (tag == "seed" && row.size() > 2),
                "The column count");
        if (tag == "seed")
            out.tables[row[0].bytes].emplace_back(row.begin() + 1, row.end());
        else
            (tag == "object"   ? out.objects
             : tag == "header" ? out.header
                               : out.history)
                .push_back(std::move(row));
    }
    return out;
}
} // namespace frozen_v38
