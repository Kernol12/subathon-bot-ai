// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738: the domain list, release 1 of the program followed by two additive synthetic steps. Two
// programs of api_009a compile the leaf with it (domain/successor_fixture_entries.inc), and their
// tests compare it with these literals. A separate script derived every digest, prefix and seal
// from migration-catalog-v1.md, sqlite-successor-catalog-v1.md (sections 4, 5 and 8a), the frozen
// objects, the four seeds and the statements below, never from the program.
#include "sqlite_successor_catalog.hpp"

#include <algorithm>
#include <array>
#include <tuple>
#include <vector>

namespace storage_035_domain {
namespace sd = subathon::server::detail;
using Object = sd::V23SchemaObject;
using Sql = std::string_view;

inline constexpr Sql a = "fixture_domain_a", b = "fixture_domain_b", c = "fixture_domain_c";
// Version 2 adds the table a.
inline constexpr Sql sql_2[]{"CREATE TABLE fixture_domain_a(ref BLOB PRIMARY KEY NOT NULL "
                             "CHECK(typeof(ref)='blob'), label TEXT NOT NULL)"};
// Version 3 adds b with its index and three triggers, then c with its three triggers.
inline constexpr Sql sql_3[]{
    "CREATE TABLE fixture_domain_b(ref BLOB PRIMARY KEY NOT NULL REFERENCES fixture_domain_a(ref), "
    "revision INTEGER NOT NULL CHECK(revision>0), delta INTEGER)",
    "CREATE INDEX fixture_domain_b_latest ON fixture_domain_b(revision DESC,ref)",
    "CREATE TRIGGER fixture_domain_b_no_update BEFORE UPDATE ON fixture_domain_b BEGIN SELECT "
    "RAISE(ABORT,'fixture_domain_b → update'); END",
    "CREATE TRIGGER fixture_domain_b_no_delete BEFORE DELETE ON fixture_domain_b BEGIN SELECT "
    "RAISE(ABORT,'fixture_domain_b → delete'); END",
    "CREATE TRIGGER fixture_domain_b_no_replace BEFORE INSERT ON fixture_domain_b WHEN "
    "EXISTS(SELECT 1 FROM fixture_domain_b WHERE ref=NEW.ref) BEGIN SELECT "
    "RAISE(ABORT,'fixture_domain_b → replace'); END",
    "CREATE TABLE fixture_domain_c(ordinal INTEGER PRIMARY KEY CHECK(ordinal>0), scene BLOB NOT "
    "NULL, publication BLOB NOT NULL, revision BLOB NOT NULL, operation BLOB NOT NULL, "
    "UNIQUE(scene,ordinal), UNIQUE(scene,publication), UNIQUE(scene,publication,revision), "
    "UNIQUE(operation))",
    "CREATE TRIGGER fixture_domain_c_no_update BEFORE UPDATE ON fixture_domain_c BEGIN SELECT "
    "RAISE(ABORT,'fixture_domain_c → update'); END",
    "CREATE TRIGGER fixture_domain_c_no_delete BEFORE DELETE ON fixture_domain_c BEGIN SELECT "
    "RAISE(ABORT,'fixture_domain_c → delete'); END",
    "CREATE TRIGGER fixture_domain_c_no_replace BEFORE INSERT ON fixture_domain_c WHEN "
    "EXISTS(SELECT 1 FROM fixture_domain_c WHERE ordinal=NEW.ordinal OR operation=NEW.operation) "
    "BEGIN SELECT RAISE(ABORT,'fixture_domain_c → replace'); END"};

// What each step adds to sqlite_schema, in the catalog's order. SQLite makes the indexes without
// SQL.
inline constexpr Object objects_2[]{
    {"index", "sqlite_autoindex_fixture_domain_a_1", a, std::nullopt}, {"table", a, a, sql_2[0]}};
inline constexpr Object objects_3[]{
    {"index", "fixture_domain_b_latest", b, sql_3[1]},
    {"index", "sqlite_autoindex_fixture_domain_b_1", b, std::nullopt},
    {"index", "sqlite_autoindex_fixture_domain_c_1", c, std::nullopt},
    {"index", "sqlite_autoindex_fixture_domain_c_2", c, std::nullopt},
    {"index", "sqlite_autoindex_fixture_domain_c_3", c, std::nullopt},
    {"index", "sqlite_autoindex_fixture_domain_c_4", c, std::nullopt},
    {"table", b, b, sql_3[0]},
    {"table", c, c, sql_3[5]},
    {"trigger", "fixture_domain_b_no_delete", b, sql_3[3]},
    {"trigger", "fixture_domain_b_no_replace", b, sql_3[4]},
    {"trigger", "fixture_domain_b_no_update", b, sql_3[2]},
    {"trigger", "fixture_domain_c_no_delete", c, sql_3[7]},
    {"trigger", "fixture_domain_c_no_replace", c, sql_3[8]},
    {"trigger", "fixture_domain_c_no_update", c, sql_3[6]}};

inline constexpr Sql id_2 = "fixture-domain-two", id_3 = "fixture-domain-three";
inline constexpr Sql digest_2 = "143a2e9348b39c6b5e9ec1934bac734b64d148ad4922dcf63cdab857e42380d7";
inline constexpr Sql digest_3 = "c2e453f790d0a6954ca53f75c0723e942e404c62a4a7ab541926a7e2caff3a74";
inline constexpr Sql prefix_2 = "eb445ed53aaa31784b8731b15b12341ddfd319d828ed6e5c30cc30608aec11ba";
inline constexpr Sql prefix_3 = "8b12bf937cbf8f52e4300520a62f563bcea496097537e2c89671f271764427e7";
// 408 + 2 + 14 objects. The advance costs 12 + 2 + 10 statements and two inspections of 430 rows
// and 477,506 bytes, a new store 4 + 3 + 196 + 2 + 10 + 6 statements and 2 + 430 rows.
inline constexpr sd::SealedSuccessorLimits sealed{{3, 20, 424, 825'239}, {24, 277, 860, 955'012}};
inline constexpr sd::SuccessorAllowance fresh{221, 8'804, 432, 477'529};

// The list on `release`, the first entry of the program. It owns its two later projections.
class Domain final {
    std::vector<Object> two_, three_;
    std::array<sd::SuccessorEntry, 3> entries_;

    static std::vector<Object> with(std::span<const Object> earlier,
                                    std::span<const Object> added) {
        std::vector<Object> all(earlier.begin(), earlier.end());
        all.insert(all.end(), added.begin(), added.end());
        std::ranges::sort(all, {}, [](const Object &o) {
            return std::tuple{o.type, o.name, o.table_name, o.sql.has_value(),
                              o.sql.value_or(Sql{})};
        });
        return all;
    }

  public:
    explicit Domain(const sd::SuccessorEntry &release)
        : two_(with(release.projection, objects_2)), three_(with(two_, objects_3)),
          entries_{release, sd::SuccessorEntry{2, id_2, sql_2, two_, digest_2, prefix_2},
                   sd::SuccessorEntry{3, id_3, sql_3, three_, digest_3, prefix_3}} {}
    Domain(const Domain &) = delete;
    Domain &operator=(const Domain &) = delete;
    [[nodiscard]] sd::SuccessorCatalog list() const { return {entries_, sealed, fresh, 2}; }
};
} // namespace storage_035_domain
