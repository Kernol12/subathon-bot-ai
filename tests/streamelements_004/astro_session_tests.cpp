// SPDX-License-Identifier: GPL-3.0-or-later
// STREAMELEMENTS-004 (#374): one invocation per row of EXAMPLES.md (`astro_session_tests <row>`).
// Expected values come from the examples table and the header rules, derived by hand; whole
// effect vectors, whole GapRecords, the report fields a row names and whole frames are
// compared. Synthetic values only (room "synthetic-room"); fake port and fake clock.
#include <subathon/server/streamelements_astro_session.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {
using namespace subathon::server::streamelements_astro_session;
namespace astro = subathon::server::streamelements_astro;
namespace core = subathon::core;
using subathon::server::ConnectorAdapter;
using subathon::server::ConnectorConnection;
using subathon::server::ConnectorConsent;
using subathon::server::ConnectorGap;
using subathon::server::ConnectorHealth;
using subathon::server::ConnectorInstallation;
using subathon::server::ConnectorReport;
using subathon::server::ConnectorSetupContext;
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
const std::string room = "synthetic-room";

Now at(std::int64_t elapsed) { return {elapsed, U + elapsed}; }
Now blind(std::int64_t elapsed) { return {elapsed, std::nullopt}; }
using Clock = Now (*)(std::int64_t);

// --- printing, for failure messages only ---
std::string describe(const Effect &effect) {
    std::ostringstream out;
    if (const auto *open = std::get_if<Open>(&effect))
        out << "Open{" << open->connection << ',' << (open->reconnect_token ? "token" : "none")
            << '}';
    else if (const auto *close = std::get_if<Close>(&effect))
        out << "Close{" << close->connection << '}';
    else if (const auto *subscribe = std::get_if<Subscribe>(&effect))
        out << "Subscribe{" << subscribe->connection << ',' << subscribe->nonce << ','
            << subscribe->room << '}';
    else if (const auto *deliver = std::get_if<Deliver>(&effect))
        out << "Deliver{" << deliver->connection << ',' << deliver->frame.size() << " bytes}";
    else if (const auto *ping = std::get_if<Ping>(&effect))
        out << "Ping{" << ping->connection << '}';
    else if (const auto *pong = std::get_if<Pong>(&effect))
        out << "Pong{" << pong->connection << ',' << pong->payload << '}';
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
    out << "{reason " << static_cast<int>(gap.reason) << ", code " << optional_text(gap.close_code)
        << ", start " << optional_text(gap.start_utc_ms) << ", open " << gap.open << ", end "
        << optional_text(gap.end_utc_ms) << '}';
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

void expect_connection(const Session &session, ConnectorConnection connection,
                       std::string_view what) {
    check(session.report({true}).connection == connection,
          std::string(what) + ": report connection");
}

void expect_state(const Session &session, ConnectorConnection connection, ConnectorGap gap,
                  std::string_view what) {
    const auto report = session.report({true});
    check(report.connection == connection, std::string(what) + ": report connection");
    check(report.gap == gap, std::string(what) + ": report gap");
}

void expect_no_declarations(const ConnectorReport &report, std::string_view what) {
    check(report.capabilities.features.empty(), std::string(what) + ": no feature declared");
    check(report.capabilities.events.empty(), std::string(what) + ": no event declared");
}

// The merged health projection of a report.
class Fixed final : public ConnectorAdapter {
  public:
    explicit Fixed(ConnectorReport report) : report_(std::move(report)) {}
    [[nodiscard]] ConnectorReport report() const override { return report_; }

  private:
    ConnectorReport report_;
};
ConnectorHealth health(const ConnectorReport &report) {
    return subathon::server::read_connector_status(Fixed{report}, ConnectorSetupContext{}).health;
}

// A gap as the table writes it: no close_code, open, no end.
GapRecord gap(GapReason reason, std::optional<std::int64_t> start) {
    return {reason, std::nullopt, start, true, std::nullopt};
}

Effects opens(std::uint64_t connection) { return {Open{connection, std::nullopt}}; }
Effects subscribes(std::uint64_t connection, std::string nonce) {
    return {Subscribe{connection, std::move(nonce), room}};
}
Effects closes(std::uint64_t connection) { return {Close{connection}}; }

std::vector<std::byte> bytes(std::string_view text) {
    std::vector<std::byte> out;
    for (const char c : text)
        out.push_back(static_cast<std::byte>(c));
    return out;
}

// --- frames ---
const std::string W =
    R"({"id":"w-1","ts":"2026-03-19T12:00:00Z","type":"welcome","data":{"message":"synthetic","client_id":"c-1"}})";

std::string A(std::string_view nonce, std::string_view canonical_room) {
    std::string out = R"({"id":"a-1","ts":"2026-03-19T12:00:01Z","type":"response","nonce":")";
    out += nonce;
    out +=
        R"(","data":{"message":"successfully subscribed to topic","topic":"channel.tips","room":")";
    out += canonical_room;
    out += R"("}})";
    return out;
}

// error_json is the raw JSON value of "error"; nonce absent when empty optional.
std::string error_frame(std::optional<std::string_view> nonce, std::string_view error_json) {
    std::string out = R"({"id":"e-1","ts":"2026-03-19T12:00:01Z","type":"response",)";
    if (nonce) {
        out += R"("nonce":")";
        out += *nonce;
        out += R"(",)";
    }
    out += R"("error":)";
    out += error_json;
    out += R"(,"data":{"message":"synthetic"}})";
    return out;
}
std::string E(std::optional<std::string_view> nonce, std::string_view error) {
    return error_frame(nonce, '"' + std::string(error) + '"');
}

std::string R(std::string_view token) {
    std::string out = R"({"type":"reconnect","data":{"message":"synthetic","reconnect_token":")";
    out += token;
    out += R"("}})";
    return out;
}

// The streamelements_001 base tip frame (astro_contract_tests.cpp) with outer id `id`.
std::string T(std::string_view id) {
    std::string out = R"json({
  "id":")json";
    out += id;
    out += R"json(", "ts":"2026-01-02T03:04:06Z",
  "type":"message", "topic":"channel.tips", "room":"synthetic-room",
  "data":{
    "_id":"tip-1", "channel":"synthetic-room", "transactionId":"transaction-1",
    "provider":"synthetic-payment-provider", "status":"success", "approved":"allowed",
    "createdAt":"2026-01-02T04:04:05.123+01:00", "updatedAt":"2026-01-02T03:04:06Z",
    "donation":{"amount":4.2, "currency":"USD",
                "user":{"username":"Synthetic Donor"}}
  }
})json";
    return out;
}

// The whole subscription for nonce "1" and "synthetic-jwt" (375.11): it names no channel.
const std::string subscription =
    R"({"type":"subscribe","nonce":"1","data":{"topic":"channel.tips","token":"synthetic-jwt","token_type":"jwt"}})";

