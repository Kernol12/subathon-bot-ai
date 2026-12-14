// SPDX-License-Identifier: GPL-3.0-or-later
// #1129 (API-013-PWD) route 1-A, native SESSION-010 lane (N): the AUTH hook inside the real
// #591 capture, rows A2-A6, B1-B5, C3-C5, C7, G1, G2 and G4-G6 of the #1129 case table
// (host-auth rebase part 2 §R4). The Qt step's outcome of each row follows from the handoff
// checked here; the (N+Q) rows check it again in tests/qt/api_013/real_tests.cpp. Expected
// values come from §R4 and the case table, never from the code under test. The port is a
// fake (this lane has no auth host): it records each reservation and its release.
#include "../qt/api_013/test_grammar.hpp"
#include "ingress_fixture.hpp"

namespace session_ingress_test {
namespace {
namespace sx = subathon::server::session_ingress;
namespace tg = subathon::server::session_ingress::testing;
using Failure = AccountTransportFailure;

// The browser sign-in guard's request on the AUTH route (POST, same-origin marker), its
// upstream projection, then `body` with its Content-Length.
std::string auth_request(std::string_view body, std::string_view method = "POST",
                         std::string_view path = auth_target) {
    std::string head(method);
    head.append(" ").append(path).append(" HTTP/1.1\r\nHost: timer.example\r\n"
                                         "Origin: https://timer.example\r\nX-Subathon-CSRF: 1\r\n");
    if (!body.empty() || method == "POST")
        head.append("Content-Length: ").append(std::to_string(body.size())).append("\r\n");
    head.append("\r\n");
    return upstream(head).append(body);
}
struct Hooked {
    std::shared_ptr<tg::TestGrammar> grammar = std::make_shared<tg::TestGrammar>();
    std::shared_ptr<tg::FakePort> port = std::make_shared<tg::FakePort>();
    AuthSetup setup() const { return {grammar, port}; }
};
void send(Ingress &f, std::string_view raw, unsigned client = 0) {
    f.connect(client);
    f.client(client).send(raw);
}
bool delivered(Ingress &f, unsigned requests = 1) {
    return f.wait([&] { return f.requests >= requests || f.removed_count > 0; });
}
// "clean": the hook neither decoded nor called the port, and no handoff carries a job.
void expect_clean(const Ingress &f, const Hooked &h) {
    EXPECT_EQ(h.grammar->measured.load(), 0U);
    EXPECT_EQ(h.grammar->decoded.load(), 0U);
    EXPECT_EQ(h.port->calls.load(), 0U);
    for (const auto &x : f.handoffs)
        EXPECT_FALSE(x.job.pending());
}
bool unavailable_or_closed(const Ingress &f) {
    return (f.handoffs.size() == 1 && failure(f.handoffs[0]) == Failure::ingress_unavailable) ||
           (f.requests == 0 && f.removed_count > 0);
}
const subathon::server::BrowserSignInGuard *guard(const sx::Handoff &h) {
    auto *result = std::get_if<subathon::server::AccountTransportResult>(&h.outcome);
    return result ? std::get_if<subathon::server::BrowserSignInGuard>(result) : nullptr;
}

// A2 (§R4 Methods): POST on the stock GET route refuses in `bound` as shipped; no hook.
TEST(Session010AuthHook, PostOnStockRouteRefused) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw"), "POST", target));
    ASSERT_TRUE(delivered(f));
    EXPECT_TRUE(unavailable_or_closed(f));
    expect_clean(f, h);
}
// A3 (§R4 Methods): a body on the stock GET route stays invalid_primitive; no hook.
TEST(Session010AuthHook, BodyOnStockRouteRefused) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    send(f, std::string(upstream("GET /api/reference/v1/timer HTTP/1.1\r\nHost: timer.example\r\n"
                                 "Authorization: Bearer "
                                 "0000000000000000000000000000000000000000000000000000000000000000"
                                 "\r\nContent-Length: 4\r\n\r\n"))
                .append("null"));
    ASSERT_TRUE(delivered(f));
    ASSERT_EQ(f.handoffs.size(), 1U);
    const auto *refusal = std::get_if<si::ReferenceRefusal>(&f.handoffs[0].outcome);
    ASSERT_NE(refusal, nullptr);
    EXPECT_EQ(*refusal, si::ReferenceRefusal::invalid_primitive);
    expect_clean(f, h);
}
// A4 (§R4 step order; P9): GET on the AUTH route is a route method mismatch in `bound`.
TEST(Session010AuthHook, GetOnAuthRouteNoJob) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    send(f, auth_request({}, "GET"));
    ASSERT_TRUE(delivered(f));
    EXPECT_TRUE(unavailable_or_closed(f));
    expect_clean(f, h);
}
// A5 (§R4 steps 1-5): a valid TG body runs the hook once and the handoff carries the job.
TEST(Session010AuthHook, AuthPostReservesAndAdmits) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(delivered(f));
    ASSERT_EQ(f.handoffs.size(), 1U);
    ASSERT_NE(guard(f.handoffs[0]), nullptr) << "the sign-in guard did not pass";
    EXPECT_EQ(guard(f.handoffs[0])->policy_revision_ref, "g1");
    EXPECT_EQ(h.grammar->measured.load(), 1U);
    EXPECT_EQ(h.grammar->decoded.load(), 1U);
    EXPECT_EQ(h.port->calls.load(), 1U);
    EXPECT_EQ(h.port->lengths(), std::vector<std::size_t>{12});
    ASSERT_TRUE(f.handoffs[0].job.pending());
    auto taken = f.handoffs[0].job.take();
    ASSERT_TRUE(taken.has_value());
    ASSERT_NE(taken->job, nullptr);
    EXPECT_FALSE(taken->refusal.has_value());
    EXPECT_EQ(taken->selection, "alice");
    const auto pw = taken->job->password();
    EXPECT_EQ(std::string(reinterpret_cast<const char *>(pw.data()), pw.size()), "synthetic-pw");
    EXPECT_FALSE(f.handoffs[0].job.take().has_value()) << "a handle is taken once";
}
// A6 (C:299-300): a raw AUTH body of 4097 bytes refuses before pass 1.
TEST(Session010AuthHook, AuthBodyOver4096NoReservation) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    const auto body = tg::tg_body("alice", std::string(4097 - 10, 'x'));
    ASSERT_EQ(body.size(), 4097U);
    send(f, auth_request(body));
    ASSERT_TRUE(delivered(f));
    expect_clean(f, h);
}
// B1 (§R4 step 1): no published pin, so no decode and no port call.
TEST(Session010AuthHook, NullPinNoDecode) {
    Hooked h;
    Ingress f(auth_facts(), false, false, h.setup());
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(delivered(f));
    expect_clean(f, h);
    for (const auto &x : f.handoffs)
        EXPECT_EQ(x.provenance.pin, nullptr);
}
// The first 10 bytes of `raw`, then the binding changes (`between`), then the rest.
void split_send(Ingress &f, const std::string &raw, const std::function<void()> &between) {
    f.connect(0);
    f.client(0).send(std::string_view(raw).substr(0, 10));
    ASSERT_TRUE(f.wait([&] { return f.read_bytes >= 10; }));
    between();
    f.client(0).send(std::string_view(raw).substr(10));
}
// B2 (§R4 step 1): the binding republished after the request's start: superseded pin.
TEST(Session010AuthHook, SupersededPinNoDecode) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    auto changed = auth_facts();
    changed.logging = 2;
    split_send(f, auth_request(tg::tg_body("alice", "synthetic-pw")),
               [&] { f.binding().publish(f.next(changed)); });
    ASSERT_TRUE(delivered(f));
    expect_clean(f, h);
    ASSERT_EQ(f.handoffs.size(), 1U);
    ASSERT_NE(f.handoffs[0].provenance.pin, nullptr);
    EXPECT_EQ(f.handoffs[0].provenance.pin->reference, "g1");
}
// B3 (§R4 Qt paragraph): the binding suspended at IO: no decode, no job, no permit.
TEST(Session010AuthHook, SuspendedAtIoNoJob) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    split_send(f, auth_request(tg::tg_body("alice", "synthetic-pw")),
               [&] { f.binding().suspend(); });
    ASSERT_TRUE(delivered(f));
    expect_clean(f, h);
}
// B4 (§R4 Qt paragraph; C:290): the policy latched while the binding's pin stays published
// (the binding does not mirror a latch): the decode runs and the job is reserved at IO.
TEST(Session010AuthHook, LatchedDecodesThenQtWipes) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    auto g2 = auth_facts();
    g2.logging = 2;
    const auto held = f.next(g2); // g1 retired and held by the binding, g2 held here
    // Advisor 1129.20 (3): g2 retired and g2b held too, so g1, g2 and g2b fill the
    // fixture's three retained snapshots (Budgets {4, 4, 3}) and g3 latches.
    auto g2b = auth_facts();
    g2b.logging = 4;
    const auto held_too = f.next(g2b);
    auto g3 = auth_facts();
    g3.logging = 3;
    EXPECT_THROW((void)f.next(g3), std::runtime_error) << "the retained budget must latch";
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(delivered(f));
    ASSERT_EQ(f.handoffs.size(), 1U);
    EXPECT_EQ(h.grammar->measured.load(), 1U);
    EXPECT_EQ(h.grammar->decoded.load(), 1U);
    EXPECT_EQ(h.port->calls.load(), 1U);
    EXPECT_TRUE(f.handoffs[0].job.pending());
    EXPECT_EQ(f.handoffs[0].provenance.pin->reference, "g1");
    (void)held;
    (void)held_too;
}
// B5 (§R4 step 1, "no visit"): the peer ends inside the body: no visit, no handoff.
TEST(Session010AuthHook, DisconnectBeforeVisitNoReservation) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    const auto raw = auth_request(tg::tg_body("alice", "synthetic-pw"));
    send(f, std::string_view(raw).substr(0, raw.size() - 5));
    f.client(0).eof();
    ASSERT_TRUE(f.wait([&] { return f.removed_count > 0; }));
    EXPECT_EQ(f.requests, 0U);
    EXPECT_TRUE(f.handoffs.empty());
    expect_clean(f, h);
}
// C3 (§R4 step 3; C:486): the port records its refusal of a 1025-byte password before any
// job; pass 2 does not run and the handle carries the refusal for the Qt step (P11).
TEST(Session010AuthHook, PasswordOverLimitNoJob) {
    Hooked h;
    h.port->refuse = sx::AuthReservationRefusal::password_size;
    Ingress f(auth_facts(), true, false, h.setup());
    send(f, auth_request(tg::tg_body("alice", std::string(1025, 'p'))));
    ASSERT_TRUE(delivered(f));
    ASSERT_EQ(f.handoffs.size(), 1U);
    EXPECT_EQ(h.grammar->measured.load(), 1U);
    EXPECT_EQ(h.grammar->decoded.load(), 0U);
    EXPECT_EQ(h.port->lengths(), std::vector<std::size_t>{1025});
    EXPECT_TRUE(h.port->events().empty());
    auto taken = f.handoffs[0].job.take();
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(taken->job, nullptr);
    EXPECT_EQ(taken->refusal, sx::AuthReservationRefusal::password_size);
}
// C4 (§R4 step 2; C:295): malformed TG and a body cut inside the grammar refuse in pass 1.
class Malformed : public ::testing::TestWithParam<int> {};
TEST_P(Malformed, MalformedBodyNoReservation) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    auto body = tg::tg_body("alice", "synthetic-pw");
    if (GetParam() == 0)
        body[0] = 'X'; // not TG
    else
        body.resize(body.size() - 3); // cut inside the password; Content-Length matches
    send(f, auth_request(body));
    ASSERT_TRUE(delivered(f));
    EXPECT_EQ(h.grammar->measured.load(), 1U);
    EXPECT_EQ(h.grammar->decoded.load(), 0U);
    EXPECT_EQ(h.port->calls.load(), 0U);
    for (const auto &x : f.handoffs)
        EXPECT_FALSE(x.job.pending());
}
INSTANTIATE_TEST_SUITE_P(C4, Malformed, ::testing::Values(0, 1), [](const auto &param) {
    return std::string(param.param == 0 ? "Syntax" : "Cut");
});
// C5 (§R4 step 2): trailing bytes after a valid TG body refuse in pass 1.
TEST(Session010AuthHook, TrailingBytesNoReservation) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw") + "!"));
    ASSERT_TRUE(delivered(f));
    EXPECT_EQ(h.grammar->measured.load(), 1U);
    EXPECT_EQ(h.grammar->decoded.load(), 0U);
    EXPECT_EQ(h.port->calls.load(), 0U);
    for (const auto &x : f.handoffs)
        EXPECT_FALSE(x.job.pending());
}
// C7 (§R4 step 4; C:483): pass 2 fails after the reservation: the whole job is wiped and the
// reservation released before the visit returns, so the handoff carries no job.
TEST(Session010AuthHook, Pass2FailureWipesJob) {
    Hooked h;
    h.grammar->fail_decode = true;
    Ingress f(auth_facts(), true, false, h.setup());
    bool released_at_release = false;
    f.after_release = [&](bool) { released_at_release = h.port->events().at(0).released; };
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(delivered(f));
    ASSERT_EQ(f.handoffs.size(), 1U);
    EXPECT_EQ(h.grammar->decoded.load(), 1U);
    ASSERT_EQ(h.port->events().size(), 1U);
    EXPECT_TRUE(released_at_release) << "released before the visit returned";
    EXPECT_TRUE(h.port->events()[0].zero_at_release) << "the written job was wiped";
    EXPECT_FALSE(f.handoffs[0].job.pending());
}
// G1, G2 (§R4 step 5; C:482): after a reservation, an unclean disposition (failed target
// wipe), a cancelled request or a stop leaves no handoff, and the job is released before
// release returns.
struct Unclean {
    const char *name;
    bool wipe;
    Ingress::Ending ending;
};
class UncleanRelease : public ::testing::TestWithParam<Unclean> {};
TEST_P(UncleanRelease, ReleaseWipes) {
    Hooked h;
    Ingress f(auth_facts(), true, GetParam().wipe, h.setup());
    f.ending = GetParam().ending;
    std::optional<bool> returned, released;
    f.after_release = [&](bool handoff) {
        returned = handoff;
        const auto e = h.port->events();
        released = e.size() == 1 && e[0].released;
    };
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(delivered(f));
    EXPECT_EQ(h.port->calls.load(), 1U);
    EXPECT_EQ(returned, false) << "release returns empty";
    EXPECT_EQ(released, true) << "the reservation is released before release returns";
    EXPECT_TRUE(f.handoffs.empty());
    EXPECT_TRUE(f.wait([&] { return f.removed_count > 0; }));
    f.stop();
    EXPECT_EQ(f.quarantined, GetParam().wipe);
}
INSTANTIATE_TEST_SUITE_P(
    G1G2, UncleanRelease,
    ::testing::Values(Unclean{"UncleanReleaseWipes", true, Ingress::Ending::commit},
                      Unclean{"CancelledReleaseWipes", false, Ingress::Ending::cancel},
                      Unclean{"StoppedReleaseWipes", false, Ingress::Ending::stop}),
    [](const auto &param) { return std::string(param.param.name); });
