// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-005 (#341): one invocation per row of EXAMPLES.md (`twitch_eventsub_session_tests <row>`).
// Expected values come from the examples table and the header rules, derived by hand; whole
// effect vectors, whole GapRecords and whole HttpRequest fields are compared. Synthetic values
// only (broadcaster "1001", sessions "s-1"/"s-2"); fake transport and fake HTTP.
#include <subathon/server/twitch_eventsub_session.hpp>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {
using namespace subathon::server::twitch_eventsub_session;
using subathon::server::ConnectorConnection;
using subathon::server::ConnectorConsent;
using subathon::server::ConnectorFeature;
using subathon::server::ConnectorGap;
using subathon::server::ConnectorInstallation;
using subathon::server::ConnectorReport;
using subathon::server::ConnectorSupport;
namespace twitch = subathon::server::twitch;
using Effects = std::vector<Effect>;
using Gaps = std::vector<GapRecord>;

int failures = 0;

bool check(bool ok, std::string_view what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
    return ok;
}

constexpr std::int64_t U = 1800000000000; // utc at elapsed 0

Now at(std::int64_t elapsed) { return {elapsed, U + elapsed}; }
Now blind(std::int64_t elapsed) { return {elapsed, std::nullopt}; }

const std::vector<Type> all_four{Type::subscribe, Type::subscription_gift,
                                 Type::subscription_message, Type::cheer};
const std::string ok_url = "wss://eventsub.wss.twitch.tv/ws?id=x";

// --- printing, for failure messages only ---
std::string type_text(Type type) {
    switch (type) {
    case Type::subscribe:
        return "subscribe";
    case Type::subscription_gift:
        return "subscription_gift";
    case Type::subscription_message:
        return "subscription_message";
    case Type::cheer:
        return "cheer";
    }
    return "?";
}

std::string describe(const Effect &effect) {
    std::ostringstream out;
    if (const auto *open = std::get_if<Open>(&effect))
        out << "Open{" << open->connection << ',' << open->url << '}';
    else if (const auto *close = std::get_if<Close>(&effect))
        out << "Close{" << close->connection << '}';
    else if (const auto *create = std::get_if<Create>(&effect))
        out << "Create{" << create->connection << ',' << type_text(create->type) << ','
            << create->session_id << '}';
    else if (const auto *deliver = std::get_if<Deliver>(&effect))
        out << "Deliver{" << deliver->connection << ',' << deliver->frame.size() << " bytes}";
    else if (const auto *rejected = std::get_if<ReportRejected>(&effect))
        out << "ReportRejected{" << rejected->token_generation << '}';
    return out.str();
}

std::string describe(const Effects &effects) {
    std::string out = "[";
    for (const auto &effect : effects)
        out += describe(effect) + ' ';
    return out + ']';
}

template <class T> std::string optional_text(const std::optional<T> &value) {
    return value ? std::to_string(*value) : std::string("absent");
}

std::string describe(const GapRecord &gap) {
    std::ostringstream out;
    out << "{types " << gap.types.size() << ", reason " << static_cast<int>(gap.reason) << ", code "
        << optional_text(gap.close_code) << ", start " << optional_text(gap.start_utc_ms)
        << ", open " << gap.open << ", end " << optional_text(gap.end_utc_ms) << '}';
    return out.str();
}

std::string describe(const Gaps &gaps) {
    std::string out = "[";
    for (const auto &gap : gaps)
        out += describe(gap) + ' ';
    return out + ']';
}

bool expect(const Effects &actual, const Effects &expected, std::string_view what) {
    return check(actual == expected, std::string(what) + ": effects " + describe(actual) +
                                         ", expected " + describe(expected));
}

bool expect_gaps(const Session &session, const Gaps &expected, std::string_view what) {
    return check(session.gaps() == expected, std::string(what) + ": gaps " +
                                                 describe(session.gaps()) + ", expected " +
                                                 describe(expected));
}

void expect_deadline(const Session &session, std::optional<std::int64_t> expected,
                     std::string_view what) {
    check(session.next_deadline_ms() == expected, std::string(what) + ": next deadline " +
                                                      optional_text(session.next_deadline_ms()) +
                                                      ", expected " + optional_text(expected));
}

