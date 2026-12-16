// SPDX-License-Identifier: GPL-3.0-or-later
// API-004 (#284) rows N01-N23 (EXAMPLES.md): the pure api.v1 negotiation processor. Each test
// compares the whole Reply (status, the full ordered header list and the body bytes) with
// values written out by hand from http-api-v1 §3/§6/§7 and reference-http-v1 §1-§4.
#include <QtTest>
#include <initializer_list>
#include <subathon/server/api_negotiation.hpp>
#include <utility>

namespace {
namespace an = subathon::server::api_negotiation;

constexpr std::string_view origin = "https://subathon.example";
constexpr std::string_view valid_offer =
    R"({"supported_versions":["api.v1"],"required_capabilities":[]})";

// Hand-written bodies (D7: compact, keys in schema order).
const std::string ok_none = R"({"selected_version":"api.v1","capabilities":[]})";
const std::string ok_timer =
    R"({"selected_version":"api.v1","capabilities":["api.timer-editorial.v1"]})";
const std::string ok_both =
    R"({"selected_version":"api.v1","capabilities":["api.timer-editorial.v1","api.milestone-progress.v1"]})";
std::string failure(std::string_view code) {
    return R"({"code":")" + std::string(code) + R"(","correlation_id":null})";
}

using Lines = std::vector<std::pair<std::string, std::string>>;
const Lines json = {{"Cache-Control", "no-store"},
                    {"Content-Type", "application/json"},
                    {"X-Content-Type-Options", "nosniff"}};
Lines with(Lines lines, std::string name, std::string value) {
    lines.emplace_back(std::move(name), std::move(value));
    return lines;
}
const Lines upgrade = with(json, "X-Subathon-Upgrade", "compatible-client-or-server");

// The whole Reply as one text, so that a mismatch shows every part.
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

// One POST to /api/v1/negotiate: Host and Content-Type first, then `extra` fields in order.
struct Wire {
    std::vector<std::pair<std::string, std::string>> raw;
    std::vector<an::Field> fields;
    std::string body;
    Wire(std::string_view body_bytes,
         std::initializer_list<std::pair<std::string, std::string>> extra, bool content_type = true)
        : body(body_bytes) {
        raw.emplace_back("Host", "subathon.example");
        if (content_type)
            raw.emplace_back("Content-Type", "application/json");
        raw.insert(raw.end(), extra.begin(), extra.end());
        for (const auto &[name, value] : raw)
            fields.push_back({name, value});
    }
    an::Request request() const {
        return {"POST",
                "/api/v1/negotiate",
                fields,
                {reinterpret_cast<const std::byte *>(body.data()), body.size()}};
    }
};

an::Profile profile(std::initializer_list<std::string_view> enabled, bool serving = true) {
    const std::vector<std::string_view> list(enabled);
    auto made = an::make_profile(serving, list, origin);
    if (!std::holds_alternative<an::Profile>(made))
        qFatal("FIXTURE: make_profile refused a valid profile");
    return std::get<an::Profile>(std::move(made));
}
QByteArray run(const an::Profile &p, const Wire &w) {
    return render(an::negotiate(p, w.request()));
}
std::string offer(std::string_view versions, std::string_view required) {
    return R"({"supported_versions":)" + std::string(versions) + R"(,"required_capabilities":)" +
           std::string(required) + "}";
}
} // namespace

