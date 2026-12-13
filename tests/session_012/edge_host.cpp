// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) T2 real-edge producer, rows RE01-RE09 of case-table-t2-v2 (advisor
// 606.12): the real foundation and SESSION-010 binding, a test-only host Transport over them
// (Q3 a), the api_host Host and the AuthHost with #606's real producer, registered cold with
// the synthetic D1 pair. edge_driver.py runs one row per process behind the pinned Caddy with
// deploy/caddy/caddy.json. Test-only: the route entry (the binding's bodyless GET mapped to
// sign_in, Q1) and the transport callback that calls release, auth_peer and #606's product
// producer step. T1's simulated consumer (one stage, then 200 "env") and password producer.
// Defaults (TB §8): read 1000, callback 1300, admission 1500, request_ms 20000: D 16000, T 16000.
// Protocol: the producer prints "SESSION012_READY <row> http=<port>"; the driver sends one
// request through the edge, then writes 'S'; the producer prints "SESSION012_RESULT <row>
// <token>" and its own assertion decides the exit status.
#include "../qt/session_012/budget_fixture.hpp"
#include "selected_identity.hpp"

#include <drogon/drogon.h>
#include <poll.h>
#include <unistd.h>

#include <cstdio>

using namespace s012;
namespace bh = subathon::server::bounded_http;
namespace ws = subathon::server::native_ws;
namespace identity = account_capture_test::selected_identity;

namespace {
constexpr auto target = std::string_view("/api/reference/v1/timer");
// How the transport callback runs the producer step (606.4 item 1).
enum class Step { in_callback, none, next_turn, helper_thread };
struct Row {
    const char *name;
    std::uint64_t admission_ms = 1500, request_ms = 20000;
    Step step = Step::in_callback;
    const char *expect = nullptr; // the row's own token; nullptr: the driver's scan decides
};

const char *token(const auth::AuthResult<auth::AuthRequestHandle> &r) {
    if (std::holds_alternative<auth::AuthRequestHandle>(r))
        return "admitted";
    if (std::holds_alternative<host::NotImplemented>(r))
        return "not_implemented";
    switch (std::get<AuthFailure>(r)) {
    case AuthFailure::expired:
        return "expired";
    case AuthFailure::unavailable:
        return "unavailable";
    default:
        return "other_refusal";
    }
}

// Reference facts (SESSION-010 S3) with the synthetic D1 pair of T1's fixture.
sp::Facts edge_facts() {
    session_policy_candidate::Facts f;
    f.routes = {{std::string(target), "GET", AccountTransportPurpose::protected_access}};
    f.limits = {64, 4096, 4096, 64, 1024, 4096, 4096};
    f.edge_artifact = pair.artifact;
    f.edge_config = pair.config;
    f.forwarding_grammar = pair.grammar;
    return f;
}

// Test-only Transport: the real foundation on drogon IO0, which is the peers' IO owner.
class EdgeTransport final : public host::Transport {
  public:
    EdgeTransport(const Row &row, std::shared_ptr<Elapsed> clock, sp::Policy &policy)
        : row_(row), clock_(std::move(clock)), policy_(policy) {}
    std::function<void(std::shared_ptr<host::AuthPeer>, si::Handoff)> begin; // Qt
    std::atomic<std::uint16_t> port{0};
    std::atomic<bool> replied{false};
    ws::Limits native{}; // the Host's Options::native

