// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333): see wire.hpp. Strict JSON reading, the §1 validation classifier and the
// URL/form/query/state codecs. No network or Qt code.
#include "wire.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <sodium.h>
#include <stdexcept>
#include <utility>

namespace subathon::server::twitch::wire {
namespace {
// --- JSON reader ------------------------------------------------------------------------------

constexpr unsigned max_depth = 16;
struct Malformed {};

class Reader {
  public:
    Reader(std::string_view text, std::span<const std::string_view> fields)
        : rest_(text), fields_(fields) {}

    JsonObject top_object() {
        JsonObject out;
        space();
        expect('{');
        if (!take('}')) {
            do {
                const auto field = member_name();
                expect(':');
                if (field)
                    out.members[*field].push_back(value(1, true));
                else
                    (void)value(1, false); // an unrecognised member: checked, then dropped
            } while (take(','));
            expect('}');
        }
        space();
        if (!rest_.empty())
            throw Malformed{};
        return out;
    }

  private:
    std::string_view rest_;
    std::span<const std::string_view> fields_;

    // Decodes a member name into wiped scratch and compares it there with the recognised fields
    // (333.43). The result views the caller's field name, never the reply; the scratch is wiped.
    std::optional<std::string_view> member_name() {
        space();
        Text name;
        read_string(name);
        for (const auto field : fields_)
            if (name.view() == field)
                return field;
        return std::nullopt;
    }

    [[nodiscard]] char front() const { return rest_.empty() ? '\0' : rest_.front(); }
    void space() {
        while (front() == ' ' || front() == '\t' || front() == '\r' || front() == '\n')
            rest_.remove_prefix(1);
    }
    bool take(char c) {
        space();
        if (front() != c)
            return false;
        rest_.remove_prefix(1);
        return true;
    }
    void expect(char c) {
        if (!take(c))
            throw Malformed{};
    }
    unsigned byte() {
        if (rest_.empty())
            throw Malformed{};
        const auto c = static_cast<unsigned char>(rest_.front());
        rest_.remove_prefix(1);
        return c;
    }
    unsigned hex4() {
        unsigned unit = 0;
        for (int i = 0; i < 4; ++i) {
            const auto c = byte();
            unit <<= 4;
            if (c >= '0' && c <= '9')
                unit |= c - '0';
            else if (c >= 'a' && c <= 'f')
                unit |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F')
                unit |= c - 'A' + 10;
            else
                throw Malformed{};
        }
        return unit;
    }
    unsigned escape() {
        switch (byte()) {
        case '"':
            return '"';
        case '\\':
            return '\\';
        case '/':
            return '/';
        case 'b':
            return '\b';
        case 'f':
            return '\f';
        case 'n':
            return '\n';
        case 'r':
            return '\r';
        case 't':
            return '\t';
        case 'u': {
            const auto first = hex4();
            if (first < 0xd800 || first > 0xdfff)
                return first;
            if (first > 0xdbff || byte() != '\\' || byte() != 'u')
                throw Malformed{};
            const auto second = hex4();
            if (second < 0xdc00 || second > 0xdfff)
                throw Malformed{};
            return 0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00);
        }
        default:
            throw Malformed{};
        }
    }
    // One UTF-8 scalar after its lead byte; overlong forms and surrogates are refused.
    unsigned utf8(unsigned lead) {
        if (lead < 0xc2 || lead > 0xf4)
            throw Malformed{};
        const unsigned tails = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        unsigned scalar = lead & (0x7fu >> (tails + 1));
        for (unsigned i = 0; i < tails; ++i) {
            const auto c = byte();
            if ((c & 0xc0) != 0x80)
                throw Malformed{};
            scalar = (scalar << 6) | (c & 0x3f);
        }
        constexpr unsigned minimum[]{0, 0x80, 0x800, 0x10000};
        if (scalar < minimum[tails] || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff))
            throw Malformed{};
        return scalar;
    }
    static void append_utf8(Text &out, unsigned scalar) {
        if (scalar < 0x80) {
            out.push_back(static_cast<char>(scalar));
            return;
        }
        const unsigned tails = scalar < 0x800 ? 1 : scalar < 0x10000 ? 2 : 3;
        constexpr unsigned prefix[]{0, 0xc0, 0xe0, 0xf0};
        out.push_back(static_cast<char>(prefix[tails] | (scalar >> (6 * tails))));
        for (unsigned i = tails; i > 0; --i)
            out.push_back(static_cast<char>(0x80 | ((scalar >> (6 * (i - 1))) & 0x3f)));
    }
    // Decodes a string into `out`, a Text sized at the raw length, which bounds the decoded length.
    // The Text wipes itself on every path, including a Malformed thrown halfway.
    void read_string(Text &out) {
        space();
        if (front() != '"')
            throw Malformed{};
        rest_.remove_prefix(1);
        std::size_t raw = 0;
        while (raw < rest_.size() && rest_[raw] != '"')
            raw += rest_[raw] == '\\' ? 2 : 1;
        out = Text(raw);
        for (auto c = byte(); c != '"'; c = byte()) {
            if (c < 0x20)
                throw Malformed{};
            if (c == '\\')
                c = escape();
            else if (c >= 0x80)
                c = utf8(c);
            append_utf8(out, c);
        }
    }
    // Checks a number's grammar and writes its exact lexeme straight into a Text of that length.
    Text number() {
        const auto start = rest_;
        const auto digits = [this] {
            if (front() < '0' || front() > '9')
                throw Malformed{};
            while (front() >= '0' && front() <= '9')
                rest_.remove_prefix(1);
        };
        if (front() == '-')
            rest_.remove_prefix(1);
        if (front() == '0')
            rest_.remove_prefix(1);
        else
            digits();
        if (front() == '.') {
            rest_.remove_prefix(1);
            digits();
        }
        if (front() == 'e' || front() == 'E') {
            rest_.remove_prefix(1);
            if (front() == '+' || front() == '-')
                rest_.remove_prefix(1);
            digits();
        }
        const auto lexeme = start.substr(0, start.size() - rest_.size());
        Text out(lexeme.size());
        for (const char c : lexeme)
            out.push_back(c);
        return out;
    }
    void literal(std::string_view word) {
        if (!rest_.starts_with(word))
            throw Malformed{};
        rest_.remove_prefix(word.size());
    }
    // `keep`: a top-level member, whose string or string-array value is retained.
    JsonValue value(unsigned depth, bool keep) {
        if (depth > max_depth)
            throw Malformed{};
        space();
        JsonValue out;
        switch (front()) {
        case '"':
            out.kind = JsonValue::Kind::string;
            read_string(out.text); // dropped with `out` when not kept; Text wipes itself
            break;
        case '{':
            out.kind = JsonValue::Kind::object;
            rest_.remove_prefix(1);
            if (!take('}')) {
                do {
                    Text name; // a nested name is checked in wiped scratch, never kept
                    read_string(name);
                    expect(':');
                    (void)value(depth + 1, false);
                } while (take(','));
                expect('}');
            }
            break;
        case '[': {
            out.kind = JsonValue::Kind::array;
            rest_.remove_prefix(1);
            // Elements are Texts: a vector that grows moves their blocks, never their bytes.
            std::vector<Text> strings;
            bool only_strings = true;
            if (!take(']')) {
                do {
                    auto element = value(depth + 1, keep);
                    if (element.kind == JsonValue::Kind::string)
                        strings.push_back(std::move(element.text));
                    else
                        only_strings = false;
                } while (take(','));
                expect(']');
            }
            if (keep && only_strings)
                out.strings = std::move(strings);
            break;
        }
        case 't':
            out.kind = JsonValue::Kind::boolean;
            literal("true");
            break;
        case 'f':
            out.kind = JsonValue::Kind::boolean;
            literal("false");
            break;
        case 'n':
            literal("null");
            break;
        default:
            out.kind = JsonValue::Kind::number;
            out.text = number();
            break;
        }
        return out;
    }
};

