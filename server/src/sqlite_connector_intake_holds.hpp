// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-882 (#882) review holds: docs/contracts/connector-intake-holds-v1.md H3-H7, H9 and the §4
// tables. The intake writers call these inside their own writer transaction. Every probe reads at
// most one row through its named index; a budget count reads at most 257 or 1025 rows. Below the
// v28 head (CD-4) the tables may be absent: available() is false there and no other function
// may be called.
#include <subathon/server/sqlite_connector_intake.hpp>

namespace subathon::server::connector_intake::holds {

// CD-4: the session's verified head is the v28 entry, which adds the two tables, or #963's v29
// entry, which keeps them. Exact heads, never a range.
[[nodiscard]] bool available(const SqliteWorkSession &);

// H4 steps 1-3 for a raw amount token: over 262144 bytes, over 512 bytes and outside the
// exact-decimal-v1 grammar, beyond the parser's limits (an overflow), or neither.
enum class Amount { ordinary, overflow, too_long, malformed };
[[nodiscard]] Amount classify(const QByteArray &token);

// An identified overflowing support input: an AmountOverflow, or an Item with its capture's
// arrival (H4).
struct Overflow {
    core::ReceiptIdentity identity;
    std::optional<core::ReceiptLinkReference> payment;
    QByteArray currency, amount;
    core::ReceiptArrival arrival;
};

// H6 key ownership: the reason-1 row at the key, if any, and whether its compared values
// (identity, payment reference, currency, amount length and SHA-256, never the arrival) equal
// the candidate's. A null candidate never equals.
enum class AtKey { free, same, other };
[[nodiscard]] AtKey overflow_at(const SqliteWorkSession &, const Scope &, const QByteArray &key,
                                const Overflow *candidate);
// H6: an intake entry (receipt or quarantine) owns the key.
[[nodiscard]] bool entry_at(const SqliteWorkSession &, const Scope &, const QByteArray &key);
// H6 identity probe: the identity is held for overflow under any key.
[[nodiscard]] bool identity_held(const SqliteWorkSession &, const core::ReceiptIdentity &);
// H4 step 5: a receipt exists for the identity (receipts' unique identity index).
[[nodiscard]] bool received(const SqliteWorkSession &, const core::ReceiptIdentity &);
// H9: the receipt has a reason-0 row.
[[nodiscard]] bool repeated(const SqliteWorkSession &, core::ReceiptId);

// H3 for a created support receipt with a reference that is not audit-only: registers the
// payment key naming the receipt, or, when it is registered, inserts the receipt's reason-0 row
// and leaves the registry unchanged. Returns true when it held the receipt.
bool register_receipt(const SqliteWorkSession &, const Scope &, const QByteArray &key,
                      core::ReceiptId, const core::ReceiptOrigin &,
                      const core::ReceiptLinkReference &);

// Order list A.7-A.9: every field within its §4 bound (else limit), the retained references
// resolve (else conflict), the H7 caps leave a slot (else full), then the reason-1 row and, for
// an unregistered payment key, its registry row.
enum class Write { held, limit, conflict, full };
[[nodiscard]] Write write_overflow(const SqliteWorkSession &, const Scope &, const QByteArray &key,
                                   const Overflow &);

} // namespace subathon::server::connector_intake::holds
