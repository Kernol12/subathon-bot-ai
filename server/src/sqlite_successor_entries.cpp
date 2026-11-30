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
#include <tuple>

namespace subathon::server::detail {
namespace {

#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
// The production list is empty: the compiled head is v23 and the advance is verify-only.
// A step appends one entry (L2: highest version plus one, last) and re-seals `sealed`.
const SuccessorCatalog production_catalog{{}, {{23, 55, 294, 2'073'591}, {12, 187, 640, 700'312}}};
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

} // namespace

#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return fixture_successor_catalog(); }
#else
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return production_catalog; }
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