// --- driving ---
Effects text(Session &session, std::uint64_t connection, const std::string &frame, const Now &now) {
    return session.advance(Text{connection, frame}, now);
}

// E4, Opened{1} e10, W on 1 e20 (E5), each step checked.
void welcomed(Session &session, bool resumed = false, Clock clock = at) {
    expect(session.advance(Start{room, resumed}, clock(0)), opens(1), "setup Start");
    expect(session.advance(Opened{1}, clock(10)), {}, "setup Opened{1}");
    expect(text(session, 1, W, clock(20)), subscribes(1, "1"), "setup W on 1");
}

// Live: E5 then A("1","synthetic-room") on 1 e30, each step checked.
void live(Session &session, bool resumed = false, Clock clock = at) {
    welcomed(session, resumed, clock);
    expect(text(session, 1, A("1", room), clock(30)), {}, "setup A on 1");
}

// "retry at t": next_deadline_ms() is t and Tick t gives [Open{connection, no token}].
void expect_retry(Session &session, std::int64_t t, std::uint64_t connection, std::string_view what,
                  Clock clock = at) {
    expect_deadline(session, t, what);
    expect(session.advance(Tick{}, clock(t)), opens(connection),
           std::string(what) + ": retry Tick");
}

void expect_item_gaps(const Session &session, std::optional<astro::Gap> only,
                      std::string_view what) {
    for (const auto reason :
         {astro::Gap::missing_tip_identity, astro::Gap::missing_transaction,
          astro::Gap::invalid_amount, astro::Gap::invalid_currency, astro::Gap::retired_delivery,
          astro::Gap::reconnect_interruption, astro::Gap::unclassifiable_text}) {
        const std::uint64_t expected = only && *only == reason ? 1 : 0;
        check(session.item_gaps(reason) == expected,
              std::string(what) + ": item_gaps(" + std::to_string(static_cast<int>(reason)) + ") " +
                  std::to_string(session.item_gaps(reason)) + ", expected " +
                  std::to_string(expected));
    }
}

// E10: Live, T("d-1") on 1 e4000, Closed{1,1006} e5000, each step checked.
void lost(Session &session, Clock clock = at) {
    live(session, false, clock);
    expect(text(session, 1, T("d-1"), clock(4000)), {Deliver{1, T("d-1")}}, "setup T on 1");
    expect(session.advance(Closed{1, 1006, std::nullopt, std::nullopt}, clock(5000)), {},
           "setup Closed{1,1006}");
}

// E21: Live, R("reconnect-token-1") on 1 e100.
void handing_off(Session &session) {
    live(session);
    expect(text(session, 1, R("reconnect-token-1"), at(100)),
           {Open{2, std::string("reconnect-token-1")}}, "setup R on 1");
}

// --- rows ---
void e1() {
    Session session;
    const auto report = session.report({false});
    check(report.installation == ConnectorInstallation::missing, "E1 installation missing");
    check(health(report) == ConnectorHealth::setup_required, "E1 health setup_required");
    check(report.connection == ConnectorConnection::unknown, "E1 connection unknown");
    check(report.gap == ConnectorGap::unknown, "E1 gap unknown");
    expect_no_declarations(report, "E1");
}

void e2() {
    Session session;
    const auto report = session.report({true});
    check(report.installation == ConnectorInstallation::unknown, "E2 installation unknown");
    check(report.account_consent == ConnectorConsent::unknown, "E2 consent unknown");
    check(report.connection == ConnectorConnection::unknown, "E2 connection unknown");
    check(report.gap == ConnectorGap::unknown, "E2 gap unknown");
    check(health(report) == ConnectorHealth::unknown, "E2 health unknown");
    expect_no_declarations(report, "E2");
}

void e3() {
    Session session;
    expect(session.advance(Start{"", false}, at(0)), {}, "E3 Start empty room");
    expect_deadline(session, std::nullopt, "E3");
    expect(session.advance(Tick{}, at(100000)), {}, "E3 Tick");
    const auto report = session.report({true});
    check(report.installation == ConnectorInstallation::missing, "E3 installation missing");
    check(report.connection == ConnectorConnection::unknown, "E3 connection unknown");
}

void e4() {
    Session session;
    expect(session.advance(Start{room, false}, at(0)), opens(1), "E4 Start");
    expect_connection(session, ConnectorConnection::connecting, "E4");
    expect_deadline(session, std::nullopt, "E4");
}

void e5() {
    Session session;
    expect(session.advance(Start{room, false}, at(0)), opens(1), "E5 Start");
    expect(session.advance(Opened{1}, at(10)), {}, "E5 Opened{1}");
    const auto asked = text(session, 1, W, at(20));
    expect(asked, subscribes(1, "1"), "E5 W on 1");
    expect_connection(session, ConnectorConnection::connecting, "E5");
    expect_gaps(session, {}, "E5");
    check(!asked.empty() && std::holds_alternative<Subscribe>(asked.front()) &&
              subscribe_frame(std::get<Subscribe>(asked.front()), bytes("synthetic-jwt")) ==
                  subscription,
          "E5 the frame sent");
}

void expect_word(const Session &, std::string_view expected, std::string_view what);

void e6() {
    Session session;
    welcomed(session);
    expect(text(session, 1, A("1", room), at(30)), {}, "E6 A on 1");
    const auto report = session.report({true});
    check(report.connection == ConnectorConnection::connected, "E6 connected");
    check(report.installation == ConnectorInstallation::validated, "E6 installation validated");
    check(report.gap == ConnectorGap::none, "E6 gap none");
    expect_gaps(session, {}, "E6");
    expect_word(session, "no word", "E6");
    // The check compares the whole configured ID, whatever its form or length.
    for (const std::string &id : {std::string("a"), std::string(256, 'a')}) {
        const auto what = "E6 ID of " + std::to_string(id.size());
        Session other;
        expect(other.advance(Start{id, false}, at(0)), opens(1), what);
        expect(other.advance(Opened{1}, at(10)), {}, what);
        expect(text(other, 1, W, at(20)), {Subscribe{1, "1", id}}, what);
        expect(text(other, 1, A("1", id), at(30)), {}, what);
        expect_state(other, ConnectorConnection::connected, ConnectorGap::none, what);
        check(other.report({true}).installation == ConnectorInstallation::validated, what);
        expect_gaps(other, {}, what);
        expect_word(other, "no word", what);
    }
}

void e7() {
    {
        Session session;
        welcomed(session);
        expect(text(session, 1, A("x", room), at(30)), {}, "E7 wrong nonce");
        expect_connection(session, ConnectorConnection::connecting, "E7 wrong nonce");
    }
    {
        Session session;
        welcomed(session);
        const std::string nonce_less =
            R"({"id":"a-1","ts":"2026-03-19T12:00:01Z","type":"response","data":{"message":"successfully subscribed to topic","topic":"channel.tips","room":"synthetic-room"}})";
        expect(text(session, 1, nonce_less, at(30)), {}, "E7 nonce-less success");
        expect_connection(session, ConnectorConnection::connecting, "E7 nonce-less success");
    }
}

