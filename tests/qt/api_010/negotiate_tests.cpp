// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560) pure rows N01-N16 (EXAMPLES.md): the reference.v1 negotiate processor
// (reference_http::negotiate). Each test compares the whole Reply (status, the full ordered
// header list and the body bytes) with values written out by hand from reference-http-v1 (RH)
// §1-§4 and its oracle rows H01-H26; nothing is taken from the processor.
#include <QtTest>
#include <initializer_list>
#include <subathon/server/reference_http.hpp>
#include <utility>

namespace {
namespace an = subathon::server::api_negotiation;
namespace rh = subathon::server::reference_http;

constexpr std::string_view origin = "https://timer.example";
constexpr std::string_view target = "/api/reference/v1/negotiate";

// Hand-written bodies (RH §2 field order, compact).
const std::string ok_timer =
    R"({"selected_version":"reference.v1","capabilities":["reference.timer-snapshot.v1"]})";
const std::string ok_none = R"({"selected_version":"reference.v1","capabilities":[]})";
std::string failure(std::string_view code, std::string_view correlation = {}) {
    return R"({"code":")" + std::string(code) + R"(","correlation_id":)" +
           (correlation.empty() ? std::string("null") : '"' + std::string(correlation) + '"') + "}";
}

using Lines = std::vector<std::pair<std::string, std::string>>;
// RH §1: every application reference response.
const Lines json = {{"Cache-Control", "no-store"},
                    {"Content-Type", "application/json"},
                    {"X-Content-Type-Options", "nosniff"}};
Lines with(Lines lines, std::string name, std::string value) {
    lines.emplace_back(std::move(name), std::move(value));
    return lines;
}
// RH §2: both version and capability failures carry the fixed upgrade header.
const Lines upgrade = with(json, "X-Subathon-Upgrade", "compatible-client-or-server");

QByteArray render(std::uint16_t status, const Lines &headers, std::string_view body) {
    QByteArray out = QByteArray::number(status) + '\n';
    for (const auto &[name, value] : headers)
        out += QByteArray::fromStdString(name + ": " + value + '\n');
    return out + '\n' + QByteArray(body.data(), qsizetype(body.size()));
}
QByteArray render(const an::Reply &reply) {
    Lines lines;
    for (const auto &h : reply.headers)
        lines.emplace_back(h.name, h.value);
    return render(reply.status, lines, reply.body);
}

// One POST: Host and (unless dropped) one Content-Type first, then `extra` fields in order.
struct Wire {
    std::vector<std::pair<std::string, std::string>> raw;
    std::vector<an::Field> fields;
    std::string body;
    Wire(std::string_view body_bytes,
         std::initializer_list<std::pair<std::string, std::string>> extra = {},
         bool content_type = true)
        : body(body_bytes) {
        raw.emplace_back("Host", "timer.example");
        if (content_type)
            raw.emplace_back("Content-Type", "application/json");
        raw.insert(raw.end(), extra.begin(), extra.end());
        for (const auto &[name, value] : raw)
            fields.push_back({name, value});
    }
    an::Request request() const {
        return {"POST",
                target,
                fields,
                {reinterpret_cast<const std::byte *>(body.data()), body.size()}};
    }
};

rh::Profile profile(bool timer = true, bool serving = true) {
    return {serving, timer, std::string(origin)};
}
QByteArray run(const rh::Profile &p, const Wire &w) {
    return render(rh::negotiate(p, w.request()));
}
std::string offer(std::string_view versions, std::string_view required) {
    return R"({"supported_versions":)" + std::string(versions) + R"(,"required_capabilities":)" +
           std::string(required) + "}";
}
const std::string valid = offer(R"(["reference.v1"])", "[]");
// A JSON array of `count` distinct valid identifiers `v0`, `v1`, ... (unknown versions).
std::string identifiers(int count, std::string_view last = {}) {
    std::string out = "[";
    for (int i = 0; i < count; ++i)
        out += (i ? ",\"v" : "\"v") + std::to_string(i) + '"';
    if (!last.empty())
        out += (count ? ",\"" : "\"") + std::string(last) + '"';
    return out + "]";
}
} // namespace