    host::Result<host::StartAccepted> start(host::Ingress &i, std::unique_ptr<ws::Profile> p,
                                            host::StartupObserver ready) override {
        ingress_ = &i;
        profile_ = std::move(p);
        // Native peers as the Host's own native profile (Options::native), as the shipped
        // transport composes them; one HTTP peer.
        const auto n = native.connections + native.incomplete_upgrades;
        auto created =
            bh::create({1 + n, 1, n, 1, 1, 8192, 4096, 5000, 5000, row_.request_ms, 5000, 10},
                       routes_, {"/foundation/ws", nullptr, nullptr, nullptr}, clock_,
                       {this, connected, request, on_ready, [](void *, void *, bh::End) {}, removed,
                        drained, [](void *, void *, bh::ReadSample) {}});
        auto *made = std::get_if<std::unique_ptr<bh::Foundation>>(&created);
        require(made != nullptr, "FIXTURE: foundation");
        foundation_ = std::move(*made);
        binding_ = si::Binding::install(*foundation_, routes_,
                                        {{{1, identity::artifact}, {3, si::Sha256{}}},
                                         {{1, identity::profile}, {3, si::Sha256{}}}});
        require(binding_ != nullptr, "FIXTURE: binding");
        binding_->publish(policy_.acquire());
        auto &app = drogon::app();
        app.disableSigtermHandling().setThreadNum(1).setIdleConnectionTimeout(0).setFileTypes({});
        app.setHomePage("").setImplicitPageEnable(false).enableGzip(false).enableBrotli(false);
        app.enableDateHeader(false).enableServerHeader(false).disableSession();
        app.enableRequestStream(false).enableCompressedRequest(false);
        const auto root = QDir::tempPath().toStdString();
        app.setDocumentRoot(root).setUploadPath(root).setClientMaxBodySize(4096);
        bh::Endpoints bind{};
        std::memcpy(bind.address.data(), "127.0.0.1", 10);
        require(std::holds_alternative<bh::Done>(bh::register_listeners(*foundation_, app, bind)),
                "FIXTURE: listeners");
        app.registerBeginningAdvice([this, &app, ready = std::move(ready)] {
            const auto http = app.getListeners().at(0).toPort();
            app.getIOLoop(0)->queueInLoop([this, http, ready] {
                port = http;
                ready(host::StartAccepted{});
            });
        });
        framework_ = std::thread([&app] { app.run(); });
        return host::StartAccepted{};
    }
    // The consumer's reply, written as a 200 by on_ready (IO0): replies are reserved in ready.
    void handoff(host::ResponseLease lease) override {
        pending_.emplace(std::move(lease));
        (void)foundation_->post(wake_.value(), bh::Intent::owner_ready);
    }
    // A refusal on Qt closes the peer; its client status is not asserted (606.15, #1290).
    void refuse() { (void)foundation_->post(wake_.value(), bh::Intent::close); }
    void stop(host::StopDeadline deadline, host::NetworkBarrierObserver done) override {
        if (!foundation_ || !framework_.joinable()) // start failed: nothing to drain
            return done({true, true, true, true});
        done_ = std::move(done);
        (void)foundation_->stop({deadline.nanoseconds});
    }

  private:
    const Row &row_;
    std::shared_ptr<Elapsed> clock_;
    sp::Policy &policy_;
    host::Ingress *ingress_ = nullptr;
    std::unique_ptr<ws::Profile> profile_;
    std::array<bh::Route, 1> routes_{bh::Route{"GET", target, 4096, 4096, 4096}};
    std::unique_ptr<bh::Foundation> foundation_;
    std::unique_ptr<si::Binding> binding_;
    std::optional<bh::Peer> peer_;
    std::optional<host::PeerLease> lease_;
    std::optional<bh::Request> retained_;
    std::optional<bh::Wake> wake_;               // the peer's, issued once at connect
    std::optional<host::ResponseLease> pending_; // set on Qt before the owner_ready post
    host::NetworkBarrierObserver done_;
    std::thread framework_;

