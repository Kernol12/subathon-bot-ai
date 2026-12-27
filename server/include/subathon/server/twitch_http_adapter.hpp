// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001c (#1118): the production twitch::HttpPort. One HTTPS/1.1 exchange per call on one
// new connection: the default instance to id.twitch.tv (token, validate, revoke: state contract
// §§1, 6-8) or api.twitch.tv (#341 Helix create), the Frankfurter one to api.frankfurter.dev
// (#1815, exchange rates). Never resends, follows a redirect or reuses a connection.
// Built on Qt Network (QSslSocket, TLS through the system OpenSSL backend) with a first-party
// HTTP/1.1 codec (advisor decision 1118.1). Examples: tests/qt/twitch_001c/EXAMPLES.md.
//
// Request rules (a request that breaks one opens no connection: not_sent):
// - Use HTTPS and a path on exactly one host allowed at construction. The default permits only
//   id.twitch.tv and api.twitch.tv. The named Frankfurter constructor permits only
//   api.frankfurter.dev. No port, userinfo or fragment and a path of at least "/"; the target
//   sent is the path plus the query, byte for byte. The target holds no SP, CR, LF or NUL (they
//   would break the request line).
// - method is GET with an empty form_body, or POST.
// - caller headers go out unchanged and in order. A name is an RFC 9110 token and is not Host,
//   Content-Length, Transfer-Encoding or Connection (any case); no name or value holds CR, LF
//   or NUL.
// - deadline is above zero.
// - wire form: METHOD SP target SP "HTTP/1.1" CRLF, "Host: " host CRLF, each caller header
//   name ": " value CRLF, for POST "Content-Length: " <decimal form_body size> CRLF,
//   "Accept-Encoding: identity" CRLF, "Connection: close" CRLF, CRLF, then form_body.
// - TLS: HTTP/1.1 over TLS only; ALPN offers exactly "http/1.1"; system trust store with host
//   name verification; no proxy; no session reuse across exchanges.
//
// Response rules (anything else is outcome_unknown once a request byte was handed over):
// - status line HTTP/1.1 or HTTP/1.0, SP, three digits 100-599, SP, reason (visible text).
//   1xx interim responses are read and dropped; the first final response is returned.
// - fields: name ":" OWS value OWS, returned as received (case kept, OWS trimmed) and in order,
//   duplicates included. A line without a colon, an obs-fold or a NUL is refused.
// - body framing: Transfer-Encoding: chunked alone, or one Content-Length (repeated identical
//   values count once), or no body for 1xx, 204 and 304. Refused: a close-delimited body, two
//   different lengths, a length together with a transfer coding, any coding but chunked, a
//   malformed or overflowing chunk size. Chunk extensions and trailers are dropped; content
//   codings are passed through undecoded.
// - bounds: max_header_bytes counts every byte that is not decoded body: every status line and
//   field section of the final and interim responses, the empty lines ending them, chunk-size
//   lines, chunk CRLFs and trailers. max_body_bytes counts decoded body bytes. Exactly at a
//   bound is accepted; one byte over is refused.
// - a body that ends early, a reset, or the deadline once a request byte was handed over is
//   outcome_unknown. Bytes after a complete response are ignored; the connection is closed.
//
// Erasure (333.43, 333.45, 333.48): the adapter's receive storage is one wire::Text, which is
// wiped when it goes, and the adapter keeps no other copy of request or reply bytes; the request
// is written piecewise from the caller's strings, with no adapter assembly buffer. Each
// HttpResponse string is allocated once at its final size and the header vector is reserved
// exactly, so the caller's wipe covers every copy.
// Limitations (1118.1 S2, on the 333.48 list): (1) Qt socket read and write buffers and OpenSSL
// record buffers hold request and reply plaintext; they use malloc, so the operator-new scan
// does not see them, and the adapter cannot wipe them; (2) kernel socket buffers, and stack and
// register residue (333.43 structural property and review); (3) HttpRequest and HttpResponse are
// plain std::string by the merged interface, and the caller wipes them (333.53 I5d ReplyWipe);
// (4) copies shorter than 12 bytes are not detected (333.48 (3)); (5) no test reaches Twitch:
// HTTP/1.1, TLS on 443 and the framing Twitch actually uses are verified live only at G-3
// (#342), with the owner's confirmation. Provider behaviour beyond these rules is not a
// supported capability.
#include <memory>
#include <subathon/server/twitch_authorization.hpp>
#include <variant>

namespace subathon::server::twitch {

namespace detail {
struct TwitchHttpLoopback;
}

class TwitchHttpAdapter final : public HttpPort {
  public:
    // Production: system trust store, no proxy, hosts id.twitch.tv and api.twitch.tv on 443.
    // Starts one private network thread. Requires a QCoreApplication.
    TwitchHttpAdapter();
    // The same for the exchange rates (#1815), but the only host is api.frankfurter.dev on 443.
    struct Frankfurter {};
    explicit TwitchHttpAdapter(Frankfurter);
    // Joins the network thread. No exchange may be in progress (precondition).
    ~TwitchHttpAdapter() override;
    TwitchHttpAdapter(const TwitchHttpAdapter &) = delete;
    TwitchHttpAdapter &operator=(const TwitchHttpAdapter &) = delete;

    // Blocks the calling thread for at most request.deadline, plus thread scheduling delay (the
    // tests allow 1000 ms). Safe from several threads at once; each call has its own connection.
    // not_sent exactly when no request byte was handed to the TLS layer; everything later,
    // including any doubt, is outcome_unknown.
    std::variant<HttpResponse, TransportFailure> exchange(const HttpRequest &request) override;

  private:
    struct State;
    explicit TwitchHttpAdapter(std::unique_ptr<State>);
    std::unique_ptr<State> state_;
    friend struct detail::TwitchHttpLoopback;
};

} // namespace subathon::server::twitch
