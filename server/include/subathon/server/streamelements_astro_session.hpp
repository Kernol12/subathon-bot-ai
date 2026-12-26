// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STREAMELEMENTS-004 (#374), narrowed by #1303: the Astro connection, its reconnect and its
// health. Pure: no socket, no clock read, no Qt, no logging, no durable state, and no JWT,
// reconnect token or connection URL kept in the session. The caller (#1306) owns the WebSocket
// port (#1347), the clock and the slot-05 JWT, and carries out the returned Effects in order.
// A Deliver frame goes to streamelements_astro::ingest (#369) with its connection as the
// generation and with journal(); nothing here credits, replays or reconstructs a missing tip.
// Durable gap rows belong to #1351 (advisor decision 1348.1 S5); this session keeps in-memory
// records only. Import and catch-up are cut: streamelements_intake_profile.hpp refuses them.
// Contract: this header and tests/streamelements_004/EXAMPLES.md (advisor decisions 374.1 to
// 374.3, 375.10, 375.12 and 1799.1).
//
// Documented readings, not observed; #375 verifies. Sources: C = the frozen #369 contract
// (sha256 cc9eb7ac...), S10 = the public Astro WebSockets page (spec l.796):
//   endpoint below (S10 "Connection"); welcome {"type":"welcome",...} sent after connecting
//     (S10 "Welcome Message"); subscribe {"type":"subscribe","nonce","data":{"topic","token",
//     "token_type"}} (C "Subscription"; S10 "Client-to-Server Request", "Authentication").
//     Observed on 26 Dec 2026 (375.11): with "room" the configured ID was refused, without it
//     the token chose the channel. So no request names one, and the answer is checked instead;
//   response {"type":"response","nonce","data":{"topic","room"}} where data.room is the
//     canonical room; an error response carries a top-level "error" string (C; S10
//     "Server-to-Client Messages", "Error Codes");
//   error values err_internal_error, err_bad_request, err_unauthorized,
//     err_deadline_exceeded, rate_limit_exceeded, invalid_message_type (S10 "Error Codes").
//     The authorization deadline and command rate limit retry (C). We also retry
//     err_internal_error (375.10). Use the fixed refusal table in EXAMPLES.md for every
//     accepted error;
//   reconnect {"type":"reconnect","data":{"reconnect_token"}}; the token goes in the query
//     ?reconnect_token= of a new connection, whose welcome restores the subscription without a
//     response; a bad token closes the new connection (C; S10 "Reconnection");
//   a draining server answers the upgrade with 502, a connection rate limit with 429 and
//     Retry-After (C; S10 "Connection", "Rate Limits");
//   the server pings every 30 s and closes after 70 s without a pong (S10 "Heartbeat"). No
//     deadline here is built on that reading (374.3 Q8);
//   binary frames are ignored (C; S10).
// UNKNOWN, failing closed (374.3): the reconnect-token lifetime, close codes, authorization and
// acknowledgement timing, the idle timeout, replay after a gap, and the maximum frame size.
// Our own bounds, not provider facts: the constants below.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <subathon/server/connector_lifecycle.hpp>
#include <subathon/server/streamelements_astro.hpp>
#include <variant>
#include <vector>

