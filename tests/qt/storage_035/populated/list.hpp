// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738: a list of catalog format 2 with every relation of release 1 and three reserved IDs, for the
// fixture list and lifecycle rows of server_storage_035_fixture. Version 1 has the frozen objects
// and the four seeds under the ID fixture-bootstrap-v1, the versions 2 and 3 are the steps a and b
// of successor_fixture_digests.hpp. It names no release, so its stores are never routed. A separate
// script derived every digest, prefix and seal from migration-catalog-v1.md and
// sqlite-successor-catalog-v1.md (sections 4, 5 and 8a), never from the program.
#include "../frozen_v38_compare.hpp"
#include "../successor_fixture_digests.hpp"
#include "../successor_support.hpp"
#include "../v38_entry.hpp"

namespace storage_035_populated {
namespace sd = subathon::server::detail;
using namespace storage_035_fixture;

inline constexpr auto id_1 = "fixture-bootstrap-v1";
inline constexpr auto digest_1 = "8c7b143cee995481310a329906bd5043f379f08f05d09d19d96cf3709ad1fda1";
inline constexpr auto digest_2 = "9a0020b490c5c81e76f0fe6aebe933c23a92d6227e48a866a32657e3ac7b817c";
inline constexpr auto digest_3 = "72c23534f389ebd9dcb065c57e30831a3ed74437ebc0dcf0253b2ca83778368b";
inline constexpr auto prefix_1 = "162a7e52df1abca5a85484c6314ccea4a819919e3b5a165c0dbd4c53c0c44f99";
inline constexpr auto prefix_2 = "f3a514ff3c165f1a126f5710846e97570096316daa72b20ca1ef9585e39a19e5";
inline constexpr auto prefix_3 = "310da1c05800efaf62b2413c88798f55c6926563f46b96d02cb72e4ca95e0810";
// 408, 409 and 411 objects. The advance costs 12 + 2 + 3 statements and two inspections of 417 rows
// and 472,096 bytes, a new store 4 + 3 + 196 + 2 + 3 + 6 statements and 2 + 417 rows.
inline constexpr sd::SealedSuccessorLimits sealed{{3, 32, 411, 821'829}, {17, 196, 834, 944'192}};
inline constexpr sd::SuccessorAllowance fresh{214, 8'804, 419, 472'119};

// The three steps, each with its own objects, for the list and its variants. Version 1 has the
// pinned objects and the 195 statements. The entries only view these texts.
inline std::vector<EntrySpec> specs() {
    static const auto reference = frozen_v38::read_reference(
        SUBATHON_FIXTURE_DIRECTORY "/frozen_v38.jsonl", text(scene_publications_v38::digest),
        text(scene_publications_v38::prefix));
    static const auto statements =
        frozen_v38::release_statements(reference.objects).join(QChar(0)).toUtf8().split('\0');
    const auto view = [](const QByteArray &b) { return std::string_view(b.data(), b.size()); };
    EntrySpec first{1, id_1, {}, {}, digest_1, prefix_1};
    for (const auto &sql : statements)
        first.statements.push_back(view(sql));
    for (const auto &o : reference.objects)
        first.added.push_back({view(o[0].bytes), view(o[1].bytes), view(o[2].bytes),
                               o[3].type == 'n' ? std::nullopt : std::optional{view(o[3].bytes)}});
    return {first,
            {2, fixture_a_id, {fixture_a_table}, {fixture_a_object}, digest_2, prefix_2},
            {3,
             fixture_b_id,
             {fixture_b_table, fixture_b_index},
             {std::begin(fixture_b_objects), std::end(fixture_b_objects)},
             digest_3,
             prefix_3}};
}

// The list that the leaf of this program returns. main() prepares it before any use, also in the
// child process of writer_open_probe.hpp, and a failure ends the program there.
inline const sd::SuccessorCatalog *prepared = nullptr;
inline void prepare() {
    static const VariantList list(specs(), sealed, {}, 2, fresh);
    prepared = &list.catalog;
}
} // namespace storage_035_populated