void expect_state(const Session &session, ConnectorConnection connection, ConnectorGap gap,
                  std::string_view what) {
    const auto report = session.report(ConnectorReport{});
    check(report.connection == connection, std::string(what) + ": report connection");
    check(report.gap == gap, std::string(what) + ": report gap");
}

void expect_connection(const Session &session, ConnectorConnection connection,
                       std::string_view what) {
    check(session.report(ConnectorReport{}).connection == connection,
          std::string(what) + ": report connection");
}

// A gap as the table writes it: all four types, open, no close_code, no end.
GapRecord gap(GapReason reason, std::optional<std::int64_t> start) {
    return {all_four, reason, std::nullopt, start, true, std::nullopt};
}

Effects creates(std::uint64_t connection, const std::string &session_id) {
    Effects out;
    for (const auto type : all_four)
        out.push_back(Create{connection, type, session_id});
    return out;
}

Effects opens(std::uint64_t connection, std::string url = std::string(default_url)) {
    return {Open{connection, std::move(url)}};
}

// --- frames ---
// W(s,k): s is the raw JSON value of the id, k the raw JSON value of keepalive_timeout_seconds.
std::string welcome(std::string_view id_json, std::string_view keepalive_json) {
    std::string out =
        R"({"metadata":{"message_id":"w-1","message_type":"session_welcome"},"payload":{"session":{"id":)";
    out += id_json;
    out += R"(,"keepalive_timeout_seconds":)";
    out += keepalive_json;
    out += "}}}";
    return out;
}
std::string W(std::string_view session_id, int keepalive) {
    return welcome('"' + std::string(session_id) + '"', std::to_string(keepalive));
}

const std::string K =
    R"({"metadata":{"message_id":"k-1","message_type":"session_keepalive"},"payload":{}})";

// The #335 E6 cheer notification frame (tests/twitch_002) with message id m and the given
// message_type; N(m) uses "notification".
std::string notification(std::string_view message_id, std::string_view message_type) {
    std::string out = R"({"metadata":{"message_id":")";
    out += message_id;
    out += R"(","message_type":")";
    out += message_type;
    out += R"(","message_timestamp":"2026-01-02T03:04:05.123456789Z",)";
    out += R"("subscription_type":"channel.cheer","subscription_version":"1"},)";
    out += R"("payload":{"subscription":{"id":"subscription-0001","status":"enabled",)";
    out += R"("type":"channel.cheer","version":"1","cost":0,)";
    out += R"("condition":{"broadcaster_user_id":"1001"},)";
    out += R"("transport":{"method":"websocket","session_id":"s-1"},)";
    out += R"("created_at":"2026-01-02T03:00:00.000000000Z"},"event":)";
    out += R"({"is_anonymous":false,"user_id":"2001","user_login":"syntheticviewer",)";
    out += R"("user_name":"SyntheticViewer","broadcaster_user_id":"1001",)";
    out +=
        R"("broadcaster_user_login":"syntheticchannel","broadcaster_user_name":"SyntheticChannel",)";
    out += R"("message":"Synthetic cheer text","bits":250}}})";
    return out;
}
std::string N(std::string_view message_id) { return notification(message_id, "notification"); }

std::string R(std::string_view url) {
    std::string out =
        R"({"metadata":{"message_id":"r-1","message_type":"session_reconnect"},"payload":{"session":{"id":"s-1","reconnect_url":")";
    out += url;
    out += R"("}}})";
    return out;
}

const std::string V =
    R"({"metadata":{"message_id":"v-1","message_type":"revocation","subscription_type":"channel.cheer","subscription_version":"1"},)"
    R"("payload":{"subscription":{"id":"subscription-0004","status":"authorization_revoked","type":"channel.cheer",)"
    R"("version":"1","condition":{"broadcaster_user_id":"1001"},"transport":{"method":"websocket","session_id":"s-1"}}}})";

// --- driving ---
Effects text(Session &session, std::uint64_t connection, const std::string &frame, const Now &now) {
    return session.advance(Text{connection, frame}, now);
}

Effects enable(Session &session, std::uint64_t connection, Type type, const Now &now) {
    return session.advance(CreateReply{connection, type, CreateOutcome::enabled}, now);
}

using Clock = Now (*)(std::int64_t);