    static EdgeTransport &self(void *owner) { return *static_cast<EdgeTransport *>(owner); }
    // Hands Q's token and handoff to the Qt owner, where the row's admission runs.
    void post(std::shared_ptr<host::AuthPeer> t, si::Handoff h) {
        QMetaObject::invokeMethod(
            QCoreApplication::instance(), [this, t, h = std::move(h)] { begin(t, h); },
            Qt::QueuedConnection);
    }
    static void connected(void *owner, bh::Peer peer) {
        auto &s = self(owner);
        auto lease = s.ingress_->connected();
        auto *l = std::get_if<host::PeerLease>(&lease);
        if (!l || s.peer_ || !std::holds_alternative<bh::Done>(peer.context(&s.peer_)) ||
            !std::holds_alternative<bh::Done>(s.foundation_->admission(peer, bh::Pause::admitted)))
            return;
        s.lease_.emplace(std::move(*l));
        s.peer_.emplace(std::move(peer));
        s.wake_.emplace(std::get<bh::Wake>(s.peer_->wake()));
    }
    static void on_ready(void *owner, void *) {
        auto &s = self(owner);
        auto view = s.pending_->take();
        const auto *v = std::get_if<host::CommandView>(&view);
        std::string body(v ? reinterpret_cast<const char *>(v->bytes.data()) : "",
                         v ? v->bytes.size() : 0);
        auto reserved = s.retained_.value().reserve_reply({200, body.size(), false});
        if (auto *r = std::get_if<bh::Reply>(&reserved)) {
            (void)r->fill(&body, [](void *b, std::span<std::byte> out) -> bh::U64 {
                const auto &text = *static_cast<std::string *>(b);
                std::memcpy(out.data(), text.data(), std::min(out.size(), text.size()));
                return std::min(out.size(), text.size());
            });
            s.replied = std::holds_alternative<bh::Done>(r->commit());
        }
        s.retained_.reset();
        s.pending_.reset();
    }
    static void request(void *owner, void *, bh::Request request) {
        auto &s = self(owner);
        s.clock_->now = 1300 * ms;
        auto handoff = s.binding_->release(request);
        auto issued = s.ingress_->auth_peer(*s.lease_);
        auto *t = std::get_if<host::AuthPeer>(&issued);
        if (!handoff || !t)
            return; // no token: the driver sees no reply and the row fails
        auto token = std::make_shared<host::AuthPeer>(std::move(*t));
        if (s.row_.step == Step::in_callback)
            auth::attach_foundation_first_read(*token, request);
        else if (s.row_.step == Step::helper_thread) // RE07: off the owner, callback waits
            std::thread([&] { auth::attach_foundation_first_read(*token, request); }).join();
        s.retained_.emplace(std::move(request));
        if (s.row_.step != Step::next_turn)
            return s.post(token, std::move(*handoff));
        drogon::app().getIOLoop(0)->queueInLoop([&s, token, h = std::move(*handoff)] {
            auth::attach_foundation_first_read(*token, *s.retained_); // RE06: after return
            s.post(token, h);
        });
    }
    static void removed(void *owner, void *) {
        auto &s = self(owner);
        if (s.lease_)
            s.ingress_->disconnected(*s.lease_);
        s.peer_.reset();
    }
    static void drained(void *owner) {
        auto &s = self(owner);
        drogon::app().quit();
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [&s] {
                s.framework_.join();
                s.retained_.reset();
                s.wake_.reset();
                s.peer_.reset();
                s.lease_.reset();
                (void)s.foundation_->finish();
                s.profile_.reset();
                s.done_({true, true, true, true});
            },
            Qt::QueuedConnection);
    }
};

bool command(char expected) {
    pollfd input{STDIN_FILENO, POLLIN, 0};
    char c = 0;
    return ::poll(&input, 1, 20000) == 1 && ::read(STDIN_FILENO, &c, 1) == 1 && c == expected;
}

