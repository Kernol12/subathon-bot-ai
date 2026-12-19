// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-003 (#264) pure rows: the closed account-auth failure replies (case rows C1-C14, F1,
// F2) and the execution-time access step on the Qt policy owner (C9, F1, F2). Every expected
// value is written out from session-transport-v1 §4 (ST), http-api-v1 §4 (H) and the #264
// narrowing (#1303 l.15, l.44: the browser cookie path answers `unavailable`), never taken from
// the code under test.
#include "session_egress.hpp"
#include "session_policy_candidate.hpp"

#include <algorithm>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
using namespace subathon::server;
namespace se = subathon::server::session_egress;
namespace sp = subathon::server::session_policy;
using Reply = subathon::server::api_negotiation::Reply;
using Header = subathon::server::api_negotiation::Header;

// H §4 l.94-96: every application-generated api.v1 response, in the bounded-http-foundation §5
// table order (no_store, json, nosniff).
const std::vector<Header> base{{"Cache-Control", "no-store"},
                               {"Content-Type", "application/json"},
                               {"X-Content-Type-Options", "nosniff"}};
// ST §4 table, l.503 and l.505; BF §5 correction 23 puts both after line 5.
const Header challenge{"WWW-Authenticate", "Bearer realm=\"subathon\""};
const Header reauthenticate{"X-Subathon-Reauthenticate", "1"};

// ST l.495-496: the closed CommonFailure object, correlation null when none was admitted.
std::string body(std::string_view code) {
    return "{\"code\":\"" + std::string(code) + "\",\"correlation_id\":null}";
}
std::vector<Header> with(const Header &extra) {
    auto out = base;
    out.push_back(extra);
    return out;
}
void expect_reply(const Reply &got, std::uint16_t status, const std::vector<Header> &headers,
                  std::string_view code) {
    EXPECT_EQ(got.status, status);
    EXPECT_EQ(got.headers, headers);
    EXPECT_EQ(got.body, body(code));
}

// Every failure observation the closed table names (ST §4, H l.133-144, #264 narrowing).
std::vector<se::Observation> every_observation() {
    std::vector<se::Observation> out;
    for (auto f :
         {AccountTransportFailure::invalid_limits, AccountTransportFailure::resource_limit,
          AccountTransportFailure::invalid_syntax, AccountTransportFailure::authentication_required,
          AccountTransportFailure::origin_or_csrf_rejected,
          AccountTransportFailure::ingress_unavailable,
          AccountTransportFailure::crypto_unavailable})
        out.emplace_back(f);
    for (auto f :
         {SessionFailure::invalid_limits, SessionFailure::resource_limit,
          SessionFailure::invalid_input, SessionFailure::unavailable,
          SessionFailure::invalid_stored_data, SessionFailure::missing, SessionFailure::revoked,
          SessionFailure::expired, SessionFailure::fresh_authentication_required})
        out.emplace_back(f);
    for (auto f :
         {se::PermissionFailure::deny, se::PermissionFailure::facts_unavailable,
          se::PermissionFailure::invalid_limits, se::PermissionFailure::invalid_reference,
          se::PermissionFailure::invalid_catalog, se::PermissionFailure::invalid_facts,
          se::PermissionFailure::invalid_request, se::PermissionFailure::invalid_policy,
          se::PermissionFailure::invalid_number, se::PermissionFailure::contradictory_individual,
          se::PermissionFailure::input_limit, se::PermissionFailure::result_limit,
          se::PermissionFailure::allocation_failure})
        out.emplace_back(f);
    out.emplace_back(se::PolicyChanged{});
    out.emplace_back(se::CookieUnavailable{});
    return out;
}

bool name_is(std::string_view name, std::string_view lower) {
    return name.size() == lower.size() &&
           std::equal(name.begin(), name.end(), lower.begin(), [](char a, char b) {
               return (a >= 'A' && a <= 'Z' ? char(a + 32) : a) == b;
           });
}
bool name_starts(std::string_view name, std::string_view lower) {
    return name.size() >= lower.size() && name_is(name.substr(0, lower.size()), lower);
}

