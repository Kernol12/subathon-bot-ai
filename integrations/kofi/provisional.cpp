// SPDX-License-Identifier: GPL-3.0-or-later
#include "provisional.hpp"

#include "server_file_json.hpp"

#include <QDateTime>
#include <algorithm>
#include <sodium/utils.h>

namespace subathon::integrations::kofi {
namespace {
namespace json = server::server_file_json;
using Kind = json::Value::Kind;

// K1-K2, https://ko-fi.com/manage/webhooks (owner-redacted text, 15 Dec 2026).
// The form carries JSON in data. We require a single field locally. Provider
// exclusivity is unverified, third-party, not confirmed by Ko-fi.
// https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14, verification.md.
std::optional<json::Value> decode(QByteArrayView media, QByteArrayView body) {
    if (media.compare("application/x-www-form-urlencoded", Qt::CaseInsensitive) != 0 ||
        body.size() > 256 * 1024 || !body.startsWith("data=") || body.contains('&'))
        return {};
    const auto encoded = body.sliced(5);
    // Local strict form profile. Validate escapes before Qt's permissive decoder.
    constexpr QByteArrayView hex = "0123456789ABCDEFabcdef";
    constexpr QByteArrayView plain =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789*-._~+";
    for (qsizetype i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '%') {
            if (encoded.size() - i < 3 || !hex.contains(encoded[i + 1]) ||
                !hex.contains(encoded[i + 2]))
                return {};
            i += 2;
        } else if (!plain.contains(encoded[i]))
            return {};
    }
    const auto bytes = QByteArray::fromPercentEncoding(encoded.toByteArray().replace('+', ' '));
    constexpr json::Bounds bounds{16, 4096, 512, 512, 0, 0, 256};
    auto parsed = json::parse(bytes, bounds);
    auto *object = std::get_if<json::Value>(&parsed);
    if (!object || object->kind != Kind::object)
        return {};
    return std::move(*object);
}

const json::Value *member(const json::Value &object, std::string_view key) {
    for (const auto &entry : object.members)
        if (entry.key == key)
            return &entry.value;
    return nullptr;
}

std::string_view required(const json::Value &object, std::string_view key) {
    const auto *value = member(object, key);
    if (!value || value->kind != Kind::string || value->text.size() > 4096 ||
        value->text.find('\0') != std::string::npos)
        return {};
    return value->text;
}

// Local exact UTC subset. Round-trip to reject normalization or discarded precision.
std::optional<std::int64_t> utc_ms(std::string_view value) {
    if ((value.size() != 20 && value.size() != 24) || !value.ends_with('Z'))
        return {};
    const auto text = QString::fromUtf8(value);
    const auto format = value.size() == 20 ? Qt::ISODate : Qt::ISODateWithMs;
    const auto time = QDateTime::fromString(text, format);
    if (!time.isValid() || time.toUTC().toString(format) != text)
        return {};
    return time.toMSecsSinceEpoch();
}

// K6, https://ko-fi.com/manage/webhooks (owner-redacted text, 15 Dec 2026).
// Tip appears in prose and Donation in the single-tip example. Only the
// category is shared. Preserve the exact type separately for receipt equality.
Category category(std::string_view type) {
    if (type == "Tip" || type == "Donation")
        return Category::tip;
    // The monthly and first-payment flags describe subscriptions (lines 50–53).
    // Never infer a tier or reconstruct missing shop details from the examples.
    if (type == "Subscription")
        return Category::membership;
    if (type == "Shop Order" || type == "Commission")
        return Category::other_payment;
    return Category::unknown;
}

Verification payment(const json::Value &object) {
    // K4-K9, https://ko-fi.com/manage/webhooks (owner-redacted text, 15 Dec 2026).
    // Accept the string shapes shown in examples. Requiring all six locally
    // avoids filling gaps. Requiredness is unverified, third-party, not confirmed by Ko-fi.
    // https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14.
    const auto id = required(object, "message_id");
    const auto timestamp = utc_ms(required(object, "timestamp"));
    const auto type = required(object, "type");
    const auto amount = required(object, "amount");
    const auto currency = required(object, "currency");
    constexpr std::string_view transaction = "kofi_transaction_id";
    const auto reference = required(object, transaction);

    // Local shape checks only. No currency registry, source clock or transaction
    // linkage is validated here. receive() enforces the exact decimal grammar.
    const auto kind = category(type);
    if (id.empty() || !timestamp || kind == Category::unknown || reference.empty() ||
        amount.empty() || amount.find_first_not_of("0123456789.") != std::string_view::npos ||
        currency.size() != 3 ||
        !std::ranges::all_of(currency, [](char c) { return c >= 'A' && c <= 'Z'; }))
        return Failure::malformed;

    // K10, https://ko-fi.com/manage/webhooks (owner-redacted text, 15 Dec 2026).
    // Lines 57–58 require hiding private messages. Discard all messages and retain
    // only the source flag. Optionality is unverified, third-party, not confirmed by Ko-fi.
    // https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14.
    Privacy privacy = Privacy::unknown;
    if (const auto *visibility = member(object, "is_public")) {
        if (visibility->kind != Kind::boolean)
            return Failure::malformed;
        privacy = visibility->boolean ? Privacy::public_allowed : Privacy::private_only;
    }
    return VerifiedPayment{
        QByteArray(id.data(), qsizetype(id.size())),
        std::string(type),
        core::ReceiptMoney{std::string(amount), std::string(currency)},
        timestamp,
        core::ReceiptLinkReference{std::string(transaction), std::string(reference)},
        {},
        kind,
        privacy,
        core::PaymentEvidence::unknown};
}
} // namespace

Verify provisional_verifier(ExpectedToken lookup) {
    return [lookup = std::move(lookup)](const intake::Scope &scope, QByteArrayView media,
                                        QByteArrayView body) -> Verification {
        if (!lookup)
            return Failure::unavailable;
        const auto object = decode(media, body);
        if (!object)
            return Failure::malformed;

        // K3, https://ko-fi.com/manage/webhooks (owner-redacted text, 15 Dec 2026).
        // The token is sent in plaintext on every request. Compare it byte for
        // byte against the server-selected scope before projecting any facts.
        const auto supplied = required(*object, "verification_token");
        if (supplied.empty())
            return Failure::malformed;
        const auto expected = lookup(scope);
        if (expected.isEmpty())
            return Failure::unavailable;
        if (supplied.size() != size_t(expected.size()) ||
            sodium_memcmp(supplied.data(), expected.data(), supplied.size()) != 0)
            return Failure::invalid_verification;
        return payment(*object);
    };
}
} // namespace subathon::integrations::kofi
