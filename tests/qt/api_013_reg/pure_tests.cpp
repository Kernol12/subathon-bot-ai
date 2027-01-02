// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B, pure rows: the desktop_sign_in guard purpose (EI A, 1280.5 and
// 1280.7 Q1), its policy line (HE1), the secret reply carrier (EG A1) and the capability
// registry entries (HE3). Expected values come from http-api-login-v1 (LG),
// http-api-owner-setup-v1 (OS), session-transport-v1 (ST), http-api-v1 (H) and the owner
// answers, never from the code. Synthetic values only; tokens and codes are built at run time.
#include "../../acceptance/session_policy_candidate.hpp"
#include "auth_secret_reply.hpp"
#include "session_policy.hpp"
#include "session_transport.hpp"

#include <QtTest/QtTest>

#include <array>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <subathon/server/api_negotiation.hpp>
#include <variant>
#include <vector>

namespace {
using namespace subathon::server;
namespace sp = session_policy;
namespace reply = auth_reply;
using Purpose = AccountTransportPurpose;
using Failure = AccountTransportFailure;

constexpr std::string_view configured = "https://timer.example";

// One ingress read: POST to a pre-session route with the given fields (ST §3 source).
struct Source final : AccountIngressSource {
    std::string_view method = "POST";
    std::vector<AccountHeaderView> fields;
    int reads = 0;
    AccountIngressRead read_current(const AccountTransportLimits &) override {
        ++reads;
        return AccountIngressView{method, configured, "p", fields};
    }
};
// A supplier that counts: a pre-session guard never resolves a credential (ST l.376-386).
int g_supplier_calls = 0;
PreparedAccountSession counting_supplier(void *, std::string_view) {
    ++g_supplier_calls;
    return SessionFailure::unavailable;
}
AccountTransportResult guard(Purpose purpose, std::vector<AccountHeaderView> fields,
                             std::string_view method = "POST") {
    Source source;
    source.method = method;
    source.fields = std::move(fields);
    return testing::prepare_transport(source, purpose, {}, counting_supplier, nullptr);
}
bool passes(const AccountTransportResult &r) {
    const auto *g = std::get_if<BrowserSignInGuard>(&r);
    return g && g->policy_revision_ref == "p";
}
bool refused_as(const AccountTransportResult &r, Failure f) {
    const auto *got = std::get_if<Failure>(&r);
    return got && *got == f;
}
const std::string token_z = std::string(64, '0'); // ST §5 token Z
const AccountHeaderView origin_field{"Origin", configured};
const AccountHeaderView marker_field{"X-Subathon-CSRF", "1"};

// HE1 harness: a seeded SESSION-010 policy (the API-013 fixture's seed) and its validation of
// the candidate facts with one more route.
struct LiveReadiness final : sp::ReadinessProducer {
    sp::ReadinessState query(const sp::Readiness &) noexcept override {
        return sp::ReadinessState::live;
    }
};
bool route_validates(std::string method, Purpose purpose) {
    const auto readiness = std::make_shared<LiveReadiness>();
    const sp::Facts f = session_policy_candidate::Facts{};
    // A fresh policy holds no snapshot, so no drain is required and only the facts' own
    // validity (the route rule among them) decides.
    auto policy = sp::Policy::construct({1, 1}, {8, 8, 8}, readiness);
    if (!policy)
        qFatal("FIXTURE: constructed policy");
    const auto attempt = policy->suspend();
    if (!attempt)
        qFatal("FIXTURE: suspend for a validation");
    sp::Facts g = f;
    g.routes.push_back({"/api/v1/login", std::move(method), purpose});
    return policy->validate(*attempt, g).has_value();
}

// The 8 synthetic recovery codes of OS §7 (26 x `0` ... 26 x `7`), concatenated.
std::string codes_0_to_7() {
    std::string out;
    for (char c = '0'; c <= '7'; ++c)
        out += std::string(26, c);
    return out;
}
std::string text(std::span<const std::byte> b) {
    return {reinterpret_cast<const char *>(b.data()), b.size()};
}
} // namespace

class Api013RegPureTests final : public QObject {
    Q_OBJECT
  private slots:
    // HE1 (EI A; 1280.7 Q1, Q3): desktop_sign_in is a valid route purpose with POST only, like
    // browser_sign_in_guard (ST l.376). Positive control: the merged guard purpose with POST.
    void he1_policy_desktop_sign_in_post_only() {
        QVERIFY2(route_validates("POST", Purpose::browser_sign_in_guard),
                 "control: browser_sign_in_guard POST validates");
        QVERIFY2(route_validates("POST", Purpose::desktop_sign_in),
                 "desktop_sign_in with POST validates");
        QVERIFY2(!route_validates("GET", Purpose::desktop_sign_in),
                 "desktop_sign_in with GET is refused");
    }

