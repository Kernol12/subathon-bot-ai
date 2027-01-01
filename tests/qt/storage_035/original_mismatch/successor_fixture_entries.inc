// SPDX-License-Identifier: GPL-3.0-or-later
// K21 E42. The DDL creates "title", the sealed projection says "label". Equal
// lengths keep both inspections within budget. Seals derived by #1523's derive.py.
#include "../successor_fixture_digests.hpp"
#include "../successor_support.hpp"

namespace subathon::server::detail {
namespace {
const SuccessorCatalog &fixture_successor_catalog() noexcept {
    namespace fx = storage_035_fixture;
    static const fx::VariantList list(
        {{24,
          fx::fixture_a_id,
          {"CREATE TABLE fixture_successor_a(id INTEGER PRIMARY KEY, title TEXT NOT NULL)"},
          {fx::fixture_a_object},
          "4ac450e20d20d9fa290ac0afbe182d9b9199530847acfa36044abbed38acb452",
          "a675ea800e67c9ec2c9dc821d94823bf6a15957fa425c83a68a05d511e03a796"}},
        {{24, 55, 295, 2'230'570}, {14, 187, 644, 701'310}});
    return list.catalog;
}
} // namespace
} // namespace subathon::server::detail
