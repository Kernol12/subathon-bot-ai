// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #738: one SHA-256 over every table of a store that has a row: its name, its column descriptions
// and its rows by rowid, each cell with its storage class and bytes. The expected values are
// computed from the stopped v23 stores of the programs of format 1, never from release 1. A table
// without a row is left out. The comparison of the whole schema with the frozen objects covers it,
// and a first row that nobody expects changes the digest.
#include "domain_advance.hpp"

#include <QDataStream>

namespace storage_035_domain {
inline QByteArray table_record(Observer &db, const QByteArray &name, const frozen_v38::Rows &rows) {
    QByteArray out;
    QDataStream to(&out, QIODevice::WriteOnly);
    to.setVersion(QDataStream::Qt_6_0); // big endian
    const auto described = db.rows("SELECT cid,name,type,\"notnull\",dflt_value,pk FROM "
                                   "pragma_table_info('" +
                                   QString(name) + "') ORDER BY cid");
    to << name << quint64(described.size());
    for (const auto &about : described)
        to << qint64(about[0].toLongLong()) << about[1].toString().toUtf8()
           << about[2].toString().toUtf8() << qint64(about[3].toLongLong())
           << (about[4].isNull() ? QByteArray() : about[4].toString().toUtf8())
           << qint64(about[5].toLongLong());
    to << quint64(rows.size());
    for (const auto &row : rows) // the rowid first, then the columns
        for (const auto &cell : row)
            to << quint8(cell.type) << cell.bytes;
    require(to.status() == QDataStream::Ok, "Write the record of " + QString(name));
    return out;
}
inline void expect_digest(const QString &path, const Tables &tables, const QByteArray &expected) {
    Observer db(path);
    QCryptographicHash all(QCryptographicHash::Sha256);
    QStringList each;
    for (const auto &[name, rows] : tables) {
        const auto record = table_record(db, name, rows);
        if (!rows.empty())
            all.addData(record);
        const auto own = QCryptographicHash::hash(record, QCryptographicHash::Sha256).toHex();
        each << QString("%1 %2 %3").arg(QString(name)).arg(rows.size()).arg(QString(own));
    }
    require(all.result().toHex() == expected, "The digest " + all.result().toHex() + " of " + path +
                                                  " is not " + expected + ":\n" + each.join('\n'));
}
} // namespace storage_035_domain