void e8() {
    Session session;
    live(session);
    expect(text(session, 1, T("d-1"), at(40)), {Deliver{1, T("d-1")}}, "E8 T on 1");
    expect_connection(session, ConnectorConnection::connected, "E8");
}

void e9() {
    Session session;
    welcomed(session);
    expect(text(session, 1, T("d-1"), at(25)), {}, "E9 T before A");
    expect_gaps(session, {}, "E9");
    expect_item_gaps(session, std::nullopt, "E9");
}

void e10() {
    Session session;
    lost(session);
    expect_gaps(session, {{GapReason::closed, 1006, U + 4000, true, std::nullopt}}, "E10");
    expect_state(session, ConnectorConnection::disconnected, ConnectorGap::unrecoverable, "E10");
    expect_retry(session, 6000, 2, "E10");
}

void e11() {
    Session session;
    lost(session);
    expect_retry(session, 6000, 2, "E11");
    expect(session.advance(Opened{2}, at(6010)), {}, "E11 Opened{2}");
    expect(text(session, 2, W, at(6020)), subscribes(2, "2"), "E11 W on 2");
    expect(text(session, 2, A("2", room), at(6030)), {}, "E11 A on 2");
    const GapRecord first{GapReason::closed, 1006, U + 4000, false, U + 6030};
    expect_gaps(session, {first}, "E11 after A");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::unrecoverable,
                 "E11 after A");
    expect(session.advance(Closed{2, std::nullopt, std::nullopt, std::nullopt}, at(7000)), {},
           "E11 Closed{2}");
    expect_gaps(session, {first, gap(GapReason::closed, U + 6030)}, "E11 second loss");
    expect_retry(session, 8000, 3, "E11 second loss");
}

void e12() {
    Session session;
    lost(session);
    std::int64_t t = 6000;
    std::uint64_t connection = 2;
    for (const std::int64_t delay : {2000, 4000, 8000, 16000, 32000, 60000, 60000}) {
        const auto what = "E12 connection " + std::to_string(connection);
        expect_retry(session, t, connection, what);
        expect(session.advance(Opened{connection}, at(t + 10)), {}, what + " Opened");
        expect(session.advance(Closed{connection, std::nullopt, std::nullopt, std::nullopt},
                               at(t + 20)),
               {}, what + " Closed");
        t = t + 20 + delay;
        ++connection;
        expect_deadline(session, t, what + " delay " + std::to_string(delay));
    }
    expect_gaps(session, {{GapReason::closed, 1006, U + 4000, true, std::nullopt}}, "E12");
}

void e13() {
    Session session;
    expect(session.advance(Start{room, false}, at(0)), opens(1), "E13 Start");
    expect(session.advance(Failed{1, std::nullopt, 502, std::nullopt}, at(5)), {}, "E13 Failed");
    expect_gaps(session, {}, "E13");
    expect_state(session, ConnectorConnection::disconnected, ConnectorGap::unknown, "E13");
    expect_retry(session, 1005, 2, "E13");
}

void e14() {
    Session session;
    expect(session.advance(Start{room, false}, at(0)), opens(1), "E14 Start");
    expect(session.advance(Failed{1, std::nullopt, 429, std::string("30")}, at(5)), {},
           "E14 Failed");
    expect_gaps(session, {}, "E14");
    expect_retry(session, 30005, 2, "E14");
}

void e15() {
    Session session;
    expect(session.advance(Start{room, false}, at(0)), opens(1), "E15 Start");
    expect(session.advance(Opened{1}, at(10)), {}, "E15 Opened{1}");
    expect(session.advance(Tick{}, at(10009)), {}, "E15 Tick e10009");
    expect(session.advance(Tick{}, at(10010)), closes(1), "E15 Tick e10010");
    expect_gaps(session, {}, "E15");
    expect_retry(session, 11010, 2, "E15");
}

void e16() {
    Session session;
    welcomed(session);
    expect(session.advance(Tick{}, at(10019)), {}, "E16 Tick e10019");
    expect(session.advance(Tick{}, at(10020)), closes(1), "E16 Tick e10020");
    expect_gaps(session, {}, "E16");
    expect_retry(session, 11020, 2, "E16");
}

void e17() {
    Session session;
    welcomed(session);
    expect(text(session, 1, E(std::nullopt, "rate_limit_exceeded"), at(40)), closes(1),
           "E17 rate limit");
    expect_gaps(session, {}, "E17");
    expect_retry(session, 1040, 2, "E17");
}

void e18() {
    Session session;
    welcomed(session);
    expect(text(session, 1, E("1", "err_deadline_exceeded"), at(40)), closes(1),
           "E18 deadline exceeded");
    expect_gaps(session, {}, "E18");
    expect_retry(session, 1040, 2, "E18");
}

// The idle state after a terminal refusal: no deadline, Tick does nothing, disconnected.
void expect_idle(Session &session, std::string_view what) {
    expect_deadline(session, std::nullopt, what);
    expect(session.advance(Tick{}, at(100000)), {}, std::string(what) + " Tick e100000");
    const auto report = session.report({true});
    check(report.connection == ConnectorConnection::disconnected,
          std::string(what) + ": disconnected");
    check(report.account_consent == ConnectorConsent::unknown,
          std::string(what) + ": consent unknown");
    expect_gaps(session, {}, what);
}

// "exact retry at t": as expect_retry, and Tick t-1 gives nothing.
void expect_exact_retry(Session &session, std::int64_t t, std::uint64_t connection,
                        std::string_view what) {
    expect_deadline(session, t, what);
    expect(session.advance(Tick{}, at(t - 1)), {}, std::string(what) + ": Tick before the retry");
    expect_retry(session, t, connection, what);
}

// The state after a retryable error on connection 1 at e40.
void expect_first_retry(Session &session, std::string_view what) {
    expect_state(session, ConnectorConnection::disconnected, ConnectorGap::unknown, what);
    check(session.report({true}).account_consent == ConnectorConsent::unknown,
          std::string(what) + ": consent unknown");
    expect_gaps(session, {}, what);
    expect_exact_retry(session, 1040, 2, what);
}

// The spelling of refusal(), or "no word".
void expect_word(const Session &session, std::string_view expected, std::string_view what) {
    const auto refusal = session.refusal();
    const auto word = refusal ? refusal_words.at(static_cast<std::size_t>(*refusal)) : "no word";
    check(word == expected, std::string(what) + ": refusal is " + std::string(word));
}

void e19() {
    Session session;
    welcomed(session);
    expect(text(session, 1, E("1", "err_unauthorized"), at(40)), closes(1), "E19 unauthorized");
    expect_idle(session, "E19");
    check(session.report({true}).installation == ConnectorInstallation::unknown,
          "E19 installation unknown");
    expect(session.advance(Start{room, false}, at(100001)), opens(2), "E19 Start again");
}

