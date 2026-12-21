// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake_fixture.hpp"

// Session contract D3-D7, D11-D12, D15 and authorization state §5.
// Keep the grant, driver and fake HTTP on one dedicated authorization thread.
using namespace api009a4;
namespace {
template <class Body> bool scenario(Body body) {
    bool result = false;
    std::exception_ptr error;
    std::unique_ptr<QThread> thread(QThread::create([&] {
        try {
            Script s;
            result = body(s) && s.valid && !s.delivered;
            s.driver->stop();
        } catch (...) {
            error = std::current_exception();
        }
    }));
    thread->start();
    thread->wait();
    if (error) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception &e) {
            QTest::qFail(e.what(), __FILE__, __LINE__);
        }
    }
    return result;
}
bool ordered(Script &s) {
    s.welcome();
    auto r = s.driver->report();
    auto p = std::get_if<TwitchReport>(&r);
    return p && p->connector.connection == ConnectorConnection::connected && p->generation == 1 &&
           s.registered == scopes && s.checked >= 4 && s.opened == std::vector<std::uint64_t>{1} &&
           s.closed.empty() && s.creates == types && p->connector.gap == ConnectorGap::none;
}
bool loss(Script &s) {
    s.welcome();
    s.send(ws::Closed{1, {1001, {}, {}}});
    auto r = s.driver->report();
    auto p = std::get_if<TwitchReport>(&r);
    return p && s.creates == types &&
           p->connector.connection == ConnectorConnection::disconnected && !p->stream_online &&
           p->connector.gap == ConnectorGap::unrecoverable &&
           p->connector.capabilities.feature_support(ConnectorFeature::gap_replay) ==
               ConnectorSupport::unsupported &&
           p->gaps.size() == 1 && p->gaps[0].open && p->gaps[0].reason == es::GapReason::closed &&
           p->gaps[0].start_utc_ms == 1000 && p->gaps[0].close_code == 1001 &&
           p->gaps[0].types.size() == 4 && !p->dropped && s.closed.empty() && s.deadline == 1000;
}
bool timeoutRetry(Script &s) {
    s.advance(9999);
    if (!s.closed.empty())
        return false;
    s.advance(10000);
    auto r = s.driver->report();
    auto p = std::get_if<TwitchReport>(&r);
    if (!p || p->connector.gap != ConnectorGap::unknown || !p->gaps.empty() ||
        s.closed != std::vector<std::uint64_t>{1} || s.deadline != 11000)
        return false;
    s.advance(10999);
    if (s.opened.size() != 1)
        return false;
    s.advance(11000);
    return s.creates.empty() && s.opened == std::vector<std::uint64_t>{1, 2};
}
bool mismatch(Script &s) {
    s.unauthorized = true;
    s.welcome();
    auto &h = s.h;
    if (s.creates.empty() || s.creates.front() != types.front() ||
        s.rejected != std::vector<std::uint64_t>{1} || !h.auth->lease_current(role, 1) ||
        auth::ended(h, 1, role) || !s.ended)
        return false;
    auto &reply = h.http.validate_by_token.at(auth::broadcaster_u100.access).body;
    reply.replace(reply.find("u-100"), 5, "u-900");
    h.http.reply(auth::Endpoint::revoke, 200, "{}");
    const auto at = h.events.size();
    h.auth->maintain();
    if (!auth::ended(h, 1, role))
        return false;
    s.ended(1);
    auth::settle(h);
    s.advance(1000);
    auto r = s.driver->report();
    auto p = std::get_if<TwitchReport>(&r);
    const auto health = h.auth->health(role);
    return p && !p->generation && !s.deadline && s.opened.size() == 1 &&
           s.closed == std::vector<std::uint64_t>{1} && health.generation == 2 &&
           health.reason == twitch::ReauthorizationReason::rejected &&
           auth::revoked_after_clean_load(h, at, "stage", auth::broadcaster_u100.access);
}
} // namespace
class TwitchTests final : public QObject {
    Q_OBJECT
  private slots:
    void C03a_ordered_enable() { QVERIFY(scenario(ordered)); }
    void C03b_established_loss() { QVERIFY(scenario(loss)); }
    void C03c_welcome_timeout() { QVERIFY(scenario(timeoutRetry)); }
    void C03d_rejected_then_mismatch() { QVERIFY(scenario(mismatch)); }
};
QTEST_GUILESS_MAIN(TwitchTests)
#include "twitch_tests.moc"
