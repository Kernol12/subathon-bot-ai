// SPDX-License-Identifier: GPL-3.0-or-later
// #1944 part 1: one saved change of the rules of a running event as it has to be stored
// (sqlite-setup-sections-v1.md §5). Every byte is laid out here from that contract, from file F and
// from the RCF1 of API-036 rule 7, never from a result of the program. start_tests.cpp and
// restore_tests.cpp seed it into a stopped store and compare what a save has stored.
#pragma once
#include "fixture.hpp"
#include "start_seed.hpp"

#include <QCryptographicHash>
#include <QMap>
#include <QtEndian>

namespace live_rules {
using namespace api_009a;
namespace seed = api009a_seed;

// Rules without any rule, with the two limits of F.
inline const QByteArray no_rules =
    R"({"maximum_chain_depth":32,"maximum_generated_events":256,"definitions":[]})";

inline QByteArray hex(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}
inline QByteArray u32(quint32 value) {
    QByteArray bytes(4, 0);
    qToBigEndian(value, bytes.data());
    return bytes;
}
// RCF1 of rules without any rule.
inline QByteArray empty_rcf1(const QByteArray &ref, quint32 depth = 32, quint32 events = 256) {
    return "RCF1" + u32(quint32(ref.size())) + ref + u32(depth) + u32(events) + u32(0);
}
// `rules` is the last key of F and of every edit of it.
inline QByteArray rules_of(const QByteArray &file) {
    const auto begin = file.indexOf("\"rules\": ") + 9;
    return file.sliced(begin, file.lastIndexOf('}') - 1 - begin);
}
// The version R or L of a file.
inline QByteArray version_of(const QByteArray &file) {
    return "server-file/" + file.sliced(file.indexOf("\"revision\": ") + 12, 1) + '/' + hex(file);
}

// One live row and its three retained values, each of which a row can change before it is stored.
struct Live {
    QByteArray rules, file, ref, rcf1;
    qint64 revision = 1, utc = 1000;
    QByteArray file_key = ref + "/file", context = "empty-" + hex(ref), text = "empty.v1",
               link = ref;
};
// `start` is the file of the Start, and `rules` have no rule.
inline Live live(const QByteArray &start, qint64 revision = 1, const QByteArray &rules = no_rules) {
    const auto file = edit(start, rules_of(start), rules);
    const auto ref = version_of(file);
    return {rules, file, ref, empty_rcf1(ref), revision};
}

// What a store holds of all this. An absent value has an empty key.
struct Records {
    SqlRows rows;
    QMap<QByteArray, QByteArray> configurations;
    QMap<QByteArray, QByteArrayList> contexts;
    bool operator==(const Records &) const = default;

    void add(const Live &x) {
        rows += SqlRow{QByteArray("I"), x.revision, "text", x.rules, QByteArray("A"), x.utc};
        configurations.insert({{x.ref, x.rcf1}, {x.file_key, x.file}});
        contexts.insert(x.context, {x.text, x.link});
        configurations.remove({});
        contexts.remove({});
    }
};
// Through a connection of its own, also beside an idle writer.
inline Records records(const QString &db) {
    Records out;
    sql::Observer store(db);
    out.rows = store.rows("SELECT installation_ref,revision,typeof(document),CAST(document AS BLOB)"
                          ",account_ref,saved_utc_ms FROM subathon_setup_sections WHERE "
                          "section='live_rules' ORDER BY revision");
    for (const auto &row : store.rows("SELECT * FROM subathon_retained_configurations"))
        out.configurations.insert(row[0].toByteArray(), row[1].toByteArray());
    for (const auto &row : store.rows("SELECT * FROM subathon_retained_contexts"))
        out.contexts.insert(row[0].toByteArray(), {row[1].toByteArray(), row[2].toByteArray()});
    return out;
}
inline Records stored_image(const QByteArray &image) {
    Rig r;
    Rig::write(r.db, image);
    return records(r.db);
}
// Stores `x` on the stopped store without the program and without any check, so that a row can
// leave out each value with an empty key.
inline void store(const QString &db, const Live &x) {
    const auto blob = [](const QByteArray &bytes) -> QByteArray {
        return "X'" + bytes.toHex() + "'";
    };
    QStringList sql{"INSERT INTO subathon_setup_sections VALUES(X'49','live_rules'," +
                    QByteArray::number(x.revision) + ",CAST(" + blob(x.rules) + " AS TEXT),X'41'," +
                    QByteArray::number(x.utc) + ')'};
    for (const auto &[key, bytes] : {std::pair{x.ref, x.rcf1}, {x.file_key, x.file}})
        if (!key.isEmpty())
            sql += "INSERT INTO subathon_retained_configurations VALUES(" + blob(key) + ',' +
                   blob(bytes) + ')';
    if (!x.context.isEmpty())
        sql += "INSERT INTO subathon_retained_contexts VALUES(" + blob(x.context) + ',' +
               blob(x.text) + ',' + (x.link.isEmpty() ? QByteArray("NULL") : blob(x.link)) + ')';
    sql::corrupt(db, sql);
}
} // namespace live_rules
