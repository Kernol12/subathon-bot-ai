// SPDX-License-Identifier: GPL-3.0-or-later
// #738: the list of the five RULES-007 programs of catalog format 2 (K23 of
// sqlite-successor-catalog-v1.md). Release 1 has the rates relation and the 18 statements of
// RULES-007, so the two later steps add only the synthetic owner tables of rule_chain_vn_ddl.hpp:
// the effects in version 2, and the modifiers, jobs and groups in version 3. A separate script
// derived every digest, prefix and seal from migration-catalog-v1.md, the sections 4, 5 and 8a of
// the contract, the frozen objects, the four seeds and the statements, never from the program.
#include "../successor/rule_chain_vn_ddl.hpp"

#include <algorithm>
#include <array>
#include <tuple>
#include <vector>

namespace subathon::server::detail {
namespace {
// The heads that verified_release accepts here, each pinned apart from the entries. Version 2
// governs but is no release.
constexpr SuccessorIdentity rules_releases[]{
    release_v1_identity,
    {3, "fixture-rules-owners",
     "a61b676bd1d67b5f976ade7d8ed92e11e97d3be7db69b0887cd68add5eccdfaf"}};

using Objects = std::vector<V23SchemaObject>;
// The earlier objects and the new tables, which have no index, in the order of the catalog.
Objects with_tables(std::span<const V23SchemaObject> earlier,
                    std::initializer_list<V23SchemaObject> added) {
    Objects all(earlier.begin(), earlier.end());
    all.insert(all.end(), added);
    std::ranges::sort(all, {}, [](const V23SchemaObject &o) {
        return std::tuple{o.type, o.name, o.table_name, o.sql.has_value(),
                          o.sql.value_or(std::string_view{})};
    });
    return all;
}

const SuccessorCatalog &domain_catalog(const SuccessorEntry &release) {
    static constexpr std::span<const std::string_view> sql =
        rules_007_successor::synthetic_statements;
    static const Objects second = with_tables(
        release.projection, {{"table", "rules007_effects", "rules007_effects", sql[0]}});
    static const Objects third =
        with_tables(second, {{"table", "rules007_modifiers", "rules007_modifiers", sql[1]},
                             {"table", "rules007_jobs", "rules007_jobs", sql[2]},
                             {"table", "rules007_groups", "rules007_groups", sql[3]}});
    static const std::array<SuccessorEntry, 3> entries{
        release,
        SuccessorEntry{2, "fixture-rules-effects", sql.first(1), second,
                       "915726f15feff7ccaf9296cf31b042a128307c8938f98db493ef0a9f4f98b319",
                       "9d17a755a7e5f24f856d2d533510706f4508ca7e9501776af556ebcb2f73a19e"},
        SuccessorEntry{3, "fixture-rules-owners", sql.subspan(1), third,
                       "a61b676bd1d67b5f976ade7d8ed92e11e97d3be7db69b0887cd68add5eccdfaf",
                       "55b77648c260b52b33017750dd19cf21cae7419ba03abadbea4c05d075d5702d"}};
    // 408, 409 and 412 objects. The advance costs 12 + 2 + 4 statements and two inspections of 418
    // rows and 472,412 bytes, a new store 4 + 3 + 196 + 2 + 4 + 6 statements and 2 + 418 rows.
    static const SuccessorCatalog catalog{entries,
                                          {{3, 21, 412, 822'068}, {18, 187, 836, 944'824}},
                                          SuccessorAllowance{215, 8'804, 420, 472'435},
                                          2,
                                          rules_releases};
    return catalog;
}
} // namespace
} // namespace subathon::server::detail
