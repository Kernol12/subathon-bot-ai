// SPDX-License-Identifier: GPL-3.0-or-later
// #1127 (API-013-NATIVE): the restricted-material rows (advisor 1127.2 Q5 = A): malformed or
// over-limit AUTH request heads carrying the canary, refused at the head before any capture copy.
// HC31 31.8 and 31.9 (C:621) and the head part of HC37 37.6 (C:627 "whole frame overage", AC C07
// bounds per 1127.4 point 5). All are characterisation rows (1127.4 point 2), each with its
// positive control: the receive owner held the canary before its whole wipe. Expected values
// come from C:480-482 and AC C07, never from the code.
#include "auth_erasure_fixture.hpp"

namespace session_ingress_test::erasure {
namespace {
using R = eo::Region;

// The AUTH route head with `line` as its request line and `extra` header lines, projected through
// the single-hop edge, then a TG body.
std::string head_request(std::string_view line, std::string_view extra) {
    const auto body = tg::tg_body("alice", "synthetic-pw");
    std::string head(line);
    head.append("\r\nHost: timer.example\r\nOrigin: https://timer.example\r\n"
                "X-Subathon-CSRF: 1\r\n");
    head.append(extra).append("Content-Length: ").append(std::to_string(body.size()));
    head.append("\r\n\r\n");
    return upstream(head).append(body);
}
const std::string line = "POST /api/auth/v1/sign-in HTTP/1.1";
// 31.8: a header field whose name is not a token, carrying the canary in its value.
std::string bad_field() { return head_request(line, "X Note: " + std::string(canary) + "\r\n"); }
// 31.9: a target carrying the canary in a query, which no route admits.
std::string bad_target() {
    return head_request("POST /api/auth/v1/sign-in?" + std::string(canary) + " HTTP/1.1", {});
}
// 37.6: nine fields of 3700 value bytes, semantic bytes over 32768 (AC C07), the canary first.
std::string fields_over() {
    std::string extra = "X-Note: " + std::string(canary) + "\r\n";
    for (int i = 0; i < 9; ++i)
        extra.append("X-Pad-")
            .append(std::to_string(i))
            .append(": ")
            .append(3700, 'p')
            .append("\r\n");
    return head_request(line, extra);
}
// 37.6: a 2049-byte target (over 2048) that begins with the canary.
std::string target_over() {
    std::string target = "/" + std::string(canary);
    target.append(2049 - target.size(), 't');
    return head_request("POST " + target + " HTTP/1.1", {});
}

enum class Head { field, target, fields_total, target_2049 };
class HeadRefused : public ::testing::TestWithParam<Head> {};
// The peer is closed before any visit: no request, no hook, no job post. Every capture slot is
// wiped whole with all-zero contents (no copy), the body slot too, and the receive owner (control:
// it held the canary) is wiped whole.
TEST_P(HeadRefused, WipesWholeNoCopy) {
    Rig f;
    const Head kind = GetParam();
    f.send(0, kind == Head::field          ? bad_field()
              : kind == Head::target       ? bad_target()
              : kind == Head::fields_total ? fields_over()
                                           : target_over());
    (void)f.through_eof(0);
    ASSERT_TRUE(f.removed(0)) << "the peer was not closed";
    EXPECT_EQ(f.requests(), 0U);
    EXPECT_EQ(f.grammar->measured.load(), 0U);
    EXPECT_EQ(f.port->calls.load(), 0U);
    EXPECT_TRUE(f.posts.empty());
    const auto w = f.wipes_of(0);
    EXPECT_TRUE(whole(w, R::field_records, records_bytes));
    EXPECT_TRUE(whole(w, R::field_arena, arena_bytes));
    EXPECT_TRUE(whole(w, R::method, method_bytes));
    EXPECT_TRUE(whole(w, R::target, target_bytes));
    for (const auto r : {R::field_arena, R::method, R::target})
        EXPECT_TRUE(never_copied(w, r)) << "region " << static_cast<int>(r) << " was copied";
    EXPECT_TRUE(held_canary(w, R::receive)) << "control: the receive owner held the canary";
    EXPECT_TRUE(whole(w, R::receive, receive_bytes));
    f.stop();
    EXPECT_TRUE(f.logs_clean);
    EXPECT_TRUE(f.wire_clean);
    EXPECT_FALSE(f.overflow);
}
std::string head_name(const ::testing::TestParamInfo<Head> &p) {
    const char *names[] = {"Row31_8Field", "Row31_9Target", "Row37_6FieldsTotal",
                           "Row37_6Target2049"};
    return names[static_cast<int>(p.param)];
}
INSTANTIATE_TEST_SUITE_P(Characterisation, HeadRefused,
                         ::testing::Values(Head::field, Head::target, Head::fields_total,
                                           Head::target_2049),
                         head_name);
} // namespace
} // namespace session_ingress_test::erasure