// --- Validation ---------------------------------------------------------------------------------

constexpr std::size_t identity_bound = 256, scope_bound = 128, scope_count_bound = 64;

bool string_within(const JsonValue *v, std::size_t bound) {
    return v && v->kind == JsonValue::Kind::string && !v->text.empty() && v->text.size() <= bound;
}

constexpr std::array<std::string_view, 5> validate_fields{"client_id", "user_id", "login", "scopes",
                                                          "expires_in"};

// §1: a JSON integer without fraction, exponent or sign, 1 <= n <= 2147483647.
std::optional<std::uint64_t> expires_seconds(const JsonValue *v) {
    if (!v || v->kind != JsonValue::Kind::number || v->text.empty() || v->text.size() > 10)
        return std::nullopt;
    std::uint64_t n = 0;
    for (const char c : v->text.view()) {
        if (c < '0' || c > '9')
            return std::nullopt;
        n = n * 10 + static_cast<std::uint64_t>(c - '0');
    }
    if (n < 1 || n > 2147483647)
        return std::nullopt;
    return n;
}

Validation mismatch(Field field) {
    Validation out;
    out.kind = Validation::Kind::mismatch;
    out.field = field;
    return out;
}
} // namespace

// --- JSON -----------------------------------------------------------------------------------

void wipe(std::string &text) noexcept {
    if (text.capacity() > 0)
        sodium_memzero(text.data(), text.capacity());
    text.clear();
}