void e20() {
    Session session;
    lost(session);
    expect_retry(session, 6000, 2, "E20");
    expect(session.advance(Opened{2}, at(6010)), {}, "E20 Opened{2}");
    expect(text(session, 2, W, at(6020)), subscribes(2, "2"), "E20 W on 2");
    expect(text(session, 2, A("2", "other-room"), at(6030)), closes(2), "E20 other room");
    expect_deadline(session, std::nullopt, "E20");
    expect(session.advance(Tick{}, at(100000)), {}, "E20 Tick e100000");
    expect_gaps(session, {{GapReason::closed, 1006, U + 4000, true, std::nullopt}}, "E20");
    expect_state(session, ConnectorConnection::disconnected, ConnectorGap::unrecoverable, "E20");
    expect_item_gaps(session, astro::Gap::reconnect_interruption, "E20");
    expect_word(session, "channel_mismatch", "E20");
}

void e21() {
    Session session;
    handing_off(session);
    expect_connection(session, ConnectorConnection::connected, "E21");
    expect_gaps(session, {}, "E21");
}

void e22() {
    Session session;
    handing_off(session);
    expect(session.advance(Opened{2}, at(110)), {}, "E22 Opened{2}");
    expect_connection(session, ConnectorConnection::connected, "E22 after Opened{2}");
    expect(text(session, 1, T("d-2"), at(120)), {Deliver{1, T("d-2")}}, "E22 T on 1");
    expect_connection(session, ConnectorConnection::connected, "E22 after T");
    expect(text(session, 2, W, at(130)), closes(1), "E22 W on 2");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::none, "E22");
    expect_gaps(session, {}, "E22");
}

void e23() {
    Session session;
    handing_off(session);
    expect(session.advance(Opened{2}, at(110)), {}, "E23 Opened{2}");
    expect(text(session, 1, T("d-2"), at(120)), {Deliver{1, T("d-2")}}, "E23 T on 1");
    expect(text(session, 2, W, at(130)), closes(1), "E23 W on 2");
    expect(text(session, 1, T("d-3"), at(140)), {}, "E23 T on retired 1");
    expect_item_gaps(session, astro::Gap::retired_delivery, "E23");
    expect_connection(session, ConnectorConnection::connected, "E23");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::unrecoverable, "E23");
}

void e24() {
    {
        Session session;
        handing_off(session);
        expect(session.advance(Opened{2}, at(110)), {}, "E24 Opened{2}");
        expect(session.advance(Closed{2, std::nullopt, std::nullopt, std::nullopt}, at(120)),
               closes(1), "E24 Closed{2}");
        expect_gaps(session, {gap(GapReason::reconnect_rejected, U + 100)}, "E24");
        expect_retry(session, 1120, 3, "E24");
    }
    {
        Session session;
        handing_off(session);
        expect(session.advance(Opened{2}, at(110)), {}, "E24b Opened{2}");
        expect(session.advance(Tick{}, at(10109)), {}, "E24b Tick e10109");
        expect(session.advance(Tick{}, at(10110)), {Close{1}, Close{2}}, "E24b Tick e10110");
        expect_gaps(session, {gap(GapReason::reconnect_rejected, U + 100)}, "E24b");
        expect_retry(session, 11110, 3, "E24b");
    }
}

void e25() {
    Session session;
    handing_off(session);
    expect(session.advance(Opened{2}, at(110)), {}, "E25 Opened{2}");
    expect(session.advance(Closed{1, 1001, std::nullopt, std::nullopt}, at(150)), closes(2),
           "E25 Closed{1}");
    expect_gaps(session, {gap(GapReason::handoff_lost, U + 100)}, "E25");
    expect_connection(session, ConnectorConnection::disconnected, "E25");
    expect_retry(session, 1150, 3, "E25");
}

// The fake intake owner for E26; ingest of an unreadable frame calls neither method.
class NoOwner final : public astro::HoldOwner {
  public:
    astro::Status submit(astro::Attempt) override {
        check(false, "E26 submit called");
        return astro::Status::ignored;
    }
    astro::Status retain_overflow(astro::NumericOverflow) override {
        check(false, "E26 retain_overflow called");
        return astro::Status::ignored;
    }
};

void e26() {
    Session session;
    live(session);
    const std::string frame = "{";
    expect(text(session, 1, frame, at(40)), {Deliver{1, frame}}, "E26 text { on 1");
    NoOwner owner;
    const astro::AcknowledgedRoute route{room, 1, "installation-1", "stream-1"};
    const core::ReceiptArrival arrival{U + 40, "connection-1", "configuration-1", "modifiers-1"};
    check(astro::ingest(frame, 1, route, arrival, core::EvidencePolicy::accept_provider_report,
                        owner, session.journal()) == astro::Status::coverage_gap,
          "E26 ingest coverage_gap");
    expect_item_gaps(session, astro::Gap::unclassifiable_text, "E26");
    expect_connection(session, ConnectorConnection::connected, "E26");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::unrecoverable, "E26");
}

void e27() {
    Session session;
    live(session);
    expect(session.advance(Binary{1}, at(40)), {}, "E27 Binary{1}");
    expect_connection(session, ConnectorConnection::connected, "E27");
}

void e28() {
    Session session;
    live(session);
    expect(session.advance(Stop{}, at(70)), closes(1), "E28 Stop");
    expect_deadline(session, std::nullopt, "E28");
    expect_state(session, ConnectorConnection::disconnected, ConnectorGap::none, "E28");
    expect_gaps(session, {}, "E28");
    expect(session.advance(Tick{}, at(100000)), {}, "E28 Tick e100000");
    expect(session.advance(Start{room, false}, at(100001)), opens(2), "E28 Start again");
}

void e29() {
    Session session;
    welcomed(session, true);
    expect(text(session, 1, A("1", room), at(30)), {}, "E29 A on 1");
    expect_gaps(session, {{GapReason::restart, std::nullopt, std::nullopt, false, U + 30}}, "E29");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::unrecoverable, "E29");
}

void e30() {
    Session session;
    lost(session, blind);
    expect_gaps(session, {{GapReason::closed, 1006, std::nullopt, true, std::nullopt}},
                "E30 after loss");
    expect_retry(session, 6000, 2, "E30", blind);
    expect(session.advance(Opened{2}, blind(6010)), {}, "E30 Opened{2}");
    expect(text(session, 2, W, blind(6020)), subscribes(2, "2"), "E30 W on 2");
    expect(text(session, 2, A("2", room), blind(6030)), {}, "E30 A on 2");
    expect_gaps(session, {{GapReason::closed, 1006, std::nullopt, false, std::nullopt}}, "E30");
}

