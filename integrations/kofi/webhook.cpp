// SPDX-License-Identifier: GPL-3.0-or-later
#include "webhook.hpp"

#include <QUuid>
#include <subathon/core/exact_decimal.hpp>

namespace subathon::integrations::kofi {
namespace {
bool reference(std::string_view value) { return !value.empty() && value.size() <= 4096; }

bool valid(const std::optional<core::ReceiptLinkReference> &link) {
    return !link || (reference(link->identifier_namespace) && reference(link->opaque_id));
}

bool valid(const std::optional<core::ReceiptMoney> &money) {
    if (!money)
        return true;
    if (!reference(money->currency))
        return false;
    try {
        (void)core::parse_decimal(money->original_decimal);
        return true;
    } catch (const std::invalid_argument &) {
        return false;
    }
}
} // namespace

Delivery receive(const Verify &verify, const intake::Scope &scope, QByteArrayView content_type,
                 QByteArrayView body) {
    if (!verify || scope.provider != "kofi" || scope.installation.isEmpty() ||
        scope.account.isEmpty() || scope.stream.isEmpty())
        return Failure::unavailable;
    auto result = verify(scope, content_type, body);
    if (const auto *error = std::get_if<Failure>(&result))
        return *error;
    auto &p = std::get<VerifiedPayment>(result);
    if (p.message_id.isEmpty() || p.message_id.size() > 4096 || !reference(p.source_type) ||
        !valid(p.payment) || !valid(p.activity) || !valid(p.money) ||
        p.category < Category::unknown || p.category > Category::other_payment ||
        p.privacy < Privacy::unknown || p.privacy > Privacy::public_allowed ||
        (p.evidence != core::PaymentEvidence::unknown &&
         p.evidence != core::PaymentEvidence::unconfirmed))
        return Failure::malformed;

    intake::Item item{};
    item.key = "kofi/" + QUuid::createUuid().toRfc4122().toHex();
    item.role = "payment";
    item.identifier_namespace = "message_id";
    item.identifier = QByteArrayView(p.message_id).toByteArray();
    item.facts = {std::move(p.source_type),
                  1,
                  p.source_utc_ms,
                  {},
                  {},
                  std::move(p.money),
                  std::move(p.payment),
                  std::move(p.activity)};
    item.source_time =
        p.source_utc_ms ? intake::SourceTimeQuality::unreliable : intake::SourceTimeQuality::absent;
    item.evidence = p.evidence;
    item.normalized = QByteArray("KOF1") + char(p.category) + char(p.privacy);
    // A reported reference is not verified linkage. No disjointness
    // evidence exists here, so API-006 retains audit-only observations.
    return item;
}
} // namespace subathon::integrations::kofi
