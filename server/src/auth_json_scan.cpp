// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 (API-013-DEC): the pure JSON body scanner. One forward pass over the borrowed body
// reports the first failure in input order (reference-http-v1 l.269-275); at each offset the
// size checks run before the encoding and syntax checks. Recursion depth is bounded by the
// container depth limit (4), and every per-object key slice lives on the stack: no allocation.
#include "auth_json_scan.hpp"

#include <array>
#include <cstdint>

namespace subathon::server::auth_body {
namespace {

// The reference "JSON request scan" row (reference-http-v1 l.219). The decoded request payload
// bound (4096 bytes, l.220) needs no counter of its own: decoding never yields more bytes than
// the tokens hold, so the 4096-byte body bound already keeps it.
constexpr std::size_t kMaxBody = 4096;
constexpr int kMaxDepth = 4;
constexpr std::size_t kMaxValues = 128;
constexpr std::size_t kMaxQuoted = 1024;
constexpr std::size_t kMaxDecoded = 512;
constexpr std::size_t kMaxName = 64;
constexpr std::size_t kMaxArray = 16;
constexpr std::size_t kMaxMembers = 10;

std::uint8_t byte_at(std::span<const std::byte> s, std::size_t i) noexcept {
    return static_cast<std::uint8_t>(s[i]);
}

int hex_value(std::uint8_t c) noexcept {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::size_t utf8_length(std::uint32_t cp) noexcept {
    return cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
}

// The allowed range of the second byte of a UTF-8 sequence led by `lead` (RFC 3629 §4). It
// excludes overlong forms, UTF-16 surrogates and code points past U+10FFFF.
struct Range {
    std::uint8_t low;
    std::uint8_t high;
};
Range second_byte_range(std::uint8_t lead) noexcept {
    switch (lead) {
    case 0xE0:
        return {0xA0, 0xBF};
    case 0xED:
        return {0x80, 0x9F};
    case 0xF0:
        return {0x90, 0xBF};
    case 0xF4:
        return {0x80, 0x8F};
    default:
        return {0x80, 0xBF};
    }
}
// The sequence length a lead byte announces, or 0 when it cannot lead one.
std::size_t sequence_length(std::uint8_t lead) noexcept {
    if (lead >= 0xC2 && lead <= 0xDF)
        return 2;
    if (lead >= 0xE0 && lead <= 0xEF)
        return 3;
    if (lead >= 0xF0 && lead <= 0xF4)
        return 4;
    return 0;
}

// Yields the decoded bytes of a string token (quotes included) one at a time, holding at most
// one code point's four bytes. `failed()` turns true on a malformed token.
class Unescaper {
  public:
    explicit Unescaper(std::span<const std::byte> token) noexcept : token_(token) {
        if (token_.size() < 2 || byte_at(token_, 0) != '"' ||
            byte_at(token_, token_.size() - 1) != '"')
            failed_ = true;
    }

    // Returns false at the end of the token or on failure.
    bool next(std::byte &out) noexcept {
        if (index_ == count_ && !refill())
            return false;
        out = pending_[index_++];
        return true;
    }
    bool failed() const noexcept { return failed_; }

  private:
    std::size_t end() const noexcept { return token_.size() - 1; }

    bool read_hex(std::uint32_t &cp) noexcept {
        if (pos_ + 4 > end())
            return false;
        cp = 0;
        for (int i = 0; i < 4; ++i) {
            const int v = hex_value(byte_at(token_, pos_++));
            if (v < 0)
                return false;
            cp = cp * 16 + static_cast<std::uint32_t>(v);
        }
        return true;
    }

    void put_code_point(std::uint32_t cp) noexcept {
        index_ = 0;
        if (cp < 0x80) {
            pending_[0] = std::byte(cp);
            count_ = 1;
        } else if (cp < 0x800) {
            pending_[0] = std::byte(0xC0 | (cp >> 6));
            pending_[1] = std::byte(0x80 | (cp & 0x3F));
            count_ = 2;
        } else if (cp < 0x10000) {
            pending_[0] = std::byte(0xE0 | (cp >> 12));
            pending_[1] = std::byte(0x80 | ((cp >> 6) & 0x3F));
            pending_[2] = std::byte(0x80 | (cp & 0x3F));
            count_ = 3;
        } else {
            pending_[0] = std::byte(0xF0 | (cp >> 18));
            pending_[1] = std::byte(0x80 | ((cp >> 12) & 0x3F));
            pending_[2] = std::byte(0x80 | ((cp >> 6) & 0x3F));
            pending_[3] = std::byte(0x80 | (cp & 0x3F));
            count_ = 4;
        }
    }

    bool refill() noexcept {
        if (failed_ || pos_ >= end())
            return false;
        const auto b = byte_at(token_, pos_++);
        if (b != '\\') {
            pending_[0] = std::byte(b);
            index_ = 0;
            count_ = 1;
            return true;
        }
        if (pos_ >= end())
            return fail();
        const auto e = byte_at(token_, pos_++);
        std::uint32_t cp = 0;
        switch (e) {
        case '"':
        case '\\':
        case '/':
            cp = e;
            break;
        case 'b':
            cp = '\b';
            break;
        case 'f':
            cp = '\f';
            break;
        case 'n':
            cp = '\n';
            break;
        case 'r':
            cp = '\r';
            break;
        case 't':
            cp = '\t';
            break;
        case 'u':
            if (!read_hex(cp))
                return fail();
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                std::uint32_t low = 0;
                if (pos_ + 2 > end() || byte_at(token_, pos_) != '\\' ||
                    byte_at(token_, pos_ + 1) != 'u')
                    return fail();
                pos_ += 2;
                if (!read_hex(low) || low < 0xDC00 || low > 0xDFFF)
                    return fail();
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                return fail();
            }
            break;
        default:
            return fail();
        }
        put_code_point(cp);
        return true;
    }

    bool fail() noexcept {
        failed_ = true;
        return false;
    }

    std::span<const std::byte> token_;
    std::size_t pos_ = 1;
    std::array<std::byte, 4> pending_{};
    std::size_t index_ = 0;
    std::size_t count_ = 0;
    bool failed_ = false;
};

// Whether two accepted string tokens decode to the same bytes.
bool same_decoded(std::span<const std::byte> a, std::span<const std::byte> b) noexcept {
    Unescaper x(a), y(b);
    for (;;) {
        std::byte p{}, q{};
        const bool more_x = x.next(p);
        const bool more_y = y.next(q);
        if (more_x != more_y)
            return false;
        if (!more_x)
            return !x.failed() && !y.failed();
        if (p != q)
            return false;
    }
}

// Whether an accepted string token decodes to exactly `name`.
bool decodes_to(std::span<const std::byte> token, std::string_view name) noexcept {
    Unescaper x(token);
    std::size_t i = 0;
    std::byte p{};
    while (x.next(p)) {
        if (i >= name.size() || p != std::byte(static_cast<unsigned char>(name[i])))
            return false;
        ++i;
    }
    return !x.failed() && i == name.size();
}

// An object key already seen in the current object: its token and decoded length.
struct KeySlice {
    std::size_t at = 0;
    std::size_t size = 0;
    std::size_t decoded = 0;
};

// Recursive descent over one body. Every function returns the first failure's cause, or
// nullopt with `pos_` just past what it accepted.
class Scanner {
  public:
    Scanner(std::span<const std::byte> body, std::span<const MemberRule> rules,
            std::span<MemberSlot> slots, RootShape &root) noexcept
        : body_(body), rules_(rules), slots_(slots), root_(root) {}