// C1: transport resource_limit (ST l.501; H l.135).
TEST(SessionEgress, C1_TransportResourceLimitIs431) {
    expect_reply(se::failure_reply(AccountTransportFailure::resource_limit), 431, base,
                 "resource_limit");
}
// C2: invalid request/header syntax (ST l.502; H l.136).
TEST(SessionEgress, C2_InvalidSyntaxIs400) {
    expect_reply(se::failure_reply(AccountTransportFailure::invalid_syntax), 400, base,
                 "invalid_primitive");
}
// C3: missing, malformed, duplicate or mixed credential (ST l.503; H l.137).
TEST(SessionEgress, C3_AuthenticationRequiredIs401WithChallenge) {
    expect_reply(se::failure_reply(AccountTransportFailure::authentication_required), 401,
                 with(challenge), "not_authorized");
}
// C4: Origin/CSRF rejection; the desktop path produces it for Bearer plus Origin (ST l.504, l.541).
TEST(SessionEgress, C4_OriginRejectionIs403) {
    expect_reply(se::failure_reply(AccountTransportFailure::origin_or_csrf_rejected), 403, base,
                 "not_authorized");
}
// C5: invalid trusted limits, ingress or crypto unavailable (ST l.507; H l.141).
TEST(SessionEgress, C5_TransportInvalidLimitsIs503) {
    expect_reply(se::failure_reply(AccountTransportFailure::invalid_limits), 503, base,
                 "unavailable");
}
TEST(SessionEgress, C5_IngressUnavailableIs503) {
    expect_reply(se::failure_reply(AccountTransportFailure::ingress_unavailable), 503, base,
                 "unavailable");
}
TEST(SessionEgress, C5_CryptoUnavailableIs503) {
    expect_reply(se::failure_reply(AccountTransportFailure::crypto_unavailable), 503, base,
                 "unavailable");
}
// C6: supplier missing/revoked/expired/invalid_input (ST l.503).
TEST(SessionEgress, C6_SupplierMissingIs401WithChallenge) {
    expect_reply(se::failure_reply(SessionFailure::missing), 401, with(challenge),
                 "not_authorized");
}
TEST(SessionEgress, C6_SupplierRevokedIs401WithChallenge) {
    expect_reply(se::failure_reply(SessionFailure::revoked), 401, with(challenge),
                 "not_authorized");
}
TEST(SessionEgress, C6_SupplierExpiredIs401WithChallenge) {
    expect_reply(se::failure_reply(SessionFailure::expired), 401, with(challenge),
                 "not_authorized");
}
TEST(SessionEgress, C6_SupplierInvalidInputIs401WithChallenge) {
    expect_reply(se::failure_reply(SessionFailure::invalid_input), 401, with(challenge),
                 "not_authorized");
}
// C7: actual valid session, required freshness absent (ST l.505, l.511-513).
TEST(SessionEgress, C7_FreshnessRequiredIs403WithReauthenticate) {
    expect_reply(se::failure_reply(SessionFailure::fresh_authentication_required), 403,
                 with(reauthenticate), "not_authorized");
}
// C8: supplier unavailable/invalid_stored_data/resource_limit/invalid_limits (ST l.507, l.509-510).
TEST(SessionEgress, C8_SupplierUnavailableIs503) {
    expect_reply(se::failure_reply(SessionFailure::unavailable), 503, base, "unavailable");
}
TEST(SessionEgress, C8_SupplierInvalidStoredDataIs503) {
    expect_reply(se::failure_reply(SessionFailure::invalid_stored_data), 503, base, "unavailable");
}
TEST(SessionEgress, C8_SupplierResourceLimitIs503) {
    expect_reply(se::failure_reply(SessionFailure::resource_limit), 503, base, "unavailable");
}
TEST(SessionEgress, C8_SupplierInvalidLimitsIs503) {
    expect_reply(se::failure_reply(SessionFailure::invalid_limits), 503, base, "unavailable");
}
// C10: permission deny or facts_unavailable (H l.142).
TEST(SessionEgress, C10_PermissionDenyIs403) {
    expect_reply(se::failure_reply(se::PermissionFailure::deny), 403, base, "not_authorized");
}
TEST(SessionEgress, C10_PermissionFactsUnavailableIs403) {
    expect_reply(se::failure_reply(se::PermissionFailure::facts_unavailable), 403, base,
                 "not_authorized");
}
// C11: the eight invalid_* errors and the three inability errors (H l.143-144).
TEST(SessionEgress, C11_PermissionErrorsAre503) {
    for (auto f :
         {se::PermissionFailure::invalid_limits, se::PermissionFailure::invalid_reference,
          se::PermissionFailure::invalid_catalog, se::PermissionFailure::invalid_facts,
          se::PermissionFailure::invalid_request, se::PermissionFailure::invalid_policy,
          se::PermissionFailure::invalid_number, se::PermissionFailure::contradictory_individual,
          se::PermissionFailure::input_limit, se::PermissionFailure::result_limit,
          se::PermissionFailure::allocation_failure}) {
        SCOPED_TRACE(static_cast<int>(f));
        expect_reply(se::failure_reply(f), 503, base, "unavailable");
    }
}
// C12: every failure carries no-store and json, no Set-Cookie, Location or Access-Control-*,
// a body of at most 1024 bytes and a generated header block of at most 2048 bytes
// (ST l.482-485, l.493-497).
TEST(SessionEgress, C12_EveryFailureIsBoundedAndCarriesNoCredentialHeader) {
    for (const auto &observation : every_observation()) {
        SCOPED_TRACE(observation.index());
        const auto got = se::failure_reply(observation);
        ASSERT_GE(got.headers.size(), 2u);
        EXPECT_EQ(got.headers[0], base[0]);
        EXPECT_EQ(got.headers[1], base[1]);
        std::size_t block = 0;
        for (const auto &h : got.headers) {
            EXPECT_FALSE(name_is(h.name, "set-cookie"));
            EXPECT_FALSE(name_is(h.name, "location"));
            EXPECT_FALSE(name_starts(h.name, "access-control-"));
            block += h.name.size() + 2 + h.value.size() + 2;
        }
        EXPECT_LE(block, 2048u);
        EXPECT_LE(got.body.size(), 1024u);
        EXPECT_FALSE(got.body.empty());
    }
}
// C13: missing/revoked/expired/invalid_input and the transport 401 are byte-identical
// (ST l.510-511: no detail of the reason).
TEST(SessionEgress, C13_Every401IsIdentical) {
    const auto transport = se::failure_reply(AccountTransportFailure::authentication_required);
    for (auto f : {SessionFailure::missing, SessionFailure::revoked, SessionFailure::expired,
                   SessionFailure::invalid_input}) {
        SCOPED_TRACE(static_cast<int>(f));
        const auto got = se::failure_reply(f);
        EXPECT_EQ(got.status, transport.status);
        EXPECT_EQ(got.headers, transport.headers);
        EXPECT_EQ(got.body, transport.body);
    }
    EXPECT_EQ(transport.status, 401);
}
// C14: the reauthenticate header only after an actual resolution requiring freshness
// (ST l.511-513): no other observation carries it.
TEST(SessionEgress, C14_ReauthenticateOnlyAfterResolvedFreshness) {
    for (const auto &observation : every_observation()) {
        SCOPED_TRACE(observation.index());
        const auto got = se::failure_reply(observation);
        const bool fresh =
            std::holds_alternative<SessionFailure>(observation) &&
            std::get<SessionFailure>(observation) == SessionFailure::fresh_authentication_required;
        EXPECT_EQ(std::count(got.headers.begin(), got.headers.end(), reauthenticate),
                  fresh ? 1 : 0);
        EXPECT_EQ(std::count(got.headers.begin(), got.headers.end(), challenge),
                  got.status == 401 ? 1 : 0);
    }
}

