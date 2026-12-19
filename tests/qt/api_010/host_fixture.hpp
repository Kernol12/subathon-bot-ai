// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560) Q rig: the real Host with FakeTransport over a disposable store migrated to the
// host's head (api_host_fixture::Store "current"), seeded with the reference state, accounts and
// grants through old literal SQL and store APIs (never the code under test), the production
// reference dispatcher, the HostClock over a synthetic session clock, and one
// RouteId::protected_route command per GET. Expected replies come from reference-http-v1 (RH),
// never from the code under test.
#pragma once
#include "../support/api_host_fixture.hpp"
#include "../support/reference_intake_fixture.hpp"

#include <subathon/server/reference_http_host.hpp>
#include <subathon/server/testing/session_clock_host.hpp>

namespace api010 {
using namespace api_host_fixture;
using namespace subathon::core;
namespace rif = reference_intake_fixture;
namespace rh = subathon::server::reference_http;
namespace pr = subathon::server::protected_route;
using K = hooks::EventKind;

// The seeded session of account A (base_sql of sqlite_account_sessions_vectors.json): installation
// I, digest of 32 zero bytes, authenticated 1000, expires 86401000.
inline SessionLookupRequest session_a() { return {"I", AccountSessionDigest{}}; }

// RH §1, §4 phase 6 replies, rendered as text: status, header lines in order, body.
inline std::string render(const api_negotiation::Reply &reply) {
    std::string out = std::to_string(reply.status) + '\n';
    for (const auto &h : reply.headers)
        out += h.name + ": " + h.value + '\n';
    return out + '\n' + reply.body;
}
inline std::string expected(std::uint16_t status, std::string_view body, bool challenge = false) {
    std::string out = std::to_string(status) +
                      "\nCache-Control: no-store\nContent-Type: application/json\n"
                      "X-Content-Type-Options: nosniff\n";
    if (challenge)
        out += "WWW-Authenticate: Bearer realm=\"subathon\"\n";
    return out + '\n' + std::string(body);
}
inline const std::string unavailable =
    expected(503, R"({"code":"unavailable","correlation_id":null})");
inline const std::string forbidden =
    expected(403, R"({"code":"not_authorized","correlation_id":null})");
inline const std::string unauthorized =
    expected(401, R"({"code":"not_authorized","correlation_id":null})", true);
// The "standard" literal state (tests/fixtures/reference-intake-v1.json): token a, Main 3480000,
// Grace 120000, configuration D with cap 3600000 (reference_intake_fixture::versions), SAS1
// observed UTC 1000. RH §2 field order.
inline const std::string standard_ok = expected(
    200, R"({"profile_version":"reference.v1","state_revision":"61","lifecycle":"active",)"
         R"("main_ms":"3480000","grace_ms":"120000","debt_ms":"0","maximum_main_ms":"3600000",)"
         R"("observed_utc_ms":"1000","paused":false})");
inline constexpr std::string_view no_reply = "no reply";

// The synthetic session clock behind the HostClock.
struct SourceClock final : CurrentSessionClock {
    std::atomic<std::int64_t> now{2000};
    std::atomic<bool> available{true};
    SessionClockResolution sample_current() override {
        return available ? SessionClockResolution{SessionClockSample{now}}
                         : SessionClockResolution{SessionSourceUnavailable{}};
    }
};

// What the store holds beyond the host's own base rows.
struct Seed {
    const char *state = "standard"; // a named literal state, or nullptr for no head
    bool grant = true;              // A's current ordinary timer.snapshot.read on T
    std::vector<QString> sql;       // further literal statements, after the seed
    QStringList corrupt;            // constraint-free literal updates before the Host opens
};
inline void seed(const QString &path, const Seed &s) {
    SqliteWriter w;
    require(w.open(path, account_sessions_fixture::limits()) == StorageError::none,
            "FIXTURE: seed writer open");
    (void)account_sessions_fixture::run(w, [&](auto context) -> QVariant {
        auto t = context.begin();
        account_sessions_fixture::Cleanup cleanup{t};
        for (const char *a : {"E", "O"})
            (void)t.execute(
                {"INSERT INTO subathon_accounts VALUES(X'49',?,1,X'46',X'4b')", {QByteArray(a)}});
        reference_authority_fixture::seed_graph(t);
        if (s.grant) {
            auto g = reference_authority_fixture::graph(false);
            for (auto &a : g.accounts)
                if (a.account == "A") {
                    PermissionPolicyEntry e;
                    e.source = "snapshot-fixture";
                    e.grant = "snapshot-use";
                    e.operation = "timer.snapshot.read";
                    e.resources = {{"timer", PermissionResourceMode::allowed_set, {"T"}}};
                    a.individual_entries.push_back(e);
                    (void)t.execute({"UPDATE subathon_permission_accounts SET entries=? "
                                     "WHERE channel=0 AND account_ref=X'41'",
                                     {reference_authority_fixture::encoded(a.individual_entries)}});
                }
        }
        if (s.state) {
            const auto c = rif::committed(s.state);
            if (c.snapshot.configuration_ref == "D") {
                const auto configs = rif::literals()["configurations"].toObject();
                const auto d = configs[configs.contains(s.state) ? s.state : "standard"].toObject();
                require(SqliteRetainedContextStore(t).retain(
                            {{RetainedKind::configuration, "D"},
                             QByteArray::fromHex(d["document_hex"].toString().toLatin1()),
                             {}}) == RetainDisposition::inserted,
                        "FIXTURE: SRC1 D retained by the old API");
            }
            require(SqliteApplicationBundleStore(t).retain_initial_state(c.snapshot) ==
                        SqliteBundleInitialDisposition::inserted,
                    "FIXTURE: SAS1 head retained by the old API");
        }
        for (const auto &sql : s.sql)
            (void)t.execute({sql, {}});
        t.commit();
        return 1;
    });
    bool done = false;
    require(w.shutdown([&] { done = true; }) == StorageError::none, "FIXTURE: seed shutdown");
    require(QTest::qWaitFor([&] { return done; }, wait_ms), "FIXTURE: seed writer barrier");
}

// The Host's dispatcher: the production reference dispatcher for protected_route commands. A
// row may add an installation-route unit of its own (R10) or forward one unit ahead of the
// production execute in the same command (R12).
struct Hooks {
    std::function<void(host::CommandHandle)> installation;
    std::function<void(host::CommandHandle &)> before_protected;
};
class Composite final : public host::CommandDispatcher {
  public:
    Composite(std::shared_ptr<rh::Dispatcher> production, std::shared_ptr<Hooks> hooks)
        : production_(std::move(production)), hooks_(std::move(hooks)) {}
    host::OwnedReply diagnostic(host::CommandView v) override { return production_->diagnostic(v); }
    void execute(host::CommandHandle h, host::CommandView v) override {
        if (v.route == host::RouteId::installation && hooks_->installation)
            return hooks_->installation(std::move(h));
        if (hooks_->before_protected)
            hooks_->before_protected(h);
        production_->execute(std::move(h), v);
    }