class NegotiateTests : public QObject {
    Q_OBJECT
  private slots:
    // N01 (RH H01, l.136-146): the first mutual version, the enabled capability.
    void N01_selects_reference_with_timer() {
        QCOMPARE(run(profile(), Wire(offer(R"(["future.v9","reference.v1"])", "[]"))),
                 render(200, json, ok_timer));
    }
    // N02 (RH H02): no mutual version is 409 before the unknown required capability.
    void N02_version_failure_wins() {
        QCOMPARE(run(profile(), Wire(offer(R"(["future.v9"])", R"(["scene.v1"])"))),
                 render(409, upgrade, failure("incompatible_version")));
    }
    // N03 (RH H03): an unsupported required capability for the selected version.
    void N03_unsupported_capability() {
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1"])", R"(["scene.v1"])"))),
                 render(422, upgrade, failure("unsupported_capability")));
    }
    // N04 (RH H04, l.146-149): timer capability not enabled: 200 with no capability, and
    // requiring it is 422.
    void N04_disabled_capability_not_advertised() {
        QCOMPARE(run(profile(false), Wire(valid)), render(200, json, ok_none));
        QCOMPARE(run(profile(false),
                     Wire(offer(R"(["reference.v1"])", R"(["reference.timer-snapshot.v1"])"))),
                 render(422, upgrade, failure("unsupported_capability")));
    }
    // N05 (RH H04, l.136-138): the empty preference list (reference.v1 disabled) is 409.
    void N05_empty_preference_list() {
        QCOMPARE(run(profile(true, false), Wire(valid)),
                 render(409, upgrade, failure("incompatible_version")));
    }
    // N06 (http-api-v1 l.55-59; RH §2 "this package"): api.v1 is never selected here.
    void N06_api_v1_not_selected() {
        QCOMPARE(run(profile(), Wire(offer(R"(["api.v1"])", "[]"))),
                 render(409, upgrade, failure("incompatible_version")));
    }
    // N07 (RH H14): duplicate decoded keys, also through an escape, are invalid JSON.
    void N07_duplicate_key() {
        const auto expected = render(400, json, failure("invalid_json"));
        QCOMPARE(run(profile(), Wire(R"({"supported_versions":["reference.v1"],)"
                                     R"("required_capabilities":[],)"
                                     R"("supported_versions":["future.v9"]})")),
                 expected);
        QCOMPARE(run(profile(), Wire(R"({"supported_versions":["reference.v1"],)"
                                     R"("required_capabilities":[],)"
                                     R"("\u0073upported_versions":["future.v9"]})")),
                 expected);
    }
    // N08 (RH H15): BOM, an overlong encoding and a lone surrogate are invalid encoding.
    void N08_invalid_encoding() {
        const auto expected = render(400, json, failure("invalid_encoding"));
        QCOMPARE(run(profile(), Wire("\xEF\xBB\xBF" + valid)), expected);
        QCOMPARE(run(profile(), Wire(offer("[\"reference.v1\",\"a\xC0\xAF\"]", "[]"))), expected);
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1","\ud800"])", "[]"))), expected);
    }
    // N09 (RH H16): JSON syntax failures; whitespace after the one value is allowed.
    void N09_invalid_json() {
        const auto expected = render(400, json, failure("invalid_json"));
        QCOMPARE(run(profile(), Wire(valid.substr(0, valid.size() - 1))), expected);
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1"])", "NaN"))), expected);
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1"])", "Infinity"))), expected);
        QCOMPARE(run(profile(), Wire(valid + valid)), expected);
        QCOMPARE(run(profile(), Wire(valid + "x")), expected);
        QCOMPARE(run(profile(), Wire(valid + " \r\n\t")), render(200, json, ok_timer));
    }
    // N10 (RH H17): closed-schema failures are invalid primitive.
    void N10_invalid_primitive() {
        const auto expected = render(400, json, failure("invalid_primitive"));
        QCOMPARE(run(profile(), Wire(R"({"supported_versions":["reference.v1"]})")), expected);
        QCOMPARE(run(profile(), Wire(R"({"supported_versions":["reference.v1"],)"
                                     R"("required_capabilities":[],"extra":[]})")),
                 expected);
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1"])", "null"))), expected);
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1","reference.v1"])", "[]"))), expected);
        QCOMPARE(run(profile(), Wire(offer("[]", "[]"))), expected);
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1",7])", "[]"))), expected);
    }
    // N11 (RH H24): identifier 64 versus 65 bytes, array 16 versus 17, escaped duplicate.
    void N11_identifier_and_array_bounds() {
        const std::string id64 = "a" + std::string(63, 'b'), id65 = "a" + std::string(64, 'b');
        const std::string tail = "\",\"reference.v1\"]"; // moc: no raw string in a macro
        QCOMPARE(run(profile(), Wire(offer("[\"" + id64 + tail, "[]"))),
                 render(200, json, ok_timer));
        QCOMPARE(run(profile(), Wire(offer("[\"" + id65 + tail, "[]"))),
                 render(400, json, failure("invalid_primitive")));
        QCOMPARE(run(profile(), Wire(offer(identifiers(15, "reference.v1"), "[]"))),
                 render(200, json, ok_timer));
        QCOMPARE(run(profile(), Wire(offer(identifiers(16, "reference.v1"), "[]"))),
                 render(413, json, failure("resource_limit")));
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1","\u0072eference.v1"])", "[]"))),
                 render(400, json, failure("invalid_primitive")));
    }
    // N12 (RH H18 JSON part, l.219, phase 4): body 4097, nesting 5, 129 values, raw token 1025,
    // 11 object members are each 413 at the first excess; 4096 bytes still parse.
    void N12_json_resource_limits() {
        const auto expected = render(413, json, failure("resource_limit"));
        auto padded = [](std::size_t size) {
            return valid + std::string(size - valid.size(), ' ');
        };
        QCOMPARE(run(profile(), Wire(padded(4096))), render(200, json, ok_timer));
        QCOMPARE(run(profile(), Wire(padded(4097))), expected);
        QCOMPARE(run(profile(), Wire(offer(R"(["reference.v1",[[["x"]]]])", "[]"))), expected);
        std::string values = "[";
        for (int i = 0; i < 9; ++i)
            values += (i ? "," : "") + identifiers(16);
        QCOMPARE(run(profile(), Wire(offer(values + "]", "[]"))), expected);
        std::string token = "\"";
        for (int i = 0; i < 170; ++i)
            token += "\\u0061";
        token += "aaa\"";
        QCOMPARE(token.size(), std::size_t(1025));
        QCOMPARE(run(profile(), Wire(offer("[" + token + R"(,"reference.v1"])", "[]"))), expected);
        std::string members =
            R"({"supported_versions":["reference.v1"],"required_capabilities":[])";
        for (int i = 0; i < 9; ++i)
            members += ",\"m" + std::to_string(i) + "\":[]";
        QCOMPARE(run(profile(), Wire(members + "}")), expected);
    }
    // N13 (RH l.82-90, H26): Content-Type, Content-Encoding and Accept on the POST.
    void N13_representation() {
        const auto media = render(415, json, failure("invalid_primitive"));
        const auto accept = render(406, json, failure("invalid_primitive"));
        QCOMPARE(run(profile(), Wire(valid, {}, false)), media);
        QCOMPARE(run(profile(), Wire(valid, {{"Content-Type", "text/plain"}}, false)), media);
        QCOMPARE(run(profile(), Wire(valid, {{"Content-Type", "application/json"}})), media);
        QCOMPARE(run(profile(),
                     Wire(valid, {{"Content-Type", "application/json; charset=utf-8"}}, false)),
                 media);
        QCOMPARE(run(profile(), Wire(valid, {{"Content-Encoding", "gzip"}})), media);
        QCOMPARE(run(profile(), Wire(valid, {{"Accept", "application/json;q=1"}})), accept);
        QCOMPARE(run(profile(), Wire(valid, {{"Accept", "application/json, */*"}})), accept);
        // Controls: case-insensitive media type, identity encoding, the two accepted Accepts.
        const auto ok = render(200, json, ok_timer);
        QCOMPARE(run(profile(), Wire(valid, {{"Content-Type", "Application/JSON"}}, false)), ok);
        QCOMPARE(run(profile(), Wire(valid, {{"Content-Encoding", "IDENTITY"}})), ok);
        QCOMPARE(run(profile(), Wire(valid, {{"Accept", "*/*"}})), ok);
        QCOMPARE(run(profile(), Wire(valid, {{"Accept", "application/json"}})), ok);
    }
    // N14 (RH l.163-167): a foreign Origin or a marker other than `1` is 403; no CORS header.
    void N14_origin_and_marker() {
        const auto expected = render(403, json, failure("not_authorized"));
        QCOMPARE(run(profile(), Wire(valid, {{"Origin", "https://other.example"}})), expected);
        QCOMPARE(run(profile(), Wire(valid, {{"X-Subathon-CSRF", "2"}})), expected);
        QCOMPARE(run(profile(),
                     Wire(valid, {{"Origin", std::string(origin)}, {"X-Subathon-CSRF", "1"}})),
                 render(200, json, ok_timer));
    }
    // N15 (RH l.94-100, H25): invalid or duplicate correlation is 400 with null correlation and
    // no echo; a valid 512-character correlation is echoed on success and placed in failures.
    void N15_correlation() {
        const auto invalid = render(400, json, failure("invalid_primitive"));
        QCOMPARE(run(profile(), Wire(valid, {{"X-Subathon-Correlation-Id", "AB"}})), invalid);
        QCOMPARE(run(profile(), Wire(valid, {{"X-Subathon-Correlation-Id", "abc"}})), invalid);
        QCOMPARE(
            run(profile(), Wire(valid, {{"X-Subathon-Correlation-Id", std::string(514, 'a')}})),
            invalid);
        QCOMPARE(run(profile(), Wire(valid, {{"X-Subathon-Correlation-Id", "ab"},
                                             {"X-Subathon-Correlation-Id", "ab"}})),
                 invalid);
        const std::string c512(512, 'f');
        QCOMPARE(run(profile(), Wire(valid, {{"X-Subathon-Correlation-Id", c512}})),
                 render(200, with(json, "X-Subathon-Correlation-Id", c512), ok_timer));
        QCOMPARE(run(profile(),
                     Wire(offer(R"(["future.v9"])", "[]"), {{"X-Subathon-Correlation-Id", "0a"}})),
                 render(409, upgrade, failure("incompatible_version", "0a")));
    }
    // N16 (changed, 560.2 Q3; RH l.74-78): conditional and range headers are 400 invalid
    // primitive. The query part is cut (a query is a route miss, the shipped fixed 400).
    void N16_conditionals_and_range() {
        const auto expected = render(400, json, failure("invalid_primitive"));
        QCOMPARE(run(profile(), Wire(valid, {{"If-None-Match", "\"x\""}})), expected);
        QCOMPARE(
            run(profile(), Wire(valid, {{"If-Modified-Since", "Sat, 19 Dec 2026 00:00:00 GMT"}})),
            expected);
        QCOMPARE(run(profile(), Wire(valid, {{"Range", "bytes=0-1"}})), expected);
    }
};

QTEST_GUILESS_MAIN(NegotiateTests)
#include "negotiate_tests.moc"
