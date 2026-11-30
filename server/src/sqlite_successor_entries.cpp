// SPDX-License-Identifier: GPL-3.0-or-later
// Sealed successor literals, docs/contracts/sqlite-successor-catalog-v1.md (r5) §3 and §8 B1.
// This leaf has exactly two strong external definitions, sqlite_successor_catalog() and
// check_successor_literals() (B3); everything else has internal linkage. Built with
// SUBATHON_SUCCESSOR_FIXTURE_CATALOG (only server_storage_035_fixture defines it), it
// returns the test fixture list in place of the production literals.
#include "sqlite_catalog_inspection.hpp"
#include "sqlite_successor_catalog.hpp"
#include "sqlite_v22_catalog.hpp"

#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
#include "successor_fixture_entries.inc"
#endif

#include <QCryptographicHash>
#include <QSet>
#include <algorithm>
#include <array>
#include <tuple>

namespace subathon::server::detail {
namespace {

#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
// v24, RATES-015 (#872): docs/contracts/rate-sync-publication-v1.md "DDL" and "The v24 step
// entry". The statement is the reviewed DDL without its terminal ";\n" (812 UTF-8 bytes).
// clang-format off
constexpr std::string_view v24_statements[]{
    R"sql(CREATE TABLE subathon_rate_sync_publication_occurrences(
    decision_ref BLOB PRIMARY KEY NOT NULL
        REFERENCES subathon_rate_decisions(decision_ref)
        CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 256),
    revision_ref BLOB NOT NULL UNIQUE
        REFERENCES subathon_rate_revisions(snapshot_ref)
        CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 256),
    observation_ref BLOB NOT NULL
        REFERENCES subathon_rate_observations(observation_ref)
        CHECK(typeof(observation_ref)='blob' AND length(observation_ref) BETWEEN 1 AND 256),
    format BLOB NOT NULL
        CHECK(typeof(format)='blob' AND length(format) BETWEEN 1 AND 128),
    body BLOB NOT NULL
        CHECK(typeof(body)='blob' AND length(body) BETWEEN 4 AND 32768)
))sql"};
// clang-format on
constexpr std::string_view v24_table = "subathon_rate_sync_publication_occurrences";
constexpr V23SchemaObject v24_objects[]{
    {"table", v24_table, v24_table, v24_statements[0]},
    {"index", "sqlite_autoindex_subathon_rate_sync_publication_occurrences_1", v24_table,
     std::nullopt},
    {"index", "sqlite_autoindex_subathon_rate_sync_publication_occurrences_2", v24_table,
     std::nullopt}};
#endif

constexpr std::string_view reserved_prefix = "fixture-";
#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
constexpr bool fixture_build = true;
#else
constexpr bool fixture_build = false;
#endif

QString text(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

// A raw SHA-256 digest from exactly 64 lowercase hex digits, or empty.
QByteArray digest(std::string_view hex) {
    if (hex.size() != 64)
        return {};
    for (const char c : hex)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return {};
    return QByteArray::fromHex(QByteArray(hex.data(), 64));
}

// The encoded_objects key (sqlite_catalog_inspection.cpp): bytewise on type, name, table,
// SQL presence, then SQL.
auto canonical_key(const V23SchemaObject &o) {
    return std::tuple{o.type, o.name, o.table_name, o.sql.has_value(),
                      o.sql.value_or(std::string_view{})};
}

bool check(const SuccessorCatalog &list) {
    const auto &v22 = sqlite_v22_catalog();
    const auto &v23 = sqlite_v23_step_data();
    QSet<QString> ids;
    QCryptographicHash prefix(QCryptographicHash::Sha256);
    for (const auto &step : v22.steps) {
        const auto raw = digest(step.content_sha256_hex);
        if (raw.isEmpty())
            return false;
        ids.insert(text(step.id));
        prefix.addData(raw);
    }
    const auto v23_raw = digest(v23.step_sha256_hex);
    if (v23_raw.isEmpty())
        return false;
    ids.insert(text(v23.id));
    prefix.addData(v23_raw);

    int version = v23.version;
    for (const auto &entry : list.entries) {
        const auto id = text(entry.id);
        const bool reserved = entry.id.starts_with(reserved_prefix);
        if (entry.version != ++version || !valid_id(id, 128) || ids.contains(id) ||
            reserved != fixture_build)
            return false;
        ids.insert(id);
        // L4 (943.8): every projection is in canonical order, without duplicates.
        for (std::size_t i = 1; i < entry.projection.size(); ++i)
            if (!(canonical_key(entry.projection[i - 1]) < canonical_key(entry.projection[i])))
                return false;
        const auto raw = digest(entry.step_sha256_hex);
        const auto chained = digest(entry.prefix_sha256_hex);
        if (raw.isEmpty() || chained.isEmpty())
            return false;
        prefix.addData(raw);
        if (prefix.result() != chained)
            return false;
    }
    return true;
}

#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
// L1: the full catalog projection, the sealed v23 projection plus v24_objects in canonical
// order (L4). A v23 projection of another size leaves the array short, and the list then
// refuses at its recomputed digest (L3).
std::array<V23SchemaObject, 297> v24_projection() {
    const auto v23 = sqlite_v23_step_data().projection;
    std::array<V23SchemaObject, 297> projection{};
    if (v23.size() + std::size(v24_objects) != projection.size())
        return projection;
    const auto rest = std::ranges::copy(v23, projection.begin()).out;
    std::ranges::copy(v24_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

// The production list: v24 only (L2). Its `sealed` limits and allowance are the contract's
// re-sealed values (#943 §4, §5).
const SuccessorCatalog &production_catalog() noexcept {
    static const auto p24 = v24_projection();
    static const SuccessorEntry entries[]{
        {24, "rate-sync-publications-v1", v24_statements, p24,
         "add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a",
         "de2ac39f12d110fc9d2f1cb8ac61ea23b812c735118e41aef3491573d259dbc7"}};
    static const SuccessorCatalog catalog{entries,
                                          {{24, 55, 297, 2'232'302}, {15, 812, 941, 1'052'097}}};
    return catalog;
}
#endif

} // namespace

#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return fixture_successor_catalog(); }
#else
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return production_catalog(); }
#endif

// L4: consecutive versions from 24, IDs valid and unique against v1-v23 and each other, the
// prefix chain over the literal digests, canonical projection order and the reserved prefix
// (refused in production, required in the fixture build). A strict subset of compilation.
bool check_successor_literals(const SuccessorCatalog &list) noexcept {
    try {
        return check(list);
    } catch (...) {
        return false;
    }
}

} // namespace subathon::server::detail
