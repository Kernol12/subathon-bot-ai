// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007 §3.3 [52] and [63] (RULES-008 #1026): installation-wide keys derived from a chain
// tuple. Each key is the 64-byte lowercase hex SHA-256 of the tuple's fields in the order given.
// The namespace comes first. Each byte-string field is written with Encode::b (u32 big-endian
// length, then the bytes); an integer field with Encode::u32 alone (4 raw big-endian bytes), as
// the sibling distinct_id writes its ordinal. The namespaces keep the families apart.
#include "contribution_review_wire.hpp"

#include <QCryptographicHash>
#include <cstdint>
#include <string>
#include <string_view>

namespace subathon::server::rule_chain_state::keys {

inline constexpr std::string_view operation_namespace = "rule-chain.operation";
inline constexpr std::string_view cutoff_notice_namespace = "rule-chain.cutoff-notice";

inline std::string digest(const review_detail::Encode &out) {
    return QCryptographicHash::hash(out.data, QCryptographicHash::Sha256).toHex().toStdString();
}

// [52]: the opaque ID of an internal receipt, for (namespace, root_ref, event_ref or unit_ref).
// The namespace is rule-chain.event or rule-chain.release (sqlite_internal_receipts.hpp).
inline std::string internal_receipt(std::string_view ns, std::string_view root,
                                    std::string_view child) {
    review_detail::Encode out;
    out.b(ns);
    out.b(root);
    out.b(child);
    return digest(out);
}

// [63]: every _units row's operation_ref, for (rule-chain.operation, root_ref, unit_ref).
// The operation's scope is the installation_ref (776.88).
inline std::string operation(std::string_view root, std::string_view unit) {
    review_detail::Encode out;
    out.b(operation_namespace);
    out.b(root);
    out.b(unit);
    return digest(out);
}

// [63]: the cutoff notice job ref, for (rule-chain.cutoff-notice, root_ref, ordinal), where
// ordinal is the _events.ordinal of the cutoff's last_event_ref.
inline std::string cutoff_notice(std::string_view root, std::uint32_t ordinal) {
    review_detail::Encode out;
    out.b(cutoff_notice_namespace);
    out.b(root);
    out.u32(ordinal);
    return digest(out);
}

} // namespace subathon::server::rule_chain_state::keys
