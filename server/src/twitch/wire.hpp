// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001 (#333), private to subathon_twitch_authorization: the strict JSON reader for Twitch
// token and validate replies, the validation classifier of state contract §1, and the URL, form,
// query and state codecs. Not a consumer interface. Advisor 333.39 Q10 and 333.40: a private
// scanner, because exchange_rate_api::detail::ReplyJson does not decode string-array members,
// cannot name a duplicated member (C333-DUP), and would pull Boost into this target.
// Erasure (333.43): every decoded or copied reply byte in the reader lives in a wire::Text.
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

// The reader's one storage type for decoded or copied reply bytes (advisor 333.43): a single heap
// block allocated at a fixed capacity, never reallocated, wiped with sodium_memzero before it is
// freed. It has no inline storage, so a move hands over the block and leaves no copy behind.
class Text final {
  public:
    Text() noexcept = default;
    explicit Text(std::size_t capacity);
    ~Text();
    Text(Text &&other) noexcept;
    Text &operator=(Text &&other) noexcept;
    Text(const Text &) = delete;
    Text &operator=(const Text &) = delete;
    // Appends within the capacity; std::length_error past it (the reader never gets there).
    void push_back(char c);
    [[nodiscard]] std::string_view view() const noexcept { return {data_, size_}; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

  private:
    void release() noexcept;
    char *data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
};

// One top-level member value. Strings are decoded; numbers keep their exact token; an array of
// strings also keeps its decoded elements. Nested values are checked for syntax only. Every
// byte it holds is in a Text, so it is wiped when the value goes.
struct JsonValue {
    enum class Kind { null, boolean, number, string, array, object } kind{Kind::null};
    Text text;                                  // decoded string, or the number token
    std::optional<std::vector<Text>> strings;   // set when an array holds only strings
};

// The recognised top-level members of a JSON object, each with every value it had (C333-DUP
// needs the repetitions). The keys view the caller's fixed field names; a member whose name is
// not one of them is compared in wiped scratch and skipped, never stored (333.43).
struct JsonObject {
    std::map<std::string_view, std::vector<JsonValue>, std::less<>> members;
    // The single value of `name`; nullptr when missing or repeated.
    [[nodiscard]] const JsonValue *one(std::string_view name) const;
    [[nodiscard]] bool repeated(std::string_view name) const;
};

// Strict RFC 8259 reader (depth at most 16, UTF-8 checked) that keeps only the members named in
// `fields`, whose views must outlive the result. nullopt: not a JSON object.
[[nodiscard]] std::optional<JsonObject> read_object(std::string_view body,
                                                    std::span<const std::string_view> fields);

// Erases a request or response string's bytes in place (its whole capacity).
void wipe(std::string &text) noexcept;

// --- Validation (state contract §1) -----------------------------------------------------------

enum class Field : std::uint8_t { body, client_id, user_id, login, scopes, expires_in };

// The expectation for one validate reply.
struct Expectation {
    std::string client_id;
    // Setup (null with any_scopes) allows user_id and login to be absent or null.
    // User tokens require both strings and, for stored grants, the stored user_id.
    enum class Identity { null, stored, any } identity{Identity::any};
    std::string stored_user_id;
    // scopes: setup requires a String[] or JSON null (§4 Probe step 2); otherwise an exact set.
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
// (malformed, duplicate or, but for `scope`, empty parameters: invalid_input; C333-EMPTY). '+'
// decodes to a space. Every name and value is decoded straight into a wire::Text, so the query's
// code and state are wiped with the Params (333.44); error, error_description and scope are held
// the same way.
using Params = std::vector<std::pair<Text, Text>>;
[[nodiscard]] std::variant<Params, Refusal> parse_query(std::string_view raw);
[[nodiscard]] const Text *param(const Params &params, std::string_view name);

} // namespace subathon::server::twitch::wire