    // HB09 (LG l.68-73, L18-L20): the desktop login guard passes only with Origin and the
    // marker both absent; Origin only and marker only fail the guard (403 at the route); the
    // browser pair is no desktop login (503 at the route, checked on the wire).
    void hb09_desktop_sign_in_both_absent_passes() {
        g_supplier_calls = 0;
        QVERIFY2(passes(guard(Purpose::desktop_sign_in, {})), "no Origin, no marker: guard passes");
        QCOMPARE(g_supplier_calls, 0);
    }
    void hb09_desktop_sign_in_origin_only_refused() {
        QVERIFY2(refused_as(guard(Purpose::browser_sign_in_guard, {origin_field}),
                            Failure::origin_or_csrf_rejected),
                 "control: the browser guard refuses Origin without the marker");
        QVERIFY2(refused_as(guard(Purpose::desktop_sign_in, {origin_field}),
                            Failure::origin_or_csrf_rejected),
                 "Origin only: origin_or_csrf_rejected");
    }
    void hb09_desktop_sign_in_marker_only_refused() {
        QVERIFY2(refused_as(guard(Purpose::desktop_sign_in, {marker_field}),
                            Failure::origin_or_csrf_rejected),
                 "marker only: origin_or_csrf_rejected");
    }
    void hb09_desktop_sign_in_browser_pair_not_passed() {
        QVERIFY2(passes(guard(Purpose::browser_sign_in_guard, {marker_field, origin_field})),
                 "control: the browser pair passes the browser guard");
        const auto r = guard(Purpose::desktop_sign_in, {marker_field, origin_field});
        QVERIFY2(std::holds_alternative<Failure>(r), "browser pair: no desktop guard pass");
    }
    void hb09_desktop_sign_in_get_refused() {
        QVERIFY2(std::holds_alternative<Failure>(guard(Purpose::desktop_sign_in, {}, "GET")),
                 "desktop_sign_in is POST only");
    }

    // HB10 (LG l.69-70, L21): a stray Authorization or account cookie does not authenticate:
    // the guard passes as without it and the supplier is never called.
    void hb10_stray_credentials_ignored() {
        const std::string bearer = "Bearer " + token_z;
        const std::string cookie = "__Host-subathon_session=" + token_z;
        g_supplier_calls = 0;
        QVERIFY2(passes(guard(Purpose::desktop_sign_in, {{"Authorization", bearer}})),
                 "stray Authorization: guard passes");
        QVERIFY2(passes(guard(Purpose::desktop_sign_in, {{"Cookie", cookie}})),
                 "stray account cookie: guard passes");
        QCOMPARE(g_supplier_calls, 0);
        QVERIFY2(refused_as(guard(Purpose::browser_sign_in_guard, {{"Authorization", bearer}}),
                            Failure::authentication_required),
                 "control: the browser guard forbids Authorization (ST l.377)");
    }