// The access step on the Qt policy owner, with a real S2 policy (session_policy) and a counted
// resolver standing in for the current supplier.
class ReadyProducer final : public sp::ReadinessProducer {
  public:
    sp::ReadinessState query(const sp::Readiness &) noexcept override {
        return sp::ReadinessState::live;
    }
};
// Synthetic lifecycle refs (session-lifecycle-v1 l.610-612): installation i, account a, session s.
ResolvedAccountSession resolved() { return {"i", "a", "s", "r", "p", 1000, 2000, true}; }
// ST §5: token Z is 64 ASCII zeros; built at run time.
std::string token_z() { return std::string(64, '0'); }

class SessionAccess : public ::testing::Test {
  protected:
    std::shared_ptr<ReadyProducer> producer = std::make_shared<ReadyProducer>();
    std::unique_ptr<sp::Policy> policy = sp::Policy::construct({11, 1}, {4, 4, 3}, producer);
    // The valid synthetic facts the S2 policy rows use (session_policy_candidate.hpp).
    subathon::server::session_policy_candidate::Facts facts;
    sp::Identity acknowledgment = 20;
    unsigned calls = 0;
    std::vector<SessionLookupRequest> lookups;
    std::vector<bool> fresh;
    AccountSessionResolution answer = resolved();
    se::Resolve resolve = [this](const SessionLookupRequest &request, bool require_fresh) {
        ++calls;
        lookups.push_back(request);
        fresh.push_back(require_fresh);
        return answer;
    };