Text::Text(std::size_t capacity)
    : data_(capacity > 0 ? new char[capacity] : nullptr), capacity_(capacity) {}

Text::~Text() { release(); }

Text::Text(Text &&other) noexcept
    : data_(std::exchange(other.data_, nullptr)), size_(std::exchange(other.size_, 0)),
      capacity_(std::exchange(other.capacity_, 0)) {}

Text &Text::operator=(Text &&other) noexcept {
    if (this != &other) {
        release();
        data_ = std::exchange(other.data_, nullptr);
        size_ = std::exchange(other.size_, 0);
        capacity_ = std::exchange(other.capacity_, 0);
    }
    return *this;
}

void Text::push_back(char c) {
    if (size_ == capacity_)
        throw std::length_error("wire::Text capacity");
    data_[size_++] = c;
}

void Text::release() noexcept {
    if (data_) {
        sodium_memzero(data_, capacity_);
        delete[] data_;
    }
    data_ = nullptr;
    size_ = capacity_ = 0;
}

const JsonValue *JsonObject::one(std::string_view name) const {
    const auto it = members.find(name);
    return it != members.end() && it->second.size() == 1 ? &it->second.front() : nullptr;
}

bool JsonObject::repeated(std::string_view name) const {
    const auto it = members.find(name);
    return it != members.end() && it->second.size() > 1;
}

std::optional<JsonObject> read_object(std::string_view body,
                                      std::span<const std::string_view> fields) {
    try {
        return Reader(body, fields).top_object();
    } catch (const Malformed &) {
        return std::nullopt;
    } catch (const std::length_error &) {
        return std::nullopt;
    }
}

// --- Validation -------------------------------------------------------------------------------

Validation classify(const std::variant<HttpResponse, TransportFailure> &reply,
                    const Expectation &expected, std::optional<std::uint64_t> receipt_utc_ms) {
    Validation out;
    // 1. Status.
    const auto *response = std::get_if<HttpResponse>(&reply);
    if (!response) {
        out.unavailable = Validation::Unavailable::transport;
        return out;
    }
    if (response->status == 401) {
        out.kind = Validation::Kind::invalid;
        return out;
    }
    if (response->status != 200) {
        out.unavailable = Validation::Unavailable::status;
        return out;
    }
    // 2. Body, field by field in the contract order; the first failure decides. A repeated
    // named field fails at that field (C333-DUP).
    const auto document = read_object(response->body, validate_fields);
    if (!document)
        return mismatch(Field::body);
    const auto &d = *document;
    const auto *client_id = d.one("client_id");
    if (!client_id || client_id->kind != JsonValue::Kind::string ||
        client_id->text.view() != expected.client_id)
        return mismatch(Field::client_id);
    // Only the setup probe allows either identity field to be absent or null (§4).
    // User tokens require both Strings of 1-256 bytes and, when stored, the same user_id.
    const bool setup = expected.identity == Expectation::Identity::null && expected.any_scopes;
    const auto identity_ok = [&](std::string_view name, const JsonValue *v) {
        if (!v)
            return setup && !d.repeated(name);
        if (expected.identity == Expectation::Identity::null)
            return v->kind == JsonValue::Kind::null;
        return string_within(v, identity_bound);
    };
    const auto *user_id = d.one("user_id");
    if (!identity_ok("user_id", user_id) || (expected.identity == Expectation::Identity::stored &&
                                             user_id->text.view() != expected.stored_user_id))
        return mismatch(Field::user_id);
    const auto *login = d.one("login");
    if (!identity_ok("login", login))
        return mismatch(Field::login);
    const auto *scopes = d.one("scopes");
    if (!scopes)
        return mismatch(Field::scopes);
    const bool string_array = scopes->kind == JsonValue::Kind::array && scopes->strings;
    if (!string_array && !(setup && scopes->kind == JsonValue::Kind::null))
        return mismatch(Field::scopes);
    // Every scope check runs on views into the wiped Texts (V333I3-7, 333.45): bounds, duplicates
    // and equality with the expected set. Nothing is copied unless the whole reply succeeds.
    std::vector<std::string_view> granted;
    if (!expected.any_scopes) {
        for (const auto &scope : *scopes->strings)
            granted.push_back(scope.view());
        std::ranges::sort(granted);
        const bool bounded = granted.size() <= scope_count_bound &&
                             std::ranges::all_of(granted, [](std::string_view s) {
                                 return !s.empty() && s.size() <= scope_bound;
                             });
        if (!bounded || std::ranges::adjacent_find(granted) != granted.end() ||
            !std::ranges::equal(granted, expected.scopes.values))
            return mismatch(Field::scopes);
    }
    const auto seconds = expires_seconds(d.one("expires_in"));
    if (!seconds)
        return mismatch(Field::expires_in);
    // 3. Clock. 4. Expiry in checked unsigned 64-bit arithmetic.
    if (!receipt_utc_ms) {
        out.unavailable = Validation::Unavailable::clock;
        return out;
    }
    const std::uint64_t add = *seconds * 1000;
    if (*receipt_utc_ms > std::numeric_limits<std::uint64_t>::max() - add)
        return mismatch(Field::expires_in);
    out.kind = Validation::Kind::valid;
    out.expires_utc_ms = *receipt_utc_ms + add;
    // The only plain copies of reply bytes, made only here, after the reply has passed every
    // check (333.44, 333.45): user_id, login and the granted scopes, the contract's non-secret
    // identity results. The setup probe's expectation yields none of them.
    if (user_id && user_id->kind == JsonValue::Kind::string)
        out.user_id = std::string(user_id->text.view());
    if (login && login->kind == JsonValue::Kind::string)
        out.login = std::string(login->text.view());
    for (const auto scope : granted)
        out.scopes.values.emplace_back(scope);
    return out;
}