    // HB07 part (LG §3): the LoginResult is exactly 84 bytes, one member, no newline.
    void hb07_login_result_bytes() {
        reply::SecretReply r;
        QVERIFY(reply::write_login_result(r, std::span<const char, 64>(token_z.data(), 64)));
        const std::string expected = "{\"session_token\":\"" + token_z + "\"}";
        QCOMPARE(expected.size(), std::size_t(84));
        QCOMPARE(r.size(), std::size_t(84));
        QCOMPARE(QByteArray::fromStdString(text(r.bytes())), QByteArray::fromStdString(expected));
    }
    // ST l.331-340: only 64 lowercase hex; anything else is refused and nothing is held.
    void hb07_login_result_refuses_non_lowerhex() {
        for (const char bad : {'A', 'g', ' '}) {
            std::string token = token_z;
            token[17] = bad;
            reply::SecretReply r;
            QVERIFY(!reply::write_login_result(r, std::span<const char, 64>(token.data(), 64)));
            QCOMPARE(r.size(), std::size_t(0));
            QVERIFY(r.bytes().empty());
        }
    }
    // HB13 part (OS l.122-132, §7): the 8 codes in port order, exactly 252 bytes.
    void hb13_owner_setup_result_bytes() {
        const auto codes = codes_0_to_7();
        reply::SecretReply r;
        QVERIFY(reply::write_owner_setup_result(r, codes));
        std::string expected = "{\"recovery_codes\":[";
        for (int i = 0; i < 8; ++i)
            expected += (i ? ",\"" : "\"") + codes.substr(std::size_t(i) * 26, 26) + "\"";
        expected += "]}";
        QCOMPARE(expected.size(), std::size_t(252));
        QCOMPARE(r.size(), std::size_t(252));
        QCOMPARE(QByteArray::fromStdString(text(r.bytes())), QByteArray::fromStdString(expected));
    }
    // OS S02: 7 or 9 codes, a lower-case or `I` symbol is no OwnerSetupResult.
    void hb13_owner_setup_result_refuses_bad_codes() {
        const auto good = codes_0_to_7();
        std::vector<std::string> bad{good.substr(0, 182), good + std::string(26, '8'), good};
        bad[2][40] = 'a';
        auto with_i = good;
        with_i[3] = 'I';
        bad.push_back(with_i);
        for (const auto &codes : bad) {
            reply::SecretReply r;
            QVERIFY(!reply::write_owner_setup_result(r, codes));
            QCOMPARE(r.size(), std::size_t(0));
        }
    }
    // EG A1: wipe() leaves the carrier holding nothing.
    void eg_wipe_holds_nothing() {
        reply::SecretReply r;
        QVERIFY(reply::write_owner_setup_result(r, codes_0_to_7()));
        QCOMPARE(r.size(), std::size_t(252));
        r.wipe();
        QCOMPARE(r.size(), std::size_t(0));
        QVERIFY(r.bytes().empty());
    }

    // HE3 (H §6 l.202-208, OS H4, LG l.24-25): the registry lists both families in table order;
    // a server advertises them only when enabled. Control: a registered entry before #1280.
    void he3_registry_entries() {
        const std::vector<std::string_view> expected{"api.timer-editorial.v1",
                                                     "api.milestone-progress.v1",
                                                     "api.timer-lifecycle.v1",
                                                     "api.owner-setup.v1",
                                                     "api.login.v1",
                                                     "api.setup-status.v1",
                                                     "api.setup-trial.v1",
                                                     "api.provider-status.v1",
                                                     "api.overlay-links.v1",
                                                     "api.twitch-setup.v1",
                                                     "api.streamelements-setup.v1",
                                                     "api.contribution-review.v1",
                                                     "api.setup-time.v1",
                                                     "api.setup-rules.v1",
                                                     "api.milestone-details.v1",
                                                     "api.setup-milestones.v1",
                                                     "api.backup-status.v1",
                                                     "api.backup-settings.v1",
                                                     "api.backup-now.v1",
                                                     "api.restore-review.v1",
                                                     "api.timer-adjustment.v1",
                                                     "api.credited-support.v1",
                                                     "api.timer-debt.v1",
                                                     "api.support-refund.v1",
                                                     "api.rates.v1",
                                                     "api.review-previews.v1",
                                                     "api.live-rules.v1",
                                                     "api.setup-trial-kinds.v1",
                                                     "api.own-sessions.v1"};
        const std::vector<std::string_view> actual(api_negotiation::registry.begin(),
                                                   api_negotiation::registry.end());
        QCOMPARE(actual.size(), expected.size());
        QVERIFY2(actual == expected, "registry order of H §6");
    }
    void he3_advertised_only_when_enabled() {
        const std::array<std::string_view, 1> control{"api.timer-lifecycle.v1"};
        QVERIFY2(std::holds_alternative<api_negotiation::Profile>(
                     api_negotiation::make_profile(true, control, configured)),
                 "control: a registered entry builds a profile");
        const std::array<std::string_view, 2> both{"api.login.v1", "api.owner-setup.v1"};
        const auto enabled = api_negotiation::make_profile(true, both, configured);
        QVERIFY2(std::holds_alternative<api_negotiation::Profile>(enabled),
                 "both entries are registered");
        const std::vector<std::string> order{"api.owner-setup.v1", "api.login.v1"};
        QVERIFY(std::get<api_negotiation::Profile>(enabled).advertised() == order);
        const auto none = api_negotiation::make_profile(true, {}, configured);
        QVERIFY(std::holds_alternative<api_negotiation::Profile>(none));
        QVERIFY(std::get<api_negotiation::Profile>(none).advertised().empty());
    }
};

QTEST_APPLESS_MAIN(Api013RegPureTests)
#include "pure_tests.moc"