// E1, Opened{1} e10, W("s-1",10) on 1 e20 (E3), each step checked.
Session welcomed(bool resumed = false, Clock clock = at) {
    Session session;
    expect(session.advance(Start{"1001", 7, resumed}, clock(0)), opens(1), "setup Start");
    expect(session.advance(Opened{1}, clock(10)), {}, "setup Opened{1}");
    expect(text(session, 1, W("s-1", 10), clock(20)), creates(1, "s-1"), "setup W on 1");
    return session;
}

// Live: E3 then the four enables on 1 at e30, each step checked.
Session live(bool resumed = false, Clock clock = at) {
    auto session = welcomed(resumed, clock);
    for (const auto type : all_four)
        expect(enable(session, 1, type, clock(30)), {}, "setup enabled " + type_text(type));
    return session;
}

// E1, Opened{1} e10, each step checked.
Session opened() {
    Session session;
    expect(session.advance(Start{"1001", 7, false}, at(0)), opens(1), "setup Start");
    expect(session.advance(Opened{1}, at(10)), {}, "setup Opened{1}");
    return session;
}

// "retry at t": next_deadline_ms() is t and Tick t gives [Open{connection, default_url}].
void expect_retry(Session &session, std::int64_t t, std::uint64_t connection,
                  std::string_view what) {
    expect_deadline(session, t, what);
    expect(session.advance(Tick{}, at(t)), opens(connection), std::string(what) + ": retry Tick");
}

// --- rows ---
void e1() {
    Session session;
    expect(session.advance(Start{"1001", 7, false}, at(0)), opens(1), "E1 Start");
    expect_state(session, ConnectorConnection::connecting, ConnectorGap::unknown, "E1");
}

void e2() {
    const Session session;
    ConnectorReport grant;
    grant.installation = ConnectorInstallation::validated;
    grant.account_consent = ConnectorConsent::granted;
    const auto report = session.report(grant);
    check(report.connection == ConnectorConnection::unknown, "E2 connection unknown");
    check(report.gap == ConnectorGap::unknown, "E2 gap unknown");
    check(report.installation == ConnectorInstallation::validated, "E2 installation validated");
    check(report.account_consent == ConnectorConsent::granted, "E2 consent granted");
    const std::map<ConnectorFeature, ConnectorSupport> features{
        {ConnectorFeature::gap_replay, ConnectorSupport::unsupported}};
    check(report.capabilities.features == features,
          "E2 features exactly {gap_replay unsupported}, history unknown");
    check(report.capabilities.events.empty(), "E2 no events");
}

void e3() {
    auto session = opened();
    expect(text(session, 1, W("s-1", 10), at(20)), creates(1, "s-1"), "E3 welcome");
    expect_connection(session, ConnectorConnection::connecting, "E3");
}

void e4() {
    auto session = welcomed();
    for (std::size_t i = 0; i < 3; ++i) {
        expect(enable(session, 1, all_four[i], at(30)), {}, "E4 enabled " + type_text(all_four[i]));
        expect_state(session, ConnectorConnection::connecting, ConnectorGap::unknown, "E4 three");
    }
    expect(enable(session, 1, Type::cheer, at(30)), {}, "E4 fourth enabled");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::none, "E4 four");
    expect_gaps(session, {}, "E4");
}

void e5() {
    auto session = live();
    const auto frame = N("m-1");
    expect(text(session, 1, frame, at(40)), {Deliver{1, frame}}, "E5 notification");
}

// E6's two Ticks on a Live session.
void keepalive_expiry(Session &session, Clock clock, std::string_view what) {
    expect(session.advance(Tick{}, clock(15019)), {}, std::string(what) + " Tick e15019");
    expect(session.advance(Tick{}, clock(15020)), {Close{1}}, std::string(what) + " Tick e15020");
}

void e6() {
    auto session = live();
    keepalive_expiry(session, at, "E6");
    expect_gaps(session, {gap(GapReason::keepalive_expired, U + 20)}, "E6");
    expect_state(session, ConnectorConnection::disconnected, ConnectorGap::unrecoverable, "E6");
}

