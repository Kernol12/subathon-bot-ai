// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560) N rows W05 and W06: the cookie pair bound and the complete application semantic
// request bound of reference-http-v1 (RH) §4 on the reference GET (wire_fixture.hpp). Sizes are
// counted here by the RH §4 formula over the exact fields the request carries.
#include "wire_fixture.hpp"

using namespace api010;
using namespace api010::wire;

namespace {
QByteArray bytes_of(const std::string &s) { return QByteArray::fromStdString(s); }
const std::string bearer_z = s3::bearer(s3::token_z());

// `count` unrelated cookie pairs c1=1; c2=1; ...; the pair at `malformed` (1-based) has no '='.
std::string cookies(int count, int malformed = 0) {
    std::string out = "Cookie: ";
    for (int i = 1; i <= count; ++i) {
        if (i > 1)
            out += "; ";
        out += "c" + std::to_string(i) + (i == malformed ? "" : "=1");
    }
    return out + "\r\n";
}

// RH §4: method + target + 12 + H + body, H = 2 + sum(name + value + 4) over every field
// occurrence the application listener receives: Host, the given fields, Connection and the
// four edge-added fields of s3::request.
std::size_t semantic_size(std::string_view method, std::string_view target,
                          const std::vector<std::pair<std::string, std::string>> &fields) {
    std::vector<std::pair<std::string, std::string>> all{{"Host", "timer.example"}};
    all.insert(all.end(), fields.begin(), fields.end());
    for (const auto &f :
         std::vector<std::pair<std::string, std::string>>{{"Connection", "close"},
                                                          {"Via", "1.1 Caddy"},
                                                          {"X-Forwarded-For", "127.0.0.1"},
                                                          {"X-Forwarded-Host", "timer.example"},
                                                          {"X-Forwarded-Proto", "https"}})
        all.push_back(f);
    std::size_t h = 2;
    for (const auto &[name, value] : all)
        h += name.size() + value.size() + 4;
    return method.size() + target.size() + 12 + h;
}
// A Bearer GET whose complete semantic size is exactly `size`, padded by one X-Pad field.
std::string sized_get(std::size_t size) {
    const std::vector<std::pair<std::string, std::string>> base{
        {"Authorization", "Bearer " + s3::token_z()}, {"X-Pad", ""}};
    const auto without = semantic_size("GET", timer, base);
    require(size > without, "FIXTURE: pad length");
    const std::string pad(size - without, 'a');
    require(semantic_size("GET", timer, {base[0], {"X-Pad", pad}}) == size,
            "FIXTURE: independent semantic size");
    return s3::request("GET", timer, bearer_z + "X-Pad: " + pad + "\r\n");
}
} // namespace

class WireLimitsTests final : public QObject {
    Q_OBJECT
  private slots:
    // W05 (RH l.336 H10): a malformed pair before the 65th → 400 invalid_primitive; 65
    // well-formed pairs → 431 resource_limit. Control: 64 well-formed pairs → 200.
    void w05_cookie_pairs() {
        WireHost live;
        QCOMPARE(bytes_of(live.get(cookies(64))), bytes_of(ok(standard_body)));
        QCOMPARE(bytes_of(live.get(cookies(65, 10))), bytes_of(invalid_primitive));
        QCOMPARE(bytes_of(live.get(cookies(65))), bytes_of(s3::header_limit));
    }
    // W06 (RH l.344 H18, l.385–386): complete semantic request 4096 → 200; 4097 → 431.
    void w06_semantic_request_bound() {
        WireHost live;
        QCOMPARE(bytes_of(live.send(sized_get(4096))), bytes_of(ok(standard_body)));
        QCOMPARE(bytes_of(live.send(sized_get(4097))), bytes_of(s3::header_limit));
    }
};

QTEST_GUILESS_MAIN(WireLimitsTests)
#include "wire_limits_tests.moc"
