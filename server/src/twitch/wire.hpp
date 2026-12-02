// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001 (#333), private to subathon_twitch_authorization: the strict JSON reader for Twitch
// token and validate replies, the validation classifier of state contract §1, and the URL, form,
// query and state codecs. Not a consumer interface. Advisor 333.39 Q10 and 333.40: a private
// scanner, because exchange_rate_api::detail::ReplyJson does not decode string-array members,
// cannot name a duplicated member (C333-DUP), and would pull Boost into this target.
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <subathon/server/twitch_authorization.hpp>
#include <variant>
#include <vector>

namespace subathon::server::twitch::wire {

// --- JSON -----------------------------------------------------------------------------------

// One top-level member value. Strings are decoded; numbers keep their exact token; an array of
// strings also keeps its decoded elements. Nested values are checked for syntax only. The value may
// hold a decoded secret, so its destructor wipes every string it owns, including a moved-from
// short string's inline buffer (R333I3-2); it is move-only.
struct JsonValue {
    enum class Kind { null, boolean, number, string, array, object } kind{Kind::null};
    std::string text;                                  // decoded string, or the number token
    std::optional<std::vector<std::string>> strings;   // set when an array holds only strings

    JsonValue() = default;
    ~JsonValue();
    JsonValue(JsonValue &&) noexcept = default;
    JsonValue &operator=(JsonValue &&) noexcept = default;
    JsonValue(const JsonValue &) = delete;
    JsonValue &operator=(const JsonValue &) = delete;
};

// The top-level members of a JSON object, each name with every value it had (C333-DUP needs the
// repetitions). Its values wipe themselves when destroyed.
struct JsonObject {
    std::map<std::string, std::vector<JsonValue>, std::less<>> members;
    ~JsonObject() = default;
    JsonObject() = default;
    JsonObject(JsonObject &&) noexcept = default;
    JsonObject &operator=(JsonObject &&) noexcept = default;
    JsonObject(const JsonObject &) = delete;
    JsonObject &operator=(const JsonObject &) = delete;
    // The single value of `name`; nullptr when missing or repeated.
    [[nodiscard]] const JsonValue *one(std::string_view name) const;
    [[nodiscard]] bool repeated(std::string_view name) const;
};

// Strict RFC 8259 reader (depth at most 16, UTF-8 checked). nullopt: not a JSON object.
[[nodiscard]] std::optional<JsonObject> read_object(std::string_view body);

// Erases a string's bytes in place (its whole capacity).
void wipe(std::string &text) noexcept;

// --- Validation (state contract §1) -----------------------------------------------------------

enum class Field : std::uint8_t { body, client_id, user_id, login, scopes, expires_in };

// The expectation for one validate reply.
struct Expectation {
    std::string client_id;
    // user_id and login: null (an app-token probe), the stored value, or any 1-256 bytes.
    enum class Identity { null, stored, any } identity{Identity::any};
    std::string stored_user_id;
    // scopes: setup accepts any String[] (§4 Probe step 2); otherwise an exact set.
    bool any_scopes = false;
    ScopeSet scopes;
};

struct Validation {
    enum class Kind { valid, invalid, unavailable, mismatch } kind{Kind::unavailable};
    enum class Unavailable { transport, status, clock } unavailable{Unavailable::transport};
    Field field{Field::body};
    std::uint64_t expires_utc_ms = 0;
    std::string user_id, login;
    ScopeSet scopes;
};

// Classifies one validate exchange against the expectation; `receipt_utc_ms` is the clock after
// the reply. Response fields the contract does not name are ignored.
[[nodiscard]] Validation classify(const std::variant<HttpResponse, TransportFailure> &reply,
                                  const Expectation &expected,
                                  std::optional<std::uint64_t> receipt_utc_ms);

// --- Codecs -----------------------------------------------------------------------------------

// Percent-encodes everything but RFC 3986 unreserved characters (space is %20).
void append_encoded(std::string &out, std::span<const unsigned char> bytes);
void append_encoded(std::string &out, std::string_view text);

// C333-STATE: unpadded base64url of the 32 attempt bytes (43 characters).
[[nodiscard]] std::string state_text(const std::array<unsigned char, 32> &bytes);

// A callback query, bounded (8192 bytes, 4096 per parameter: resource_limit) before its shape
// (malformed, empty or duplicate parameters: invalid_input). '+' decodes to a space.
using Params = std::vector<std::pair<std::string, std::string>>;
[[nodiscard]] std::variant<Params, Refusal> parse_query(std::string_view raw);
[[nodiscard]] const std::string *param(const Params &params, std::string_view name);

} // namespace subathon::server::twitch::wire
