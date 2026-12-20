// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B, wire rows HB02-HB17, HE2 and the correlation rows of 1280.7 Q5,
// plus the decoder adapter rows (HB06 and the adapters' contract). Each row is one process
// (the native profile and the Drogon application install once per process). Expected bytes
// come from LG, OS, BF, RB2/RB3 and the owner answers (fixture.hpp header), never from the host.
// Rows marked ET-pending use the owner-setup guard of owner item ET option A (reference-http-v1
// l.160-167: marker absent or one `1`, Origin absent or the configured one).
#include "auth_route_decoders.hpp"
#include "fixture.hpp"

#include <subathon/server/session_lifecycle.hpp>

using namespace api013reg;
namespace {
using account_sessions_fixture::scenario;
using subathon::server::CredentialPublication;
using subathon::server::SessionClockSample;
using subathon::server::SessionCredentialMetadata;
using subathon::server::SessionRetention;

SessionCredentialMetadata meta() {
    return {"i", "A", "S1", "R1", SessionRetention::normal, 2000, 2000, 86402000};
}
auth::testing::RequestLeaves newest(const LiveAuthHost &h) {
    const auto all = AuthAccess::requests(*h.auth_host);
    require(!all.empty(), "An admitted original's leaves");
    return all.back();
}
std::string text(const std::vector<std::byte> &b) {
    return {reinterpret_cast<const char *>(b.data()), b.size()};
}
std::span<const std::byte> view(const std::string &s) {
    return {reinterpret_cast<const std::byte *>(s.data()), s.size()};
}
// Publishes the LoginResult of token Z for the original admitted last.
CredentialPublication publish_z(LiveAuthHost &h) {
    const auto emitter = h.bridge->claim_login_emitter();
    require(emitter != nullptr, "A claimed login emitter");
    const auto t = token_z();
    return emitter->publish(std::span<const char, 64>(t.data(), 64), meta(),
                            SessionClockSample{2000});
}
} // namespace

