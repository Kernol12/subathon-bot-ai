// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// CONFIG (#1305) private strict JSON reader for the server file. RFC 8259 only: no comments,
// no BOM, no trailing data, duplicate object keys refused, UTF-8 and surrogates checked.
// Numbers are kept as their exact token text; objects keep their members in document order.
// QJsonDocument is not used because it silently keeps the last duplicate key and accepts
// lone surrogates (#1305 contract draft, probe evidence).
// Shared file: CONFIG (#1305) owns it; API-004 (#284) reuses it for the negotiation body
// through the Bounds overload (one JSON reader, decision 284.1 D8).

#include <QByteArrayView>
#include <cstddef>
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
// encoding (Bounds overload only): a leading BOM, ill-formed UTF-8 or a lone surrogate escape.
// limit (Bounds overload only): a collection, value, token or string bound exceeded, at its
// first excess and before the bytes at that offset are decoded.
// syntax: every other fault. The first fault in the bytes wins.
enum class Fault { syntax, depth, encoding, limit };

// CONFIG's reader: depth bound only; an encoding fault is reported as syntax.
[[nodiscard]] std::variant<Value, Fault> parse(QByteArrayView bytes, int maximum_depth);
// #1682: also records where the value of the top-level member `key` (decoded) stands in the
// bytes: `begin` is its first byte and `end` is just past its last. Both stay 0 without it.
struct Source {
    std::string key;
    qsizetype begin{0};
    qsizetype end{0};
};
[[nodiscard]] std::variant<Value, Fault> parse(QByteArrayView bytes, int maximum_depth,
                                               Source &source);

// The bounded scan of reference-http-v1 §4 "JSON request scan" (API-004). Zero = no bound.
struct Bounds {
    int depth = 0;                  // the top-level array or object is depth 1
    std::size_t values = 0;         // every value, containers and the top level included
    std::size_t array_items = 0;    // per array
    std::size_t object_members = 0; // per object
    std::size_t token_bytes = 0;    // one raw quoted token, quotes and escapes included
    std::size_t string_bytes = 0;   // one decoded string value
    std::size_t key_bytes = 0;      // one decoded member name
};
[[nodiscard]] std::variant<Value, Fault> parse(QByteArrayView bytes, const Bounds &bounds);

} // namespace subathon::server::server_file_json
