// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) fixture successor list (730.16, 730.17, correction 03; K18/K20 shape).
// sqlite_successor_entries.cpp includes it in place of its production literals only under
// SUBATHON_SUCCESSOR_FIXTURE_CATALOG, which only the session_016 fixture targets set.
//
// Entries, every one under a `fixture-` ID (K14):
// - v24 and v25: the reviewed rules_007 fixture list's own entries (`fixture-rates-v24`, a copy of
//   the production rates entry, and fixture vN), so that the RULES-007 host finds its step
//   (rules007_step, rule_chain_host.cpp:41-52) and verified_rules007 holds at 25 (K19);
// - v26: `fixture-provider-credential-removal-v1`, the v26 statements byte for byte
//   (v26_statements.hpp) and the v26 objects on the v25 projection (correction 03);
// - v27 (only with SESSION_016_FIXTURE_V27=1): one synthetic table, so v26 is not the last entry;
// - with SESSION_016_FIXTURE_OTHER_V26=1, v26 carries `fixture-session-016-other-v26` (C730P1-1).
#ifndef SESSION_016_FIXTURE_OTHER_V26
#define SESSION_016_FIXTURE_OTHER_V26 0
#endif
// No handwritten seal: the rules_007 list's helpers derive every digest, prefix, limit and
// allowance from the compiled manifest (§4, §5).
#ifndef SESSION_016_FIXTURE_V27
#define SESSION_016_FIXTURE_V27 0
#endif
#define fixture_successor_catalog session_016_rules_007_list
#include "../../rules_007/successor/successor_fixture_entries.inc"
#undef fixture_successor_catalog
#include "../v26_statements.hpp"

namespace subathon::server::detail {
namespace {
inline constexpr std::string_view s016_v27_table = "fixture_session_016_v27";
inline constexpr std::string_view s016_v27_id = "fixture-session-016-v27";
inline constexpr std::string_view s016_v27_statement =
    "CREATE TABLE fixture_session_016_v27(id INTEGER PRIMARY KEY)";

struct Session016Fixture {
    std::vector<std::string_view> statements[4];
    std::vector<V23SchemaObject> projection[4];
    std::vector<std::string> names; // autoindex names; reserved, so views stay valid
    std::array<std::string, 4> digest_hex, prefix_hex;
    std::array<SuccessorEntry, 4> entries{};
    SuccessorCatalog catalog{};
};

void fill_session_016_fixture(Session016Fixture &f) {
    const auto &r7 = session_016_rules_007_list();
    for (std::size_t i = 0; i < 2; ++i) {
        f.statements[i].assign(r7.entries[i].statements.begin(), r7.entries[i].statements.end());
        f.projection[i].assign(r7.entries[i].projection.begin(), r7.entries[i].projection.end());
    }
    f.names.reserve(4);
    // v26: the v25 projection plus both tables and their primary-key autoindexes (D3).
    f.statements[2].assign(session_016_v26::statements.begin(), session_016_v26::statements.end());
    f.projection[2] = f.projection[1];
    for (const auto &[table, sql] :
         {std::pair{session_016_v26::intents, session_016_v26::statements[0]},
          std::pair{session_016_v26::audit, session_016_v26::statements[1]}}) {
        f.projection[2].push_back({"table", table, table, sql});
        f.names.push_back("sqlite_autoindex_" + std::string(table) + "_1");
        f.projection[2].push_back({"index", f.names.back(), table, std::nullopt});
    }
    canonical(f.projection[2]);
    // v27: one INTEGER PRIMARY KEY table, which SQLite backs with no autoindex.
    f.statements[3] = {s016_v27_statement};
    f.projection[3] = f.projection[2];
    f.projection[3].push_back({"table", s016_v27_table, s016_v27_table, s016_v27_statement});
    canonical(f.projection[3]);

    const std::array<std::string_view, 4> ids{
        r7.entries[0].id, r7.entries[1].id,
        SESSION_016_FIXTURE_OTHER_V26 ? "fixture-session-016-other-v26"
                                      : session_016_v26::fixture_id,
        s016_v27_id};
    const std::size_t n = SESSION_016_FIXTURE_V27 ? 4 : 3;
    const auto &compiled = std::get<CompiledV23>(compiled_v23());
    const auto first_head = static_cast<qint32>(compiled.manifest.steps.size());
    QCryptographicHash prefix(QCryptographicHash::Sha256);
    for (const auto &hash : compiled.hashes)
        prefix.addData(hash);
    auto manifest = compiled.manifest;
    for (std::size_t i = 0; i < n; ++i) {
        const auto version = first_head + 1 + static_cast<qint32>(i);
        const auto step = fixture_step(version, ids[i], f.statements[i], f.projection[i]);
        const auto digest = migration_content_sha256(step);
        prefix.addData(digest);
        f.digest_hex[i] = digest.toHex().toStdString();
        f.prefix_hex[i] = prefix.result().toHex().toStdString();
        f.entries[i] = {version,         ids[i],          f.statements[i],
                        f.projection[i], f.digest_hex[i], f.prefix_hex[i]};
        manifest.steps.append(step);
        manifest.supported_starting_versions.append(version);
    }
    f.catalog = {std::span<const SuccessorEntry>(f.entries.data(), n),
                 {fixture_limits(manifest), fixture_allowance(manifest, first_head)}};
}

const SuccessorCatalog &fixture_successor_catalog() noexcept {
    static Session016Fixture fixture;
    static const bool built = (fill_session_016_fixture(fixture), true);
    static_cast<void>(built);
    return fixture.catalog;
}

} // namespace
} // namespace subathon::server::detail