    std::optional<BodyCause> run() noexcept {
        skip_whitespace();
        if (auto cause = value(0, kMaxQuoted, kMaxDecoded, nullptr))
            return cause;
        skip_whitespace();
        if (!at_end())
            return unexpected(); // a second or trailing value
        return std::nullopt;
    }

  private:
    bool at_end() const noexcept { return pos_ >= body_.size(); }
    std::uint8_t peek() const noexcept { return byte_at(body_, pos_); }

    void skip_whitespace() noexcept {
        while (!at_end()) {
            const auto b = peek();
            if (b != ' ' && b != '\t' && b != '\n' && b != '\r')
                return;
            ++pos_;
        }
    }

    // The cause for a byte that cannot continue the JSON text at `pos_`. The end of the body
    // and any other syntax error are invalid_json; a byte that does not start valid UTF-8, or
    // a byte order mark, is invalid_encoding.
    std::optional<BodyCause> unexpected() const noexcept {
        if (at_end())
            return BodyCause::invalid_json;
        const auto lead = peek();
        if (lead < 0x80)
            return BodyCause::invalid_json;
        const auto n = sequence_length(lead);
        if (n == 0 || pos_ + n > body_.size())
            return BodyCause::invalid_encoding;
        const auto second = second_byte_range(lead);
        const auto b1 = byte_at(body_, pos_ + 1);
        if (b1 < second.low || b1 > second.high)
            return BodyCause::invalid_encoding;
        for (std::size_t i = 2; i < n; ++i) {
            const auto b = byte_at(body_, pos_ + i);
            if (b < 0x80 || b > 0xBF)
                return BodyCause::invalid_encoding;
        }
        if (lead == 0xEF && b1 == 0xBB && byte_at(body_, pos_ + 2) == 0xBF)
            return BodyCause::invalid_encoding; // U+FEFF, the byte order mark
        return BodyCause::invalid_json;
    }

