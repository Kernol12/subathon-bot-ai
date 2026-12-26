// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-005 (#341): the EventSub WebSocket session, its health and its unrecoverable gaps.
// Pure: no socket, no HTTP, no token bytes, no clock read, no Qt, no durable state. The caller
// (#1306) owns the WebSocket port, the twitch::HttpPort (#1118), the clock and the broadcaster
// token lease, and carries out the returned Effects in order. A Deliver frame goes to
// twitch_eventsub::normalize (#335) and then to connector intake; nothing here credits.
// Contract: this header and tests/twitch_005/EXAMPLES.md (advisor decision 341.1).
//
// Plan-time readings of spec S1/S3 (l.787-789), not observed and not supported capabilities;
// #342 verifies them live (advisor decision 341.1, S3; #342's list):
//   envelope metadata.message_type: session_welcome | session_keepalive | notification |
//     session_reconnect | revocation;
//   session_welcome: payload.session.id (string), payload.session.keepalive_timeout_seconds
//     (integer) and the range the provider uses for it; session_keepalive and that any
//     valid frame resets the keepalive timer; session_reconnect:
//     payload.session.reconnect_url (string); revocation: the message type that reports a
//     revoked subscription (its members and status values are not read);
//   the default URL below, and that every reconnect_url starts with reconnect_prefix (D10);
//   a reconnect keeps the session's subscriptions; closing a connection removes them (D5);
//   Helix create answers 202 with data[0].{type, version, status, transport.session_id}, and
//   401 for a bad or expired token (D4);
//   the four v1 subscriptions need the scopes channel:read:subscriptions and bits:read (D4).
// Our own bounds, not provider facts (D11, D12): the 10 s welcome deadline, the accepted
// keepalive_timeout_seconds range 10..600, the reserve of 5 s for a late frame, and the retry
// backoff 1 s doubling to 60 s.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <subathon/server/connector_lifecycle.hpp>
#include <subathon/server/twitch_authorization.hpp> // HttpRequest, HttpResponse, TransportFailure
#include <subathon/server/twitch_eventsub.hpp>      // Type
#include <variant>
#include <vector>

namespace subathon::server::twitch_eventsub_session {
using Type = twitch_eventsub::Type; // all four, in enum order, version 1

inline constexpr std::string_view default_url = "wss://eventsub.wss.twitch.tv/ws";
// A reconnect_url is accepted only with exactly this prefix (D10).
inline constexpr std::string_view reconnect_prefix = "wss://eventsub.wss.twitch.tv/";

// elapsed_ms: the caller's monotonic clock, used for deadlines only. utc_ms: server UTC when
// known. Gap records copy utc_ms and never invent one (D6).
struct Now {
    std::int64_t elapsed_ms;
    std::optional<std::int64_t> utc_ms;
};

// --- inputs ---
// resumed: the composer's intake source for this broadcaster was activated in an earlier run.
struct Start {
    std::string broadcaster_user_id;
    std::uint64_t token_generation;
    bool resumed;
};
struct Opened {
    std::uint64_t connection;
};
struct Text {
    std::uint64_t connection;
    std::string_view frame;
};
struct Closed {
    std::uint64_t connection;
    std::optional<std::uint16_t> code;
};
// The caller's result of one Helix create: classify_create's outcome, or no_token when the
// lease refused (D15).
enum class CreateOutcome { enabled, unauthorized, no_token, failed };
struct CreateReply {
    std::uint64_t connection;
    Type type;
    CreateOutcome outcome;
};
struct TokenEnded {
    std::uint64_t token_generation; // GrantObserver::ended(broadcaster, g)
};
struct Tick {};
struct Stop {};
using Input = std::variant<Start, Opened, Text, Closed, CreateReply, TokenEnded, Tick, Stop>;

// --- effects ---
struct Open { // ids 1, 2, 3, ... never reused
    std::uint64_t connection;
    std::string url;
    bool operator==(const Open &) const = default;
};
struct Close {
    std::uint64_t connection;
    bool operator==(const Close &) const = default;
};
struct Create {
    std::uint64_t connection;
    Type type;
    std::string session_id;
    bool operator==(const Create &) const = default;
};
struct Deliver { // bytes unchanged
    std::uint64_t connection;
    std::string frame;
    bool operator==(const Deliver &) const = default;
};
struct ReportRejected { // Authorization::report_rejected
    std::uint64_t token_generation;
    bool operator==(const ReportRejected &) const = default;
};
using Effect = std::variant<Open, Close, Create, Deliver, ReportRejected>;

enum class GapReason {
    closed,
    keepalive_expired,
    welcome_expired,
    protocol_error,
    revoked,
    token_ended,
    create_failed,
    restart
};
struct GapRecord {
    std::vector<Type> types; // always all four, in enum order (D5)
    GapReason reason;
    std::optional<std::uint16_t> close_code;  // only for closed
    std::optional<std::int64_t> start_utc_ms; // last valid frame of the lost session (D6)
    bool open;                                // true until all four are enabled again
    std::optional<std::int64_t> end_utc_ms;   // set at that enable when utc is known
    bool operator==(const GapRecord &) const = default;
};

// Rules (each is an examples row):
// - Start when idle: Open{next, default_url}; otherwise ignored. Opened arms a 10 s welcome
//   deadline. A valid frame is a strict JSON object of at most 262144 bytes with a string
//   metadata.message_type; it is the session's last contact and moves its connection's
//   keepalive deadline to elapsed + keepalive_timeout_seconds * 1000 + 5000 (D11).
// - Welcome on a fresh connection: Create for the four types in enum order. Welcome on a
//   handoff connection: Close the old one, no Create (D14).
// - notification after welcome: Deliver. session_keepalive and unknown types: nothing; an
//   unknown type counts as contact only and is never mapped to a known type (D13).
// - session_reconnect once all four are enabled: Open{next, reconnect_url}; both connections
//   deliver until the new welcome. A handoff connection that fails is closed and the old one
//   stays.
// - All four enabled on the current session: connected; backoff resets to 1000 ms; an open
//   gap closes; the first enable sets the baseline, and with resumed records a restart gap.
// - Loss of the current session (Closed, a deadline, revocation, protocol error, a create
//   outcome other than enabled, TokenEnded for the current generation): Close what is still
//   open, then open one gap if the baseline is set and no gap is open. unauthorized first
//   emits ReportRejected. no_token, TokenEnded and Stop go idle (wait for Start); the others
//   retry with Open{next, default_url} after 1000 ms, doubling to 60000 ms (D12).
// - Stop: Close all, idle, no gap (D18). Inputs for other connections or generations: none.
// - Protocol errors (rows X1-X10): a frame that is not valid, a welcome with an id that is not a
//   non-empty string or a keepalive that is not an integer 10..600, a second welcome on a
//   connection, a notification or session_reconnect before welcome, a reconnect_url without
//   reconnect_prefix, a session_reconnect during a handoff, and a session_reconnect on the
//   current connection before all four types are enabled (no handoff Open; 341.2).
// Close effects come in ascending connection id.
class Session {
  public:
    [[nodiscard]] std::vector<Effect> advance(const Input &, const Now &);
    // The earliest welcome, keepalive or retry deadline; the caller sends Tick at or after it.
    [[nodiscard]] std::optional<std::int64_t> next_deadline_ms() const;
    // installation and account_consent copied from the grant's report (#333 report(role));
    // connection: unknown before Start, connecting from Open to all four enabled, connected
    // while all four are enabled, disconnected otherwise; gap: unknown before the baseline,
    // none with no record, unrecoverable once any record exists (D7), never open or recovered
    // (D6). Features: gap_replay unsupported only; everything else stays unknown (D17).
    [[nodiscard]] ConnectorReport report(const ConnectorReport &grant) const;
    [[nodiscard]] const std::vector<GapRecord> &gaps() const; // oldest first, at most 256
    [[nodiscard]] std::uint64_t dropped_gaps() const;         // oldest dropped past 256

