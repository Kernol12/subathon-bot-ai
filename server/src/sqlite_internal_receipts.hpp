// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string_view>
#include <subathon/server/sqlite_receipts.hpp>

namespace subathon::server {
// RULES-007 §3.3 (RULES-008 #1026; I776A-1, I776A-6): the internal receipt write path. Only
// the rule-chain host calls it, inside its own unit transaction. It is the one path that
// admits the reserved provider; every connector and intake path keeps refusing it.
inline constexpr std::string_view internal_event_namespace = "rule-chain.event";
inline constexpr std::string_view internal_release_namespace = "rule-chain.release";

enum class InternalReceiptStatus { created, existing };
struct InternalReceiptWrite {
    InternalReceiptStatus status;
    core::ReceiptId id;
};

// Writes the original through the receipt allocator and exactly one attempt (ordinal 1,
// disposition created) on the caller's active session, without committing or ending it.
// The identity must carry the reserved provider and one of the two namespaces, otherwise
// SqliteReceiptInputFailure(invalid_identity). An identity already stored is returned as
// `existing` with no new row; the caller decides whether it belongs to the same chain tuple
// (a digest bound to another tuple is the caller's typed conflict, §3.3).
[[nodiscard]] InternalReceiptWrite write_internal_receipt(const SqliteWorkSession &,
                                                          const core::ReceiptIdentity &,
                                                          const core::ReceiptFacts &,
                                                          const core::ReceiptArrival &);
} // namespace subathon::server