    void SetUp() override { ASSERT_NE(policy, nullptr); }
    sp::Pin publish(const sp::Facts &next) {
        const auto attempt = policy->suspend();
        if (!attempt)
            return {};
        const auto candidate = policy->validate(*attempt, next);
        if (!candidate)
            return {};
        return policy->publish(candidate->attempt,
                               {*candidate, ++acknowledgment, next.profile, next.listener,
                                next.configuration, next.address});
    }
    static AccountSessionDigest digest(std::uint8_t fill) {
        AccountSessionDigest d{};
        d.fill(fill);
        return d;
    }
    static PreparedTransportSession prepared(AccountTransportKind kind, const sp::Pin &pin) {
        return {digest(7), kind, pin ? pin->reference : std::string()};
    }
};

// C9: prepared under `p`, the policy changed to `p2` before execution: 503 unavailable and the
// supplier is never called (ST l.426-428, l.507; AI l.325-327). Control: the current pin resolves.
TEST_F(SessionAccess, C9_ChangedPolicyAtExecutionIs503WithoutSupplier) {
    const auto old = publish(facts);
    ASSERT_NE(old, nullptr);
    auto changed = facts;
    changed.limits.result_bytes = 1;
    const auto current = publish(changed);
    ASSERT_NE(current, nullptr);
    ASSERT_FALSE(policy->is_current(old));
    const auto got = se::authorize(
        *policy, old, prepared(AccountTransportKind::desktop_bearer, old), "i", false, resolve);
    ASSERT_TRUE(std::holds_alternative<Reply>(got));
    expect_reply(std::get<Reply>(got), 503, base, "unavailable");
    EXPECT_EQ(calls, 0u);
    const auto control =
        se::authorize(*policy, current, prepared(AccountTransportKind::desktop_bearer, current),
                      "i", false, resolve);
    EXPECT_TRUE(std::holds_alternative<ResolvedAccountSession>(control));
    EXPECT_EQ(calls, 1u);
}
// The supplier gets the host's installation and the original digest, and the route's freshness
// (ST l.428-431); its resolution is the result.
TEST_F(SessionAccess, C9_CurrentPolicyResolvesTheOriginalDigest) {
    const auto pin = publish(facts);
    ASSERT_NE(pin, nullptr);
    const auto got = se::authorize(
        *policy, pin, prepared(AccountTransportKind::desktop_bearer, pin), "i", true, resolve);
    ASSERT_TRUE(std::holds_alternative<ResolvedAccountSession>(got));
    EXPECT_EQ(std::get<ResolvedAccountSession>(got).session_ref, "s");
    ASSERT_EQ(lookups.size(), 1u);
    EXPECT_EQ(lookups[0].installation_ref, "i");
    EXPECT_EQ(lookups[0].digest, digest(7));
    EXPECT_EQ(fresh, std::vector<bool>{true});
}
// C7 through the step: an actual resolution that requires freshness answers 403 + reauthenticate.
TEST_F(SessionAccess, C7_ResolvedFreshnessRequiredIs403WithReauthenticate) {
    const auto pin = publish(facts);
    ASSERT_NE(pin, nullptr);
    answer = SessionFailure::fresh_authentication_required;
    const auto got = se::authorize(
        *policy, pin, prepared(AccountTransportKind::desktop_bearer, pin), "i", true, resolve);
    ASSERT_TRUE(std::holds_alternative<Reply>(got));
    expect_reply(std::get<Reply>(got), 403, with(reauthenticate), "not_authorized");
    EXPECT_EQ(calls, 1u);
}
// C14 through the step: a transport refusal never reaches the supplier and never reauthenticates.
TEST_F(SessionAccess, C14_TransportRefusalNeverResolvesOrReauthenticates) {
    const auto pin = publish(facts);
    ASSERT_NE(pin, nullptr);
    const auto got = se::authorize(*policy, pin, AccountTransportFailure::authentication_required,
                                   "i", true, resolve);
    ASSERT_TRUE(std::holds_alternative<Reply>(got));
    expect_reply(std::get<Reply>(got), 401, with(challenge), "not_authorized");
    EXPECT_EQ(calls, 0u);
}
// F1: a desktop session revoked at execution answers 401 with the challenge and no Set-Cookie
// (ST l.503, l.546).
TEST_F(SessionAccess, F1_DesktopRevokedIs401WithChallengeAndNoCookie) {
    const auto pin = publish(facts);
    ASSERT_NE(pin, nullptr);
    answer = SessionFailure::revoked;
    const auto got = se::authorize(
        *policy, pin, prepared(AccountTransportKind::desktop_bearer, pin), "i", false, resolve);
    ASSERT_TRUE(std::holds_alternative<Reply>(got));
    const auto &reply = std::get<Reply>(got);
    expect_reply(reply, 401, with(challenge), "not_authorized");
    for (const auto &h : reply.headers)
        EXPECT_FALSE(name_is(h.name, "set-cookie"));
    EXPECT_EQ(calls, 1u);
}
// F2 (changed by the #264 narrowing, #1303 l.15/l.44): a prepared browser-cookie session on a
// current policy answers 503 unavailable, never resolves, sets no cookie and shows no token.
TEST_F(SessionAccess, F2_BrowserCookieSessionIsUnavailable) {
    const auto pin = publish(facts);
    ASSERT_NE(pin, nullptr);
    const auto got = se::authorize(
        *policy, pin, prepared(AccountTransportKind::browser_cookie, pin), "i", false, resolve);
    ASSERT_TRUE(std::holds_alternative<Reply>(got));
    const auto &reply = std::get<Reply>(got);
    expect_reply(reply, 503, base, "unavailable");
    for (const auto &h : reply.headers) {
        EXPECT_FALSE(name_is(h.name, "set-cookie"));
        EXPECT_EQ(h.value.find(token_z()), std::string::npos);
    }
    EXPECT_EQ(reply.body.find(token_z()), std::string::npos);
    EXPECT_EQ(calls, 0u);
}
} // namespace