  private:
    // One WebSocket connection the caller was told to open and has not reported closed.
    struct Link {
        std::uint64_t id{};
        bool opened{};
        bool welcomed{};
        std::int64_t keepalive_ms{};
        std::optional<std::int64_t> deadline_ms; // welcome deadline, then keepalive deadline
    };
    enum class After { retry, idle };

    std::vector<Effect> receive(Link &, std::string_view frame, const Now &);
    std::vector<Effect> fail_handoff();
    std::vector<Effect> lose(GapReason, std::optional<std::uint16_t> close_code, bool peer_closed,
                             After, const Now &, bool report_rejected = false);
    void enable(const Now &);
    void add_gap(GapRecord);

    std::uint64_t token_generation_{};
    bool started_{};
    bool resumed_{};
    bool baseline_{};
    std::uint64_t last_connection_{};
    std::optional<Link> current_;
    std::optional<Link> handoff_;
    std::string session_id_;
    std::array<bool, 4> enabled_{};
    std::optional<std::int64_t> retry_at_ms_;
    std::int64_t backoff_ms_{1000};
    std::optional<std::int64_t> last_contact_utc_ms_;
    std::vector<GapRecord> gaps_;
    std::uint64_t dropped_gaps_{};
};

// The Helix create request without credentials (D3): the caller adds Authorization and
// Client-Id from its lease and erases them after the exchange (#333); #1118 sends the given
// headers and body unchanged. POST https://api.twitch.tv/helix/eventsub/subscriptions, header
// Content-Type: application/json, form_body =
// {"type":T,"version":"1","condition":{"broadcaster_user_id":B},
// "transport":{"method":"websocket","session_id":S}} with no whitespace, other fields default.
[[nodiscard]] twitch::HttpRequest create_request(Type, std::string_view broadcaster_user_id,
                                                 std::string_view session_id);
// enabled: status 202 and data is exactly one object with this type, version "1", status
// "enabled" and transport.session_id S. unauthorized: status 401. Everything else: failed.
[[nodiscard]] CreateOutcome
classify_create(const std::variant<twitch::HttpResponse, twitch::TransportFailure> &, Type,
                std::string_view session_id);
} // namespace subathon::server::twitch_eventsub_session
