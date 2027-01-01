// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "fixture.hpp"
#include <QCryptographicHash>

// Rows of published scenes (#445), written by hand. No product code makes or reads them here.
namespace scene_sql {
// §3, empty forest: revision 0 with the browser scene of
// schemas/http/api-v1/examples/scene-frozen.json.
inline QByteArray browser(char scene) {
    using namespace Qt::Literals::StringLiterals;
    return "SCD\1\0\0\0\032subathon.scene-document.v1\0\0\0\1"_ba + scene +
           QByteArray::fromHex("00000001 30 00000000 00000001 01 00000000 00000004 31393230"
                               "00000004 31303830 00 00000003 302e35 00000003 302e35 01"
                               "00000000 00000000 00000000 00000000 00000000");
}
// Draft 0 with its revision 0, the published pair of `scene`. It sorts before D and A.
inline void append_source(Tables &rows, char scene = 'S') {
    const QByteArray i("I"), s(1, scene), zero("0");
    rows.first.append(SqlRow{i, s, zero, zero, QVariant{}});
    rows.second.append(SqlRow{i, s, zero, zero, QVariant{}, browser(scene)});
}
// The row of L, or of M after L, in the column order of the schema. A later ordinal has an
// earlier time.
inline SqlRow publication(int ordinal, char scene = 'S', bool next = false) {
    const QByteArray s(1, scene), l("L\0x", 3), m("L\0y", 3), id = next ? m : l;
    auto frozen = QByteArray(
        R"({"version":"subathon.overlay-scene.v1","publication":{"kind":"publication",)"
        R"("modelVersion":"subathon.scene-document.v1","sceneId":"@S","publicationId":"@P",)"
        R"("targetRevisionId":"30"},"content":{"modelVersion":"subathon.scene-document.v1",)"
        R"("sceneId":"@S","revisionId":"30","label":"","intendedOutputs":["browser"],)"
        R"("requiredFeatures":[],"canvas":{"width":"1920","height":"1080","fit":"aspect-fit",)"
        R"("alignX":"0.5","alignY":"0.5","clip":true},"roots":[],"nodes":[],"styles":[],)"
        R"("externalReferences":[],"mediaAttachments":[]},"bindings":{"version":)"
        R"("subathon.scene-bindings-conditions-timeline.v1","definitions":[]},"assets":)"
        R"({"version":"subathon.scene-assets-packages.v1","revisions":[]}})");
    frozen.replace("@S", s.toHex()).replace("@P", id.toHex());
    SqlRow row{qlonglong(ordinal), QByteArray("I"), s, id, QByteArray("0"), qlonglong(1)};
    row << QByteArray("0") << QVariant{} << (next ? QVariant(l) : QVariant{}) << QByteArray("U")
        << "P" + QByteArray::number(ordinal) << QByteArray::fromHex("0000000000000001")
        << qlonglong(10 - ordinal) << qlonglong(0) << qlonglong(680)
        << QCryptographicHash::hash(frozen, QCryptographicHash::Sha256) << frozen;
    return row;
}
inline QString insert(const QString &table, const SqlRow &row) {
    QStringList values;
    for (const auto &value : row)
        if (value.isNull())
            values << "NULL";
        else if (value.metaType() == QMetaType::fromType<QByteArray>())
            values << "X'" + QString::fromLatin1(value.toByteArray().toHex()) + "'";
        else
            values << value.toString();
    return "INSERT INTO subathon_scene_" + table + " VALUES(" + values.join(',') + ")";
}
// One transaction beside the idle writer of `path`, with foreign keys on.
inline void write(const QString &path, const QStringList &inserts) {
    raw::Observer file(path);
    file.rows("PRAGMA foreign_keys=ON");
    require(file.rows("PRAGMA foreign_keys").at(0).at(0).toInt() == 1, "Foreign keys are on");
    file.rows("BEGIN IMMEDIATE");
    for (const auto &sql : inserts)
        file.rows(sql);
    file.rows("COMMIT");
}
// Publishes L with its draft and revision, or M after L, as `ordinal` of the store.
inline void publish(Store &db, int ordinal, char scene = 'S', bool next = false) {
    Tables source;
    append_source(source, scene);
    QStringList sql;
    if (!next)
        sql << insert("revisions", source.second[0]) << insert("drafts", source.first[0]);
    write(db.path, sql << insert("publications", publication(ordinal, scene, next)));
}
// The three scene tables hold exactly these rows.
inline void kept(Store &db, const Tables &rows, const SqlRows &publications) {
    require(same(db.rows(), rows), "Exact draft and revision rows");
    require(same({db.sql("SELECT * FROM subathon_scene_publications ORDER BY ordinal"), {}},
                 {publications, {}}),
            "Exact publication rows");
}
} // namespace scene_sql