    // One value; a container here has depth `parent_depth + 1`. A string uses the bounds
    // given. `slot`, when set (a root member named by a rule), records what was found.
    std::optional<BodyCause> value(int parent_depth, std::size_t max_quoted,
                                   std::size_t max_decoded, MemberSlot *slot) noexcept {
        if (at_end())
            return BodyCause::invalid_json;
        if (++values_ > kMaxValues)
            return BodyCause::resource_limit;
        const std::size_t start = pos_;
        ValueKind kind{};
        std::size_t decoded = 0;
        bool truth = false;
        std::optional<BodyCause> cause;
        switch (peek()) {
        case '{':
            kind = ValueKind::object;
            cause = object(parent_depth + 1);
            break;
        case '[':
            kind = ValueKind::array;
            cause = array(parent_depth + 1);
            break;
        case '"':
            kind = ValueKind::string;
            cause = string(max_quoted, max_decoded, decoded);
            break;
        case 't':
            kind = ValueKind::boolean;
            truth = true;
            cause = literal("true");
            break;
        case 'f':
            kind = ValueKind::boolean;
            cause = literal("false");
            break;
        case 'n':
            kind = ValueKind::null;
            cause = literal("null");
            break;
        default:
            kind = ValueKind::number;
            cause = number();
            break;
        }
        if (cause)
            return cause;
        if (slot != nullptr)
            *slot = MemberSlot{true, kind, start, pos_ - start, decoded, truth};
        return std::nullopt;
    }

    std::optional<BodyCause> object(int depth) noexcept {
        if (depth > kMaxDepth)
            return BodyCause::resource_limit;
        const bool is_root = depth == 1;
        if (is_root)
            root_.object = true;
        ++pos_; // '{'
        std::array<KeySlice, kMaxMembers> keys{};
        std::size_t count = 0;
        skip_whitespace();
        if (!at_end() && peek() == '}') {
            ++pos_;
            return std::nullopt;
        }
        for (;;) {
            if (at_end() || peek() != '"')
                return unexpected();
            if (count == kMaxMembers)
                return BodyCause::resource_limit;
            KeySlice key{pos_, 0, 0};
            if (auto cause = string(kMaxQuoted, kMaxName, key.decoded))
                return cause;
            key.size = pos_ - key.at;
            const auto key_token = body_.subspan(key.at, key.size);
            for (std::size_t i = 0; i < count; ++i)
                if (keys[i].decoded == key.decoded &&
                    same_decoded(body_.subspan(keys[i].at, keys[i].size), key_token))
                    return BodyCause::invalid_json; // duplicate decoded key
            keys[count++] = key;

            std::size_t max_quoted = kMaxQuoted;
            std::size_t max_decoded = kMaxDecoded;
            MemberSlot *slot = nullptr;
            if (is_root) {
                root_.members = count;
                for (std::size_t i = 0; i < rules_.size() && slot == nullptr; ++i)
                    if (decodes_to(key_token, rules_[i].name)) {
                        slot = &slots_[i];
                        max_quoted = rules_[i].max_quoted;
                        max_decoded = rules_[i].max_decoded;
                    }
                if (slot == nullptr)
                    root_.unknown_member = true;
            }

            skip_whitespace();
            if (at_end() || peek() != ':')
                return unexpected();
            ++pos_;
            skip_whitespace();
            if (auto cause = value(depth, max_quoted, max_decoded, slot))
                return cause;
            skip_whitespace();
            if (!at_end() && peek() == '}') {
                ++pos_;
                return std::nullopt;
            }
            if (at_end() || peek() != ',')
                return unexpected();
            ++pos_;
            skip_whitespace();
        }
    }