void e31() {
    Session session;
    live(session);
    Gaps expected;
    std::int64_t ack = 30; // elapsed of the last A
    std::uint64_t connection = 1;
    for (int loss = 0; loss < 257; ++loss) {
        const std::int64_t t = ack + 1000; // the loss
        const auto what = "E31 loss " + std::to_string(loss + 1);
        expect(session.advance(Closed{connection, std::nullopt, std::nullopt, std::nullopt}, at(t)),
               {}, what + " Closed");
        ++connection;
        expect_retry(session, t + 1000, connection, what); // backoff reset by each A
        expect(session.advance(Opened{connection}, at(t + 1010)), {}, what + " Opened");
        expect(text(session, connection, W, at(t + 1020)),
               subscribes(connection, std::to_string(connection)), what + " W");
        expect(text(session, connection, A(std::to_string(connection), room), at(t + 1030)), {},
               what + " A");
        expected.push_back({GapReason::closed, std::nullopt, U + ack, false, U + t + 1030});
        ack = t + 1030;
    }
    expected.erase(expected.begin());
    expect_gaps(session, expected, "E31");
    check(session.dropped_gaps() == 1, "E31 dropped_gaps 1");
}

void e33() {
    const auto jwt = bytes("synthetic-jwt");
    check(subscribe_frame(Subscribe{1, "1", room}, jwt) == subscription, "E33 subscribe frame");
    check(subscribe_frame(Subscribe{1, "1", R"(a"b\c)"}, jwt) == subscription, "E33 other room");
    check(
        subscribe_frame(Subscribe{1, "1", room}, bytes(R"(a"b\c)")) ==
            R"({"type":"subscribe","nonce":"1","data":{"topic":"channel.tips","token":"a\"b\\c","token_type":"jwt"}})",
        "E33 escaped token");
}

void e34() {
    Session session;
    live(session);
    const std::string unknown = R"({"type":"synthetic-kind"})";
    expect(text(session, 1, unknown, at(40)), {Deliver{1, unknown}}, "E34 unknown type");
    const std::vector<std::pair<std::string, std::string>> control{
        {"W", W},
        {"A", A("1", room)},
        {"E unauthorized", E("1", "err_unauthorized")},
        {"E rate limit", E(std::nullopt, "rate_limit_exceeded")},
        {"R empty token", R("")},
        {"R no token", R"({"type":"reconnect","data":{}})"}};
    std::int64_t t = 50;
    for (const auto &[name, frame] : control)
        expect(text(session, 1, frame, at(t++)), {}, "E34 " + name);
    expect_connection(session, ConnectorConnection::connected, "E34");
    expect_gaps(session, {}, "E34");
}

void e35() {
    int number = 0;
    for (const std::string value :
         {R"("err_internal_error")", R"("err_bad_request")", R"("invalid_message_type")",
          R"("err_synthetic_future")", R"("")", "5"}) {
        Session session;
        welcomed(session);
        const auto what = "E35 case " + std::to_string(++number);
        expect(text(session, 1, error_frame("1", value), at(40)), closes(1), what);
        if (value == R"("err_internal_error")")
            expect_first_retry(session, what);
        else
            expect_idle(session, what);
    }
}

void e36() {
    check(connect_url(Open{1, std::nullopt}) == "wss://astro.streamelements.com/", "E36 no token");
    check(connect_url(Open{2, std::string("rt-1")}) ==
              "wss://astro.streamelements.com/?reconnect_token=rt-1",
          "E36 rt-1");
    check(connect_url(Open{3, std::string("a.b_c-d~e")}) ==
              "wss://astro.streamelements.com/?reconnect_token=a.b_c-d~e",
          "E36 unreserved");
    check(connect_url(Open{4, std::string("a&b=c+d e/f%")}) ==
              "wss://astro.streamelements.com/?reconnect_token=a%26b%3Dc%2Bd%20e%2Ff%25",
          "E36 percent-encoded");
}

void e37() {
    const std::vector<std::pair<std::string, std::int64_t>> forms{
        {"2", 2005},     {"0", 1005},     {"", 1005},
        {"-1", 1005},    {"2.5", 1005},   {"abc", 1005},
        {" 2", 1005},    {"+2", 1005},    {"Wed, 21 Oct 2015 07:28:00 GMT", 1005},
        {"300", 300005}, {"301", 300005}, {"99999999999999999999", 300005}};
    for (const auto &[value, retry] : forms) {
        Session session;
        const auto what = "E37 Retry-After '" + value + "'";
        expect(session.advance(Start{room, false}, at(0)), opens(1), what + " Start");
        expect(session.advance(Failed{1, std::nullopt, 429, value}, at(5)), {}, what);
        expect_retry(session, retry, 2, what);
    }
    Session session;
    live(session);
    expect(session.advance(Closed{1, 1001, std::nullopt, std::string("5")}, at(5000)), {},
           "E37 Closed after Live");
    expect_retry(session, 10000, 2, "E37 Closed after Live");
}

void e38() {
    {
        Session session;
        live(session);
        expect(session.advance(PingFrame{1, "p-1"}, at(40)), {Pong{1, "p-1"}}, "E38 ping p-1");
        expect(session.advance(PingFrame{1, ""}, at(41)), {Pong{1, ""}}, "E38 empty ping");
        expect(session.advance(PingFrame{9, "x"}, at(42)), {}, "E38 other connection");
    }
    {
        Session session;
        expect(session.advance(Start{room, false}, at(0)), opens(1), "E38 Start");
        expect(session.advance(Opened{1}, at(10)), {}, "E38 Opened{1}");
        expect(session.advance(PingFrame{1, "p-0"}, at(15)), {Pong{1, "p-0"}},
               "E38 ping before welcome");
    }
    {
        Session session;
        handing_off(session);
        expect(session.advance(Opened{2}, at(110)), {}, "E38 Opened{2}");
        expect(session.advance(PingFrame{2, "p-2"}, at(115)), {Pong{2, "p-2"}},
               "E38 ping on handoff");
    }
}

void e39() {
    Session session;
    live(session);
    expect_deadline(session, 30010, "E39 first ping");
    expect(session.advance(Tick{}, at(30009)), {}, "E39 Tick e30009");
    expect(session.advance(Tick{}, at(30010)), {Ping{1}}, "E39 Tick e30010");
    expect_deadline(session, 40010, "E39 pong deadline");
    expect(session.advance(PongFrame{1}, at(30500)), {}, "E39 PongFrame");
    expect_deadline(session, 60010, "E39 next ping");
    expect(session.advance(Tick{}, at(60010)), {Ping{1}}, "E39 Tick e60010");
    expect(session.advance(Tick{}, at(70009)), {}, "E39 Tick e70009");
    expect(session.advance(Tick{}, at(70010)), closes(1), "E39 Tick e70010");
    expect_gaps(session, {gap(GapReason::deadline, U + 30)}, "E39");
    expect_retry(session, 71010, 2, "E39");
}

