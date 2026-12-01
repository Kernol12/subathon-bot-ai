// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Test-only declarations of the STREAMELEMENTS-002 contract, revision 1 (#371).
// The implementation stage moves them unchanged into
// server/include/subathon/server/streamelements_payment.hpp and replaces this
// file's body with that include, as astro_fixture_api.hpp did for #369.

#include <optional>
#include <string_view>
#include <subathon/core/contribution.hpp>
#include <subathon/server/streamelements_astro.hpp>

namespace subathon::server::streamelements_astro {

// Duplicate-check key of a completed tip's payment. #882 applies the hold for a
// later distinct tip with an equal key. The scope is the exact receipt origin,
// because the provider documents no wider uniqueness domain for transactionId
// (advisor 369.1). The reported payment provider label is never part of it
// (advisor 369.3).
struct PaymentKey {
    core::ReceiptOrigin origin;
    core::ReceiptLinkReference transaction;
    bool operator==(const PaymentKey &) const = default;
};

// Role of this origin in its overlap set as the installation configured it
// (API-006 PolicyMember.primary). The caller supplies it; payload content,
// equal names, amounts or timestamps never select or change it.
enum class SourceAuthority { authoritative, mirror, unselected };

// Connector capture for one forwarded completed-tip attempt.
struct SupportCapture {
    std::optional<PaymentKey> payment;
    core::PaymentEvidence evidence{core::PaymentEvidence::unknown};
    core::ContributionConditions conditions;
    bool operator==(const SupportCapture &) const = default;
};

// Pure projection; no lookup, hold, credit or durable write. policy_ref names
// the retained configuration that holds the evidence policy and source selection.
[[nodiscard]] SupportCapture capture_support(const Attempt &attempt, SourceAuthority authority,
                                             std::string_view policy_ref);
} // namespace subathon::server::streamelements_astro

namespace payment_fixture = subathon::server::streamelements_astro;