namespace subathon::server::streamelements_astro_session {
inline constexpr std::string_view endpoint = "wss://astro.streamelements.com/";

// Our own bounds (374.2 Q8 and D4 of 374.3; not provider facts).
inline constexpr std::int64_t welcome_deadline_ms = 10000; // Opened to welcome
inline constexpr std::int64_t ack_deadline_ms = 10000;     // Subscribe to its response
inline constexpr std::int64_t ping_interval_ms = 30000;    // our RFC 6455 ping
inline constexpr std::int64_t pong_deadline_ms = 10000;    // our ping to its pong
inline constexpr std::int64_t first_backoff_ms = 1000;     // doubles per retry
inline constexpr std::int64_t max_backoff_ms = 60000;
inline constexpr std::int64_t max_retry_after_ms = 300000; // cap on a Retry-After wait
inline constexpr std::size_t gap_limit = 256;

// elapsed_ms: the caller's monotonic clock, for deadlines only. utc_ms: server UTC when known.
// Gap records copy utc_ms and never invent one.
struct Now {
    std::int64_t elapsed_ms;
    std::optional<std::int64_t> utc_ms;
};

// --- inputs (the #1347 port reports these for the connections it was told to open) ---
// The caller sends Start at program start or with a new credential generation, never to retry.
// resumed: the composer's intake source for this channel was activated in an earlier run.
struct Start {
    std::string configured_room;
    bool resumed;
};
struct Opened {
    std::uint64_t connection;
};
struct Text {
    std::uint64_t connection;
    std::string_view frame;
};
struct Binary {
    std::uint64_t connection;
};
struct PingFrame { // a server ping; RFC 6455 requires a pong with the same payload
    std::uint64_t connection;
    std::string payload;
};
struct PongFrame { // a pong, the answer to our Ping
    std::uint64_t connection;
};
// Closed: an opened connection ended. Failed: the open failed before Opened. Both carry what
// the port saw: close code, HTTP status of the upgrade, and the Retry-After header value as
// received. Retry-After counts only as a non-negative integer of seconds (D4).
struct Closed {
    std::uint64_t connection;
    std::optional<std::uint16_t> close_code;
    std::optional<std::uint16_t> http_status;
    std::optional<std::string> retry_after;
};
struct Failed {
    std::uint64_t connection;
    std::optional<std::uint16_t> close_code;
    std::optional<std::uint16_t> http_status;
    std::optional<std::string> retry_after;
};
struct Tick {};
struct Stop {};
using Input =
    std::variant<Start, Opened, Text, Binary, PingFrame, PongFrame, Closed, Failed, Tick, Stop>;

// --- effects ---
// reconnect_token is a secret (D3): pass it to connect_url and drop it.
struct Open { // ids 1, 2, 3, ... are the generations and are never reused
    std::uint64_t connection;
    std::optional<std::string> reconnect_token;
    bool operator==(const Open &) const = default;
};
struct Close {
    std::uint64_t connection;
    bool operator==(const Close &) const = default;
};
struct Subscribe { // the caller sends subscribe_frame(this, jwt) on the connection
    std::uint64_t connection;
    std::string nonce;
    std::string room; // the configured ID that the answer must name; never sent
    bool operator==(const Subscribe &) const = default;
};
struct Deliver { // bytes unchanged
    std::uint64_t connection;
    std::string frame;
    bool operator==(const Deliver &) const = default;
};
struct Ping { // our RFC 6455 ping, empty payload
    std::uint64_t connection;
    bool operator==(const Ping &) const = default;
};
struct Pong { // the RFC 6455 answer to a server ping
    std::uint64_t connection;
    std::string payload;
    bool operator==(const Pong &) const = default;
};
using Effect = std::variant<Open, Close, Subscribe, Deliver, Ping, Pong>;

enum class GapReason { closed, deadline, reconnect_rejected, handoff_lost, restart };
struct GapRecord {
    GapReason reason;
    std::optional<std::uint16_t> close_code;  // only for closed
    std::optional<std::int64_t> start_utc_ms; // last JSON-object text frame before the loss
    bool open;                                // true until the next acknowledgement
    std::optional<std::int64_t> end_utc_ms;   // set at that acknowledgement when utc is known
    bool operator==(const GapRecord &) const = default;
};

// Why the subscription failed, by the refusal table in EXAMPLES.md. channel_mismatch is ours:
// StreamElements accepted it for another channel. The session keeps only this value, never the
// provider's text, except reported_channel().
enum class Refusal {
    unauthorized,
    bad_request,
    message_type,
    internal,
    deadline,
    rate_limit,
    other,
    channel_mismatch
};
// The fixed spelling of each Refusal, in its order.
inline constexpr std::array<std::string_view, 8> refusal_words{
    "unauthorized", "bad_request", "message_type", "internal",
    "deadline",     "rate_limit",  "other",        "channel_mismatch"};
// Whether the session stops trying after this word. After the others it retries.
[[nodiscard]] constexpr bool ends_attempts(Refusal word) {
    return word != Refusal::internal && word != Refusal::deadline && word != Refusal::rate_limit;
}
// Whether a channel ID may be shown: 1 to 64 characters from A-Z, a-z, 0-9, _ and -. This never
// decides which ID is accepted.
[[nodiscard]] constexpr bool showable_channel(std::string_view id) {
    return !id.empty() && id.size() <= 64 &&
           id.find_first_not_of(
               "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") ==
               std::string_view::npos;
}

struct SetupFacts {
    bool credential_present; // the composer's slot-05 lookup
};

// Rules (each is an examples row):
// - Start when idle with a non-empty room: Open{next, no token}; an empty room is ignored and
//   reports the installation missing; Start while active is ignored. Opened arms the welcome
//   deadline and the first ping at elapsed + ping_interval_ms.
// - Text frames are read by their top-level "type" (a JSON object of at most 256 KiB):
//   welcome on the current connection: Subscribe{connection, fresh nonce, room} and the ack
//   deadline (once per connection); welcome on the handoff connection: it becomes current and
//   the old one is Closed. response: a matching success acknowledges (connected). Only a
//   pending response counts. Require its nonce except for rate_limit_exceeded. Close and retry
//   err_deadline_exceeded, rate_limit_exceeded and err_internal_error. Close and stay idle on
//   every other accepted error. A success with another room than the configured one, compared
//   exactly, Closes and goes idle with channel_mismatch. reconnect on an acknowledged
//   connection with a non-empty string token: Open{next, token}, and both connections run
//   until the new welcome. Control frames are never delivered. Every other frame, readable or
//   not, is a Deliver on the acknowledged current connection, a retired delivery (counted in
//   journal()) on an older one, and nothing otherwise. Binary frames: nothing.
// - PingFrame on an open connection: Pong with the same payload. Every ping_interval_ms the
//   current connection gets a Ping; no PongFrame within pong_deadline_ms is a loss.
// - Only the loss of the acknowledged connection records a gap (369.8): Closed or Failed of
//   it (closed, or handoff_lost while a handoff runs), the pong deadline (deadline), and a
//   handoff that closes, fails or misses its welcome deadline (reconnect_rejected). Close what
//   is still open, add the gap, and retry. Losses before the acknowledgement add no gap.
// - Retry: Open{next, no token} after the backoff (first_backoff_ms doubling to
//   max_backoff_ms, reset at an acknowledgement), or after a valid Retry-After when that is
//   longer, capped at max_retry_after_ms.
// - The first acknowledgement sets the baseline, and with resumed records a restart gap. Every
//   acknowledgement closes an open gap.
// - Stop: Close all, idle, no gap. Inputs for other connections: nothing.
// - refusal(): the word of an accepted error or of another channel. Keep the word through
//   backoff or idle until the next Open, accepted Start or Stop. Ignored inputs leave it
//   unchanged.
// Close effects come in ascending connection id.
class Session {
  public:
    [[nodiscard]] std::vector<Effect> advance(const Input &, const Now &);
    // The earliest welcome, ack, ping, pong, handoff or retry deadline; the caller sends Tick
    // at or after it.
    [[nodiscard]] std::optional<std::int64_t> next_deadline_ms() const;
    // installation: missing without credential or with an empty configured room; validated
    // after an acknowledgement in this run (Q5); otherwise unknown. account_consent unknown.
    // connection: unknown before Start, connecting from Open to the acknowledgement, connected
    // while acknowledged, disconnected otherwise. gap: unknown before the baseline;
    // unrecoverable once any GapRecord exists, any gap was dropped past 256 or any item-gap
    // count is above zero (every counted streamelements_astro::Gap reason, the retired delivery
    // included; 374.4); none only when there is none of these; never open or recovered (Q4).
    // Capabilities: none declared, so every feature stays unknown (spec l.496).
    [[nodiscard]] ConnectorReport report(const SetupFacts &) const;
    [[nodiscard]] const std::vector<GapRecord> &gaps() const; // oldest first, at most 256
    [[nodiscard]] std::uint64_t dropped_gaps() const;         // oldest dropped past 256
    // Item gaps that ingest and the retired-delivery rule report, counted per reason.
    [[nodiscard]] std::uint64_t item_gaps(streamelements_astro::Gap) const;
    // Why the last subscription was refused; absent when it was not.
    [[nodiscard]] std::optional<Refusal> refusal() const { return refusal_; }
    // The other channel beside channel_mismatch, for exactly as long, when it may be shown;
    // otherwise empty. For the owner's status only: no report, log or audit.
    [[nodiscard]] const std::string &reported_channel() const { return reported_channel_; }
    // The journal that ingest reports into for this session.
    [[nodiscard]] streamelements_astro::CoverageJournal &journal();