void e7() {
    auto session = live();
    expect(text(session, 1, K, at(5000)), {}, "E7 keepalive");
    expect(session.advance(Tick{}, at(15020)), {}, "E7 Tick e15020");
    expect(session.advance(Tick{}, at(20000)), {Close{1}}, "E7 Tick e20000");
    expect_gaps(session, {gap(GapReason::keepalive_expired, U + 5000)}, "E7");
}

void e8() {
    auto session = live();
    keepalive_expiry(session, at, "E8");
    expect(session.advance(Tick{}, at(16019)), {}, "E8 Tick e16019");
    expect(session.advance(Tick{}, at(16020)), opens(2), "E8 Tick e16020");
    expect(session.advance(Opened{2}, at(16030)), {}, "E8 Opened{2}");
    expect(session.advance(Tick{}, at(26030)), {Close{2}}, "E8 Tick e26030");
    expect(session.advance(Tick{}, at(28030)), opens(3), "E8 Tick e28030");
    expect_gaps(session, {gap(GapReason::keepalive_expired, U + 20)}, "E8 still one gap");
}

// E9's recovery after E6 on connection 2 with session "s-2".
void recover(Session &session, Clock clock, std::string_view what) {
    const std::string w(what);
    expect(session.advance(Tick{}, clock(16020)), opens(2), w + " Tick e16020");
    expect(session.advance(Opened{2}, clock(16030)), {}, w + " Opened{2}");
    expect(text(session, 2, W("s-2", 10), clock(16040)), creates(2, "s-2"), w + " W on 2");
    for (const auto type : all_four)
        expect(enable(session, 2, type, clock(16050)), {}, w + " enabled on 2 " + type_text(type));
}

void e9() {
    auto session = live();
    keepalive_expiry(session, at, "E9");
    recover(session, at, "E9");
    expect_gaps(session,
                {{all_four, GapReason::keepalive_expired, std::nullopt, U + 20, false, U + 16050}},
                "E9");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::unrecoverable, "E9");
    // The next loss retries after 1000 (backoff reset at the full enable).
    expect(session.advance(Closed{2, std::nullopt}, at(16060)), {}, "E9 next loss");
    expect_retry(session, 17060, 3, "E9 next loss");
}

void e10() {
    auto session = live();
    expect(text(session, 1, R(ok_url), at(100)), opens(2, ok_url), "E10 reconnect");
    expect_connection(session, ConnectorConnection::connected, "E10 after reconnect");
    expect(session.advance(Opened{2}, at(110)), {}, "E10 Opened{2}");
    expect_connection(session, ConnectorConnection::connected, "E10 after Opened{2}");
    const auto frame = N("m-2");
    expect(text(session, 1, frame, at(120)), {Deliver{1, frame}}, "E10 notification on 1");
    expect_connection(session, ConnectorConnection::connected, "E10 during handoff");
    expect(text(session, 2, W("s-1", 10), at(130)), {Close{1}}, "E10 welcome on 2");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::none, "E10");
    expect_gaps(session, {}, "E10");
}

void e11() {
    auto session = live();
    expect(text(session, 1, R(ok_url), at(100)), opens(2, ok_url), "E11 reconnect");
    expect(session.advance(Opened{2}, at(110)), {}, "E11 Opened{2}");
    expect(text(session, 1, K, at(10050)), {}, "E11 keepalive on 1");
    expect(session.advance(Tick{}, at(10110)), {Close{2}}, "E11 Tick e10110");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::none, "E11");
    expect_gaps(session, {}, "E11");
    // Connection 1 stays: it still delivers.
    const auto frame = N("m-3");
    expect(text(session, 1, frame, at(10120)), {Deliver{1, frame}}, "E11 connection 1 stays");
}

void e12() {
    for (const std::string url : {"wss://example.invalid/ws", "ws://eventsub.wss.twitch.tv/ws"}) {
        auto session = live();
        expect(text(session, 1, R(url), at(100)), {Close{1}}, "E12 " + url);
        expect_gaps(session, {gap(GapReason::protocol_error, U + 100)}, "E12 " + url);
    }
}

void e13() {
    auto session = live();
    expect(text(session, 1, V, at(50)), {Close{1}}, "E13 revocation");
    expect_gaps(session, {gap(GapReason::revoked, U + 50)}, "E13");
    expect_retry(session, 1050, 2, "E13");
}