class Api013RegWireTests final : public QObject {
    Q_OBJECT
  private slots:
    // HB02 (RB2 l.131-149): a valid desktop login reaches the sign_in starter once, with the
    // job holding exactly the password and the selection `streamer`; nothing answered yet.
    void HB02_login_reaches_dispatcher() {
        scenario([] {
            LiveAuthHost h;
            auto o = h.open(post(login_path, login_body()));
            require(h.admitted_logins(1), "HB02: one admitted sign_in original");
            const auto q = newest(h);
            require(q.purpose == auth::AuthPurpose::sign_in, "HB02: purpose sign_in");
            require(q.selection == user(), "HB02: selection streamer");
            require(q.job_allocated && text(q.job) == pw8(), "HB02: job = the password");
            require(h.logins.size() == 1 && h.resolves == 0, "HB02: no session resolved");
        });
    }
    // HB03 (RB2 l.172-185, OS §3), ET-pending: the desktop owner-setup request (marker `1`, no
    // Origin, desktop/src/http_transport.cpp) reaches the initial_owner starter once; the job
    // holds the password, P15 was called once (GE G5).
    void HB03_owner_setup_reaches_m1() {
        scenario([] {
            LiveAuthHost h;
            auto o = h.open(post(setup_path, setup_body(), marker));
            require(h.admitted_setups(1), "HB03: one admitted initial_owner original");
            const auto q = newest(h);
            require(q.job_allocated && text(q.job) == pw8(), "HB03: job password");
            require(q.selection == user(), "HB03: selection streamer");
            require(h.keys->calls == 1 && h.logins.empty(), "HB03: P15 once, no login");
        });
    }
    // HB04 (RB3 item 10, LG l.155-158): no budget registered: the fixed 503 and close.
    void HB04_no_budget_fixed_503() {
        scenario([] {
            LiveAuthHost h({false});
            const auto r = h.send(post(login_path, login_body()));
            require(r.closed && r.bytes == unavailable, "HB04: fixed 503 unavailable");
            require(h.logins.empty(), "HB04: nothing admitted");
        });
    }
    // HB07 (LG §3 l.85-102): the published token reaches the peer as exactly the 84-byte
    // LoginResult with the K1 lines; the emitter reports the handoff.
    void HB07_login_token_reply() {
        scenario([] {
            LiveAuthHost h;
            std::optional<CredentialPublication> sent;
            h.on_login = [&](auth::AuthRequestHandle &) { sent = publish_z(h); };
            const auto r = h.send(post(login_path, login_body()));
            const std::string body = "{\"session_token\":\"" + token_z() + "\"}";
            require(r.closed && r.bytes == ok_reply(body), "HB07: 200 LoginResult, K1");
            require(sent == CredentialPublication::handed_to_emitter, "HB07: handed to emitter");
        });
    }
    // 1280.7 Q5 (LG l.38-40): a valid correlation is echoed in the success header.
    void HB07_login_token_correlation_echo() {
        scenario([] {
            LiveAuthHost h;
            h.on_login = [&](auth::AuthRequestHandle &) { (void)publish_z(h); };
            const auto r = h.send(post(login_path, login_body(), correlation_line()));
            const std::string body = "{\"session_token\":\"" + token_z() + "\"}";
            require(r.closed && r.bytes == ok_reply(body, correlation), "Q5: success echo");
        });
    }
    // HB07 (LG l.111-115): with no waiting request the emitter reports delivery_unknown.
    void HB12_emitter_without_original_unknown() {
        scenario([] {
            LiveAuthHost h;
            const auto emitter = h.bridge->claim_login_emitter();
            require(emitter != nullptr, "HB12: an emitter even without an original");
            const auto t = token_z();
            require(emitter->publish(std::span<const char, 64>(t.data(), 64), meta(),
                                     SessionClockSample{2000}) ==
                        CredentialPublication::delivery_unknown,
                    "HB12: delivery_unknown");
        });
    }
    // HB07 (LG §3 l.94-102, l.111-115; auth_login_parts.hpp "the emitter claimed for that
    // original"; advisor 1280.26, R1280W-1): the emitter claimed in A's starter stays bound to
    // A after B was admitted; a claim outside any starter is bound to nothing. A's peer gets the
    // whole LoginResult, B's peer only the fixed 503 when B ends without a reply.
    void HB07_emitter_bound_to_own_original() {
        scenario([] {
            LiveAuthHost h;
            std::vector<std::shared_ptr<subathon::server::SessionCredentialEmitter>> own;
            h.on_login = [&](auth::AuthRequestHandle &) {
                own.push_back(h.bridge->claim_login_emitter());
            };
            auto a = h.open(post(login_path, login_body()));
            require(h.admitted_logins(1), "HB07 own: A admitted");
            h.logins[0].end_password_work();
            require(!AuthAccess::inspect(*h.auth_host).permit_held, "HB07 own: A's permit freed");
            auto b = h.open(post(login_path, login_body()));
            require(h.admitted_logins(2), "HB07 own: B admitted");
            require(own.size() == 2 && own[0] && own[1], "HB07 own: one emitter per starter");
            const auto t = token_z();
            const std::span<const char, 64> z(t.data(), 64);
            const auto late = h.bridge->claim_login_emitter();
            require(late && late->publish(z, meta(), SessionClockSample{2000}) ==
                                CredentialPublication::delivery_unknown,
                    "HB07 own: a claim outside a starter reaches no original");
            require(own[0]->publish(z, meta(), SessionClockSample{2000}) ==
                        CredentialPublication::handed_to_emitter,
                    "HB07 own: A's emitter hands to A");
            const auto ra = a.read();
            require(ra.closed && ra.bytes == ok_reply("{\"session_token\":\"" + t + "\"}"),
                    "HB07 own: A's peer gets the 200 LoginResult, K1");
            h.logins[1].cancel();
            const auto rb = b.read();
            require(rb.closed && rb.bytes == unavailable, "HB07 own: B's peer gets the fixed 503");
        });
    }
    // HB08 (LG l.142, l.151-154): the refusal set of a sign_in original is 403 not_authorized.
    void HB08_refusal_403() {
        scenario([] {
            LiveAuthHost h;
            h.stages->refusal = "not_authorized";
            h.on_login = [](auth::AuthRequestHandle &q) {
                (void)q.try_stage(auth::StageKind::initial_read, {});
            };
            const auto r = h.send(post(login_path, login_body()));
            require(r.closed && r.bytes == forbidden, "HB08: 403 not_authorized");
        });
    }
    // 1280.7 Q5 (LG l.38-40): the 403 body echoes a valid correlation; no echo header.
    void HB08_refusal_403_correlation_echo() {
        scenario([] {
            LiveAuthHost h;
            h.stages->refusal = "not_authorized";
            h.on_login = [](auth::AuthRequestHandle &q) {
                (void)q.try_stage(auth::StageKind::initial_read, {});
            };
            const auto r = h.send(post(login_path, login_body(), correlation_line()));
            require(r.closed && r.bytes == forbidden_with(correlation), "Q5: 403 body echo");
        });
    }
    // 1280.7 Q5: a correlation of invalid shape gets the fixed 503 (EH = B2), nothing admitted.
    void Q5_invalid_correlation_fixed_503() {
        scenario([] {
            LiveAuthHost h;
            const auto r =
                h.send(post(login_path, login_body(), "X-Subathon-Correlation-Id: XY\r\n"));
            require(r.closed && r.bytes == unavailable, "Q5: invalid correlation 503");
            require(h.logins.empty(), "Q5: nothing admitted");
        });
    }
    // HB09 (LG l.68-73, L18-L20; 1280.7 Q2): guard rows on the wire.
    void HB09_origin_only_403() {
        scenario([] {
            LiveAuthHost h;
            const auto r = h.send(post(login_path, login_body(), origin_line()));
            require(r.closed && r.bytes == forbidden && h.logins.empty(), "HB09: Origin only");
        });
    }
    void HB09_marker_only_403() {
        scenario([] {
            LiveAuthHost h;
            const auto r = h.send(post(login_path, login_body(), marker));
            require(r.closed && r.bytes == forbidden && h.logins.empty(), "HB09: marker only");
        });
    }
    void HB09_browser_pair_503() {
        scenario([] {
            LiveAuthHost h;
            const auto r =
                h.send(post(login_path, login_body(), std::string(marker) + origin_line()));
            require(r.closed && r.bytes == unavailable && h.logins.empty(), "HB09: browser pair");
        });
    }
    // HB10 (LG l.69-70, L21): a stray Authorization is ignored: the login is admitted as HB02
    // and no session is resolved.
    void HB10_stray_authorization_ignored() {
        scenario([] {
            LiveAuthHost h;
            auto o = h.open(post(login_path, login_body(), bearer(token_z())));
            require(h.admitted_logins(1), "HB10: admitted");
            require(newest(h).selection == user() && h.resolves == 0, "HB10: not adopted");
        });
    }
    // HB11 (LG l.144, L22): while the permit is held, a second login gets the fixed 503.
    void HB11_busy_permit_503() {
        scenario([] {
            LiveAuthHost h;
            auto first = h.open(post(login_path, login_body()));
            require(h.admitted_logins(1), "HB11: first original holds the permit");
            const auto r = h.send(post(login_path, login_body()));
            require(r.closed && r.bytes == unavailable, "HB11: busy 503");
            require(h.logins.size() == 1, "HB11: no second admission");
        });
    }
    // HB13 (OS l.122-132, IE E5), ET-pending: the secret output delivers the 8 codes as the
    // exact 252-byte OwnerSetupResult with the K1 lines.
    void HB13_owner_setup_codes_reply() {
        scenario([] {
            LiveAuthHost h;
            bool reserved = false;
            h.on_setup = [&](auth::AuthRequestHandle &) {
                const auto out = h.bridge->secret_output();
                reserved = out && out->reserve();
                if (reserved) {
                    const auto codes = codes_0_to_7();
                    out->deliver(codes);
                    out->release();
                }
            };
            const auto r = h.send(post(setup_path, setup_body(), marker));
            require(reserved, "HB13: output reserved");
            require(r.closed && r.bytes == ok_reply(recovery_body(codes_0_to_7())),
                    "HB13: 200 OwnerSetupResult, K1");
        });
    }
    // HB14 (OS l.144-150, l.177-179 H2), ET-pending: an original that ends with no reply gets
    // 503 unavailable rather than a silent close.
    void HB14_owner_setup_end_without_reply_503() {
        scenario([] {
            LiveAuthHost h;
            h.on_setup = [](auth::AuthRequestHandle &q) { q.cancel(); };
            const auto r = h.send(post(setup_path, setup_body(), marker));
            require(r.closed && r.bytes == unavailable, "HB14: 503 unavailable");
        });
    }
    // HB15 (LG l.55, l.146; EH = B2): remembered login is unavailable; nothing admitted.
    void HB15_remember_true_503() {
        scenario([] {
            LiveAuthHost h;
            const auto body =
                obj({{"username", str(user())}, {"password", str(pw8())}, {"remember", "true"}});
            const auto r = h.send(post(login_path, body));
            require(r.closed && r.bytes == unavailable && h.logins.empty(), "HB15: remember");
        });
    }
    // HB15 (LG l.29-31, R01; characterisation): re-authentication answers 503 after phases 1-3,
    // no session read. Positive control: the composed probe route still answers.
    void HB15_reauthenticate_503() {
        scenario([] {
            LiveAuthHost h;
            const auto r = h.send(post(reauth_path, "{}", bearer(token_z())));
            require(r.closed && r.bytes == unavailable && h.resolves == 0, "HB15: reauthenticate");
            // After the row: the control's own session read would count in `resolves`.
            const auto control = h.send(request("GET", probe, bearer(token_z())));
            require(control.closed && control.bytes == probe_ok, "HB15: control probe");
        });
    }
    // HB16 (LG l.136, H §1 interim; characterisation): GET on each AUTH path is the listener's
    // fixed 400 and close. Positive control: the composed probe route still answers.
    void HB16_get_fixed_400() {
        scenario([] {
            LiveAuthHost h;
            const auto control = h.send(request("GET", probe, bearer(token_z())));
            require(control.closed && control.bytes == probe_ok, "HB16: control probe");
            for (const auto path : {login_path, setup_path, reauth_path}) {
                const auto r = h.send(request("GET", path, {}));
                require(r.closed && r.bytes == fixed_400, "HB16: GET fixed 400");
            }
        });
    }
    // HB17 (R606-4, R-check PS2; check row): with the real budget on the shared elapsed source,
    // the admitted original carries a fixed lease and pipeline deadline.
    void HB17_shared_elapsed_source() {
        scenario([] {
            LiveAuthHost h;
            auto o = h.open(post(login_path, login_body()));
            require(h.admitted_logins(1), "HB17: admitted with the real budget");
            const auto q = newest(h);
            require(q.lease_deadline > 0 && q.pipeline_deadline > 0, "HB17: deadlines fixed");
        });
    }
    // HE2 (OS l.44-47, ET option A), ET-pending: the owner-setup guard on the wire.
    void HE2_setup_configured_origin_admitted() {
        scenario([] {
            LiveAuthHost h;
            auto o = h.open(post(setup_path, setup_body(), std::string(marker) + origin_line()));
            require(h.admitted_setups(1), "HE2: marker and configured Origin");
        });
    }
    void HE2_setup_no_marker_admitted() {
        scenario([] {
            LiveAuthHost h;
            auto o = h.open(post(setup_path, setup_body()));
            require(h.admitted_setups(1), "HE2: no marker, no Origin (RH l.165-166)");
        });
    }
    void HE2_setup_foreign_origin_403() {
        scenario([] {
            LiveAuthHost h;
            const auto r = h.send(
                post(setup_path, setup_body(), std::string(marker) + std::string(foreign_origin)));
            require(r.closed && r.bytes == forbidden && h.setups.empty(), "HE2: foreign Origin");
        });
    }
    void HE2_setup_bad_marker_403() {
        scenario([] {
            LiveAuthHost h;
            const auto r = h.send(post(setup_path, setup_body(), "X-Subathon-CSRF: 2\r\n"));
            require(r.closed && r.bytes == forbidden && h.setups.empty(), "HE2: marker 2");
        });
    }

