// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// CONFIG (#1305) private strict JSON reader for the server file. RFC 8259 only: no comments,
// no BOM, no trailing data, duplicate object keys refused, UTF-8 and surrogates checked.
// Numbers are kept as their exact token text; objects keep their members in document order.
// QJsonDocument is not used because it silently keeps the last duplicate key and accepts
// lone surrogates (#1305 contract draft, probe evidence).

#include <QByteArrayView>
#include <string>
#include <variant>
#include <vector>

namespace subathon::server::server_file_json {

struct Member;
struct Value {
    enum class Kind { null, boolean, number, string, array, object };
    Kind kind{Kind::null};
    bool boolean{false};
    std::string text;            // number: the exact token; string: the decoded UTF-8 bytes
    std::vector<Value> items;    // array elements
    std::vector<Member> members; // object members, document order, unique keys
};
struct Member {
    std::string key;
    Value value;
};

// depth: a nesting deeper than the bound (the top-level array or object is depth 1).
// syntax: every other fault. The first fault in the bytes wins.
enum class Fault { syntax, depth };

[[nodiscard]] std::variant<Value, Fault> parse(QByteArrayView bytes, int maximum_depth);

} // namespace subathon::server::server_file_json
