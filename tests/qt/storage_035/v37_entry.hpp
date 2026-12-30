// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "v36_entry.hpp"
#include "v37_sql.hpp"

// #1588. sqlite-timer-adjustments-v1.md, derived independently from the frozen v1-v36 steps.
namespace timer_adjustments_v37 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view prefix =
    "622c34b186951b396a1b3d88429f7de6fa9f03a152e6de1d59c938858fb8e649";
inline constexpr sd::SealedSuccessorLimits seal{{37, 55, 400, 4'808'421}, {76, 3564, 880, 933'544}};
inline constexpr sd::SuccessorAllowance fresh{245, 8804, 442, 466'795};
inline constexpr qsizetype objects = 6;
// Build the frozen predecessor from a stopped donor at `from`, preserving its rows.
inline void build_v36(const s3::DisposableFile &f, int from = 23) {
    if (from != 35)
        restore_review_v36::build_v35(f, from);
    session_016_v26::apply_step(f, restore_review_v36::statements, 36, restore_review_v36::id,
                                restore_review_v36::digest);
}
inline void upgrade(const s3::DisposableFile &file) {
    build_v36(file);
    subathon::server::SqliteWriter writer;
    qt_test_support::require(writer.open(file.path(), s3::setup_profile) ==
                                     subathon::server::StorageError::none &&
                                 storage_035_fixture::head(writer) == 36,
                             "Open populated v36");
    s3::expect_current(storage_035_fixture::advance(writer), 37, 1);
}
// Every object of the step names its table.
inline bool owns(const QString &name) { return name == rates_015::qtext(table); }
inline subathon::server::SqlRows history37() {
    auto rows = restore_review_v36::history36();
    rows.append(
        {s3::integer(37), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}

inline QList<QStringList> without_v37(QList<QStringList> rows) {
    const auto name = "t:" + rates_015::qtext(table);
    qsizetype removed = 0;
    const auto drop = [&](const char *type, const QString &object, const QString &sql) {
        removed += rows.removeAll({type, object, name, sql});
    };
    const auto text = [](std::string_view sql) { return "t:" + rates_015::qtext(sql); };
    drop("t:table", name, text(statements[0]));
    drop("t:index", "t:sqlite_autoindex_" + name.mid(2) + "_1", "null");
    drop("t:index", name + "_latest", text(statements[1]));
    drop("t:trigger", name + "_no_update", text(statements[2]));
    drop("t:trigger", name + "_no_delete", text(statements[3]));
    drop("t:trigger", name + "_no_replace", text(statements[4]));
    qt_test_support::require(
        removed == objects &&
            std::ranges::none_of(rows, [](const auto &r) { return owns(r[2].mid(2)); }),
        "Six exact timer-adjustment objects");
    return rows;
}
} // namespace timer_adjustments_v37
