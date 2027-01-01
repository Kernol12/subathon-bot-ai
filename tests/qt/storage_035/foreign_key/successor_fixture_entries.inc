// SPDX-License-Identifier: GPL-3.0-or-later
// #738 (738.45): the first step of format2_literals.hpp, then a step whose last statement refers to
// a clock row that only the store can have. Both references are deferred, so the statement and the
// append run, and the last inspection is the first to see a missing parent. A separate script
// derived the digests, prefixes and seals (sections 4, 5 and 8a).
#include "../format2/format2_literals.hpp"
#include "../successor_support.hpp"

namespace subathon::server::detail {
namespace {
const SuccessorCatalog &fixture_successor_catalog() noexcept {
    namespace fx = storage_035_fixture;
    namespace f2 = storage_035_format2;
    static constexpr std::string_view
        child = "fixture_foreign_child",
        ddl = "CREATE TABLE fixture_foreign_child(id INTEGER PRIMARY KEY, clock_id INTEGER NOT "
              "NULL REFERENCES fixture_clock(id) DEFERRABLE INITIALLY DEFERRED, version INTEGER "
              "NOT NULL REFERENCES subathon_migration_history(version) DEFERRABLE INITIALLY "
              "DEFERRED)";
    static const fx::VariantList list(
        {{1,
          f2::steps[0].id,
          {std::begin(f2::sql_1), std::end(f2::sql_1)},
          {std::begin(f2::objects_1), std::end(f2::objects_1)},
          f2::steps[0].step_sha256_hex,
          f2::steps[0].prefix_sha256_hex},
         {2,
          "fixture-foreign-key-v1",
          {ddl, "INSERT INTO fixture_foreign_child VALUES (1, 2, 2)"},
          {{"table", child, child, ddl}},
          "a9141f6c144bf74a8c0ced0b656ebe145e608dfdd4b3d347c93a4a3c668a822a",
          "9b77b50cc11589ccc51936046c396780f2e9f0a28cea41b06c1c9343a30274c0"}},
        {{2, 22, 6, 2'107}, {15, 247, 22, 6'042}}, {}, 2, SuccessorAllowance{19, 247, 13, 3'044});
    return list.catalog;
}
} // namespace
} // namespace subathon::server::detail