// --- Codecs -------------------------------------------------------------------------------------

void append_encoded(std::string &out, std::span<const unsigned char> bytes) {
    constexpr char hex[] = "0123456789ABCDEF";
    for (const auto c : bytes) {
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
                                c == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0f]);
        }
    }
}

void append_encoded(std::string &out, std::string_view text) {
    append_encoded(out, std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
}

std::string state_text(const std::array<unsigned char, 32> &bytes) {
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(43);
    std::size_t i = 0;
    for (; i + 3 <= bytes.size(); i += 3) {
        const unsigned v = (bytes[i] << 16) | (bytes[i + 1] << 8) | bytes[i + 2];
        for (int shift = 18; shift >= 0; shift -= 6)
            out.push_back(alphabet[(v >> shift) & 0x3f]);
    }
    // 32 = 30 + 2: the last two bytes give three characters and no padding.
    const unsigned v = (bytes[i] << 16) | (bytes[i + 1] << 8);
    out.push_back(alphabet[(v >> 18) & 0x3f]);
    out.push_back(alphabet[(v >> 12) & 0x3f]);
    out.push_back(alphabet[(v >> 6) & 0x3f]);
    return out;
}

namespace {
constexpr std::size_t query_bound = 8192, parameter_bound = 4096;

int hex_digit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

// Decodes one query component straight into a Text: the decoded length never exceeds the raw one.
std::optional<Text> decode_component(std::string_view text) {
    Text out(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '+') {
            out.push_back(' ');
        } else if (text[i] == '%') {
            if (i + 2 >= text.size())
                return std::nullopt;
            const int high = hex_digit(text[i + 1]), low = hex_digit(text[i + 2]);
            if (high < 0 || low < 0)
                return std::nullopt;
            out.push_back(static_cast<char>(high * 16 + low));
            i += 2;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}
} // namespace

std::variant<Params, Refusal> parse_query(std::string_view raw) {
    // Bounds first: the whole query, then every parameter (its name=value text).
    if (raw.size() > query_bound)
        return Refusal::resource_limit;
    std::vector<std::string_view> segments;
    for (std::size_t start = 0; !raw.empty() && start <= raw.size();) {
        const auto end = std::min(raw.find('&', start), raw.size());
        segments.push_back(raw.substr(start, end - start));
        start = end + 1;
    }
    if (std::ranges::any_of(segments, [](std::string_view s) { return s.size() > parameter_bound; }))
        return Refusal::resource_limit;
    // Then shape: each parameter is a non-empty name, '=', and a well-formed value; no name twice.
    // C333-EMPTY (advisor 333.47): an empty value of a parsed parameter (state §7 step 2) is
    // invalid_input, except `scope`, whose empty value is accepted and has no effect.
    constexpr std::array<std::string_view, 4> non_empty{"code", "state", "error",
                                                        "error_description"};
    Params out;
    for (const auto segment : segments) {
        const auto equals = segment.find('=');
        if (equals == std::string_view::npos || equals == 0)
            return Refusal::invalid_input;
        auto name = decode_component(segment.substr(0, equals));
        auto value = decode_component(segment.substr(equals + 1));
        if (!name || !value || name->empty() || param(out, name->view()) ||
            (value->empty() && std::ranges::find(non_empty, name->view()) != non_empty.end()))
            return Refusal::invalid_input;
        out.emplace_back(std::move(*name), std::move(*value));
    }
    return out;
}

const Text *param(const Params &params, std::string_view name) {
    for (const auto &[key, value] : params)
        if (key.view() == name)
            return &value;
    return nullptr;
}

} // namespace subathon::server::twitch::wire
