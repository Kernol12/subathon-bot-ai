// SPDX-License-Identifier: GPL-3.0-or-later
// DEPLOYMENT-007 (#593) I23: Via occurrences at the SESSION-010 ingress, opt-in red
// before the single-Via check widens (advisor 592.2, ruling 593.2 Q3). Rule: count
// every Via; the LAST Via must be exactly `1.1 Caddy`; no uniqueness; earlier values
// are unrestricted, retained and counted, with no trust or discount (AI l.420, ST
// l.172, l.593). Projections are the literal sizes: base149 + forwarding87 + Via16
// (fixture `forwarding`) + 17 per incoming `Via: 1.0 edge-a`-sized line. Kept out of
// UpstreamProjection so the required session-010-s3 count stays 37.
#include "ingress_fixture.hpp"

namespace session_ingress_test {
namespace {
using Failure = AccountTransportFailure;

// The fixture vector without its leading `Via: 1.1 Caddy` line (87 bytes).
constexpr auto forwarding_only = forwarding.substr(16);
static_assert(forwarding_only.size() == 87 && fx::desktop.size() == 149);

// The desktop control with `before` lines ahead of the vector, the vector's Via line
// replaced by `last_via` (empty: none), and `after` lines behind it.
std::string literal(std::string_view before, std::string_view last_via,
                    std::string_view after = {}) {
    std::string out(fx::desktop.substr(0, fx::desktop.size() - 2));
    return out.append(before).append(last_via).append(forwarding_only).append(after).append("\r\n");
}

struct Row {
    const char *name;
    std::string raw;
    std::size_t fields;
    std::size_t projection; // independently: 149 + the listed line sizes
    bool prepares;
};
constexpr auto by_name = [](const auto &param) { return std::string(param.param.name); };
constexpr auto caddy = "Via: 1.1 Caddy\r\n"sv;   // 16
constexpr auto edge_a = "Via: 1.0 edge-a\r\n"sv; // 17
constexpr auto edge_b = "vIa: 1.1 edge-b\r\n"sv; // 17
constexpr auto pad = "X-Pad: a\r\n"sv;           // 10

class ViaOccurrences : public ::testing::TestWithParam<Row> {};
TEST_P(ViaOccurrences, CountedThenLastViaDecides) {
    const auto &c = GetParam();
    ASSERT_EQ(c.raw.size(), c.projection) << "row literal disagrees with its derivation";
    Ingress f;
    f.connect(0);
    f.client(0).send(c.raw);
    ASSERT_TRUE(f.wait([&] { return f.requests >= 1 || f.removed_count > 0; }));
    ASSERT_EQ(f.handoffs.size(), 1U) << "no handoff for the captured upstream request";
    const auto &h = f.handoffs[0];
    EXPECT_EQ(h.provenance.fields, c.fields);
    EXPECT_EQ(h.provenance.projection, c.projection);
    const auto *p = prepared(h);
    if (c.prepares) {
        ASSERT_NE(p, nullptr) << "Via occurrences refused instead of counted";
        EXPECT_TRUE(std::equal(p->digest.begin(), p->digest.end(), digest_z.begin()));
        EXPECT_EQ(p->transport, AccountTransportKind::desktop_bearer);
        EXPECT_EQ(p->policy_revision_ref, "g1");
        EXPECT_EQ(crypto_calls.load(), 1U);
    } else {
        EXPECT_EQ(p, nullptr);
        EXPECT_EQ(failure(h), Failure::ingress_unavailable);
        EXPECT_EQ(crypto_calls.load(), 0U);
    }
}
INSTANTIATE_TEST_SUITE_P(
    I23, ViaOccurrences,
    ::testing::Values(
        // AI l.420: 149 + 17 + 17 + 16 + 87 = 286, fields 2 + 3 Via + 3 forwarding.
        Row{"I23_286", literal(std::string(edge_a) + std::string(edge_b), caddy), 8, 286, true},
        // Same plus normalized `X-Pad: a` (10): 296, 9 fields.
        Row{"I23_296", literal(std::string(edge_a) + std::string(edge_b) + std::string(pad), caddy),
            9, 296, true},
        // Single-Via control (today's Desktop252): 149 + 16 + 87.
        Row{"SingleVia252", literal({}, caddy), 6, 252, true},
        // 593.2 Q3: an earlier client `Via: 1.1 Caddy` is admitted and counted: 268, 7.
        Row{"EarlierClientCaddy268", literal(caddy, caddy), 7, 268, true},
        // Q3 "earlier values unrestricted", ST l.172 "including empty strings": an
        // earlier empty Via (`Via: ` CRLF = 7) is counted: 149 + 7 + 16 + 87 = 259, 7.
        Row{"EarlierEmptyVia259", literal("Via: \r\n"sv, caddy), 7, 259, true},
        // Q3 "unrestricted": a non-empty earlier value with no protocol shape
        // (`Via: (x)` CRLF = 10) is counted: 149 + 10 + 16 + 87 = 262, 7 fields. Kills a
        // widening that refuses non-protocol earlier values while allowing empty ones.
        Row{"EarlierFreeFormVia262", literal("Via: (x)\r\n"sv, caddy), 7, 262, true},
        // Q3 "count every Via": four occurrences, last `1.1 Caddy`: 149 + 17 + 17 + 17
        // + 16 + 87 = 303, fields 2 + 4 Via + 3 = 9. Kills an invented three-Via cap.
        Row{"FourVia303",
            literal(std::string(edge_a) + std::string(edge_b) + std::string(edge_a), caddy), 9, 303,
            true},
        // Near misses: the last Via is wrong (an otherwise valid earlier Caddy Via does
        // not rescue it), the Caddy Via is absent, or there is no Via at all.
        Row{"LastViaEdgeA269", literal({}, caddy, edge_a), 7, 269, false},
        // A mixed-case name is still a Via occurrence (ST l.172): last is `1.1 edge-b`.
        Row{"LastViaMixedCaseName269", literal({}, caddy, edge_b), 7, 269, false},
        // Whole value only, no comma-list reading (ST l.172 "no comma merge"):
        // `Via: 1.0 edge-a, 1.1 Caddy` CRLF = 28; 149 + 16 + 28 + 87 = 280.
        Row{"LastViaPrefixed280", literal(caddy, "Via: 1.0 edge-a, 1.1 Caddy\r\n"sv), 7, 280,
            false},
        Row{"LastViaLowercase268", literal(caddy, "Via: 1.1 caddy\r\n"sv), 7, 268, false},
        Row{"LastViaVersion268", literal(caddy, "Via: 1.0 Caddy\r\n"sv), 7, 268, false},
        Row{"LastViaSuffix269", literal(caddy, "Via: 1.1 Caddyx\r\n"sv), 7, 269, false},
        Row{"LastViaComment272", literal(caddy, "Via: 1.1 Caddy (x)\r\n"sv), 7, 272, false},
        Row{"CaddyViaAbsent270", literal(std::string(edge_a) + std::string(edge_b), {}), 7, 270,
            false},
        Row{"NoViaAtAll236", literal({}, {}), 5, 236, false}),
    by_name);
} // namespace
} // namespace session_ingress_test