// G4 (§R4 guarantees; C:19): pass 1 and pass 2 each run exactly once per request, and nothing
// reads the body after retire.
TEST(Session010AuthHook, DecodeOncePerRequest) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    std::optional<unsigned> at_release;
    f.after_release = [&](bool) { at_release = h.grammar->measured + h.grammar->decoded; };
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(delivered(f));
    EXPECT_EQ(at_release, 2U);
    f.handoffs.clear(); // the handoff and its job leave
    f.stop();
    EXPECT_EQ(h.grammar->measured.load(), 1U);
    EXPECT_EQ(h.grammar->decoded.load(), 1U);
}
// G5 (§R4 guarantees): with the hook the release order is retire, revoke, then the handoff:
// on a clean disposition the handoff leaves with its job still reserved, and the job is
// released only when the last copy of that handoff drops.
TEST(Session010AuthHook, ReleaseOrderWithHook) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    std::optional<bool> returned, released;
    f.after_release = [&](bool handoff) {
        returned = handoff;
        const auto e = h.port->events();
        released = e.size() == 1 && e[0].released;
    };
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(delivered(f));
    EXPECT_EQ(returned, true);
    EXPECT_EQ(released, false);
    ASSERT_EQ(f.handoffs.size(), 1U);
    EXPECT_TRUE(f.handoffs[0].job.pending());
    auto copy = f.handoffs[0];
    f.handoffs.clear();
    EXPECT_FALSE(h.port->events().at(0).released) << "a copy keeps the job";
    copy = {};
    EXPECT_TRUE(h.port->events().at(0).released) << "the last copy releases it";
}
// G6 (§R4 guarantees; capture ABI :17, :128): the hook is a member of the one binding, so
// the Foundation has one capture install; a foreign install afterwards is refused, and a
// second hook install is refused too.
void foreign_capture(void *, subathon::server::account_capture::CaptureLease) {}
TEST(Session010AuthHook, HookIsNoSecondInstall) {
    Hooked h;
    Ingress f(auth_facts(), true, false, h.setup());
    EXPECT_FALSE(std::holds_alternative<bh::Done>(
        subathon::server::account_capture::install(f.foundation(), {&h, foreign_capture})));
    EXPECT_FALSE(f.binding().install_auth({1}, {h.grammar, h.port}));
    send(f, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(delivered(f));
    ASSERT_EQ(f.handoffs.size(), 1U);
    EXPECT_TRUE(f.handoffs[0].job.pending()) << "the installed hook still runs";
}
} // namespace
} // namespace session_ingress_test