void e14() {
    auto session = live();
    expect(session.advance(TokenEnded{7}, at(60)), {Close{1}}, "E14 TokenEnded{7}");
    expect(session.advance(Tick{}, at(100000)), {}, "E14 Tick e100000");
    expect(session.advance(Start{"1001", 8, false}, at(100001)), opens(2), "E14 Start");
    expect_gaps(session, {gap(GapReason::token_ended, U + 20)}, "E14");
}

void e15() {
    auto session = live();
    expect(session.advance(TokenEnded{6}, at(60)), {}, "E15 TokenEnded{6}");
    expect_connection(session, ConnectorConnection::connected, "E15");
}

void e16() {
    auto session = welcomed();
    expect(session.advance(CreateReply{1, Type::subscribe, CreateOutcome::unauthorized}, at(25)),
           {ReportRejected{7}, Close{1}}, "E16 unauthorized");
    expect(session.advance(Tick{}, at(1025)), opens(2), "E16 Tick e1025");
    expect_gaps(session, {}, "E16");
    check(session.report(ConnectorReport{}).gap == ConnectorGap::unknown, "E16 gap unknown");
}

void e17() {
    auto session = welcomed();
    expect(session.advance(CreateReply{1, Type::cheer, CreateOutcome::failed}, at(25)), {Close{1}},
           "E17 failed");
    expect_retry(session, 1025, 2, "E17");
    expect_gaps(session, {}, "E17");
}

void e18() {
    auto session = welcomed();
    expect(session.advance(CreateReply{1, Type::subscribe, CreateOutcome::no_token}, at(25)),
           {Close{1}}, "E18 no_token");
    expect(session.advance(Tick{}, at(100000)), {}, "E18 Tick e100000");
    expect(session.advance(Start{"1001", 8, false}, at(100001)), opens(2), "E18 Start");
}

void e19() {
    auto session = live(true);
    expect_gaps(session,
                {{all_four, GapReason::restart, std::nullopt, std::nullopt, false, U + 30}}, "E19");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::unrecoverable, "E19");
}

void e20() {
    auto session = live(false, blind);
    keepalive_expiry(session, blind, "E20");
    expect_gaps(session, {gap(GapReason::keepalive_expired, std::nullopt)}, "E20 loss");
    recover(session, blind, "E20");
    expect_gaps(
        session,
        {{all_four, GapReason::keepalive_expired, std::nullopt, std::nullopt, false, std::nullopt}},
        "E20 recovery");
}

void e21() {
    auto session = live();
    expect(session.advance(Stop{}, at(70)), {Close{1}}, "E21 Stop");
    expect(session.advance(Tick{}, at(100000)), {}, "E21 Tick e100000");
    expect_connection(session, ConnectorConnection::disconnected, "E21");
    expect_gaps(session, {}, "E21");
}

void e22() {
    auto session = live();
    const std::string frame =
        R"({"metadata":{"message_id":"u-1","message_type":"session_future"},"payload":{}})";
    expect(text(session, 1, frame, at(5000)), {}, "E22 unknown type");
    expect(session.advance(Tick{}, at(15020)), {}, "E22 Tick e15020");
    expect_deadline(session, 20000, "E22");
}

void e23() {
    auto session = live();
    expect(text(session, 9, N("m-1"), at(40)), {}, "E23 notification on 9");
    expect(session.advance(CreateReply{9, Type::cheer, CreateOutcome::enabled}, at(41)), {},
           "E23 CreateReply on 9");
    expect(session.advance(Closed{9, std::nullopt}, at(42)), {}, "E23 Closed{9}");
    expect_connection(session, ConnectorConnection::connected, "E23");
}

void e24() {
    auto session = live();
    expect(session.advance(Closed{1, 4003}, at(80)), {}, "E24 Closed{1,4003}");
    expect_gaps(session, {{all_four, GapReason::closed, 4003, U + 20, true, std::nullopt}}, "E24");
    expect_retry(session, 1080, 2, "E24");
}

void e25() {
    auto session = live();
    expect(session.advance(Start{"1001", 7, false}, at(40)), {}, "E25 Start");
}

