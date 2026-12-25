// SPDX-License-Identifier: GPL-3.0-or-later
#include "server_file_json.hpp"

#include <climits>
#include <cstdint>
#include <set>

namespace subathon::server::server_file_json {
namespace {

struct Failure {
    Fault fault;
};

class Parser {
  public:
    Parser(QByteArrayView bytes, const Bounds &bounds, int maximum_depth, Source *source = nullptr)
        : in_(bytes), bounds_(bounds), maximum_depth_(maximum_depth), source_(source) {}

    Value document() {
        if (in_.size() >= 3 && byte(0) == 0xEF && byte(1) == 0xBB && byte(2) == 0xBF)
            fail(Fault::encoding); // a leading BOM
        auto top = value(0);
        whitespace();
        if (at_ != in_.size())
            fail_at(at_); // trailing data
        return top;
    }

  private:
    [[noreturn]] static void fail(Fault fault = Fault::syntax) { throw Failure{fault}; }
    // A fault at the byte at `pos`: encoding when no well-formed UTF-8 sequence starts there,
    // so that invalid bytes outside strings are encoding faults, not syntax faults.
    [[noreturn]] void fail_at(qsizetype pos) const {
        fail(pos < in_.size() && byte(pos) >= 0x80 && !well_formed_at(pos) ? Fault::encoding
                                                                           : Fault::syntax);
    }

    [[nodiscard]] unsigned char byte(qsizetype pos) const {
        return static_cast<unsigned char>(in_[pos]);
    }
    [[nodiscard]] bool more() const { return at_ < in_.size(); }
    [[nodiscard]] unsigned char peek() const {
        if (!more())
            fail();
        return byte(at_);
    }
    unsigned char next() {
        const auto c = peek();
        ++at_;
        return c;
    }
    void expect(char c) {
        if (peek() != static_cast<unsigned char>(c))
            fail_at(at_);
        ++at_;
    }
    void whitespace() {
        while (more()) {
            const auto c = in_[at_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                return;
            ++at_;
        }
    }
    // Size admission precedes decoding at the same offset (reference-http-v1 §4 phase 4).
    static void bound(std::size_t used, std::size_t limit) {
        if (limit && used > limit)
            fail(Fault::limit);
    }

    Value value(int depth) {
        whitespace();
        bound(++values_, bounds_.values);
        switch (peek()) {
        case '{':
            return object(depth + 1);
        case '[':
            return array(depth + 1);
        case '"': {
            Value v;
            v.kind = Value::Kind::string;
            v.text = string(bounds_.string_bytes);
            return v;
        }
        case 't':
            return literal("true", Value::Kind::boolean, true);
        case 'f':
            return literal("false", Value::Kind::boolean, false);
        case 'n':
            return literal("null", Value::Kind::null, false);
        default:
            return number();
        }
    }

    Value literal(std::string_view word, Value::Kind kind, bool boolean) {
        for (const char c : word)
            expect(c);
        Value v;
        v.kind = kind;
        v.boolean = boolean;
        return v;
    }

    void enter(int depth) {
        if (depth > maximum_depth_)
            fail(Fault::depth);
        ++at_; // the opening bracket
    }
    // Before the next entry of a collection that already holds `count`: a closing bracket here
    // is the parser's own syntax fault, anything else is one more entry.
    void admit_entry(std::size_t count, std::size_t limit, char close) {
        whitespace();
        if (more() && peek() != static_cast<unsigned char>(close))
            bound(count + 1, limit);
    }

    Value object(int depth) {
        enter(depth);
        Value v;
        v.kind = Value::Kind::object;
        std::set<std::string> keys;
        whitespace();
        if (peek() == '}') {
            ++at_;
            return v;
        }
        for (;;) {
            admit_entry(v.members.size(), bounds_.object_members, '}');
            if (peek() != '"')
                fail_at(at_);
            auto key = string(bounds_.key_bytes);
            if (!keys.insert(key).second)
                fail(); // duplicate key
            whitespace();
            expect(':');
            whitespace();
            const auto begin = at_;
            const bool wanted = source_ && depth == 1 && key == source_->key;
            v.members.push_back({std::move(key), value(depth)});
            if (wanted)
                source_->begin = begin, source_->end = at_;
            whitespace();
            const auto c = peek();
            if (c == '}') {
                ++at_;
                return v;
            }
            if (c != ',')
                fail_at(at_);
            ++at_;
        }
    }

    Value array(int depth) {
        enter(depth);
        Value v;
        v.kind = Value::Kind::array;
        whitespace();
        if (peek() == ']') {
            ++at_;
            return v;
        }
        for (;;) {
            admit_entry(v.items.size(), bounds_.array_items, ']');
            v.items.push_back(value(depth));
            whitespace();
            const auto c = peek();
            if (c == ']') {
                ++at_;
                return v;
            }
            if (c != ',')
                fail_at(at_);
            ++at_;
        }
    }

    static bool digit(unsigned char c) { return c >= '0' && c <= '9'; }
    void digits() {
        if (!more() || !digit(peek()))
            fail_at(at_);
        while (more() && digit(peek()))
            ++at_;
    }

    // -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?, kept as text.
    Value number() {
        const auto start = at_;
        if (peek() == '-')
            ++at_;
        if (peek() == '0')
            ++at_;
        else
            digits();
        if (more() && peek() == '.') {
            ++at_;
            digits();
        }
        if (more() && (peek() == 'e' || peek() == 'E')) {
            ++at_;
            if (more() && (peek() == '+' || peek() == '-'))
                ++at_;
            digits();
        }
        Value v;
        v.kind = Value::Kind::number;
        v.text.assign(in_.data() + start, static_cast<std::size_t>(at_ - start));
        return v;
    }

    unsigned hex4() {
        unsigned unit = 0;
        for (int i = 0; i != 4; ++i) {
            const auto c = next();
            unit <<= 4;
            if (c >= '0' && c <= '9')
                unit |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f')
                unit |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                unit |= static_cast<unsigned>(c - 'A' + 10);
            else
                fail();
        }
        return unit;
    }

    static void append_utf8(std::string &out, std::uint32_t cp) {
        const auto byte = [&out](std::uint32_t b) { out.push_back(static_cast<char>(b)); };
        if (cp < 0x80) {
            byte(cp);
        } else if (cp < 0x800) {
            byte(0xC0 | (cp >> 6));
            byte(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            byte(0xE0 | (cp >> 12));
            byte(0x80 | ((cp >> 6) & 0x3F));
            byte(0x80 | (cp & 0x3F));
        } else {
            byte(0xF0 | (cp >> 18));
            byte(0x80 | ((cp >> 12) & 0x3F));
            byte(0x80 | ((cp >> 6) & 0x3F));
            byte(0x80 | (cp & 0x3F));
        }
    }

    void escape(std::string &out) {
        switch (next()) {
        case '"':
            out.push_back('"');
            return;
        case '\\':
            out.push_back('\\');
            return;
        case '/':
            out.push_back('/');
            return;
        case 'b':
            out.push_back('\b');
            return;
        case 'f':
            out.push_back('\f');
            return;
        case 'n':
            out.push_back('\n');
            return;
        case 'r':
            out.push_back('\r');
            return;
        case 't':
            out.push_back('\t');
            return;
        case 'u':
            break;
        default:
            fail();
        }
        std::uint32_t cp = hex4();
        if (cp >= 0xDC00 && cp <= 0xDFFF)
            fail(Fault::encoding); // lone low surrogate
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (!more() || byte(at_) != '\\' || at_ + 1 >= in_.size() || byte(at_ + 1) != 'u')
                fail(Fault::encoding); // high surrogate without its low half
            at_ += 2;
            const auto low = hex4();
            if (low < 0xDC00 || low > 0xDFFF)
                fail(Fault::encoding); // high surrogate without its low half
            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        }
        append_utf8(out, cp);
    }

    // The length of the well-formed UTF-8 sequence (RFC 3629: no overlong forms, surrogates
    // or > U+10FFFF) that starts at `pos`, or 0 when none does.
    [[nodiscard]] int sequence_at(qsizetype pos) const {
        const auto lead = byte(pos);
        int count = 0;
        unsigned char low = 0x80, high = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF) {
            count = 1;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            count = 2;
            if (lead == 0xE0)
                low = 0xA0;
            else if (lead == 0xED)
                high = 0x9F;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            count = 3;
            if (lead == 0xF0)
                low = 0x90;
            else if (lead == 0xF4)
                high = 0x8F;
        } else {
            return 0;
        }
        for (int i = 1; i <= count; ++i) {
            if (pos + i >= in_.size())
                return 0;
            const auto c = byte(pos + i);
            if (c < low || c > high)
                return 0;
            low = 0x80;
            high = 0xBF;
        }
        return count + 1;
    }
    [[nodiscard]] bool well_formed_at(qsizetype pos) const { return sequence_at(pos) != 0; }

