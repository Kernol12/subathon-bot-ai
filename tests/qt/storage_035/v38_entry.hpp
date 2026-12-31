// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "v37_entry.hpp"
#include "v38_sql.hpp"

// #445. sqlite-scene-publications-v1.md, derived independently from the frozen v1-v37 steps.
namespace scene_publications_v38 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view prefix =
    "111aaf9a1aa19198c2ac77c9c16c75425ae6e17b91450ecb0bf3211d9e692bd5";
inline constexpr sd::SealedSuccessorLimits seal{{38, 55, 408, 5'024'409}, {81, 3564, 898, 952'522}};
inline constexpr sd::SuccessorAllowance fresh{250, 8804, 451, 476'284};
inline constexpr qsizetype objects = 8;
// Build the frozen predecessor from a stopped donor at `from`, preserving its rows.
inline void build_v37(const s3::DisposableFile &f, int from = 23) {
    if (from != 36)
        timer_adjustments_v37::build_v36(f, from);
    session_016_v26::apply_step(f, timer_adjustments_v37::statements, 37, timer_adjustments_v37::id,
                                timer_adjustments_v37::digest);
}
inline void upgrade(const s3::DisposableFile &file) {
    build_v37(file);
    subathon::server::SqliteWriter writer;
    qt_test_support::require(writer.open(file.path(), s3::setup_profile) ==
                                     subathon::server::StorageError::none &&
                                 storage_035_fixture::head(writer) == 37,
                             "Open populated v37");
    s3::expect_current(storage_035_fixture::advance(writer), 38, 1);
}
// Every object of the step names its table.
inline bool owns(const QString &name) { return name == rates_015::qtext(table); }
inline subathon::server::SqlRows history38() {
    auto rows = timer_adjustments_v37::history37();
    rows.append(
        {s3::integer(38), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}

inline QList<QStringList> without_v38(QList<QStringList> rows) {
    const auto name = "t:" + rates_015::qtext(table);
    qsizetype removed = 0;
    const auto drop = [&](const char *type, const QString &object, const QString &sql) {
        removed += rows.removeAll({type, object, name, sql});
    };
    const auto text = [](std::string_view sql) { return "t:" + rates_015::qtext(sql); };
    drop("t:table", name, text(statements[0]));
    for (int i = 1; i <= 4; ++i)
        drop("t:index", "t:sqlite_autoindex_" + name.mid(2) + '_' + QString::number(i), "null");
    drop("t:trigger", name + "_no_update", text(statements[1]));
    drop("t:trigger", name + "_no_delete", text(statements[2]));
    drop("t:trigger", name + "_no_replace", text(statements[3]));
    qt_test_support::require(
        removed == objects &&
            std::ranges::none_of(rows, [](const auto &r) { return owns(r[2].mid(2)); }),
        "Eight exact scene-publication objects");
    return rows;
}
} // namespace scene_publications_v38