// Outage k (0..256) loses the session on connection k+1, whose welcome came at w(k), by Closed
// at w(k)+100; the retry Tick comes at w(k)+1100, Opened at +1110, the welcome on k+2 at +1120
// (= w(k+1)) and the four enables at w(k+1)+10. Record k = {closed, start U+w(k), open false,
// end U+w(k+1)+10}.
void e26() {
    const auto w = [](std::int64_t k) { return 20 + 1120 * k; };
    auto session = live();
    for (std::int64_t k = 0; k <= 256 && failures == 0; ++k) {
        const auto c = static_cast<std::uint64_t>(k) + 1;
        const auto what = "E26 outage " + std::to_string(k);
        expect(session.advance(Closed{c, std::nullopt}, at(w(k) + 100)), {}, what + " Closed");
        expect(session.advance(Tick{}, at(w(k) + 1100)), opens(c + 1), what + " retry");
        expect(session.advance(Opened{c + 1}, at(w(k) + 1110)), {}, what + " Opened");
        expect(text(session, c + 1, W("s-1", 10), at(w(k + 1))), creates(c + 1, "s-1"),
               what + " welcome");
        for (const auto type : all_four)
            expect(enable(session, c + 1, type, at(w(k + 1) + 10)), {}, what + " enabled");
    }
    Gaps expected;
    for (std::int64_t k = 1; k <= 256; ++k)
        expected.push_back(
            {all_four, GapReason::closed, std::nullopt, U + w(k), false, U + w(k + 1) + 10});
    check(session.gaps().size() == 256, "E26 gaps().size() 256");
    check(session.gaps() == expected, "E26 records are outages 1..256");
    check(session.dropped_gaps() == 1, "E26 dropped_gaps() 1");
}

void e27() {
    for (const std::string type : {"Notification", "notification ", "session_notification"}) {
        auto session = live();
        expect(text(session, 1, notification("m-9", type), at(5000)), {},
               "E27 '" + type + "' no Deliver");
        expect(session.advance(Tick{}, at(15020)), {}, "E27 '" + type + "' Tick e15020");
        expect_deadline(session, 20000, "E27 '" + type + "'");
        expect_connection(session, ConnectorConnection::connected, "E27 '" + type + "'");
        expect_gaps(session, {}, "E27 '" + type + "'");
    }
}

// #1796: keepalives 10400 ms apart keep one connection without a gap; with a keepalive of 30 s
// the reserve is the same 5000 ms.
void e28() {
    auto session = live();
    constexpr std::pair<std::int64_t, std::int64_t> rounds[]{
        {10020, 10420}, {20420, 20820}, {30820, 31220}, {41220, 41620}, {51620, 52020}};
    for (const auto &[tick, keepalive] : rounds) {
        expect(session.advance(Tick{}, at(tick)), {}, "E28 Tick e" + std::to_string(tick));
        expect(text(session, 1, K, at(keepalive)), {}, "E28 K e" + std::to_string(keepalive));
    }
    expect_state(session, ConnectorConnection::connected, ConnectorGap::none, "E28");
    expect_gaps(session, {}, "E28");
    expect_deadline(session, 67020, "E28");

    auto slow = opened();
    expect(text(slow, 1, W("s-1", 30), at(20)), creates(1, "s-1"), "E28 30 s welcome");
    for (const auto type : all_four)
        expect(enable(slow, 1, type, at(30)), {}, "E28 30 s enabled " + type_text(type));
    expect(slow.advance(Tick{}, at(35019)), {}, "E28 30 s Tick e35019");
    expect(slow.advance(Tick{}, at(35020)), {Close{1}}, "E28 30 s Tick e35020");
}

// Live, then one frame on 1 at e that is a protocol error: [Close{1}] and one protocol_error
// gap with the given start.
void live_protocol_error(const std::string &frame, std::int64_t e,
                         std::optional<std::int64_t> start, std::string_view what) {
    auto session = live();
    expect(text(session, 1, frame, at(e)), {Close{1}}, what);
    expect_gaps(session, {gap(GapReason::protocol_error, start)}, what);
}

void x1() {
    const std::string head =
        R"({"metadata":{"message_id":"p-1","message_type":"session_keepalive"},"payload":{},"padding":")";
    const std::string tail = R"("})";
    const auto frame = head + std::string(262145 - head.size() - tail.size(), 'x') + tail;
    check(frame.size() == 262145, "X1 frame is 262145 bytes");
    live_protocol_error(frame, 40, U + 20, "X1 oversized");
}