// Every string an effect carries, except Open.reconnect_token.
std::vector<std::string> effect_strings(const Effects &effects) {
    std::vector<std::string> out;
    for (const auto &effect : effects) {
        if (const auto *subscribe = std::get_if<Subscribe>(&effect)) {
            out.push_back(subscribe->nonce);
            out.push_back(subscribe->room);
        } else if (const auto *deliver = std::get_if<Deliver>(&effect)) {
            out.push_back(deliver->frame);
        } else if (const auto *pong = std::get_if<Pong>(&effect)) {
            out.push_back(pong->payload);
        }
    }
    return out;
}

void e40() {
    // Low-entropy synthetic secrets, built at runtime.
    const std::string jwt = "jwt." + std::string(16, 'j');
    const std::string token = "rt." + std::string(16, 'r');
    const std::string url = std::string(endpoint) + "?reconnect_token=" + token;

    Session session;
    Effects all;
    const auto run = [&](const Input &input, const Now &now) {
        auto effects = session.advance(input, now);
        all.insert(all.end(), effects.begin(), effects.end());
        return effects;
    };
    run(Start{room, false}, at(0));
    run(Opened{1}, at(10));
    const auto subscribe = run(Text{1, W}, at(20));
    check(subscribe == subscribes(1, "1"), "E40 Subscribe");
    if (subscribe.size() == 1 && std::holds_alternative<Subscribe>(subscribe.front())) {
        const auto frame = subscribe_frame(std::get<Subscribe>(subscribe.front()), bytes(jwt));
        const auto first = frame.find(jwt);
        check(first != std::string::npos && frame.find(jwt, first + 1) == std::string::npos,
              "E40 frame holds the JWT once");
    }
    run(Text{1, A("1", room)}, at(30));
    const std::string reconnect = R(token);
    const auto handoff = run(Text{1, reconnect}, at(100));
    check(handoff == Effects{Open{2, token}}, "E40 handoff Open holds the token");
    check(connect_url(Open{2, token}) == url, "E40 connect_url holds the token");
    run(Opened{2}, at(110));
    run(Text{2, W}, at(130));
    run(Closed{2, std::nullopt, std::nullopt, std::nullopt}, at(200));
    expect_connection(session, ConnectorConnection::disconnected, "E40 after Closed{2}");
    const auto retry = run(Tick{}, at(1200));
    check(retry == opens(3), "E40 retry Open has no token");

    std::size_t opens_with_token = 0;
    for (const auto &effect : all)
        if (const auto *open = std::get_if<Open>(&effect); open && open->reconnect_token)
            ++opens_with_token;
    check(opens_with_token == 1, "E40 exactly one Open holds a token");
    for (const auto &value : effect_strings(all))
        for (const auto &secret : {jwt, token, url})
            check(value.find(secret) == std::string::npos, "E40 an effect holds a secret");
    const auto report = session.report({true});
    expect_no_declarations(report, "E40");
    check(report.connection == ConnectorConnection::connecting, "E40 connecting after the retry");
    expect_gaps(session, {gap(GapReason::closed, U + 130)}, "E40 gap holds only times");
}

// The fake intake owner for E41-E44; ingest of an item gap calls neither method.
class NoIntake final : public astro::HoldOwner {
  public:
    explicit NoIntake(std::string row) : row_(std::move(row)) {}
    astro::Status submit(astro::Attempt) override {
        check(false, row_ + " submit called");
        return astro::Status::ignored;
    }
    astro::Status retain_overflow(astro::NumericOverflow) override {
        check(false, row_ + " retain_overflow called");
        return astro::Status::ignored;
    }

  private:
    std::string row_;
};

// T("d-1") with `from` replaced by `to`; `from` must occur once.
std::string tip_with(std::string_view from, std::string_view to, std::string_view what) {
    std::string frame = T("d-1");
    const auto at_from = frame.find(from);
    if (!check(at_from != std::string::npos && frame.find(from, at_from + 1) == std::string::npos,
               std::string(what) + ": base frame holds the replaced text once"))
        return frame;
    return frame.replace(at_from, from.size(), to);
}

// E41-E44: Live, the tip on 1 e40, then ingest(tip, 1, route, …, journal()). The #369
// contract (l.107-110) records each as a coverage gap; 374.4: any item gap makes the report
// gap unrecoverable.
void ingest_gap(const std::string &frame, astro::Gap reason, std::string_view what) {
    Session session;
    live(session);
    expect(text(session, 1, frame, at(40)), {Deliver{1, frame}}, std::string(what) + " tip on 1");
    NoIntake owner{std::string(what)};
    const astro::AcknowledgedRoute route{room, 1, "installation-1", "stream-1"};
    const core::ReceiptArrival arrival{U + 40, "connection-1", "configuration-1", "modifiers-1"};
    check(astro::ingest(frame, 1, route, arrival, core::EvidencePolicy::accept_provider_report,
                        owner, session.journal()) == astro::Status::coverage_gap,
          std::string(what) + " ingest coverage_gap");
    expect_item_gaps(session, reason, what);
    expect_gaps(session, {}, what);
    expect_state(session, ConnectorConnection::connected, ConnectorGap::unrecoverable, what);
}

void e41() {
    ingest_gap(tip_with(R"("_id":"tip-1")", R"("_id":"")", "E41"), astro::Gap::missing_tip_identity,
               "E41");
}

void e42() {
    ingest_gap(tip_with(R"("transactionId":"transaction-1",)", "", "E42"),
               astro::Gap::missing_transaction, "E42");
}

void e43() {
    ingest_gap(tip_with(R"("amount":4.2)", R"("amount":"4.2")", "E43"), astro::Gap::invalid_amount,
               "E43");
}

void e44() {
    ingest_gap(tip_with(R"("currency":"USD")", R"("currency":"usd")", "E44"),
               astro::Gap::invalid_currency, "E44");
}

// The session counts reconnect_interruption only next to a GapRecord; this row records it
// through journal() alone, so the count by itself decides the report gap (374.4).
void e45() {
    Session session;
    live(session);
    session.journal().record(astro::Gap::reconnect_interruption);
    expect_item_gaps(session, astro::Gap::reconnect_interruption, "E45");
    expect_gaps(session, {}, "E45");
    check(session.dropped_gaps() == 0, "E45 dropped_gaps 0");
    expect_state(session, ConnectorConnection::connected, ConnectorGap::unrecoverable, "E45");
}