    std::optional<BodyCause> array(int depth) noexcept {
        if (depth > kMaxDepth)
            return BodyCause::resource_limit;
        ++pos_; // '['
        std::size_t count = 0;
        skip_whitespace();
        if (!at_end() && peek() == ']') {
            ++pos_;
            return std::nullopt;
        }
        for (;;) {
            if (count == kMaxArray)
                return BodyCause::resource_limit;
            ++count;
            if (auto cause = value(depth, kMaxQuoted, kMaxDecoded, nullptr))
                return cause;
            skip_whitespace();
            if (!at_end() && peek() == ']') {
                ++pos_;
                return std::nullopt;
            }
            if (at_end() || peek() != ',')
                return unexpected();
            ++pos_;
            skip_whitespace();
        }
    }

    // A string token at `pos_` ('"'). `raw` counts the token's bytes, quotes and escapes
    // included, and `decoded` the bytes it decodes to. Each is checked against its bound when
    // the byte that would exceed it is reached, before that byte is interpreted.
    std::optional<BodyCause> string(std::size_t max_quoted, std::size_t max_decoded,
                                    std::size_t &decoded) noexcept {
        std::size_t raw = 1;
        decoded = 0;
        ++pos_; // '"'
        // Admits the next byte of the token into `b`, or says why it cannot.
        const auto take = [&](std::uint8_t &b) -> std::optional<BodyCause> {
            if (at_end())
                return BodyCause::invalid_json; // unterminated string
            if (++raw > max_quoted)
                return BodyCause::resource_limit;
            b = peek();
            ++pos_;
            return std::nullopt;
        };
        const auto add_decoded = [&](std::size_t n) -> std::optional<BodyCause> {
            decoded += n;
            if (decoded > max_decoded)
                return BodyCause::resource_limit;
            return std::nullopt;
        };
        const auto take_hex = [&](std::uint32_t &cp) -> std::optional<BodyCause> {
            cp = 0;
            for (int i = 0; i < 4; ++i) {
                std::uint8_t c = 0;
                if (auto cause = take(c))
                    return cause;
                const int v = hex_value(c);
                if (v < 0)
                    return BodyCause::invalid_json;
                cp = cp * 16 + static_cast<std::uint32_t>(v);
            }
            return std::nullopt;
        };

        for (;;) {
            std::uint8_t b = 0;
            if (auto cause = take(b))
                return cause;
            if (b == '"')
                return std::nullopt;
            if (b < 0x20)
                return BodyCause::invalid_json; // unescaped control character
            if (b < 0x80 && b != '\\') {
                if (auto cause = add_decoded(1))
                    return cause;
                continue;
            }
            if (b == '\\') {
                std::uint8_t e = 0;
                if (auto cause = take(e))
                    return cause;
                switch (e) {
                case '"':
                case '\\':
                case '/':
                case 'b':
                case 'f':
                case 'n':
                case 'r':
                case 't':
                    if (auto cause = add_decoded(1))
                        return cause;
                    continue;
                case 'u':
                    break;
                default:
                    return BodyCause::invalid_json;
                }
                std::uint32_t cp = 0;
                if (auto cause = take_hex(cp))
                    return cause;
                if (cp >= 0xDC00 && cp <= 0xDFFF)
                    return BodyCause::invalid_encoding; // lone low surrogate
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    // A high surrogate must be followed by `\u` and a low surrogate.
                    std::uint8_t c = 0;
                    if (at_end() || peek() != '\\')
                        return BodyCause::invalid_encoding;
                    if (auto cause = take(c))
                        return cause;
                    if (at_end() || peek() != 'u')
                        return BodyCause::invalid_encoding;
                    if (auto cause = take(c))
                        return cause;
                    std::uint32_t low = 0;
                    if (auto cause = take_hex(low))
                        return cause;
                    if (low < 0xDC00 || low > 0xDFFF)
                        return BodyCause::invalid_encoding;
                    if (auto cause = add_decoded(4))
                        return cause;
                    continue;
                }
                if (auto cause = add_decoded(utf8_length(cp)))
                    return cause;
                continue;
            }
            // A raw UTF-8 sequence: each of its bytes is one decoded byte.
            if (auto cause = add_decoded(1))
                return cause;
            const auto n = sequence_length(b);
            if (n == 0)
                return BodyCause::invalid_encoding;
            const auto second = second_byte_range(b);
            for (std::size_t i = 1; i < n; ++i) {
                if (at_end())
                    return BodyCause::invalid_encoding; // cut sequence
                if (++raw > max_quoted)
                    return BodyCause::resource_limit;
                if (auto cause = add_decoded(1))
                    return cause;
                const auto c = peek();
                const auto low = i == 1 ? second.low : std::uint8_t{0x80};
                const auto high = i == 1 ? second.high : std::uint8_t{0xBF};
                if (c < low || c > high)
                    return BodyCause::invalid_encoding;
                ++pos_;
            }
        }
    }

