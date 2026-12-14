// SPDX-License-Identifier: GPL-3.0-or-later
#include "provider.hpp"

#include <QMessageAuthenticationCode>
#include <QUrlQuery>
#include <array>
#include <sodium.h>

namespace subathon::server::patreon {
QUrl authorization_url(const QByteArray &client_id, const QUrl &redirect, const Scopes &scopes,
                       const QByteArray &state) {
    QByteArrayList requested;
    for (const auto &scope : scopes)
        requested.push_back(scope);
    QUrl url("https://www.patreon.com/oauth2/authorize");
    QUrlQuery query;
    query.addQueryItem("response_type", "code");
    query.addQueryItem("client_id", QUrl::toPercentEncoding(QString::fromLatin1(client_id)));
    query.addQueryItem("redirect_uri",
                       QUrl::toPercentEncoding(redirect.toString(QUrl::FullyEncoded)));
    query.addQueryItem("scope", QUrl::toPercentEncoding(QString::fromLatin1(requested.join(' '))));
    query.addQueryItem("state", QString::fromLatin1(state));
    url.setQuery(query);
    return url;
}

bool authentic(QByteArrayView original, QByteArrayView signature, QByteArrayView webhook_key) {
    // Reject anything other than 16 hex-encoded bytes. QByteArray::fromHex
    // alone tolerates omitted or non-hex characters.
    if (webhook_key.isEmpty() || signature.size() != 32)
        return false;
    std::array<unsigned char, 16> supplied{};
    size_t decoded = 0;
    if (sodium_hex2bin(supplied.data(), supplied.size(), signature.data(), 32, nullptr, &decoded,
                       nullptr) != 0 ||
        decoded != supplied.size())
        return false;
    const auto expected =
        QMessageAuthenticationCode::hash(original, webhook_key, QCryptographicHash::Md5);
    return expected.size() == 16 &&
           sodium_memcmp(expected.constData(), supplied.data(), supplied.size()) == 0;
}
} // namespace subathon::server::patreon