void x2() {
    live_protocol_error("[]", 40, U + 20, "X2 array");
    live_protocol_error(
        R"({"metadata":{"message_id":"d-1","message_type":"session_keepalive"},)"
        R"("metadata":{"message_id":"d-2","message_type":"session_keepalive"},"payload":{}})",
        40, U + 20, "X2 duplicate metadata");
}

void x3() {
    live_protocol_error(R"({"metadata":{"message_id":"x"},"payload":{}})", 40, U + 20,
                        "X3 no message_type");
}

void x4() {
    for (const std::string keepalive : {"9", "601", "\"10\""}) {
        auto session = opened();
        expect(text(session, 1, welcome("\"s-1\"", keepalive), at(20)), {Close{1}},
               "X4 keepalive " + keepalive);
        expect_gaps(session, {}, "X4 keepalive " + keepalive);
        expect_retry(session, 1020, 2, "X4 keepalive " + keepalive);
    }
}

// E1, Opened{1}, then one frame on 1 at e20: [Close{1}] and no gap.
void opened_protocol_error(const std::string &frame, std::string_view what) {
    auto session = opened();
    expect(text(session, 1, frame, at(20)), {Close{1}}, what);
    expect_gaps(session, {}, what);
}

void x5() { opened_protocol_error(W("", 10), "X5 empty session id"); }

void x6() { opened_protocol_error(N("m-1"), "X6 notification before welcome"); }

void x7() { live_protocol_error(W("s-1", 10), 100, U + 100, "X7 second welcome"); }

void x8() {
    auto session = live();
    expect(text(session, 1, R(ok_url), at(100)), opens(2, ok_url), "X8 reconnect");
    expect(session.advance(Opened{2}, at(110)), {}, "X8 Opened{2}");
    expect(text(session, 1, R(ok_url), at(120)), {Close{1}, Close{2}}, "X8 second reconnect");
    expect_gaps(session, {gap(GapReason::protocol_error, U + 120)}, "X8");
}

void x9() { opened_protocol_error(R(ok_url), "X9 reconnect before welcome"); }

// 341.2: a session_reconnect on the current connection before all four types are enabled is a
// protocol error: Close, no handoff Open, no gap before the baseline, retry after 1000 ms.
void x10() {
    auto session = welcomed();
    for (std::size_t i = 0; i < 3; ++i)
        expect(enable(session, 1, all_four[i], at(30)), {},
               "X10 enabled " + type_text(all_four[i]));
    expect(text(session, 1, R(ok_url), at(100)), {Close{1}}, "X10 reconnect before all four");
    expect_gaps(session, {}, "X10");
    expect_retry(session, 1100, 2, "X10");
}

void h1() {
    const auto request = create_request(Type::cheer, "1001", "s-1");
    check(request.method == "POST", "H1 method");
    check(request.url == "https://api.twitch.tv/helix/eventsub/subscriptions", "H1 url");
    const std::vector<std::pair<std::string, std::string>> headers{
        {"Content-Type", "application/json"}};
    check(request.headers == headers, "H1 headers exactly Content-Type (no Authorization or "
                                      "Client-Id)");
    check(request.form_body ==
              R"({"type":"channel.cheer","version":"1","condition":{"broadcaster_user_id":"1001"},)"
              R"("transport":{"method":"websocket","session_id":"s-1"}})",
          "H1 body");
    check(request.deadline == std::chrono::milliseconds{10000}, "H1 deadline");
    check(request.max_body_bytes == 65536, "H1 max_body_bytes");
    check(request.max_header_bytes == 16384, "H1 max_header_bytes");
}

std::string subscription(std::string_view status, std::string_view type,
                         std::string_view session_id) {
    std::string out = R"({"id":"sub-1","status":")";
    out += status;
    out += R"(","type":")";
    out += type;
    out += R"(","version":"1","transport":{"method":"websocket","session_id":")";
    out += session_id;
    out += R"("}})";
    return out;
}

const std::string enabled_body =
    R"({"data":[)" + subscription("enabled", "channel.cheer", "s-1") + "]}";

using Reply = std::variant<twitch::HttpResponse, twitch::TransportFailure>;

Reply response(int status, std::string body) { return twitch::HttpResponse{status, {}, body}; }