void e46() {
    Session session;
    expect(session.advance(Start{room, false}, at(0)), opens(1), "E46 Start");
    std::int64_t t = 0;
    std::uint64_t n = 1;
    for (const std::int64_t retry : {1040, 3080, 7120, 15160, 31200, 63240, 123280, 183320}) {
        const auto nonce = std::to_string(n);
        const auto what = "E46 connection " + nonce;
        expect(session.advance(Opened{n}, at(t + 10)), {}, what);
        expect(text(session, n, W, at(t + 20)), subscribes(n, nonce), what);
        expect(text(session, n, E(nonce, "err_internal_error"), at(t + 40)), closes(n), what);
        expect_gaps(session, {}, what);
        expect_exact_retry(session, retry, ++n, what);
        if (failures > 0)
            return; // without its retry there is no next connection to drive
        t = retry;
    }
    expect(session.advance(Opened{9}, at(183330)), {}, "E46 Opened{9}");
    expect(text(session, 9, W, at(183340)), subscribes(9, "9"), "E46 W on 9");
    expect(text(session, 9, A("9", room), at(183350)), {}, "E46 A on 9");
    expect_connection(session, ConnectorConnection::connected, "E46 A on 9");
    expect(session.advance(Closed{9, std::nullopt, std::nullopt, std::nullopt}, at(183360)), {},
           "E46 Closed{9}");
    expect_connection(session, ConnectorConnection::disconnected, "E46 Closed{9}");
    expect_gaps(session, {gap(GapReason::closed, U + 183350)}, "E46 Closed{9}");
    expect_exact_retry(session, 184360, 10, "E46 Closed{9}");
}

// The refusal table of EXAMPLES.md, by hand; error is the raw JSON value.
const struct {
    std::optional<std::string_view> nonce;
    std::string error;
    std::string_view word;
    bool retries;
} refusals[] = {
    {"1", R"("err_unauthorized")", "unauthorized", false},
    {"1", R"("err_bad_request")", "bad_request", false},
    {"1", R"("invalid_message_type")", "message_type", false},
    {"1", R"("err_internal_error")", "internal", true},
    {"1", R"("err_deadline_exceeded")", "deadline", true},
    {"1", R"("rate_limit_exceeded")", "rate_limit", true},
    {std::nullopt, R"("rate_limit_exceeded")", "rate_limit", true},
    {"1", R"("err_synthetic_future")", "other", false},
    {"1", R"("")", "other", false},
    {"1", "5", "other", false},
};

void e47() {
    int number = 0;
    for (const auto &[nonce, error, word, retries] : refusals) {
        Session session;
        welcomed(session);
        const auto what = "E47 case " + std::to_string(++number);
        expect(text(session, 1, error_frame(nonce, error), at(40)), closes(1), what);
        expect_word(session, word, what);
        retries ? expect_first_retry(session, what) : expect_idle(session, what);
    }
}

void e48() {
    std::vector<std::string> ignored{
        R"({"type":"response","nonce":"1","data":{"topic":"channel.tips"}})",
        R"({"type":"response","nonce":"1","data":{"topic":"channel.tips","room":""}})",
        R"({"type":"response","nonce":"1","data":{"topic":"channel.tips","room":5}})"};
    for (const auto &row : refusals) {
        if (row.word == "rate_limit")
            continue;
        ignored.push_back(error_frame(std::nullopt, row.error));
        ignored.push_back(error_frame("x", row.error));
    }
    int number = 0;
    for (const auto &frame : ignored) {
        Session session;
        welcomed(session);
        const auto what = "E48 case " + std::to_string(++number);
        expect(text(session, 1, frame, at(40)), {}, what);
        expect_connection(session, ConnectorConnection::connecting, what);
        expect_word(session, "no word", what);
        expect_deadline(session, 10020, what);
        expect(session.advance(Tick{}, at(10019)), {}, what + " Tick e10019");
        expect(session.advance(Tick{}, at(10020)), closes(1), what + " Tick e10020");
        expect_word(session, "no word", what + " after the timeout");
        expect_exact_retry(session, 11020, 2, what);
    }
    const auto expect_ignored = [](Session &session, std::uint64_t connection, std::int64_t elapsed,
                                   std::string_view what) {
        expect(text(session, connection, E("1", "err_internal_error"), at(elapsed)), {}, what);
        expect_connection(session, ConnectorConnection::connected, what);
        expect_word(session, "no word", what);
    };
    Session acknowledged;
    live(acknowledged);
    expect_ignored(acknowledged, 1, 40, "E48 on live 1");
    Session handoff;
    handing_off(handoff);
    expect(handoff.advance(Opened{2}, at(110)), {}, "E48 Opened{2}");
    expect_ignored(handoff, 2, 120, "E48 on handoff 2");
    expect(text(handoff, 2, W, at(130)), closes(1), "E48 W on 2");
    expect_ignored(handoff, 1, 140, "E48 on retired 1");
    Session rebound; // E20
    lost(rebound);
    expect_retry(rebound, 6000, 2, "E48 rebound");
    expect(rebound.advance(Opened{2}, at(6010)), {}, "E48 rebound Opened{2}");
    expect(text(rebound, 2, W, at(6020)), subscribes(2, "2"), "E48 rebound W on 2");
    expect(text(rebound, 2, A("2", "other-room"), at(6030)), closes(2), "E48 rebound A on 2");
    expect_word(rebound, "channel_mismatch", "E48 rebound");
    expect_deadline(rebound, std::nullopt, "E48 rebound");
    expect_gaps(rebound, {{GapReason::closed, 1006, U + 4000, true, std::nullopt}}, "E48 rebound");
}

void e49() {
    // One input, its whole effects and the word after it.
    const auto step = [](Session &session, const Input &input, std::int64_t elapsed,
                         const Effects &effects, std::string_view word) {
        const auto what = "E49 e" + std::to_string(elapsed);
        expect(session.advance(input, at(elapsed)), effects, what);
        expect_word(session, word, what);
    };
    Session idle;
    welcomed(idle);
    step(idle, Text{1, E("1", "err_unauthorized")}, 40, closes(1), "unauthorized");
    step(idle, Text{1, E("1", "err_internal_error")}, 41, {}, "unauthorized");
    step(idle, Tick{}, 100000, {}, "unauthorized");
    step(idle, Start{room, false}, 100001, opens(2), "no word");
    Session stopped;
    welcomed(stopped);
    step(stopped, Text{1, E("1", "err_unauthorized")}, 40, closes(1), "unauthorized");
    step(stopped, Stop{}, 41, {}, "no word");
    expect_deadline(stopped, std::nullopt, "E49 after Stop");
    Session backoff;
    welcomed(backoff);
    step(backoff, Text{1, E("1", "err_deadline_exceeded")}, 40, closes(1), "deadline");
    step(backoff, Start{room, false}, 41, {}, "deadline");
    step(backoff, Tick{}, 1039, {}, "deadline");
    expect_deadline(backoff, 1040, "E49 backoff");
    step(backoff, Tick{}, 1040, opens(2), "no word");
    step(backoff, Opened{2}, 1050, {}, "no word");
    step(backoff, Text{2, W}, 1060, subscribes(2, "2"), "no word");
    step(backoff, Text{2, A("2", room)}, 1070, {}, "no word");
    expect_connection(backoff, ConnectorConnection::connected, "E49 backoff");
}

