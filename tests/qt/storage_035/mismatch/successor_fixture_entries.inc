// SPDX-License-Identifier: GPL-3.0-or-later
// K21 E42, on catalog format 2 (#738): the first step of format2_literals.hpp, then a step whose DDL
// creates "title" where the sealed projection says "label". Equal lengths keep both inspections
// within budget. A separate script derived the digests, prefixes and seals (sections 4, 5 and 8a).
#include "../format2/format2_literals.hpp"
#include "../successor_support.hpp"

namespace subathon::server::detail {
namespace {
const SuccessorCatalog &fixture_successor_catalog() noexcept {
    namespace fx = storage_035_fixture;
    namespace f2 = storage_035_format2;
    static const fx::VariantList list(
        {{1,
          f2::steps[0].id,
          {std::begin(f2::sql_1), std::end(f2::sql_1)},
          {std::begin(f2::objects_1), std::end(f2::objects_1)},
          f2::steps[0].step_sha256_hex,
          f2::steps[0].prefix_sha256_hex},
         {2,
          fx::fixture_a_id,
          {"CREATE TABLE fixture_successor_a(id INTEGER PRIMARY KEY, title TEXT NOT NULL)"},
          {fx::fixture_a_object},
          "cbe5ffcda982ad3c1cbcc0e2d9c58008a8cbc5a44b1e2eb543fb584f9fd38911",
          "9754b69a1e9f56c2054cd1039083660afaec056d6fe14b57b138e6167dcafd24"}},
        {{2, 22, 6, 1'713}, {14, 187, 22, 5'346}}, {}, 2, SuccessorAllowance{18, 187, 13, 2'696});
    return list.catalog;
}
} // namespace
} // namespace subathon::server::detail