    // Adapter rows (LG §2, OS §2, RB2 l.128-149; HB06).
    void AD1_login_adapter_measure_decode() {
        scenario([] {
            ar::LoginRouteDecoder d;
            const auto body = login_body();
            require(d.measure(view(body)) == std::optional<std::size_t>(8), "AD1: length 8");
            std::string password(8, '\xEE'), selection;
            require(d.decode(view(body), std::as_writable_bytes(std::span(password)), selection),
                    "AD1: pass 2");
            require(password == pw8() && selection == user(), "AD1: bytes and selection");
        });
    }
    void AD2_login_adapter_refuses_remember_true() {
        scenario([] {
            ar::LoginRouteDecoder d;
            const auto control =
                obj({{"username", str(user())}, {"password", str(pw8())}, {"remember", "false"}});
            require(d.measure(view(control)) == std::optional<std::size_t>(8),
                    "AD2: remember false accepted");
            const auto body =
                obj({{"username", str(user())}, {"password", str(pw8())}, {"remember", "true"}});
            require(!d.measure(view(body)), "AD2: remember true refused in pass 1");
        });
    }
    void HB06_login_adapter_wrong_span_writes_nothing() {
        scenario([] {
            ar::LoginRouteDecoder d;
            const auto body = login_body();
            require(d.measure(view(body)) == std::optional<std::size_t>(8), "HB06: measured");
            std::string buffer(16, '\xEE'), selection = "unchanged";
            require(!d.decode(view(body), std::as_writable_bytes(std::span(buffer).first(7)),
                              selection),
                    "HB06: wrong span refused");
            require(buffer == std::string(16, '\xEE') && selection == "unchanged",
                    "HB06: nothing written");
        });
    }
    void AD3_owner_setup_adapter() {
        scenario([] {
            ar::OwnerSetupRouteDecoder d;
            const auto body = setup_body();
            const auto lengths = d.measure(view(body));
            require(lengths && lengths->password == 8 && lengths->token == 26, "AD3: lengths");
            std::string password(8, '\xEE'), code(26, '\xEE');
            si::GuardedSelection selection;
            require(d.decode(view(body), std::as_writable_bytes(std::span(password)),
                             std::as_writable_bytes(std::span(code)), selection),
                    "AD3: pass 2");
            require(password == pw8() && code == code26(), "AD3: both secrets");
            require(selection.username == std::optional<std::string>(user()), "AD3: username");
            std::string short_code(25, '\xEE');
            si::GuardedSelection untouched;
            require(!d.decode(view(body), std::as_writable_bytes(std::span(password)),
                              std::as_writable_bytes(std::span(short_code)), untouched) &&
                        short_code == std::string(25, '\xEE') && !untouched.username,
                    "AD3: wrong span writes nothing");
        });
    }
};

QTEST_GUILESS_MAIN(Api013RegWireTests)
#include "wire_tests.moc"