    // One quoted token. `decoded_limit` bounds the decoded bytes; the raw token, quotes and
    // escapes included, is bounded by Bounds::token_bytes.
    std::string string(std::size_t decoded_limit) {
        const auto start = at_;
        const auto raw = [&] {
            bound(static_cast<std::size_t>(at_ - start) + 1, bounds_.token_bytes);
        };
        raw();
        expect('"');
        std::string out;
        for (;;) {
            raw();
            const auto c = next();
            if (c == '"')
                return out;
            if (c < 0x20)
                fail(); // raw control character
            if (c == '\\') {
                escape(out);
            } else if (c < 0x80) {
                out.push_back(static_cast<char>(c));
            } else {
                const auto length = sequence_at(at_ - 1);
                if (!length)
                    fail(Fault::encoding);
                out.append(in_.data() + (at_ - 1), static_cast<std::size_t>(length));
                at_ += length - 1;
            }
            bound(static_cast<std::size_t>(at_ - start), bounds_.token_bytes); // escape, sequence
            bound(out.size(), decoded_limit);
        }
    }

    QByteArrayView in_;
    Bounds bounds_;
    qsizetype at_{0};
    std::size_t values_{0};
    int maximum_depth_;
    Source *source_;
};

std::variant<Value, Fault> parse_file(QByteArrayView bytes, int maximum_depth, Source *source) {
    try {
        return Parser(bytes, Bounds{}, maximum_depth, source).document();
    } catch (const Failure &failure) {
        return failure.fault == Fault::encoding ? Fault::syntax : failure.fault;
    }
}

} // namespace

std::variant<Value, Fault> parse(QByteArrayView bytes, int maximum_depth) {
    return parse_file(bytes, maximum_depth, nullptr);
}

std::variant<Value, Fault> parse(QByteArrayView bytes, int maximum_depth, Source &source) {
    return parse_file(bytes, maximum_depth, &source);
}

std::variant<Value, Fault> parse(QByteArrayView bytes, const Bounds &bounds) {
    try {
        return Parser(bytes, bounds, bounds.depth ? bounds.depth : INT_MAX).document();
    } catch (const Failure &failure) {
        return failure.fault;
    }
}

} // namespace subathon::server::server_file_json
