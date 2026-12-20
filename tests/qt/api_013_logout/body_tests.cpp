// SPDX-License-Identifier: GPL-3.0-or-later
// #1463 body rows B01–B08: refused logout bodies (LG §2: LogoutRequest is exactly `{}`). The
// bounded phase-4 scan and closed body check run before the route guard (LG l.32–34). Each row
// is one call with exactly one changed input and its positive control (fixture.hpp refusal).
// Expected values from LG, RH and BF, never from the code.
#include "fixture.hpp"

using namespace api013logout;

namespace {
const std::string invalid_json = s3::failure("HTTP/1.1 400 Bad Request", "invalid_json");
const std::string invalid_encoding = s3::failure("HTTP/1.1 400 Bad Request", "invalid_encoding");
// BF l.1115–1117: the fixed 413 control literal (72 bytes).
constexpr auto fixed_413 =
    "HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"sv;
static_assert(fixed_413.size() == 72);
} // namespace

class BodyTests final : public QObject {
    Q_OBJECT
  private slots:
    // B01, B02 (LG l.48–49, l.140): an extra member or a wrong body type → invalid_primitive.
    void b01_extra_member_is_400() {
        LogoutHost live;
        refusal(live, Post{}.with_body(R"({"a":1})"), invalid_primitive);
    }
    void b02_array_body_is_400() {
        LogoutHost live;
        refusal(live, Post{}.with_body("[]"), invalid_primitive);
    }
    // B03, B04 (LG l.139, RH l.82, l.272–274): JSON syntax or an empty body → invalid_json.
    void b03_unclosed_object_is_400() {
        LogoutHost live;
        refusal(live, Post{}.with_body("{"), invalid_json);
    }
    void b04_empty_body_is_400() {
        LogoutHost live;
        refusal(live, Post{}.with_body(""), invalid_json);
    }
    // B05 (LG l.138): an invalid UTF-8 byte in a key → invalid_encoding.
    void b05_invalid_utf8_is_400() {
        LogoutHost live;
        refusal(live, Post{}.with_body("{\"\xff\":1}"), invalid_encoding);
    }
    // B06 (RH l.256–258, BF l.770–773; 1463.2 Q5): a 4097-byte JSON body → the fixed 413.
    void b06_body_over_4096_is_413() {
        LogoutHost live;
        const std::string body = "{\"a\":\"" + std::string(4097 - 8, 'a') + "\"}";
        require(body.size() == 4097, "FIXTURE: body length");
        refusal(live, Post{}.with_body(body), std::string(fixed_413));
    }
    // B07, B08 (LG l.32–34, l.74): the body check runs before the guard and the credential.
    void b07_body_before_origin_guard() {
        LogoutHost live;
        refusal(live,
                Post{}
                    .with_extra("Origin: " + std::string(s3::origin) + "\r\n")
                    .with_body(R"({"a":1})"),
                invalid_primitive);
    }
    void b08_body_before_credential() {
        LogoutHost live;
        refusal(live, Post{}.with_auth("").with_body(R"({"a":1})"), invalid_primitive);
    }
};

QTEST_GUILESS_MAIN(BodyTests)
#include "body_tests.moc"
