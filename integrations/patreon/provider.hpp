// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QUrl>
#include <functional>
#include <optional>
#include <set>
#include <variant>

namespace subathon::server::patreon {
// Internal v1. https://docs.patreon.com/#oauth and #apiv2-oauth. Only the
// installation's public client ID, registered redirect, scopes and one-time
// state travel through the browser. No project service participates.
using Scopes = std::set<QByteArray>;
[[nodiscard]] QUrl authorization_url(const QByteArray &client_id, const QUrl &redirect,
                                     const Scopes &, const QByteArray &state);

struct Source {
    QByteArray account;
    QByteArray campaign;
    bool operator==(const Source &) const = default;
};

struct Exchange {
    QByteArray client_id;
    QUrl redirect;
    quint64 setup_revision;
    QByteArray code;
};

// Private, server-only. The port resolves installation material by revision.
// Exchange the code directly at Patreon's token endpoint and establish identity
// and campaign ownership via v2 identity and owned campaigns. Missing evidence
// remains absent. Never infer returned scopes from the requested scopes.
struct Evidence {
    QByteArray grant_material;
    std::optional<Source> owner;
    std::optional<Scopes> granted;
};
enum class ProviderFailure { denied, revoked, unavailable };
using Verification = std::variant<Evidence, ProviderFailure>;
struct Provider {
    virtual ~Provider() = default;
    // Nonblocking, bound to one installation and connector. No provider I/O
    // in a writer unit. Own and erase the code after use. Complete on the Qt
    // owner with owned evidence and relinquish the grant buffer to the caller.
    virtual void verify(Exchange, std::function<void(Verification)>) = 0;
};

// https://docs.patreon.com/#webhooks authenticates the exact body by hex
// HMAC-MD5. No signed trigger, retry identity or payment identity is assumed.
[[nodiscard]] bool authentic(QByteArrayView original, QByteArrayView signature,
                             QByteArrayView webhook_key);
} // namespace subathon::server::patreon