class NegotiationTests : public QObject {
    Q_OBJECT
  private slots:
    void N01_empty_registry_selects_api_v1() {
        QCOMPARE(ok_none.size(), std::size_t(47));
        QCOMPARE(run(profile({}), Wire(valid_offer, {})), render(200, json, ok_none));
    }
    void N02_enabled_capability_advertised() {
        QCOMPARE(run(profile({"api.timer-editorial.v1"}), Wire(valid_offer, {})),
                 render(200, json, ok_timer));
    }
    void N03_registry_order() {
        QCOMPARE(run(profile({"api.milestone-progress.v1", "api.timer-editorial.v1"}),
                     Wire(valid_offer, {})),
                 render(200, json, ok_both));
    }
    void N04_unknown_and_other_versions_skipped() {
        QCOMPARE(
            run(profile({}), Wire(offer(R"(["example.v9","api.v1","reference.v1"])", "[]"), {})),
            render(200, json, ok_none));
    }
    void N05_reference_only_is_incompatible() {
        QCOMPARE(run(profile({}), Wire(offer(R"(["reference.v1"])", "[]"), {})),
                 render(409, upgrade, failure("incompatible_version")));
    }
    void N06_version_before_capability() {
        QCOMPARE(run(profile({}),
                     Wire(offer(R"(["example.v9"])", R"(["example.unregistered.v1"])"), {})),
                 render(409, upgrade, failure("incompatible_version")));
    }
    void N07_disabled_api_v1_is_incompatible() {
        QCOMPARE(run(profile({}, false), Wire(valid_offer, {})),
                 render(409, upgrade, failure("incompatible_version")));
    }
    void N08_unregistered_required_capability() {
        QCOMPARE(
            run(profile({}), Wire(offer(R"(["api.v1"])", R"(["example.unregistered.v1"])"), {})),
            render(422, upgrade, failure("unsupported_capability")));
    }
    void N09_registered_not_enabled_capability() {
        QCOMPARE(
            run(profile({}), Wire(offer(R"(["api.v1"])", R"(["api.milestone-progress.v1"])"), {})),
            render(422, upgrade, failure("unsupported_capability")));
    }
    void N10_enabled_required_capability() {
        QCOMPARE(run(profile({"api.timer-editorial.v1"}),
                     Wire(offer(R"(["api.v1"])", R"(["api.timer-editorial.v1"])"), {})),
                 render(200, json, ok_timer));
    }
    void N11_unregistered_enabled_entry_refused() {
        const std::vector<std::string_view> enabled{"example.unregistered.v1"};
        const auto made = an::make_profile(true, enabled, origin);
        QVERIFY(std::holds_alternative<an::ProfileFailure>(made));
        QCOMPARE(std::get<an::ProfileFailure>(made), an::ProfileFailure::unregistered);
    }
    void N12_duplicate_enabled_entry_refused() {
        const std::vector<std::string_view> enabled{"api.timer-editorial.v1",
                                                    "api.timer-editorial.v1"};
        const auto made = an::make_profile(true, enabled, origin);
        QVERIFY(std::holds_alternative<an::ProfileFailure>(made));
        QCOMPARE(std::get<an::ProfileFailure>(made), an::ProfileFailure::duplicate);
    }
    void N13_duplicate_key_is_invalid_json() {
        const auto body =
            R"({"supported_versions":["api.v1"],"supported_versions":["api.v1"],"required_capabilities":[]})";
        QCOMPARE(run(profile({}), Wire(body, {})), render(400, json, failure("invalid_json")));
    }
    void N14_closed_schema() {
        const auto expected = render(400, json, failure("invalid_primitive"));
        QCOMPARE(
            run(profile({}),
                Wire(R"({"supported_versions":["api.v1"],"required_capabilities":[],"x":1})", {})),
            expected);
        QCOMPARE(run(profile({}), Wire(R"({"supported_versions":["api.v1"]})", {})), expected);
        QCOMPARE(
            run(profile({}), Wire(R"({"supported_versions":[1],"required_capabilities":[]})", {})),
            expected);
    }
    void N15_first_excess_is_resource_limit() {
        const auto expected = render(413, json, failure("resource_limit"));
        std::string padded(valid_offer);
        padded.resize(4097, ' '); // trailing JSON whitespace: the body itself is valid
        QCOMPARE(run(profile({}), Wire(padded, {})), expected);
        std::string versions = "[\"api.v1\"";
        for (int i = 2; i <= 16; ++i)
            versions += ",\"example.v" + std::to_string(i) + "\"";
        // Control: sixteen offered versions are within the bound.
        QCOMPARE(run(profile({}), Wire(offer(versions + "]", "[]"), {})),
                 render(200, json, ok_none));
        QCOMPARE(run(profile({}), Wire(offer(versions + ",\"example.v17\"]", "[]"), {})), expected);
    }
    void N16_invalid_utf8_is_invalid_encoding() {
        QCOMPARE(run(profile({}), Wire(std::string_view("\x7B\xFF\x7D", 3), {})),
                 render(400, json, failure("invalid_encoding")));
    }
    void N17_public_marker() {
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"X-Subathon-CSRF", "2"}})),
                 render(403, json, failure("not_authorized")));
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"X-Subathon-CSRF", "1"}})),
                 render(200, json, ok_none));
    }
    void N18_public_origin() {
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"Origin", "https://other.example"}})),
                 render(403, json, failure("not_authorized")));
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"Origin", "https://subathon.example"}})),
                 render(200, json, ok_none));
        QCOMPARE(run(profile({}), Wire(valid_offer, {})), render(200, json, ok_none));
    }
    void N19_correlation_echo() {
        QCOMPARE(
            run(profile({}),
                Wire(offer(R"(["reference.v1"])", "[]"), {{"X-Subathon-Correlation-Id", "0a1b"}})),
            render(409, upgrade, R"({"code":"incompatible_version","correlation_id":"0a1b"})"));
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"X-Subathon-Correlation-Id", "0a1b"}})),
                 render(200, with(json, "X-Subathon-Correlation-Id", "0a1b"), ok_none));
    }
    void N20_uppercase_correlation_refused() {
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"X-Subathon-Correlation-Id", "0A1B"}})),
                 render(400, json, failure("invalid_primitive")));
    }
    void N21_representation() {
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"Content-Type", "text/plain"}}, false)),
                 render(415, json, failure("invalid_primitive")));
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"Accept", "text/html"}})),
                 render(406, json, failure("invalid_primitive")));
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"Content-Encoding", "gzip"}})),
                 render(415, json, failure("invalid_primitive")));
    }
    void N22_incidental_credential_ignored() {
        QCOMPARE(run(profile({}), Wire(valid_offer, {{"Authorization", "Bearer example-token"}})),
                 render(200, json, ok_none));
    }
    void N23_body_scan_before_origin() {
        QCOMPARE(run(profile({}),
                     Wire(R"({"supported_versions":)", {{"Origin", "https://other.example"}})),
                 render(400, json, failure("invalid_json")));
    }
};

QTEST_GUILESS_MAIN(NegotiationTests)
#include "negotiation_tests.moc"