  private:
    std::shared_ptr<rh::Dispatcher> production_;
    std::shared_ptr<Hooks> hooks_;
};

struct HostRig {
    Store store;
    std::shared_ptr<Elapsed> elapsed = std::make_shared<Elapsed>();
    std::shared_ptr<Log> log = std::make_shared<Log>();
    std::shared_ptr<FakeTransport> transport = std::make_shared<FakeTransport>();
    std::shared_ptr<Hooks> hooks = std::make_shared<Hooks>();
    std::shared_ptr<rh::Dispatcher> production;
    std::shared_ptr<SourceClock> clock = std::make_shared<SourceClock>();
    ReferenceConfigurationArchive configuration{rif::versions()};
    std::unique_ptr<host::Host> instance;
    std::unique_ptr<session_clock::HostClock> host_clock;
    std::unique_ptr<rh::SnapshotRead> read;

    explicit HostRig(Seed s = {}, bool timer_enabled = true,
                     std::function<void(host::Options &)> configure = {})
        : production(std::make_shared<rh::Dispatcher>(timer_enabled)) {
        seed(store.path, s);
        if (!s.corrupt.isEmpty())
            account_sessions_fixture::corrupt(store.path, s.corrupt);
        transport->retain_replies = true;
        host::Options o;
        o.store_path = store.path.toStdString();
        o.writer_limits = account_sessions_fixture::limits();
        o.writer_limits.pending_batches = 128;
        if (configure)
            configure(o);
        instance =
            hooks::HostAccess::create(std::move(o), std::make_unique<TransportOwner>(transport),
                                      std::make_unique<Composite>(production, hooks),
                                      {elapsed, [l = log](const auto &e) { l->add(e); }});
        host_clock = session_clock::testing::HostClockAccess::create(*instance, clock);
        read = std::make_unique<rh::SnapshotRead>(configuration, *host_clock);
        production->bind(*read);
        success(instance->start([](auto) {}), "FIXTURE: Host::start");
        require(QTest::qWaitFor([&] { return instance->inspect().storage_active; }, wait_ms),
                "FIXTURE: serving with active storage");
    }
    ~HostRig() {
        log->set_observer({});
        instance->request_stop();
        if (!QTest::qWaitFor(
                [&] {
                    const auto s = instance->inspect();
                    return (s.state == host::State::stopped || s.state == host::State::failed) &&
                           s.writer_barrier && s.network_barrier && s.owner_cleanup;
                },
                wait_ms))
            std::_Exit(90); // fixture: no fabricated shutdown
    }
    host::PeerLease peer() {
        return transport->on_io(
            [&] { return success(transport->ingress->connected(), "FIXTURE: peer connect"); });
    }
    host::Result<host::Admitted> submit(const host::PeerLease &p, host::RouteId route,
                                        std::span<const std::byte> input) {
        return transport->on_io(
            [&] { return transport->ingress->try_submit(p, {}, route, input); });
    }
    // One command on `p` with `input`: "refused" when the Host does not admit it; otherwise,
    // once the command ended or was cancelled, the decoded reply handed to the transport as
    // text, "undecodable reply" when its bytes do not decode, or "no reply".
    std::string command(const host::PeerLease &p, std::span<const std::byte> input,
                        host::RouteId route = host::RouteId::protected_route) {
        const auto ended = log->count(K::command_ended) + log->count(K::command_cancelled);
        const auto handed = transport->handoffs.load();
        if (!std::holds_alternative<host::Admitted>(submit(p, route, input)))
            return "refused";
        if (!QTest::qWaitFor(
                [&] {
                    return log->count(K::command_ended) + log->count(K::command_cancelled) > ended;
                },
                wait_ms))
            return "command never ended";
        // A handed reply reaches the fake transport's IO owner after the end event.
        (void)QTest::qWaitFor([&] { return transport->handoffs.load() > handed; }, 200);
        if (transport->handoffs.load() == handed)
            return std::string(no_reply);
        const auto index = handed; // retained replies keep their handoff order (8 slots)
        std::vector<std::byte> bytes;
        const bool took = transport->on_io([&] {
            auto view = transport->replies[index]->take();
            if (!std::holds_alternative<host::CommandView>(view))
                return false;
            const auto &v = std::get<host::CommandView>(view);
            bytes.assign(v.bytes.begin(), v.bytes.end());
            return v.route == host::RouteId::protected_route;
        });
        if (!took)
            return "reply on another route";
        const auto reply = pr::decode_reply(bytes);
        return reply ? render(*reply) : "undecodable reply";
    }
    std::string get(const host::PeerLease &p, SessionLookupRequest lookup = session_a()) {
        const auto input = pr::encode_command({0, std::move(lookup)});
        return command(p, input);
    }
};
} // namespace api010
