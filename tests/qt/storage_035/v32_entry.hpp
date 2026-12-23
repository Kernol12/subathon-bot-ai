// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../session_016/v26_entry.hpp"
#include "v31_entry.hpp"

// #1262. Contract §2, MC framing, SC §§4–5 and FS6, independently replayed through v31.
namespace scene_v32 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view id = "scene-drafts-v1";
inline constexpr std::string_view digest =
    "1c6938eb118e9a451555e276850ae52c6b8b818ce467054fb1245ac5956273c9";
inline constexpr std::string_view prefix =
    "a675b1d72398ef2d247e2b2f6b9b0a265588a97b5fe6a7c15ce1b034f200c807";
inline constexpr sd::SealedSuccessorLimits seal{{32, 55, 380, 3'783'363}, {60, 3564, 830, 886'830}};
inline constexpr sd::SuccessorAllowance fresh{229, 8804, 417, 443'438};
inline constexpr qsizetype objects = 5;
inline constexpr std::string_view tables[]{"subathon_scene_drafts", "subathon_scene_revisions"};
// clang-format off
inline constexpr std::string_view statements[]{R"sql(CREATE TABLE subathon_scene_drafts(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 scene_id BLOB NOT NULL CHECK(typeof(scene_id)='blob' AND length(scene_id) BETWEEN 1 AND 65536),
 draft_id BLOB NOT NULL CHECK(typeof(draft_id)='blob' AND length(draft_id) BETWEEN 1 AND 65536),
 head_id BLOB NOT NULL CHECK(typeof(head_id)='blob' AND length(head_id) BETWEEN 1 AND 65536),
 base_id BLOB CHECK(base_id IS NULL OR (typeof(base_id)='blob' AND length(base_id) BETWEEN 1 AND 65536)),
 PRIMARY KEY(installation_ref,scene_id,draft_id),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref),
 FOREIGN KEY(installation_ref,scene_id,draft_id,head_id) REFERENCES subathon_scene_revisions(installation_ref,scene_id,draft_id,revision_id)))sql",
R"sql(CREATE TABLE subathon_scene_revisions(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 scene_id BLOB NOT NULL CHECK(typeof(scene_id)='blob' AND length(scene_id) BETWEEN 1 AND 65536),
 revision_id BLOB NOT NULL CHECK(typeof(revision_id)='blob' AND length(revision_id) BETWEEN 1 AND 65536),
 draft_id BLOB NOT NULL CHECK(typeof(draft_id)='blob' AND length(draft_id) BETWEEN 1 AND 65536),
 parent_id BLOB CHECK(parent_id IS NULL OR (typeof(parent_id)='blob' AND length(parent_id) BETWEEN 1 AND 65536 AND parent_id<>revision_id)),
 content BLOB NOT NULL CHECK(typeof(content)='blob' AND length(content) BETWEEN 1 AND 18874368),
 PRIMARY KEY(installation_ref,scene_id,revision_id),
 UNIQUE(installation_ref,scene_id,draft_id,revision_id),
 FOREIGN KEY(installation_ref,scene_id,draft_id) REFERENCES subathon_scene_drafts(installation_ref,scene_id,draft_id) DEFERRABLE INITIALLY DEFERRED,
 FOREIGN KEY(installation_ref,scene_id,draft_id,parent_id) REFERENCES subathon_scene_revisions(installation_ref,scene_id,draft_id,revision_id)))sql"};
// clang-format on
// Build the frozen predecessor from a stopped S23 (or S27) donor, preserving its rows.
inline void build_v31(const s3::DisposableFile &f, int from = 23) {
    if (from == 23) {
        rates_015::build_v24(f);
        acct_012_v26::build_v25(f);
        access_001a_v27::build_v26(f);
        api_882_v28::build_v27(f);
    }
    if (from != 29)
        twitch_963_v29::build_v28(f);
    if (from != 29)
        session_016_v26::apply_step(f, std::array{twitch_963_v29::statement}, 29,
                                    twitch_963_v29::id, twitch_963_v29::digest);
    session_016_v26::apply_step(f, rule_intake_v30::statements, 30, rule_intake_v30::id,
                                rule_intake_v30::digest);
    session_016_v26::apply_step(f, overlay_v31::statements, 31, overlay_v31::id,
                                overlay_v31::digest);
}
inline void upgrade(const s3::DisposableFile &file) {
    build_v31(file);
    subathon::server::SqliteWriter writer;
    qt_test_support::require(writer.open(file.path(), s3::setup_profile) ==
                                     subathon::server::StorageError::none &&
                                 storage_035_fixture::head(writer) == 31,
                             "Open populated v31");
    s3::expect_current(storage_035_fixture::advance(writer), 32, 1);
}
inline bool owns(const QString &table) {
    return table == rates_015::qtext(tables[0]) || table == rates_015::qtext(tables[1]);
}
inline subathon::server::SqlRows history32() {
    auto rows = overlay_v31::history31();
    rows.append(
        {s3::integer(32), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}

inline QList<QStringList> without_v32(QList<QStringList> rows) {
    QList<QStringList> actual, expected;
    for (int i : {0, 1}) {
        const auto name = rates_015::qtext(tables[i]);
        expected.append({"t:index", "t:sqlite_autoindex_" + name + "_1", "t:" + name, "null"});
        if (i == 1)
            expected.append({"t:index", "t:sqlite_autoindex_" + name + "_2", "t:" + name, "null"});
    }
    for (int i : {0, 1}) {
        const auto n = "t:" + rates_015::qtext(tables[i]);
        expected.append({"t:table", n, n, "t:" + rates_015::qtext(statements[i])});
    }
    for (const auto &r : rows)
        if (owns(r[2].mid(2)))
            actual.append(r);
    qt_test_support::require(actual == expected, "Five exact scene objects");
    rows.removeIf([](const QStringList &r) { return owns(r[2].mid(2)); });
    return rows;
}
} // namespace scene_v32
