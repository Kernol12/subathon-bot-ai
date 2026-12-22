// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <subathon/server/session_resolution.hpp>
#include <variant>

namespace subathon::server {
// EI A (owner, 1280.5): desktop_sign_in is the desktop login route's pre-session guard: POST
// only, Origin and the browser marker both absent, a stray credential ignored and never
// adopted (http-api-login-v1 l.68-73).
// ET A (owner, 1280.9): public_pre_session is the public POST guard of a pre-session route
// such as owner setup (reference-http-v1 l.160-167): POST only, the marker absent or one `1`,
// the Origin absent or the configured one, any credential ignored and never adopted.
enum class AccountTransportPurpose : std::uint8_t {
    protected_access,
    browser_sign_in_guard,
    desktop_sign_in,
    public_pre_session,
    overlay_read
};
enum class AccountTransportKind : std::uint8_t { browser_cookie, desktop_bearer };
enum class AccountTransportFailure : std::uint8_t {
    invalid_limits,
    resource_limit,
    invalid_syntax,
    authentication_required,
    origin_or_csrf_rejected,
    ingress_unavailable,
    crypto_unavailable
};
struct AccountHeaderView {
    std::string_view name, value;
};
struct AccountIngressView {
    std::string_view method, configured_origin, policy_revision_ref;
    std::span<const AccountHeaderView> fields;
};
struct AccountIngressUnavailable {};
using AccountIngressRead = std::variant<AccountIngressView, AccountIngressUnavailable>;
struct AccountTransportLimits {
    std::uint64_t field_count = 64, field_bytes = 8192;
    std::uint64_t header_bytes = 32768, cookie_pairs = 64;
    std::uint64_t origin_bytes = 1024, policy_reference_bytes = 4096;
    std::uint64_t result_bytes = 4096;
    bool operator==(const AccountTransportLimits &) const = default;
};
namespace session_transport_detail {
bool canonical_origin(std::string_view);
bool valid_limits(const AccountTransportLimits &);
} // namespace session_transport_detail

class AccountIngressSource {
  public:
    virtual ~AccountIngressSource() = default;
    virtual AccountIngressRead read_current(const AccountTransportLimits &) = 0;
};
struct PreparedTransportSession {
    AccountSessionDigest digest;
    AccountTransportKind transport;
    std::string policy_revision_ref;
};
struct BrowserSignInGuard {
    std::string policy_revision_ref;
};
using AccountTransportResult =
    std::variant<PreparedTransportSession, BrowserSignInGuard, AccountTransportFailure>;

AccountTransportResult prepare_account_transport(AccountIngressSource &, AccountTransportPurpose,
                                                 const AccountTransportLimits & = {});
namespace testing {
using TransportSupplier = PreparedAccountSession (*)(void *, std::string_view);
AccountTransportResult prepare_transport(AccountIngressSource &, AccountTransportPurpose,
                                         const AccountTransportLimits &, TransportSupplier, void *);
} // namespace testing
} // namespace subathon::server
