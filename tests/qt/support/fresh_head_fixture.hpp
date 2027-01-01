// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ACCT-012 (#1046, advisor 1046.17): the production head shape for the settlement rows. The
// fresh-store entry takes an empty file to the compiled head (#1304 §8a); W1, the Start stage's
// call (clock_start_checkpoint.cpp:93), stages the initial state with its configuration, clock
// root and slot in place of retain_initial_state, which refuses on every governing head. The
// shared fixtures take it through financial_refund_fixture::FreshHead, so only users of this
// header need server/src and subathon_sqlite_successor_advance.
#include "sqlite_financial_refunds_fixture.hpp"

#include "sqlite_clock_checkpoint.hpp"
#include "sqlite_successor_catalog.hpp"

namespace fresh_head_fixture {
using namespace financial_refund_fixture;

// W1's kind-0 seed root, laid out as storage_003/head_writers_fixture.hpp root_document:
// 0x00 | u32 BE body length | 0x01, four u32-BE-prefixed refs (scope, ref, token, token),
// four u64 BE counters (0, 0, 1, 1).
inline QByteArray seed_root(const QByteArray &scope, const QByteArray &ref,
                            const QByteArray &token) {
    const auto put_be = [](QByteArray &out, quint64 value, int width) {
        for (int shift = (width - 1) * 8; shift >= 0; shift -= 8)
            out.append(char((value >> shift) & 0xff));
    };
    QByteArray body(1, '\1');
    for (const auto *part : {&scope, &ref, &token, &token}) {
        put_be(body, quint64(part->size()), 4);
        body.append(*part);
    }
    for (const quint64 counter : {0, 0, 1, 1})
        put_be(body, counter, 8);
    QByteArray document(1, '\0');
    put_be(document, quint64(body.size()), 4);
    return document + body;
}

// The reviewed slot bytes of advisor 949.4 (storage_003/head_writers_fixture.hpp slot_document):
// installation "install" (the fixture principal's), timer "T", lineage "L".
// clang-format off
inline const QByteArray slot_document = QByteArray::fromHex(
    "00" "00000007" "696e7374616c6c" "00000001" "54" "00000001" "4c"
    "0000000150000000014f00000001430000000156" "010000000000000000010000000000000000"
    "0100000000000000000000");
// clang-format on

// The fresh-store entry on the empty writer file; the store reaches the head of the program's list.
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
inline constexpr qint32 head = 38; // The temporary old list (#738).
#elif defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
inline constexpr qint32 head = 3; // Release 1 and the two steps of the domain list (#738).
#else
inline constexpr qint32 head = 1; // Release 1 of catalog format 2 (#738).
#endif
inline qint64 store(SqliteWriter &writer) {
    const auto migration = completed<MigrationResult>(
        [&](auto done) { return detail::enqueue_fresh_store(writer, {}, std::move(done)).error; });
    normal(migration.work);
    require(migration.reason == MigrationReason::none && migration.report &&
                migration.report->state == CatalogState::current &&
                migration.report->version == head && migration.report->applied == head,
            "The production fresh-store entry takes the empty file to its head");
    return migration.report->version;
}

// W1 in the caller's unit: the initial state, its configuration, root (1,0) and slot S(1,1).
inline void initial(const SqliteWorkSession &session, const RetainedDocument &configuration,
                    const ApplicationStateSnapshot &snapshot) {
    const detail::ClockInitialCheckpoint checkpoint{
        "install", "T", "L",           {"S", "J"},
        1000,      0,   slot_document, seed_root("S", "J", bytes(snapshot.token))};
    const auto staged =
        detail::stage_clock_checkpoint_initial(session, configuration, snapshot, checkpoint);
    require(std::get_if<SqliteBundleInitialDisposition>(&staged) &&
                std::get<SqliteBundleInitialDisposition>(staged) ==
                    SqliteBundleInitialDisposition::inserted,
            "W1 stages the initial state, its configuration, clock root and slot");
}

inline FreshHead production() { return {store, initial}; }
} // namespace fresh_head_fixture