    std::optional<BodyCause> literal(std::string_view word) noexcept {
        for (const char c : word) {
            if (at_end() || peek() != static_cast<unsigned char>(c))
                return unexpected();
            ++pos_;
        }
        return std::nullopt;
    }

    // RFC 8259 §6: -? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?
    std::optional<BodyCause> number() noexcept {
        const auto digit = [&] { return !at_end() && peek() >= '0' && peek() <= '9'; };
        const auto digits = [&]() -> std::optional<BodyCause> {
            if (!digit())
                return unexpected();
            while (digit())
                ++pos_;
            return std::nullopt;
        };
        if (!at_end() && peek() == '-')
            ++pos_;
        if (!at_end() && peek() == '0')
            ++pos_;
        else if (auto cause = digits())
            return cause;
        if (!at_end() && peek() == '.') {
            ++pos_;
            if (auto cause = digits())
                return cause;
        }
        if (!at_end() && (peek() == 'e' || peek() == 'E')) {
            ++pos_;
            if (!at_end() && (peek() == '+' || peek() == '-'))
                ++pos_;
            if (auto cause = digits())
                return cause;
        }
        return std::nullopt;
    }

    std::span<const std::byte> body_;
    std::span<const MemberRule> rules_;
    std::span<MemberSlot> slots_;
    RootShape &root_;
    std::size_t pos_ = 0;
    std::size_t values_ = 0;
};

} // namespace

std::optional<BodyCause> scan_body(std::span<const std::byte> body,
                                   std::span<const MemberRule> rules, std::span<MemberSlot> slots,
                                   RootShape &root) noexcept {
    root = RootShape{};
    for (auto &slot : slots)
        slot = MemberSlot{};
    if (slots.size() != rules.size())
        return BodyCause::resource_limit; // fail closed: no slot for every rule
    if (body.size() > kMaxBody)
        return BodyCause::resource_limit;
    return Scanner(body, rules, slots, root).run();
}

bool decode_string(std::span<const std::byte> token, std::span<std::byte> out) noexcept {
    // Count first, so a wrong size or a malformed token writes nothing; then write.
    std::size_t n = 0;
    {
        Unescaper counter(token);
        std::byte b{};
        while (counter.next(b))
            ++n;
        if (counter.failed() || n != out.size())
            return false;
    }
    Unescaper writer(token);
    std::byte b{};
    for (std::size_t i = 0; i < n && writer.next(b); ++i)
        out[i] = b;
    return true;
}

} // namespace subathon::server::auth_body
