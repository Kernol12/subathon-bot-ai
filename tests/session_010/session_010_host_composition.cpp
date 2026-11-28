// SPDX-License-Identifier: GPL-3.0-or-later
#include "session_host_fixture.hpp"

namespace session_host_test {
namespace {
constexpr auto unavailable = 503;
constexpr auto ok = 200;

void expect_prepared(const si::Handoff &handoff, std::string_view revision,
                     std::uint16_t client_port) {
    auto *transport = prepared(handoff);
    ASSERT_NE(transport, nullptr);
    ASSERT_NE(handoff.provenance.pin, nullptr);
    EXPECT_EQ(handoff.provenance.pin->reference, revision);
    EXPECT_EQ(transport->policy_revision_ref, revision);
    EXPECT_EQ(transport->transport, AccountTransportKind::desktop_bearer);
    EXPECT_TRUE(std::ranges::equal(transport->digest, digest_z));
    EXPECT_STREQ(handoff.provenance.peer_address.data(), "127.0.0.1");
    EXPECT_EQ(handoff.provenance.peer_port, client_port);
    EXPECT_NE(handoff.provenance.connection, 0U);
    EXPECT_NE(handoff.provenance.sequence, 0U);
}

struct Supplier {
    unsigned calls = 0;
    unsigned effects = 0;
    unsigned disclosures = 0;
    int execute(QtOwner &owner, const si::Handoff &handoff) {
        EXPECT_EQ(QThread::currentThread(), owner.lifetime.thread());
        return host::execute(*owner.policy, handoff, [&](const si::Handoff &) {
            ++calls;
            ++effects;
            ++disclosures;
        });
    }
    void expect_untouched() const {
        EXPECT_EQ(calls, 0U);
        EXPECT_EQ(effects, 0U);
        EXPECT_EQ(disclosures, 0U);
    }
};

TEST(SessionHostS4, PairsTwoOwnersAndRetiresOnlyItsOwnProducer) {
    QtApplication qt;
    QtOwner a(11), b(12);
    ASSERT_NE(a.policy, nullptr);
    ASSERT_NE(b.policy, nullptr);
    const auto a_pin = a.publish();
    const auto b_pin = b.publish();
    ASSERT_NE(a_pin, nullptr);
    ASSERT_NE(b_pin, nullptr);
    EXPECT_EQ(a_pin->reference, "g1");
    EXPECT_EQ(b_pin->reference, "g1");
    EXPECT_EQ(a.policy->acquire(), a_pin);
    EXPECT_EQ(b.policy->acquire(), b_pin);

    auto crossed = host::compose_policy(a.lifetime, a.identity, a.producer, b.producer);
    if (crossed) {
        // Exercise a foreign producer that can acknowledge the exact attempt.
        // An unavailable acknowledgment alone would not observe Host pairing.
        EXPECT_FALSE(b.publish_with(*crossed, reference_facts(), nullptr, false, false))
            << "foreign readiness producer published a Host snapshot";
        EXPECT_FALSE(crossed->acquire());
    }

    host::retire(a.producer, nullptr);
    EXPECT_FALSE(a.policy->is_current(a_pin));
    EXPECT_FALSE(a.policy->acquire());
    EXPECT_TRUE(b.policy->is_current(b_pin));
    EXPECT_EQ(b.policy->acquire(), b_pin);
}

TEST(SessionHostS4, RefusedColdInstallDoesNotRegisterListeners) {
    QtApplication qt;
    QtOwner a(11);
    LiveFoundation f(a, false, LiveFoundation::Install::after_registration);
    EXPECT_FALSE(f.composed);
    EXPECT_EQ(f.registration_attempts, 0U)
        << "composition tried to register listeners despite failed binding installation";
    ASSERT_NE(f.publish(), nullptr); // The policy alone must not admit the account request.
    f.start();
    f.send(0);
    ASSERT_TRUE(f.wait([&] { return f.requests == 1; }));
    qt.drain(a.lifetime);
    EXPECT_EQ(crypto_calls.load(), 0U);
    EXPECT_EQ(f.queue_calls, 0U);
    EXPECT_TRUE(f.received.empty());
    f.close_client(0);
    f.stop();
}

TEST(SessionHostS4, SameGenerationDoesNotGiveAnotherOwnerAuthority) {
    QtApplication qt;
    QtOwner a(11), b(12);
    const auto a_pin = a.publish();
    ASSERT_NE(a_pin, nullptr);
    LiveFoundation f(b);
    ASSERT_TRUE(f.composed);
    const auto b_pin = f.publish();
    ASSERT_NE(b_pin, nullptr);
    ASSERT_EQ(a_pin->reference, b_pin->reference);
    f.start();

    f.send(0);
    ASSERT_TRUE(f.wait([&] { return f.requests == 1; }));
    qt.drain(b.lifetime);
    ASSERT_EQ(f.received.size(), 1U);
    expect_prepared(f.received[0], "g1", f.client_ports[0]);
    Supplier crossed;
    EXPECT_EQ(crossed.execute(a, f.received[0]), unavailable);
    crossed.expect_untouched();

    f.close_client(0);
    ASSERT_TRUE(f.wait([&] { return f.removals == 1; }));
    f.send(1);
    ASSERT_TRUE(f.wait([&] { return f.requests == 2; }));
    qt.drain(b.lifetime);
    ASSERT_EQ(f.received.size(), 2U);
    expect_prepared(f.received[1], "g1", f.client_ports[1]);
    Supplier control;
    EXPECT_EQ(control.execute(b, f.received[1]), ok);
    EXPECT_EQ(control.calls, 1U);
}

TEST(SessionHostS4, RetiredOwnerRefusesPinnedExecutionAndNewAdmission) {
    QtApplication qt;
    QtOwner a(11), b(12);
    auto other = b.publish();
    ASSERT_NE(other, nullptr);
    LiveFoundation f(a);
    ASSERT_TRUE(f.composed);
    ASSERT_NE(f.publish(), nullptr);
    f.start();
    f.send(0);
    ASSERT_TRUE(f.wait([&] { return f.requests == 1; }));
    qt.drain(a.lifetime);
    ASSERT_EQ(f.received.size(), 1U);
    expect_prepared(f.received[0], "g1", f.client_ports[0]);
    f.close_client(0);
    ASSERT_TRUE(f.wait([&] { return f.removals == 1; }));

    f.retire_producer();
    Supplier retired;
    EXPECT_EQ(retired.execute(a, f.received[0]), unavailable);
    retired.expect_untouched();
    EXPECT_EQ(b.policy->acquire(), other);
    EXPECT_TRUE(b.policy->is_current(other));

    const auto calls = crypto_calls.load();
    f.send(1);
    ASSERT_TRUE(f.wait([&] { return f.requests == 2 || f.removals == 2; }));
    qt.drain(a.lifetime);
    EXPECT_EQ(crypto_calls.load(), calls);
    if (f.received.size() > 1)
        EXPECT_EQ(failure(f.received.back()), AccountTransportFailure::ingress_unavailable);
}

TEST(SessionHostS4, ChangedGenerationRejectsPinnedRequestWithoutRebinding) {
    QtApplication qt;
    QtOwner a(11);
    LiveFoundation f(a);
    ASSERT_TRUE(f.composed);
    ASSERT_NE(f.publish(), nullptr);
    f.start();
    f.send(0);
    ASSERT_TRUE(f.wait([&] { return f.requests == 1; }));
    qt.drain(a.lifetime);
    ASSERT_EQ(f.received.size(), 1U);
    expect_prepared(f.received[0], "g1", f.client_ports[0]);
    f.close_client(0);
    ASSERT_TRUE(f.wait([&] { return f.removals == 1; }));

    auto facts = reference_facts();
    facts.logging = 2;
    const auto g2 = f.publish(facts);
    ASSERT_NE(g2, nullptr);
    ASSERT_EQ(g2->reference, "g2");
    Supplier stale;
    EXPECT_EQ(stale.execute(a, f.received[0]), unavailable);
    stale.expect_untouched();
    expect_prepared(f.received[0], "g1", f.client_ports[0]);

    f.send(1);
    ASSERT_TRUE(f.wait([&] { return f.requests == 2; }));
    qt.drain(a.lifetime);
    ASSERT_EQ(f.received.size(), 2U);
    expect_prepared(f.received[1], "g2", f.client_ports[1]);
    Supplier fresh;
    EXPECT_EQ(fresh.execute(a, f.received[1]), ok);
    EXPECT_EQ(fresh.calls, 1U);
}

struct IdentityCase {
    const char *name;
    sp::Identity sp::Facts::*member;
    sp::Identity value;
};
class IdentityRefusal : public ::testing::TestWithParam<IdentityCase> {};

TEST_P(IdentityRefusal, RefusesInitialSnapshotBeforeAdmission) {
    QtApplication qt;
    QtOwner a(11);
    LiveFoundation f(a);
    ASSERT_TRUE(f.composed);
    auto facts = reference_facts();
    facts.*GetParam().member = GetParam().value;
    EXPECT_EQ(f.publish(facts), nullptr);

    f.start();
    f.send(0);
    ASSERT_TRUE(f.wait([&] { return f.requests > 0 || f.removals > 0; }));
    qt.drain(a.lifetime);
    EXPECT_EQ(crypto_calls.load(), 0U);
    for (const auto &handoff : f.received)
        EXPECT_EQ(failure(handoff), AccountTransportFailure::ingress_unavailable);
}

TEST_P(IdentityRefusal, RefusesReplacementSnapshotBeforeAdmission) {
    QtApplication qt;
    QtOwner a(11);
    LiveFoundation f(a);
    ASSERT_TRUE(f.composed);
    ASSERT_NE(f.publish(), nullptr);
    f.start();
    f.send(0);
    ASSERT_TRUE(f.wait([&] { return f.requests == 1; }));
    qt.drain(a.lifetime);
    ASSERT_EQ(f.received.size(), 1U);
    expect_prepared(f.received[0], "g1", f.client_ports[0]);
    f.close_client(0);
    ASSERT_TRUE(f.wait([&] { return f.removals == 1; }));

    auto facts = reference_facts();
    facts.*GetParam().member = GetParam().value;
    const auto field = GetParam().member;
    const bool drain_required = field == &sp::Facts::foundation || field == &sp::Facts::native_abi;
    EXPECT_EQ(f.publish(facts, drain_required), nullptr);
    EXPECT_FALSE(a.policy->acquire());
    const auto calls = crypto_calls.load();
    f.send(1);
    ASSERT_TRUE(f.wait([&] { return f.requests == 2 || f.removals == 2; }));
    qt.drain(a.lifetime);
    EXPECT_EQ(crypto_calls.load(), calls);
    if (f.received.size() > 1)
        EXPECT_EQ(failure(f.received.back()), AccountTransportFailure::ingress_unavailable);
}

INSTANTIATE_TEST_SUITE_P(
    S4, IdentityRefusal,
    ::testing::Values(IdentityCase{"CrossedFoundation", &sp::Facts::foundation, 2},
                      IdentityCase{"UnknownFoundation", &sp::Facts::foundation, 3},
                      IdentityCase{"ZeroFoundation", &sp::Facts::foundation, 0},
                      IdentityCase{"CrossedAbi", &sp::Facts::native_abi, 2},
                      IdentityCase{"UnknownAbi", &sp::Facts::native_abi, 3},
                      IdentityCase{"ZeroAbi", &sp::Facts::native_abi, 0},
                      IdentityCase{"CrossedGrammar", &sp::Facts::forwarding_grammar, 2},
                      IdentityCase{"UnknownGrammar", &sp::Facts::forwarding_grammar, 3},
                      IdentityCase{"ZeroGrammar", &sp::Facts::forwarding_grammar, 0}),
    [](const auto &entry) { return entry.param.name; });

TEST(SessionHostS4, CleanReleaseQueuesExactlyOneTypedHandoff) {
    QtApplication qt;
    QtOwner a(11);
    LiveFoundation f(a);
    ASSERT_TRUE(f.composed);
    ASSERT_NE(f.publish(), nullptr);
    f.start();
    f.send(0);
    ASSERT_TRUE(f.wait([&] { return f.requests == 1; }));
    EXPECT_EQ(f.target_wipes_during_release, 1U);
    EXPECT_EQ(f.queue_calls, 1U);
    EXPECT_TRUE(f.queued_after_release);
    EXPECT_TRUE(f.queue_posted);
    EXPECT_TRUE(f.received.empty());
    qt.drain(a.lifetime);
    ASSERT_EQ(f.received.size(), 1U);
    expect_prepared(f.received[0], "g1", f.client_ports[0]);
    f.stop();
    EXPECT_TRUE(f.wire_clean);
    EXPECT_TRUE(f.logs_clean);
}

struct CleanupCase {
    const char *name;
    LiveFoundation::Ending ending;
    bool fail_wipe;
};
class CleanupRefusal : public ::testing::TestWithParam<CleanupCase> {};
TEST_P(CleanupRefusal, PreparedRequestNeverEntersQueueAfterCleanupRefusal) {
    QtApplication qt;
    QtOwner a(11);
    const auto &test = GetParam();
    LiveFoundation f(a, test.fail_wipe);
    ASSERT_TRUE(f.composed);
    ASSERT_NE(f.publish(), nullptr);
    f.ending = test.ending;
    f.start();
    f.send(0);
    ASSERT_TRUE(f.wait([&] { return f.requests == 1; }));
    EXPECT_EQ(crypto_calls.load(), 1U) << "real request never prepared";
    if (test.fail_wipe)
        EXPECT_EQ(f.target_wipes_during_release, 1U) << "release never attempted target wipe";
    EXPECT_EQ(f.queue_calls, 0U);
    qt.drain(a.lifetime);
    EXPECT_TRUE(f.received.empty());
    ASSERT_TRUE(f.wait([&] { return f.removals == 1; }));
    f.stop();
    EXPECT_EQ(f.quarantined, test.fail_wipe);
}

INSTANTIATE_TEST_SUITE_P(
    S4, CleanupRefusal,
    ::testing::Values(CleanupCase{"FailedTargetWipe", LiveFoundation::Ending::clean, true},
                      CleanupCase{"Cancelled", LiveFoundation::Ending::cancel, false},
                      CleanupCase{"Stopped", LiveFoundation::Ending::stop, false},
                      CleanupCase{"Disconnected", LiveFoundation::Ending::disconnect, false}),
    [](const auto &entry) { return entry.param.name; });
} // namespace
} // namespace session_host_test