  private:
    class Counter final : public streamelements_astro::CoverageJournal {
      public:
        void record(streamelements_astro::Gap gap) override;
        std::array<std::uint64_t, 7> counts{};
    };
    // One connection the caller was told to open and has not reported ended.
    struct Link {
        std::uint64_t id{};
        bool opened{};
        bool welcomed{};
        std::optional<std::int64_t> deadline_ms; // welcome, then ack (or handoff welcome)
        std::optional<std::int64_t> ping_ms;     // our next Ping
        std::optional<std::int64_t> pong_ms;     // the pong deadline of our last Ping
    };
    enum class After { retry, idle };

    std::vector<Effect> receive(Link &, std::string_view frame, const Now &);
    std::vector<Effect> end(std::uint64_t connection, std::optional<std::uint16_t> close_code,
                            const std::optional<std::string> &retry_after, const Now &);
    std::vector<Effect> lose(std::optional<GapReason>, std::optional<std::uint16_t> close_code,
                             std::optional<std::uint64_t> ended, After,
                             std::optional<std::int64_t> retry_after_ms, const Now &);
    std::vector<Effect> tick(const Now &);
    bool acknowledged() const;
    void acknowledge(const Now &);
    void add_gap(GapRecord);

    streamelements_astro::TransportState transport_;
    Counter journal_;
    bool started_{};
    bool room_missing_{};
    bool resumed_{};
    bool baseline_{};
    bool validated_{};
    std::uint64_t last_connection_{};
    std::optional<Link> current_;
    std::optional<Link> handoff_;
    std::optional<std::int64_t> retry_at_ms_;
    std::optional<Refusal> refusal_;
    std::string reported_channel_;
    std::int64_t backoff_ms_{first_backoff_ms};
    std::optional<std::int64_t> last_contact_utc_ms_;
    std::vector<GapRecord> gaps_;
    std::uint64_t dropped_gaps_{};
};

// The only function that sees the JWT. The result is a secret: send it, then drop it.
// {"type":"subscribe","nonce":N,"data":{"topic":"channel.tips","token":J,"token_type":"jwt"}}
// with no whitespace; strings carry the JSON escapes.
[[nodiscard]] std::string subscribe_frame(const Subscribe &, std::span<const std::byte> jwt);
// The connection URL, a secret when it carries a token (D3): endpoint, or
// endpoint + "?reconnect_token=" + the token with every byte outside the RFC 3986 unreserved
// set percent-encoded in upper-case hex.
[[nodiscard]] std::string connect_url(const Open &);
} // namespace subathon::server::streamelements_astro_session