void run(const Row &row) {
    auto elapsed = std::make_shared<Elapsed>();
    auto log = std::make_shared<Log>();
    Store store("current");
    auto readiness = std::make_shared<LiveReadiness>();
    const auto f = edge_facts();
    auto policy = sp::Policy::seed_for_test(
        {1, 1}, {8, 8, 8}, readiness, 1, f,
        {{{1, 41}, 42}, 21, f.profile, f.listener, f.configuration, f.address});
    require(policy && policy->acquire(), "Seeded SESSION-010 policy g1");
    auto owned = std::make_unique<EdgeTransport>(row, elapsed, *policy);
    auto &transport = *owned;
    host::Options o;
    o.store_path = store.path.toStdString();
    o.writer_limits = account_sessions_fixture::limits();
    o.writer_limits.pending_batches = 128; // as the host fixture's Rig
    transport.native = o.native;
    auto instance =
        hooks::HostAccess::create(std::move(o), std::move(owned),
                                  std::make_unique<DispatcherOwner>(std::make_shared<Dispatcher>()),
                                  {elapsed, [log](const auto &e) { log->add(e); }});
    auto consumer = std::make_shared<Consumer>();
    consumer->done = [](auto &c) { (void)c.finish_auth(auth::ReplyKind::success, reply("env")); };
    auth::AuthPorts ports;
    ports.directory = std::make_shared<Directory>();
    ports.dispatchers[auth::AuthPurpose::sign_in] = consumer;
    auto auth_host = std::make_unique<auth::AuthHost>(*instance, *policy, std::move(ports));
    auth::testing::BudgetAccess::register_simulated_producer(
        *auth_host, [] { return std::string("synthetic-pw"); });
    elapsed->now = 500 * ms;
    (void)ok(auth_host->register_budget(pair), "Cold budget registration");
    std::optional<auth::AuthResult<auth::AuthRequestHandle>> result;
    std::optional<bool> clean; // a refusal left the fresh host with no association
    transport.begin = [&](std::shared_ptr<host::AuthPeer> t, si::Handoff h) {
        elapsed->now = row.admission_ms * ms;
        result = auth_host->try_begin_auth(std::move(*t), h, auth::AuthPurpose::sign_in);
        if (auto *q = std::get_if<auth::AuthRequestHandle>(&*result))
            return (void)q->try_stage(StageKind::initial_read, bytes("a"));
        clean = instance->inspect().associations == 0;
        transport.refuse();
    };
    success(instance->start([](auto r) { success(std::move(r), "Startup completion"); }),
            "Host::start");
    require(
        QTest::qWaitFor([&] { return instance->inspect().state == host::State::serving; }, wait_ms),
        "Actual serving");
    elapsed->now = 1000 * ms; // the accept and the first positive read
    std::printf("SESSION012_READY %s http=%u\n", row.name, unsigned(transport.port.load()));
    std::fflush(stdout);
    require(
        QTest::qWaitFor([&] { return result && (transport.replied.load() || clean); }, wait_ms * 2),
        "FIXTURE: request through the edge");
    const std::string got = token(*result);
    const auto dispatches = consumer->completions.load();
    std::printf("SESSION012_RESULT %s %s dispatches=%u\n", row.name, got.c_str(), dispatches);
    std::fflush(stdout);
    require(command('S'), "FIXTURE: completion byte");
    result.reset();
    instance->request_stop();
    require(QTest::qWaitFor([&] { return instance->inspect().network_barrier; }, wait_ms),
            "FIXTURE: network barrier");
    // Own assertion: admitted, one dispatch (RE01); refused, no stage, nothing reserved (TB).
    if (row.expect)
        require(got == row.expect && (clean ? *clean && !dispatches : dispatches == 1), row.name);
}
} // namespace

// One slot per row; RE05 and RE09 differ from RE02 only in what the driver sends and scans.
class Session012EdgeHost final : public QObject {
    Q_OBJECT
  private slots:
    void RE01_admitted() {
        scenario([] { run({"RE01_admitted", 13999, 20000, Step::in_callback, "admitted"}); });
    }
    void RE02_anchor_equality() {
        scenario([] { run({"RE02_anchor_equality", 14000, 20000, Step::in_callback, "expired"}); });
    }
    void RE03_shipped_request_deadline() {
        scenario([] {
            run({"RE03_shipped_request_deadline", 4000, 5000, Step::in_callback, "expired"});
        });
    }
    void RE03c_shipped_control() {
        scenario([] { run({"RE03c_shipped_control", 3999, 5000, Step::in_callback, "admitted"}); });
    }
    void RE04_no_observation() {
        scenario([] { run({"RE04_no_observation", 1500, 20000, Step::none, "unavailable"}); });
    }
    void RE05_client_time_input() {
        scenario(
            [] { run({"RE05_client_time_input", 14000, 20000, Step::in_callback, "expired"}); });
    }
    void RE06_after_callback() {
        scenario([] { run({"RE06_after_callback", 1500, 20000, Step::next_turn, "unavailable"}); });
    }
    void RE07_off_owner_inside_callback() {
        scenario([] {
            run({"RE07_off_owner_inside_callback", 1500, 20000, Step::helper_thread,
                 "unavailable"});
        });
    }
    void RE09_no_copy_in_output() {
        scenario([] { run({"RE09_no_copy_in_output", 14000, 20000, Step::in_callback, nullptr}); });
    }
};
QTEST_GUILESS_MAIN(Session012EdgeHost)
#include "edge_host.moc"
