// SPDX-License-Identifier: GPL-3.0-or-later
// Fixture successor list (contract r5 §8 B2): two synthetic additive entries, v24 and v25,
// under the reserved `fixture-` prefix (943.3). sqlite_successor_entries.cpp includes it in
// place of its production literals only under SUBATHON_SUCCESSOR_FIXTURE_CATALOG, which only
// server_storage_035_fixture defines. Each projection is built once from the sealed v23
// projection plus the fixture objects, in canonical order (943.6). Digests, prefixes and the
// seal are the test author's script-derived literals (B5).
#include "successor_fixture_digests.hpp"

#include <algorithm>
#include <tuple>
#include <vector>

namespace subathon::server::detail {
namespace {
namespace fx = storage_035_fixture;

// The sealed v23 projection plus `added`, sorted by the encoded_objects key.
std::vector<V23SchemaObject> fixture_projection(std::initializer_list<V23SchemaObject> added) {
    const auto base = sqlite_v23_step_data().projection;
    std::vector<V23SchemaObject> projection(base.begin(), base.end());
    projection.insert(projection.end(), added);
    std::ranges::sort(projection, {}, [](const V23SchemaObject &o) {
        return std::tuple{o.type, o.name, o.table_name, o.sql.has_value(),
                          o.sql.value_or(std::string_view{})};
    });
    return projection;
}

constexpr std::string_view fixture_a_sql[]{fx::fixture_a_table};
constexpr std::string_view fixture_b_sql[]{fx::fixture_b_table, fx::fixture_b_index};

const SuccessorCatalog &fixture_successor_catalog() noexcept {
    static const auto p24 = fixture_projection({fx::fixture_a_object});
    static const auto p25 = fixture_projection(
        {fx::fixture_a_object, fx::fixture_b_objects[0], fx::fixture_b_objects[1]});
    static const SuccessorEntry entries[]{
        {24, fx::fixture_a_id, fixture_a_sql, p24, fx::fixture_a_digest, fx::fixture_a_prefix},
        {25, fx::fixture_b_id, fixture_b_sql, p25, fx::fixture_b_digest, fx::fixture_b_prefix}};
    static const SuccessorCatalog catalog{entries,
                                          {{25, 55, 297, 2'387'914}, {19, 197, 1'237, 1'396'174}}};
    return catalog;
}

} // namespace
} // namespace subathon::server::detail