void expect_outcome(const Reply &reply, CreateOutcome expected, std::string_view what) {
    check(classify_create(reply, Type::cheer, "s-1") == expected, what);
}

void h2() { expect_outcome(response(202, enabled_body), CreateOutcome::enabled, "H2 enabled"); }

void h3() {
    const std::pair<std::string, std::string> cases[]{
        {"status authorization_revoked",
         R"({"data":[)" + subscription("authorization_revoked", "channel.cheer", "s-1") + "]}"},
        {"other type", R"({"data":[)" + subscription("enabled", "channel.subscribe", "s-1") + "]}"},
        {"session s-2", R"({"data":[)" + subscription("enabled", "channel.cheer", "s-2") + "]}"},
        {"two data objects", R"({"data":[)" + subscription("enabled", "channel.cheer", "s-1") +
                                 "," + subscription("enabled", "channel.cheer", "s-1") + "]}"},
        {"body {}", "{}"}};
    for (const auto &[what, body] : cases)
        expect_outcome(response(202, body), CreateOutcome::failed, "H3 " + what);
}

void h4() {
    expect_outcome(response(401, ""), CreateOutcome::unauthorized, "H4 401 empty body");
    expect_outcome(response(401, R"({"error":"Unauthorized","status":401})"),
                   CreateOutcome::unauthorized, "H4 401 with body");
}

void h5() {
    for (const int status : {403, 409, 429, 500})
        expect_outcome(response(status, enabled_body), CreateOutcome::failed,
                       "H5 status " + std::to_string(status));
    expect_outcome(twitch::TransportFailure::not_sent, CreateOutcome::failed, "H5 not_sent");
    expect_outcome(twitch::TransportFailure::outcome_unknown, CreateOutcome::failed,
                   "H5 outcome_unknown");
}

struct Row {
    std::string_view name;
    void (*run)();
};
constexpr Row rows[]{{"e1-start", e1},
                     {"e2-report-before-start", e2},
                     {"e3-welcome-creates", e3},
                     {"e4-all-four-enabled", e4},
                     {"e5-notification-delivers", e5},
                     {"e6-keepalive-expiry", e6},
                     {"e7-keepalive-moves", e7},
                     {"e8-backoff-doubles", e8},
                     {"e9-recovery-closes-gap", e9},
                     {"e10-reconnect-handoff", e10},
                     {"e11-failed-handoff-keeps-old", e11},
                     {"e12-reconnect-url-prefix", e12},
                     {"e13-revocation", e13},
                     {"e14-token-ended", e14},
                     {"e15-other-generation", e15},
                     {"e16-create-unauthorized", e16},
                     {"e17-create-failed", e17},
                     {"e18-create-no-token", e18},
                     {"e19-restart-gap", e19},
                     {"e20-utc-unknown", e20},
                     {"e21-stop", e21},
                     {"e22-unknown-type-contact", e22},
                     {"e23-other-connection", e23},
                     {"e24-closed-code", e24},
                     {"e25-start-when-active", e25},
                     {"e26-gap-cap", e26},
                     {"e27-near-miss-type-no-deliver", e27},
                     {"e28-late-keepalive", e28},
                     {"x1-oversized-frame", x1},
                     {"x2-not-strict-object", x2},
                     {"x3-missing-message-type", x3},
                     {"x4-keepalive-out-of-range", x4},
                     {"x5-empty-session-id", x5},
                     {"x6-notification-before-welcome", x6},
                     {"x7-second-welcome", x7},
                     {"x8-second-reconnect", x8},
                     {"x9-reconnect-before-welcome", x9},
                     {"x10-reconnect-before-enabled", x10},
                     {"h1-create-request", h1},
                     {"h2-classify-enabled", h2},
                     {"h3-classify-failed-shapes", h3},
                     {"h4-classify-unauthorized", h4},
                     {"h5-classify-other-failures", h5}};
} // namespace

int main(int argc, char **argv) {
    if (argc != 2) {
        std::cerr << "usage: twitch_eventsub_session_tests <row>\n";
        return 2;
    }
    for (const auto &row : rows) {
        if (row.name == argv[1]) {
            row.run();
            return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    std::cerr << "unknown row " << argv[1] << '\n';
    return 2;
}
