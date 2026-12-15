// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <subathon/server/connector_intake.hpp>

namespace subathon::integrations::kofi {
namespace intake = server::connector_intake;

// Internal source projection for schema 1. See verification.md for the local
// profile. No names, free text, credential material or raw payload enter intake.
// membership records a subscription category only, with no inferred tier.
enum class Category { unknown = 0, tip = 1, membership = 2, other_payment = 3 };
// Preserve the source message flag only. Even public_allowed grants no publication rights.
enum class Privacy { unknown = 0, private_only = 1, public_allowed = 2 };
struct VerifiedPayment {
    QByteArray message_id;
    std::string source_type;
    std::optional<core::ReceiptMoney> money;
    std::optional<std::int64_t> source_utc_ms;
    std::optional<core::ReceiptLinkReference> payment, activity;
    Category category{Category::unknown};
    Privacy privacy{Privacy::unknown};
    core::PaymentEvidence evidence{core::PaymentEvidence::unknown};
};

enum class Failure { unavailable, invalid_verification, malformed };
using Verification = std::variant<Failure, VerifiedPayment>;

// The server binds credential access to this configured source. A verifier
// must validate the encoding and authenticity of this exact body, reject
// ambiguity and discard unknown fields. The concrete verifier is offline only.
using Verify = std::function<Verification(const intake::Scope &, QByteArrayView content_type,
                                          QByteArrayView body)>;

// Schema 1 normalized bytes are KOF1, then category (unknown/tip/membership/other
// = 0/1/2/3) and privacy (unknown/private/public = 0/1/2), one byte each.
// The owner captures evidence and arrival. Preserve the entire Item and key
// for same-attempt recovery. A new POST always gets a new key.
using Delivery = std::variant<Failure, intake::Item>;
[[nodiscard]] Delivery receive(const Verify &, const intake::Scope &, QByteArrayView content_type,
                               QByteArrayView body);
} // namespace subathon::integrations::kofi
