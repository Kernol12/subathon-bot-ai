// SPDX-License-Identifier: GPL-3.0-or-later
#include "server_file_json.hpp"

#include <cstdint>
#include <set>

namespace subathon::server::server_file_json {
namespace {

struct Failure {
    Fault fault;
};

class Parser {
  public:
    Parser(QByteArrayView bytes, int maximum_depth) : in_(bytes), maximum_depth_(maximum_depth) {}

    Value document() {
        auto top = value(0);
        whitespace();
        if (at_ != in_.size())
            fail(); // trailing data
        return top;
    }

  private:
    [[noreturn]] static void fail(Fault fault = Fault::syntax) { throw Failure{fault}; }

    [[nodiscard]] bool more() const { return at_ < in_.size(); }
    [[nodiscard]] unsigned char peek() const {
        if (!more())
            fail();
        return static_cast<unsigned char>(in_[at_]);
    }
    unsigned char next() {
        const auto c = peek();
        ++at_;
        return c;
    }
    void expect(char c) {
        if (next() != static_cast<unsigned char>(c))
            fail();
    }
    void whitespace() {
        while (more()) {
            const auto c = in_[at_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                return;
            ++at_;
        }
    }

    Value value(int depth) {
        whitespace();
        switch (peek()) {
        case '{':
            return object(depth + 1);
        case '[':
            return array(depth + 1);
        case '"': {
            Value v;
            v.kind = Value::Kind::string;
            v.text = string();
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
            whitespace();
            if (peek() != '"')
                fail();
            auto key = string();
            if (!keys.insert(key).second)
                fail(); // duplicate key
            whitespace();
            expect(':');
            v.members.push_back({std::move(key), value(depth)});
            whitespace();
            const auto c = next();
            if (c == '}')
                return v;
            if (c != ',')
                fail();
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
            v.items.push_back(value(depth));
            whitespace();
            const auto c = next();
            if (c == ']')
                return v;
            if (c != ',')
                fail();
        }
    }

    static bool digit(unsigned char c) { return c >= '0' && c <= '9'; }
    void digits() {
        if (!more() || !digit(peek()))
            fail();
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
            fail(); // lone low surrogate
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            expect('\\');
            expect('u');
            const auto low = hex4();
            if (low < 0xDC00 || low > 0xDFFF)
                fail(); // high surrogate without its low half
            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        }
        append_utf8(out, cp);
    }

    // One well-formed UTF-8 sequence (RFC 3629: no overlong forms, surrogates or > U+10FFFF).
    void utf8(std::string &out, unsigned char lead) {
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
            fail();
        }
        out.push_back(static_cast<char>(lead));
        for (int i = 0; i != count; ++i) {
            const auto c = next();
            if (c < low || c > high)
                fail();
            out.push_back(static_cast<char>(c));
            low = 0x80;
            high = 0xBF;
        }
    }

    std::string string() {
        expect('"');
        std::string out;
        for (;;) {
            const auto c = next();
            if (c == '"')
                return out;
            if (c < 0x20)
                fail(); // raw control character
            if (c == '\\')
                escape(out);
            else if (c < 0x80)
                out.push_back(static_cast<char>(c));
            else
                utf8(out, c);
        }
    }

    QByteArrayView in_;
    qsizetype at_{0};
    int maximum_depth_;
};

} // namespace

std::variant<Value, Fault> parse(QByteArrayView bytes, int maximum_depth) {
    try {
        return Parser(bytes, maximum_depth).document();
    } catch (const Failure &failure) {
        return failure.fault;
    }
}

} // namespace subathon::server::server_file_json