// StreamElements names another channel than the configured one on the first answer.
void e50() {
    for (const std::string other : {"other-room", "Synthetic-room"})
        for (const bool resumed : {false, true}) {
            Session session;
            welcomed(session, resumed);
            const auto what = "E50 " + other + (resumed ? " resumed" : "");
            expect(text(session, 1, T("d-1"), at(25)), {}, what + " tip before");
            expect(text(session, 1, A("1", other), at(30)), closes(1), what);
            expect(text(session, 1, T("d-1"), at(40)), {}, what + " tip after");
            expect_idle(session, what);
            expect_word(session, "channel_mismatch", what);
            expect_state(session, ConnectorConnection::disconnected, ConnectorGap::unknown, what);
            check(session.report({true}).installation == ConnectorInstallation::unknown,
                  what + ": installation unknown");
            expect_item_gaps(session, std::nullopt, what);
        }
}

void e51() {
    const auto step = [](Session &session, const Input &input, std::int64_t elapsed,
                         const Effects &effects, std::string_view word) {
        const auto what = "E51 e" + std::to_string(elapsed);
        expect(session.advance(input, at(elapsed)), effects, what);
        expect_word(session, word, what);
    };
    const std::string other = A("1", "other-room"), right = A("1", room), next = A("2", room);
    Session again, stopped;
    for (auto *session : {&again, &stopped}) {
        welcomed(*session);
        step(*session, Text{1, other}, 30, closes(1), "channel_mismatch");
        step(*session, Text{1, other}, 40, {}, "channel_mismatch");
        step(*session, Text{1, right}, 41, {}, "channel_mismatch");
        expect_deadline(*session, std::nullopt, "E51");
        expect_state(*session, ConnectorConnection::disconnected, ConnectorGap::unknown, "E51");
    }
    step(again, Start{room, false}, 50, opens(2), "no word");
    expect_connection(again, ConnectorConnection::connecting, "E51 Start");
    step(again, Opened{2}, 60, {}, "no word");
    step(again, Text{2, W}, 70, subscribes(2, "2"), "no word");
    step(again, Text{1, right}, 75, {}, "no word");
    step(again, Text{2, next}, 80, {}, "no word");
    expect_state(again, ConnectorConnection::connected, ConnectorGap::none, "E51 A on 2");
    step(stopped, Stop{}, 50, {}, "no word");
    expect_deadline(stopped, std::nullopt, "E51 Stop");
    expect_connection(stopped, ConnectorConnection::disconnected, "E51 Stop");
}

// Another channel in an answer that does not belong to the pending subscription.
void e52() {
    int number = 0;
    for (
        const std::string &frame :
        {A("x", "other-room"),
         std::string(R"({"type":"response","data":{"topic":"channel.tips","room":"other-room"}})"),
         std::string(
             R"({"type":"response","nonce":"1","data":{"topic":"channel.other","room":"other-room"}})"),
         std::string(
             R"({"type":"response","nonce":"1","nonce":"1","data":{"topic":"channel.tips","room":"other-room"}})")}) {
        Session session;
        welcomed(session);
        const auto what = "E52 case " + std::to_string(++number);
        expect(text(session, 1, frame, at(30)), {}, what);
        expect_state(session, ConnectorConnection::connecting, ConnectorGap::unknown, what);
        expect_word(session, "no word", what);
        expect(session.advance(Tick{}, at(10019)), {}, what + " Tick e10019");
        expect(session.advance(Tick{}, at(10020)), closes(1), what + " Tick e10020");
        expect(text(session, 1, A("1", room), at(10030)), {}, what + " late A");
        expect_connection(session, ConnectorConnection::disconnected, what + " late A");
        expect_word(session, "no word", what + " wait");
        expect_exact_retry(session, 11020, 2, what);
        expect(session.advance(Opened{2}, at(11030)), {}, what + " Opened{2}");
        expect(text(session, 2, W, at(11040)), subscribes(2, "2"), what + " W on 2");
        expect(text(session, 1, A("2", "other-room"), at(11050)), {}, what + " A on 1");
        expect(text(session, 2, A("2", room), at(11060)), {}, what + " A on 2");
        expect_state(session, ConnectorConnection::connected, ConnectorGap::none, what);
        expect_word(session, "no word", what);
    }
    Session connected;
    live(connected);
    for (const std::string &id : {std::string("other-room"), room, room}) {
        expect(text(connected, 1, A("1", id), at(40)), {}, "E52 live");
        expect_state(connected, ConnectorConnection::connected, ConnectorGap::none, "E52 live");
        expect_word(connected, "no word", "E52 live");
    }
}

struct Row {
    std::string_view name;
    void (*run)();
};

const Row rows[] = {
    {"e1-report-no-credential", e1},
    {"e2-report-before-start", e2},
    {"e3-empty-room-ignored", e3},
    {"e4-start-opens", e4},
    {"e5-welcome-subscribes", e5},
    {"e6-ack-connects", e6},
    {"e7-wrong-nonce", e7},
    {"e8-tip-delivers", e8},
    {"e9-tip-before-ack", e9},
    {"e10-ack-loss-gap", e10},
    {"e11-recovery-closes-gap", e11},
    {"e12-backoff-doubles", e12},
    {"e13-draining-502", e13},
    {"e14-retry-after-longer", e14},
    {"e15-welcome-deadline", e15},
    {"e16-ack-deadline", e16},
    {"e17-rate-limit-retries", e17},
    {"e18-auth-deadline-retries", e18},
    {"e19-unauthorized-idle", e19},
    {"e20-binding-failure-idle", e20},
    {"e21-reconnect-opens", e21},
    {"e22-handoff", e22},
    {"e23-retired-delivery", e23},
    {"e24-handoff-rejected", e24},
    {"e25-handoff-lost", e25},
    {"e26-unreadable-text", e26},
    {"e27-binary-ignored", e27},
    {"e28-stop", e28},
    {"e29-restart-gap", e29},
    {"e30-utc-unknown", e30},
    {"e31-gap-cap", e31},
    {"e33-subscribe-frame", e33},
    {"e34-control-not-delivered", e34},
    {"e35-unmapped-error-idle", e35},
    {"e36-connect-url", e36},
    {"e37-retry-after-forms", e37},
    {"e38-pong-duty", e38},
    {"e39-our-ping", e39},
    {"e40-no-secret-in-state", e40},
    {"e41-missing-tip-identity-gap", e41},
    {"e42-missing-transaction-gap", e42},
    {"e43-invalid-amount-gap", e43},
    {"e44-invalid-currency-gap", e44},
    {"e45-interruption-count-gap", e45},
    {"e46-internal-backoff", e46},
    {"e47-refusal-words", e47},
    {"e48-ignored-errors", e48},
    {"e49-refusal-lifetime", e49},
    {"e50-channel-mismatch", e50},
    {"e51-mismatch-lifetime", e51},
    {"e52-mismatch-ignored", e52},
};
} // namespace

int main(int argc, char **argv) {
    if (argc != 2) {
        std::cerr << "usage: astro_session_tests <row>\n";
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
