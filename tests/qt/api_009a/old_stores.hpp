// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738: genuine stores of catalog format 1 for the refusals of the program. Any store that has the
// objects of version 38 gets the header and the first history rows of format 1, from the
// independent literals of storage_035 and never from the shipped list.
#include "../access_001a/v27_entry.hpp"
#include "../acct_012/v26_entry.hpp"
#include "../api_882/v28_entry.hpp"
#include "../storage_035/v38_entry.hpp"

namespace api_009a {
inline QStringList to_format_1(int version = 38) {
    QStringList sql{"UPDATE subathon_catalog SET catalog_format=1",
                    "DELETE FROM subathon_migration_history"};
    for (const auto &row : scene_publications_v38::history38().first(version))
        sql << QString("INSERT INTO subathon_migration_history VALUES(%1,'%2',X'%3')")
                   .arg(row[0].toString(), row[1].toString(),
                        QString::fromLatin1(row[2].toByteArray().toHex()));
    return sql;
}
// Version 37 as its own server left it: without the one table of version 38.
inline QStringList to_format_1_v37() {
    return to_format_1(37) + QStringList{"DROP TABLE subathon_scene_publications"};
}
} // namespace api_009a
