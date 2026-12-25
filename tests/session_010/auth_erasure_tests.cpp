// SPDX-License-Identifier: GPL-3.0-or-later
// #1127 (API-013-NATIVE): native-side erasure and capture-credit rows of host-auth-continuations-
// v1.md HC31, HC33 (raw part), HC35, HC37 and HC40 (C:621-630), on the real #591 capture lane
// with the #1129 AUTH hook, the test grammar and the fake reservation port. Expected values come
// from the contract (C:84, C:266-292, C:476-485), BF and the advisor rulings 1127.2/1127.4, never
// from the code. Rows marked `characterisation` test behaviour already in source (1127.4 point
// 2): each carries a positive control in the same run (the region held the canary or nonzero
// bytes before its wipe). The other rows are new behaviour: the AUTH capture credits (C:84) and
// the transport scratch hook (HC40, Q4 = A). Synthetic canaries only; loopback only.
#include "auth_erasure_fixture.hpp"
#include "session_scratch_observer.hpp"

#include <chrono>
#include <subathon/server/session_resolution.hpp>

namespace session_ingress_test::erasure {
namespace {
using R = eo::Region;
using Use = bh::RawUse;
namespace ss = subathon::server::session_scratch::testing;

const std::string note = "X-Note: " + std::string(canary) + "\r\n"; // the header canary
const std::string password3("a\0b", 3);                             // 61 00 62 (C:623)

// The browser sign-in request on the AUTH route (POST, exact Origin; the marker unless
// `marker` is false), `extra` header lines, Content-Length `length` (default: the body's) and
// the body; projected through the single-hop edge.
std::string auth_request(std::string_view body, std::string_view extra = {}, bool marker = true,
                         std::optional<std::size_t> length = std::nullopt) {
    std::string head("POST /api/auth/v1/sign-in HTTP/1.1\r\nHost: timer.example\r\n"
                     "Origin: https://timer.example\r\n");
    if (marker)
        head.append("X-Subathon-CSRF: 1\r\n");
    head.append(extra).append("Content-Length: ");
    head.append(std::to_string(length.value_or(body.size()))).append("\r\n\r\n");
    return upstream(head).append(body);
}
// A valid TG body whose password is the canary.
std::string canary_body() { return tg::tg_body("alice", canary); }
// An AUTH request whose body stays 16 bytes short of its Content-Length (a live raw scope).
std::string partial_auth() {
    const auto body = canary_body();
    return auth_request(body, note, true, body.size() + 16);
}
bool delivered_or_closed(Rig &f, unsigned peer = 0) {
    return f.wait([&] { return f.requests_of(peer) >= 1; }) || f.removed(peer, 0ms);
}
// Ends client `peer` (EOF) and waits for its removal.
void end_peer(Rig &f, unsigned peer = 0) {
    f.client(peer).eof();
    ASSERT_TRUE(f.removed(peer)) << "peer " << peer << " not removed";
}
// HC31/HC35 whole-capacity oracle (C:480-482) for one peer that sent `note` in a header and
// the canary in its body, with the positive controls of 1127.4 point 2.
void expect_whole(const std::vector<Wipe> &w, bool body_copied = true) {
    EXPECT_TRUE(whole(w, R::field_records, records_bytes));
    EXPECT_TRUE(whole(w, R::field_arena, arena_bytes));
    EXPECT_TRUE(held_canary(w, R::field_arena)) << "control: the header canary was captured";
    EXPECT_TRUE(whole(w, R::method, method_bytes));
    EXPECT_TRUE(held_bytes(w, R::method)) << "control";
    EXPECT_TRUE(whole(w, R::target, target_bytes));
    EXPECT_TRUE(held_bytes(w, R::target)) << "control";
    EXPECT_TRUE(whole(w, R::body, body_bytes));
    if (body_copied)
        EXPECT_TRUE(held_canary(w, R::body)) << "control: the body canary was owned";
    EXPECT_TRUE(held_canary(w, R::receive)) << "control: the receive owner held the canary";
    EXPECT_TRUE(whole(w, R::receive, receive_bytes)) << "receive not wiped whole at close";
}
// After stop: nothing reached the log channel or a client wire, and the recorder kept all.
void expect_clean_sinks(Rig &f) {
    f.stop();
    EXPECT_TRUE(f.logs_clean) << "a canary reached the active log channel";
    EXPECT_TRUE(f.wire_clean) << "a canary reached a client wire";
    EXPECT_FALSE(f.overflow);
}

// ---- HC31 before-permit refusal secrets (C:621; C:266-272, C:480-483) ----
// 31.1-31.5, 31.7 (characterisation): a refusal before or at the reservation leaves no job
// and no job post, and every raw owner is wiped whole at its unwind (the peer then ends).
enum class Refusal { guard, superseded, suspended, busy, records_full, trailing };
class Hc31Refusal : public ::testing::TestWithParam<Refusal> {};
TEST_P(Hc31Refusal, WipesWholeNoJob) {
    const auto kind = GetParam();
    Rig f;
    if (kind == Refusal::busy)
        f.port->refuse = sx::AuthReservationRefusal::busy;
    if (kind == Refusal::records_full)
        f.port->refuse = sx::AuthReservationRefusal::stage_records;
    auto body = canary_body();
    if (kind == Refusal::trailing)
        body += "!"; // 31.7: trailing bytes after the password, HTTP framing valid
    const auto raw = auth_request(body, note, kind != Refusal::guard);
    if (kind == Refusal::superseded || kind == Refusal::suspended) {
        f.send(0, std::string_view(raw).substr(0, 10));
        ASSERT_TRUE(f.read_at_least(0, 10));
        if (kind == Refusal::superseded) {
            auto changed = auth_facts();
            changed.logging = 2;
            f.binding().publish(f.next(changed));
        } else
            f.binding().suspend();
        f.client(0).send(std::string_view(raw).substr(10));
    } else
        f.send(0, raw);
    ASSERT_TRUE(delivered_or_closed(f));
    const bool reaches_port = kind == Refusal::busy || kind == Refusal::records_full;
    EXPECT_EQ(f.port->calls.load(), reaches_port ? 1U : 0U);
    EXPECT_EQ(f.grammar->decoded.load(), 0U);
    EXPECT_TRUE(f.port->events().empty()) << "no job was reserved";
    for (auto &p : f.posts) {
        auto taken = p.handoff.job.take();
        if (reaches_port) {
            ASSERT_TRUE(taken.has_value()) << "the handle carries the refusal";
            EXPECT_EQ(taken->job, nullptr);
            EXPECT_EQ(taken->refusal, kind == Refusal::busy
                                          ? sx::AuthReservationRefusal::busy
                                          : sx::AuthReservationRefusal::stage_records);
        } else
            EXPECT_FALSE(taken.has_value()) << "no job post";
    }
    if (!f.removed(0, 0ms))
        end_peer(f);
    expect_whole(f.wipes_of(0));
    expect_clean_sinks(f);
}
std::string refusal_name(const ::testing::TestParamInfo<Refusal> &p) {
    const char *names[] = {"Row31_1Guard",    "Row31_2Superseded",  "Row31_3Suspended",
                           "Row31_4PortBusy", "Row31_5RecordsFull", "Row31_7Trailing"};
    return names[static_cast<int>(p.param)];
}
INSTANTIATE_TEST_SUITE_P(Characterisation, Hc31Refusal,
                         ::testing::Values(Refusal::guard, Refusal::superseded, Refusal::suspended,
                                           Refusal::busy, Refusal::records_full, Refusal::trailing),
                         refusal_name);

// Eight AUTH requests on peers 0-7, each with its body 16 bytes short: eight live raw scopes.
void eight_live(Rig &f) {
    const auto raw = partial_auth();
    for (unsigned i = 0; i < 8; ++i) {
        f.send(i, raw);
        ASSERT_TRUE(f.read_at_least(i, raw.size())) << "peer " << i << " not read";
    }
    ASSERT_EQ(f.requests(), 0U);
}
// 31.6 (new behaviour; C:269-270, C:84): with the eight AUTH credits held, a ninth AUTH request
// is refused before any capture copy: its canary never reaches a capture slot, no request or
// post exists for it, its peer closes and its receive owner is wiped whole.
TEST(Api013NativeHC31, Row31_6CreditsFullNinthRefusedBeforeCopy) {
    Rig f;
    eight_live(f);
    f.send(8, auth_request(canary_body(), note));
    EXPECT_TRUE(f.removed(8, 3000ms)) << "the ninth peer was not closed";
    EXPECT_EQ(f.requests_of(8), 0U) << "the ninth request was delivered";
    const auto w = f.wipes_of(8);
    EXPECT_FALSE(held_canary(w, R::field_arena)) << "the header canary was captured";
    EXPECT_FALSE(held_canary(w, R::body)) << "the body canary was owned";
    EXPECT_TRUE(held_canary(w, R::receive)) << "control: the receive owner held the canary";
    EXPECT_TRUE(whole(w, R::receive, receive_bytes));
    for (const auto &p : f.posts)
        EXPECT_NE(p.peer, 8U) << "a post for the ninth request";
    expect_clean_sinks(f);
}
// 31.10 (characterisation; C:621 "incl pending-on-close", C:480): a refused request (31.1's
// input) followed in the same write by a pipelined request carrying the canary, with a closing
// reply: the pending bytes are wiped whole on close as `pending` (sequence 0) and no successor is
// parsed.
TEST(Api013NativeHC31, Row31_10PendingAfterRefusalWipedOnClose) {
    Profile p;
    p.close_reply = true;
    Rig f(p);
    const auto first = auth_request(tg::tg_body("alice", "synthetic-pw"), {}, false);
    const auto later = auth_request(canary_body(), note);
    f.send(0, first + later);
    ASSERT_TRUE(f.wait([&] { return f.requests() >= 1; }));
    ASSERT_TRUE(f.removed(0)) << "the closing reply did not end the peer";
    EXPECT_EQ(f.requests(), 1U) << "the pipelined successor was parsed";
    bool pending_canary = false, pending_whole = false;
    for (const auto &w : f.wipes_of(0)) {
        if (w.region != R::receive || w.use != Use::pending)
            continue;
        EXPECT_EQ(w.sequence, 0U) << "pending carries sequence 0";
        pending_canary |= w.phase == eo::Phase::before_sodium && w.canary;
        pending_whole |=
            w.phase == eo::Phase::after_sodium && w.size == receive_bytes && w.first == w.end;
    }
    EXPECT_TRUE(pending_canary) << "control: the pending bytes held the canary";
    EXPECT_TRUE(pending_whole) << "pending bytes not wiped whole on close";
    expect_clean_sinks(f);
}
// 31.11 (characterisation; C:621 "no generic map/log/host clone", C:485): the canary was in the
// capture slots, yet neither the active log channel nor the client wire carried it, and the
// handoff holds only nonsecret outcome and provenance (no job). The log scanner's positive
// control runs in the rig's constructor (bind_checked_log). Host-side generic copies: see the
// coverage note (no host on this lane).
TEST(Api013NativeHC31, Row31_11NoCloneOnLogOrWire) {
    Rig f;
    f.send(0, auth_request(canary_body(), note, false));
    ASSERT_TRUE(delivered_or_closed(f));
    if (!f.removed(0, 0ms))
        end_peer(f);
    const auto w = f.wipes_of(0);
    EXPECT_TRUE(held_canary(w, R::field_arena)) << "control: the canary was captured";
    EXPECT_TRUE(held_canary(w, R::body)) << "control";
    for (const auto &p : f.posts)
        EXPECT_FALSE(p.handoff.job.pending());
    expect_clean_sinks(f);
}

// ---- HC33 raw part: successful transfer (C:623; C:291-292, C:482) ----
// One valid AUTH request with password 61 00 62 and the header canary; the port reserves.
void transfer(Rig &f) {
    f.send(0, auth_request(tg::tg_body("alice", password3), note));
    ASSERT_TRUE(f.wait([&] { return f.requests() >= 1; }));
}
// 33.1 (characterisation): before the sink is entered, the body, the consumed receive range,
// the field records and arena, the method and the target are wiped (whole for the capture
// slots); exactly one post.
TEST(Api013NativeHC33, Row33_1WipesPrecedePost) {
    Rig f;
    transfer(f);
    ASSERT_EQ(f.posts.size(), 1U) << "exactly one post";
    ASSERT_TRUE(f.posts[0].handoff.job.pending()) << "the port reserved a job";
    const auto all = f.wipes();
    std::vector<Wipe> prior;
    for (std::size_t i = 0; i < f.posts[0].wipes_before; ++i)
        if (all[i].peer == f.context(0))
            prior.push_back(all[i]);
    EXPECT_TRUE(whole(prior, R::body, body_bytes)) << "body not wiped before the post";
    EXPECT_TRUE(held_bytes(prior, R::body)) << "control: the body held the password";
    EXPECT_TRUE(whole(prior, R::field_records, records_bytes));
    EXPECT_TRUE(whole(prior, R::field_arena, arena_bytes));
    EXPECT_TRUE(held_canary(prior, R::field_arena)) << "control";
    EXPECT_TRUE(whole(prior, R::method, method_bytes));
    EXPECT_TRUE(whole(prior, R::target, target_bytes));
    EXPECT_TRUE(held_bytes(prior, R::target)) << "control";
    bool consumed = false;
    for (const auto &w : after(prior, R::receive))
        consumed |= w.use == Use::current && w.first == w.end;
    EXPECT_TRUE(consumed) << "consumed receive not wiped before the post";
    EXPECT_TRUE(held_canary(prior, R::receive)) << "control: the consumed range held the canary";
    expect_clean_sinks(f);
}
// 33.2 (characterisation): the reserved job holds exactly the three bytes 61 00 62, and the
// handoff's nonsecret selection holds no copy of them.
TEST(Api013NativeHC33, Row33_2JobHoldsExactPassword) {
    Rig f;
    transfer(f);
    ASSERT_EQ(f.posts.size(), 1U);
    EXPECT_EQ(f.port->lengths(), std::vector<std::size_t>{3});
    auto taken = f.posts[0].handoff.job.take();
    ASSERT_TRUE(taken.has_value());
    ASSERT_NE(taken->job, nullptr);
    const auto pw = taken->job->password();
    EXPECT_EQ(std::string(reinterpret_cast<const char *>(pw.data()), pw.size()), password3);
    EXPECT_EQ(taken->selection, "alice");
    EXPECT_EQ(taken->selection.find(password3), std::string::npos);
    expect_clean_sinks(f);
}
// 33.3 (characterisation; C:482 "Any failure unwinds/wipes"): after the reservation, a release
// that ends unclean (the reply cancelled and its peer closed, or a stop) posts nothing; the
// handle wipes the whole job and releases it; the raw owners are wiped whole.
class Hc33Unclean : public ::testing::TestWithParam<Rig::Ending> {};
TEST_P(Hc33Unclean, Row33_3NoPostJobWiped) {
    Rig f;
    f.ending = GetParam();
    transfer(f);
    EXPECT_TRUE(f.posts.empty()) << "an unclean release posted";
    const auto events = f.port->events();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_TRUE(events[0].released);
    EXPECT_TRUE(events[0].zero_at_release) << "the job was not wiped whole";
    if (GetParam() == Rig::Ending::cancel)
        ASSERT_TRUE(f.removed(0));
    f.stop();
    const auto w = f.wipes_of(0);
    EXPECT_TRUE(whole(w, R::body, body_bytes));
    EXPECT_TRUE(held_bytes(w, R::body)) << "control: the body held the password";
    EXPECT_TRUE(whole(w, R::field_arena, arena_bytes));
    EXPECT_TRUE(held_canary(w, R::field_arena)) << "control";
    EXPECT_TRUE(whole(w, R::method, method_bytes));
    EXPECT_TRUE(whole(w, R::target, target_bytes));
    EXPECT_TRUE(whole(w, R::receive, receive_bytes));
    EXPECT_TRUE(f.logs_clean);
}
INSTANTIATE_TEST_SUITE_P(Characterisation, Hc33Unclean,
                         ::testing::Values(Rig::Ending::cancel, Rig::Ending::stop),
                         [](const auto &p) {
                             return std::string(p.param == Rig::Ending::cancel ? "Cancelled"
                                                                               : "Stopped");
                         });

// ---- HC35 raw cleanup during early transport (C:625; C:480-482; BF l.722-729, l.800-812) ----
// 35.1, 35.2, 35.5 (characterisation): a live AUTH scope mid-body ends by EOF, by its request
// deadline (50 ms profile, the elapsed source moved past it) or by stop/finish: no dispatch, no
// port call, every raw owner wiped whole before free; pool destruction tags the final receive
// wipe owner_teardown (R5) and the recorder stays consistent.
// The read sample precedes the parse, so a deadline or a stop issued straight after it can win
// and nothing is captured (#1738). One IO0 round trip ends that read's turn; the live scope then
// holds its credit.
enum class Exit { eof, deadline, stop };
class Hc35MidBody : public ::testing::TestWithParam<Exit> {};
TEST_P(Hc35MidBody, WipesWholeNoDispatch) {
    Profile p;
    if (GetParam() == Exit::deadline)
        p.request_ms = 50;
    Rig f(p);
    const auto raw = partial_auth();
    f.send(0, raw);
    ASSERT_TRUE(f.read_at_least(0, raw.size()));
    (void)f.inspect();
    ASSERT_EQ(f.held(), 1U) << "the AUTH credit was not taken before the exit";
    if (GetParam() == Exit::eof)
        end_peer(f);
    else if (GetParam() == Exit::deadline) {
        f.advance(51ms);
        EXPECT_TRUE(f.removed(0)) << "the request deadline did not close the peer";
    } else
        f.stop();
    EXPECT_EQ(f.requests(), 0U);
    EXPECT_EQ(f.port->calls.load(), 0U);
    const auto w = f.wipes_of(0);
    expect_whole(w);
    if (GetParam() == Exit::stop)
        EXPECT_TRUE(whole_receive(w, Use::owner_teardown)) << "no owner_teardown receive wipe";
    expect_clean_sinks(f);
}
std::string exit_name(const ::testing::TestParamInfo<Exit> &p) {
    const char *names[] = {"Row35_1Eof", "Row35_2Deadline", "Row35_5PoolDestruction"};
    return names[static_cast<int>(p.param)];
}
INSTANTIATE_TEST_SUITE_P(Characterisation, Hc35MidBody,
                         ::testing::Values(Exit::eof, Exit::deadline, Exit::stop), exit_name);
// `count` pad fields of 3500 bytes each (nonzero), so the receive owner fills past 57344 bytes.
std::string pads(unsigned count) {
    std::string out;
    for (unsigned i = 0; i < count; ++i)
        out.append("X-Pad-")
            .append(std::to_string(i))
            .append(": ")
            .append(3500, 'p')
            .append("\r\n");
    return out;
}
// 35.3 (characterisation; C:625 "incl moved-from/stale regions", C:476 relocation; BF l.811-812;
// 1127.4 point 1): a complete AUTH request and the first part of an incomplete pipelined
// successor in one write leave less than 8192 writable bytes; after the request is delivered,
// the successor's last 2000 bytes need one more read, so the receive owner must compact first
// (BF l.722-724). Then EOF. At free, the whole receive owner holds nonzero bytes exactly in
// [8, 8 + n), n the successor bytes sent (the survivors moved to prefix 8), and zero everywhere
// else, then is wiped whole.
TEST(Api013NativeHC35, Row35_3CompactionLeavesOnlySurvivors) {
    Rig f;
    const auto first = auth_request(tg::tg_body("alice", "synthetic-pw"), note + pads(8));
    const auto later = upstream("POST /api/auth/v1/sign-in HTTP/1.1\r\nHost: timer.example\r\n" +
                                note + pads(9) + "\r\n");
    const auto n = later.size() - 4; // cut inside the last pad field: an incomplete head
    const auto part = n - 2000;
    ASSERT_GT(first.size() + part, 65536U - 8192U) << "FIXTURE: compaction not forced";
    f.send(0, first + later.substr(0, part));
    ASSERT_TRUE(f.wait([&] { return f.requests() >= 1; }));
    ASSERT_TRUE(f.read_at_least(0, first.size() + part));
    f.client(0).send(std::string_view(later).substr(part, n - part));
    ASSERT_TRUE(f.read_at_least(0, first.size() + n)) << "the later bytes were not read";
    end_peer(f);
    EXPECT_EQ(f.requests(), 1U) << "the incomplete successor was dispatched";
    const auto w = f.wipes_of(0);
    const auto terminal = std::find_if(w.begin(), w.end(), [](const Wipe &x) {
        return x.region == R::receive && x.phase == eo::Phase::before_sodium &&
               x.size == receive_bytes;
    });
    ASSERT_NE(terminal, w.end()) << "no whole receive wipe at free";
    EXPECT_EQ(terminal->first, 8U) << "bytes before prefix 8, or survivors not at prefix 8";
    EXPECT_EQ(terminal->end, 8U + n) << "stale bytes beyond the survivors";
    EXPECT_TRUE(terminal->canary) << "control: the survivors carry the successor's canary";
    EXPECT_TRUE(whole(w, R::receive, receive_bytes));
    EXPECT_TRUE(held_canary(w, R::field_arena)) << "control: the first request was captured";
    expect_clean_sinks(f);
}
// 35.6 (characterisation; C:625 "stop with later pipelined bytes", C:480): a stop during a
// complete AUTH request followed in the same write by later bytes carrying the canary: the
// pending bytes are wiped whole on close (pending, sequence 0) and no successor is parsed.
TEST(Api013NativeHC35, Row35_6StopWipesPending) {
    Rig f;
    f.ending = Rig::Ending::stop;
    const auto first = auth_request(tg::tg_body("alice", "synthetic-pw"));
    f.send(0, first + auth_request(canary_body(), note));
    ASSERT_TRUE(f.wait([&] { return f.requests() >= 1; }));
    f.stop();
    EXPECT_EQ(f.requests(), 1U) << "a successor was parsed";
    bool control = false;
    for (const auto &w : before(f.wipes_of(0), R::receive))
        control |= w.use == Use::pending && w.sequence == 0 && w.canary;
    EXPECT_TRUE(control) << "control: the pending bytes held the canary";
    EXPECT_TRUE(whole_receive(f.wipes_of(0), Use::pending)) << "pending not wiped whole";
    EXPECT_TRUE(f.logs_clean);
}
// 35.8 (new behaviour; C:625 "no dropped charged capture", C:84 "until wiped/drained"): on each
// exit of 35.1, 35.2, 35.5 and 35.6 the AUTH request's credit stays held through every wipe of its
// capture slots and body (field records, arena, method, target, body), and the count is 0 once
// the peer is gone.
// The three partial requests wait for the parse as 35.1 does (#1738). stop_pending does not: its
// complete request is released, and its credit returned, before the rig reports the delivery.
enum class CreditExit { eof, deadline, stop_mid_body, stop_pending };
class Hc35Credit : public ::testing::TestWithParam<CreditExit> {};
TEST_P(Hc35Credit, Row35_8HeldThroughWipesThenReturned) {
    const auto exit = GetParam();
    Profile p;
    if (exit == CreditExit::deadline)
        p.request_ms = 50;
    Rig f(p);
    if (exit == CreditExit::stop_pending) {
        f.ending = Rig::Ending::stop;
        f.send(0, auth_request(tg::tg_body("alice", "synthetic-pw")) + partial_auth());
        ASSERT_TRUE(f.wait([&] { return f.requests() >= 1; }));
    } else {
        const auto raw = partial_auth();
        f.send(0, raw);
        ASSERT_TRUE(f.read_at_least(0, raw.size()));
        (void)f.inspect();
        ASSERT_EQ(f.held(), 1U) << "the AUTH credit was not taken before the exit";
    }
    if (exit == CreditExit::eof)
        end_peer(f);
    else if (exit == CreditExit::deadline) {
        f.advance(51ms);
        ASSERT_TRUE(f.removed(0));
    }
    if (exit == CreditExit::eof || exit == CreditExit::deadline)
        EXPECT_EQ(f.held(), 0U) << "credit not returned after the peer ended";
    f.stop();
    EXPECT_EQ(f.held_after_finish, 0U) << "credit not returned at quiescence";
    unsigned slot_events = 0;
    for (const auto &w : f.wipes_of(0)) {
        if (w.region == R::receive)
            continue;
        ++slot_events;
        EXPECT_EQ(w.credits, 1U) << "credit not held while region " << static_cast<int>(w.region)
                                 << " was charged";
    }
    EXPECT_GE(slot_events, 10U) << "control: five regions, two phases each";
}
std::string credit_exit_name(const ::testing::TestParamInfo<CreditExit> &p) {
    const char *names[] = {"Eof", "Deadline", "StopMidBody", "StopPending"};
    return names[static_cast<int>(p.param)];
}
INSTANTIATE_TEST_SUITE_P(NewBehaviour, Hc35Credit,
                         ::testing::Values(CreditExit::eof, CreditExit::deadline,
                                           CreditExit::stop_mid_body, CreditExit::stop_pending),
                         credit_exit_name);

// ---- HC37 capture arithmetic (C:627; C:84, C:269-272, C:506-513; BF l.914, l.927, F09) ----
// 37.1 (new behaviour): profile I = 9 (Q2 = A). With eight AUTH scopes live, a ninth AUTH
// request refuses after request-line binding and before method/target/field/body copy: its slots
// are wiped with all-zero contents (R3 correction), no request is delivered and its peer closes.
// Control: the eight live scopes' slots held their copies.
TEST(Api013NativeHC37, Row37_1NinthAuthScopeRefusedBeforeCopy) {
    Rig f;
    eight_live(f);
    f.send(8, auth_request(canary_body(), note));
    EXPECT_TRUE(f.removed(8, 3000ms)) << "the ninth peer was not closed";
    EXPECT_EQ(f.requests_of(8), 0U);
    f.stop();
    const auto w = f.wipes_of(8);
    for (const auto r : {R::method, R::target, R::field_records, R::field_arena, R::body})
        EXPECT_TRUE(never_copied(w, r)) << "region " << static_cast<int>(r) << " was copied";
    EXPECT_TRUE(whole(w, R::receive, receive_bytes));
    for (unsigned i = 0; i < 8; ++i)
        EXPECT_TRUE(held_bytes(f.wipes_of(i), R::method)) << "control: peer " << i;
}
// 37.2 (characterisation; C:270 "Other routes keep their upstream capture admission"): with the
// same eight AUTH scopes live, a request on the non-AUTH reference route is admitted.
TEST(Api013NativeHC37, Row37_2OtherRouteAdmitted) {
    Rig f;
    eight_live(f);
    f.send(8, upstream(fx::desktop));
    ASSERT_TRUE(f.wait([&] { return f.requests_of(8) >= 1; })) << "the GET request was refused";
    ASSERT_EQ(f.posts.size(), 1U);
    EXPECT_EQ(f.posts[0].peer, 8U);
    EXPECT_NE(prepared(f.posts[0].handoff), nullptr) << "not admitted under its own admission";
    EXPECT_EQ(f.requests(), 1U) << "control: the eight AUTH scopes stay live";
}
// 37.3 (new behaviour; C:84): the eight live AUTH scopes hold eight credits; when one ends
// (wiped, drained) its credit returns, and a new AUTH request is admitted and returns its credit
// after release.
TEST(Api013NativeHC37, Row37_3FreedCreditAdmitsNext) {
    Rig f;
    eight_live(f);
    // IO0 takes the eighth credit at that peer's head parse, after its read sample; the credit
    // take notifies nothing, so the bounded wait may end at its bound with the predicate rechecked.
    ASSERT_TRUE(f.wait([&] { return f.held() == 8U; }))
        << "the eighth AUTH credit was not taken within the wait bound";
    EXPECT_EQ(f.held(), 8U) << "eight live AUTH scopes hold eight credits";
    end_peer(f, 0);
    EXPECT_EQ(f.held(), 7U) << "the ended scope's credit did not return";
    f.send(8, auth_request(tg::tg_body("alice", "synthetic-pw")));
    ASSERT_TRUE(f.wait([&] { return f.requests_of(8) >= 1; })) << "the new request was refused";
    ASSERT_EQ(f.posts.size(), 1U);
    EXPECT_TRUE(f.posts[0].handoff.job.pending()) << "admitted: the port reserved its job";
    EXPECT_EQ(f.held(), 7U) << "the admitted request kept its credit after release";
}
// 37.4 (characterisation; C:627 "129th peer refuses before receive/read", BF F09): on the
// reference peer count P = 128 (HTTP quota 127, native 1: BF l.927 HTTP + native = P), every
// HTTP peer is occupied; one more connection is neither accepted nor read.
TEST(Api013NativeHC37, Row37_4PeerBeyondCapNotAccepted) {
    Profile p;
    p.peers = 128;
    Rig f(p);
    const auto started = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < 127; ++i)
        f.connect(i);
    const auto full = f.inspect();
    EXPECT_EQ(full.current.http_peers, 127U) << "control: the HTTP quota is occupied";
    f.connect_unaccepted(127);
    f.client(127).send(auth_request(canary_body(), note));
    std::this_thread::sleep_for(300ms);
    const auto later = f.inspect();
    EXPECT_EQ(later.accept_attempts, full.accept_attempts);
    EXPECT_EQ(later.current.constructed, full.current.constructed);
    EXPECT_EQ(later.current.peers, full.current.peers);
    EXPECT_EQ(later.bytes_read, full.bytes_read) << "the extra connection was read";
    f.client(127).reset();
    f.stop();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    RecordProperty("wall_ms", static_cast<int>(ms.count()));
}
// 37.5 (characterisation; C:480-482, C:506-513): the observed whole capacities are the contract
// literals, and the active and native sums computed from them are 835776 and 8701056.
TEST(Api013NativeHC37, Row37_5CapacitiesAndSums) {
    Rig f;
    f.send(0, auth_request(canary_body(), note));
    ASSERT_TRUE(f.wait([&] { return f.requests() >= 1; }));
    end_peer(f);
    const auto w = f.wipes_of(0);
    auto size_of = [&](R r) {
        std::uint64_t largest = 0;
        for (const auto &x : after(w, r))
            largest = std::max<std::uint64_t>(largest, x.size);
        return largest;
    };
    for (const auto r : {R::field_records, R::field_arena, R::method, R::target, R::body})
        for (const auto &x : after(w, r))
            EXPECT_EQ(x.size, size_of(r)) << "a partial slot wipe";
    EXPECT_TRUE(held_bytes(w, R::method)) << "control";
    const auto rcv = size_of(R::receive), arena = size_of(R::field_arena);
    const auto method = size_of(R::method), target = size_of(R::target), body = size_of(R::body);
    EXPECT_EQ(rcv, 65544U);
    EXPECT_EQ(size_of(R::field_records), 1024U);
    EXPECT_EQ(arena, 32768U);
    EXPECT_EQ(method, 16U);
    EXPECT_EQ(target, 2048U);
    EXPECT_EQ(body, 4096U);
    EXPECT_EQ(8 * (rcv + arena + method + target + body), 835776U);
    EXPECT_EQ(128 * rcv + 8 * (arena + method + target + body), 8701056U);
    expect_clean_sinks(f);
}
// A head-refused AUTH request: Content-Length 4097 over the route's body ceiling 4096, with 64
// body bytes carrying the canary sent with the head.
std::string body_4097() {
    std::string body(canary);
    body.append(64 - canary.size(), 'b');
    return auth_request(body, note, true, 4097);
}
// 37.6 body part (characterisation; Q6 per 1127.4 point 5, BF F05P): 4097 is refused at the head
// with 413 before any copy: no request, no job, all capture slots and the body wiped with
// all-zero contents, the receive owner (control: it held the canary) wiped whole.
TEST(Api013NativeHC37, Row37_6Body4097RefusedBeforeCopy) {
    Rig f;
    f.send(0, body_4097());
    EXPECT_EQ(f.through_eof(0), large_body);
    ASSERT_TRUE(f.removed(0));
    EXPECT_EQ(f.requests(), 0U);
    EXPECT_EQ(f.grammar->measured.load(), 0U);
    EXPECT_EQ(f.port->calls.load(), 0U);
    const auto w = f.wipes_of(0);
    for (const auto r : {R::method, R::target, R::field_arena, R::body})
        EXPECT_TRUE(never_copied(w, r)) << "region " << static_cast<int>(r) << " was copied";
    EXPECT_TRUE(held_canary(w, R::receive)) << "control";
    EXPECT_TRUE(whole(w, R::receive, receive_bytes));
    expect_clean_sinks(f);
}
// 37.7 (new behaviour; C:84 "including rejected requests until wiped/drained", 1127.4 point 3):
// the head-refused AUTH request of 37.6 holds its credit through every wipe of its slots.
TEST(Api013NativeHC37, Row37_7RefusedRequestHoldsCreditUntilWiped) {
    Rig f;
    f.send(0, body_4097());
    ASSERT_TRUE(f.removed(0));
    unsigned slot_events = 0;
    for (const auto &w : f.wipes_of(0))
        if (w.region != R::receive) {
            ++slot_events;
            EXPECT_EQ(w.credits, 1U)
                << "credit not held while region " << static_cast<int>(w.region) << " was charged";
        }
    EXPECT_GE(slot_events, 8U) << "control: the slots were wiped";
}
// 37.8 (new behaviour; C:84): that credit is returned once the wipes are done: held at the last
// slot wipe, zero after the peer is removed and at quiescence.
TEST(Api013NativeHC37, Row37_8RefusedRequestCreditReturnedAfterWipe) {
    Rig f;
    f.send(0, body_4097());
    ASSERT_TRUE(f.removed(0));
    const auto w = f.wipes_of(0);
    const auto last = std::find_if(w.rbegin(), w.rend(), [](const Wipe &x) {
        return x.region != R::receive && x.phase == eo::Phase::after_sodium;
    });
    ASSERT_NE(last, w.rend()) << "control: the slots were wiped";
    EXPECT_EQ(last->credits, 1U) << "returned before the last slot wipe";
    EXPECT_EQ(f.held(), 0U) << "not returned after the wipes";
    f.stop();
    EXPECT_EQ(f.held_after_finish, 0U);
}

// ---- HC40 transport scratch (C:630, C:482; ST l.138-152, l.410-421; Q4 = A) ----
// Records the scratch observer's notifications (buffer, phase, size, all zero).
struct ScratchLog {
    struct Event {
        ss::Buffer buffer;
        ss::Phase phase;
        std::size_t size;
        bool zero;
    };
    std::vector<Event> events;
    ScratchLog() {
        events.reserve(64);
        EXPECT_TRUE(ss::install_scratch_observer({this, visit}));
    }
    ~ScratchLog() { (void)ss::install_scratch_observer({nullptr, nullptr}); }
    static void visit(void *owner, ss::Buffer b, ss::Phase p,
                      std::span<const std::byte> bytes) noexcept {
        auto &self = *static_cast<ScratchLog *>(owner);
        if (self.events.size() < self.events.capacity())
            self.events.push_back({b, p, bytes.size(),
                                   std::all_of(bytes.begin(), bytes.end(),
                                               [](std::byte x) { return x == std::byte{}; })});
    }
    // Exactly one after_wipe notification of `buffer`, of `size` bytes, all zero.
    bool wiped_whole(ss::Buffer buffer, std::size_t size) const {
        unsigned seen = 0;
        bool ok = true;
        for (const auto &e : events)
            if (e.buffer == buffer && e.phase == ss::Phase::after_wipe)
                ++seen, ok &= e.size == size && e.zero;
        return seen == 1 && ok;
    }
};
// A 64-lowerhex patterned session token (never random-looking).
std::string token() {
    std::string out;
    for (int i = 0; i < 4; ++i)
        out += "0123456789abcdef";
    return out;
}
// 40.1 (new behaviour): the real supplier's prepare of a valid token wipes its 32-byte raw and
// 60-byte framed scratch whole before it returns. Control: both held bytes before the wipe.
TEST(Api013NativeHC40, Row40_1ScratchWipedOnReturn) {
    ScratchLog log;
    const auto result = subathon::server::prepare_account_session(token());
    EXPECT_TRUE(std::holds_alternative<subathon::server::AccountSessionDigest>(result));
    EXPECT_TRUE(log.wiped_whole(ss::Buffer::raw_token, 32));
    EXPECT_TRUE(log.wiped_whole(ss::Buffer::framed, 60));
    bool raw_control = false, frame_control = false;
    for (const auto &e : log.events)
        if (e.phase == ss::Phase::before_wipe)
            (e.buffer == ss::Buffer::raw_token ? raw_control : frame_control) |= !e.zero;
    EXPECT_TRUE(raw_control && frame_control) << "control: the scratch held the token";
}
// 40.2 (new behaviour): an invalid hex character at position 0, 31, 32 or 63 refuses
// invalid_input, and both scratch buffers are wiped whole on that return.
class Hc40InvalidHex : public ::testing::TestWithParam<int> {};
TEST_P(Hc40InvalidHex, Row40_2RefusesAndWipesScratch) {
    ScratchLog log;
    auto t = token();
    t[GetParam()] = 'g';
    const auto result = subathon::server::prepare_account_session(t);
    const auto *failure = std::get_if<subathon::server::SessionFailure>(&result);
    ASSERT_NE(failure, nullptr);
    EXPECT_EQ(*failure, subathon::server::SessionFailure::invalid_input);
    EXPECT_TRUE(log.wiped_whole(ss::Buffer::raw_token, 32));
    EXPECT_TRUE(log.wiped_whole(ss::Buffer::framed, 60));
}
INSTANTIATE_TEST_SUITE_P(NewBehaviour, Hc40InvalidHex, ::testing::Values(0, 31, 32, 63),
                         [](const auto &p) { return "At" + std::to_string(p.param); });
// 40.3 (new behaviour): a 63- or 65-character token refuses before any scratch exists: no
// scratch notification. Control in the same observer: a valid token then yields both wipes.
class Hc40Length : public ::testing::TestWithParam<int> {};
TEST_P(Hc40Length, Row40_3RefusesBeforeScratch) {
    ScratchLog log;
    auto t = token();
    t.resize(static_cast<std::size_t>(GetParam()), 'a');
    const auto refused = subathon::server::prepare_account_session(t);
    EXPECT_TRUE(std::holds_alternative<subathon::server::SessionFailure>(refused));
    EXPECT_TRUE(log.events.empty()) << "scratch existed for a wrong length";
    (void)subathon::server::prepare_account_session(token());
    EXPECT_TRUE(log.wiped_whole(ss::Buffer::raw_token, 32)) << "control";
    EXPECT_TRUE(log.wiped_whole(ss::Buffer::framed, 60)) << "control";
}
INSTANTIATE_TEST_SUITE_P(NewBehaviour, Hc40Length, ::testing::Values(63, 65),
                         [](const auto &p) { return "Length" + std::to_string(p.param); });
// 40.5 (characterisation; C:630 "sign-in runs pre-session guard and never adopts the cookie's
// identity", ST l.418-419): a sign-in on the AUTH route that also carries an account session
// cookie yields BrowserSignInGuard only: zero supplier prepare calls and no digest. Control: the
// same cookie on the reference route is prepared once.
TEST(Api013NativeHC40, Row40_5SignInWithCookieNoSupplier) {
    Rig f;
    const std::string cookie = "Cookie: __Host-subathon_session=" + std::string(64, '0') + "\r\n";
    const auto crypto = crypto_calls.load();
    f.send(0, auth_request(tg::tg_body("alice", "synthetic-pw"), cookie));
    ASSERT_TRUE(f.wait([&] { return f.requests() >= 1; }));
    ASSERT_EQ(f.posts.size(), 1U);
    auto *result =
        std::get_if<subathon::server::AccountTransportResult>(&f.posts[0].handoff.outcome);
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(std::holds_alternative<subathon::server::BrowserSignInGuard>(*result));
    EXPECT_EQ(prepared(f.posts[0].handoff), nullptr) << "a digest in the sign-in handoff";
    EXPECT_EQ(crypto_calls.load(), crypto) << "the supplier prepared the cookie";
    f.send(1, upstream("GET /api/reference/v1/timer HTTP/1.1\r\nHost: timer.example\r\n" + cookie +
                       "X-Subathon-CSRF: 1\r\n\r\n"));
    ASSERT_TRUE(f.wait([&] { return f.requests_of(1) >= 1; }));
    ASSERT_EQ(f.posts.size(), 2U);
    EXPECT_NE(prepared(f.posts[1].handoff), nullptr) << "control: the cookie route prepares";
    EXPECT_EQ(crypto_calls.load(), crypto + 1) << "control";
}
} // namespace
} // namespace session_ingress_test::erasure
