// SPDX-License-Identifier: GPL-3.0-or-later
// #1944: one saved change of the rules of a running event as it has to be stored
// (sqlite-setup-sections-v1.md §5). Every byte is laid out here from that contract, from file F and
// from the RCF1 of API-036 rule 7, never from a result of the program. start_tests.cpp and
// restore_tests.cpp seed it into a stopped store and compare what a save has stored. For the new
// arrivals see live_arrival_cases.hpp.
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
// The value of `rules`, wherever this key stands. No text in these files has a brace.
inline QByteArray rules_of(const QByteArray &file) {
    const auto begin = file.indexOf("\"rules\": {") + 9;
    auto end = begin;
    for (int depth = 0; end == begin || depth; ++end)
        depth += (file.at(end) == '{') - (file.at(end) == '}');
    return file.sliced(begin, end - begin);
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
// `start` is the file of the Start. The RCF1 is that of `rules` without any rule.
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
// Makes the started event of a stopped store Ready, which the program never stores. Only the
// lifecycle of the head changes, in its column and in its SAS1 document. The fields before it are
// walked by hand, and the phase and the two times behind it show that the walk ends there.
inline void make_ready(const QString &db) {
    const QString where = " WHERE token=(SELECT token FROM subathon_app_head)";
    const auto read = [&] {
        return sql::Observer(db).rows("SELECT * FROM subathon_app_states" + where);
    };
    auto rows = read();
    require(rows.size() == 1 && rows[0].size() == 11, "PREREQUISITE: one head");
    auto &row = rows[0]; // Column 2 is the document, and 4 to 7 are these four fields.
    auto document = row[2].toByteArray();
    qsizetype at = 4; // Behind "SAS1".
    const auto count = [&] {
        const auto value = qFromBigEndian<quint32>(document.sliced(at, 4).constData());
        at += 4;
        return qsizetype(value);
    };
    const auto text = [&] {
        const auto size = count();
        at += size;
    };
    text(); // The configuration.
    if (document.at(at++))
        text(); // The basis.
    text();     // The clock lineage.
    text();     // The observation.
    at += 8;    // Its UTC.
    const auto steps = count();
    at += steps * 17; // Elapsed time, UTC and pause of each step.
    text();           // The policy.
    const auto active =
        QByteArray("\1\0", 2) + u32(0) + u32(row[6].toUInt()) + u32(0) + u32(row[7].toUInt());
    require(document.startsWith("SAS1") && document.mid(at, active.size()) == active &&
                row[4] == 1 && row[5] == 0,
            "PREREQUISITE: the head is Active in Main");
    document[at] = 0;
    row[2] = document;
    row[4] = 0;
    sql::corrupt(db, {"UPDATE subathon_app_states SET lifecycle=0,document=X'" + document.toHex() +
                      '\'' + where});
    require(read() == rows, "PREREQUISITE: only the lifecycle has changed");
}
} // namespace live_rules
