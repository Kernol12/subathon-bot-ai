// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560) N rig: the real Host over real SQL (the Q rig's seed) behind the shipping Drogon
// transport over loopback, composed through protected_commands (560.7 O2): the #264 access step
// on the Qt policy owner (the SESSION-003 rig's owner, binding and facts), then the reference
// GET as one RouteId::protected_route command answered by the production reference dispatcher.
// The negotiate POST is a composed public route over reference_http::negotiate. Expected bytes
// come from reference-http-v1 (RH) and the bounded-http-foundation head (BF), never from the
// host. One process per row: the native profile installs once per process.
#pragma once
#include "../session_003/fixture.hpp"
#include "host_fixture.hpp"
#include "protected_commands.hpp"

#include <chrono>
#include <thread>

namespace api010::wire {
namespace s3 = session003;
namespace pc = subathon::server::protected_commands;
using namespace std::literals;

constexpr auto timer = "/api/reference/v1/timer"sv;
constexpr auto negotiate = "/api/reference/v1/negotiate"sv;

// The supplier digest of token Z (s3::digest_z) as stored hex, replacing the seeded zero digest
// of session S so the Bearer Z of the wire reaches the same SQL session as the Q rig's lookup.
constexpr auto digest_z_hex = "a226d544ff92f3247dc784e949c846999fde801e4581c6bb219fde070591d3ea";
inline QString digest_z_sql() {
    return QString("UPDATE subathon_account_sessions SET digest=X'%1' WHERE session_ref=X'53'")
        .arg(digest_z_hex);
}

// The access step's session source: session S of account A in installation I (the seeded SQL
// rows), digest of Z, authenticated 1000, expiring 86401000.
struct Sessions final : subathon::server::CurrentSessionSource {
    subathon::server::SessionLookup load_current(const SessionLookupRequest &request,
                                                 const subathon::server::SessionLimits &) override {
        if (request.digest != s3::digest_z)
            return subathon::server::SessionMissing{};
        subathon::server::CompleteSessionFacts f;
        f.session = {"I",  "A",  "S",          "E",
                     "F",  "R",  s3::digest_z, subathon::server::SessionRecordState::active,
                     1000, 1000, 86401000};
        f.account = {"I", "A", "F", true};
        f.installation = {"I", "E"};
        f.snapshot_ref = "p";
        return f;
    }
};

// RH §1, §2 and BF §5: the 200 head and the RH §2 body of the "standard" state.
constexpr auto standard_body =
    R"({"profile_version":"reference.v1","state_revision":"61","lifecycle":"active",)"
    R"("main_ms":"3480000","grace_ms":"120000","debt_ms":"0","maximum_main_ms":"3600000",)"
    R"("observed_utc_ms":"1000","paused":false})"sv;
inline std::string ok(std::string_view body, std::string_view correlation = {}) {
    std::string out = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                      "\r\nConnection: close\r\nCache-Control: no-store\r\n"
                      "Content-Type: application/json\r\nX-Content-Type-Options: nosniff\r\n";
    if (!correlation.empty())
        out += "X-Subathon-Correlation-Id: " + std::string(correlation) + "\r\n";
    return out + "\r\n" + std::string(body);
}
// RH l.94–97: invalid or duplicate correlation, and the 560.4 GET field checks.
inline const std::string invalid_primitive =
    s3::failure("HTTP/1.1 400 Bad Request", "invalid_primitive");

struct Setup {
    bool timer_enabled = true;
    Seed seed{};
};
struct WireHost {
    Store store;
    QTemporaryDir scratch;
    std::shared_ptr<Log> log = std::make_shared<Log>();
    std::shared_ptr<Hooks> hooks = std::make_shared<Hooks>();
    std::shared_ptr<rh::Dispatcher> production;
    std::shared_ptr<SourceClock> clock = std::make_shared<SourceClock>();
    ReferenceConfigurationArchive configuration{rif::versions()};
    s3::PolicyOwner owner;
    Sessions sessions;
    unsigned resolves = 0;
    std::unique_ptr<host::Host> instance;
    std::unique_ptr<session_clock::HostClock> host_clock;
    std::unique_ptr<rh::SnapshotRead> read;
    std::uint16_t http_port = 0, native_port = 0; // native: the internal WebSocket listener

    explicit WireHost(Setup setup = {})
        : production(std::make_shared<rh::Dispatcher>(setup.timer_enabled)) {
        require(scratch.isValid(), "FIXTURE: scratch parent");
        setup.seed.sql.push_back(digest_z_sql());
        seed(store.path, setup.seed);
        host::Options o;
        o.store_path = store.path.toStdString();
        o.writer_limits = account_sessions_fixture::limits();
        o.writer_limits.pending_batches = 128;
        const rh::Profile profile{true, setup.timer_enabled, std::string(s3::origin)};
        o.public_routes = {
            {"POST", std::string(negotiate),
             [profile](const api_negotiation::Request &r) { return rh::negotiate(profile, r); }}};
        host::DrogonOptions network;
        network.scratch_parent = QDir(scratch.path()).canonicalPath().toStdString();
        pc::Composition c;
        c.access.registry = s3::admitted();
        c.access.facts = s3::reference_facts();
        c.access.publish = [this](s3::si::Binding &b, const s3::sp::Facts &f) {
            return owner.publish(b, f);
        };
        c.access.policy = owner.policy.get();
        c.access.installation_ref = "I";
        c.access.resolve = [this](const SessionLookupRequest &r,
                                  bool fresh) -> subathon::server::AccountSessionResolution {
            ++resolves;
            return subathon::server::resolve_current_account_session(r, fresh, sessions, *clock);
        };
        c.commands = {{std::string(timer), false}};
        auto transport = pc::make_drogon_transport(
            network,
            [this](const host::ListenerEndpoints &e) {
                http_port = e.http_port;
                native_port = e.port;
            },
            std::move(c));
        require(std::holds_alternative<std::unique_ptr<host::Transport>>(transport),
                "FIXTURE: composed Drogon transport");
        instance = hooks::HostAccess::create(
            std::move(o), std::move(std::get<std::unique_ptr<host::Transport>>(transport)),
            std::make_unique<Composite>(production, hooks),
            {{}, [l = log](const auto &e) { l->add(e); }});
        host_clock = session_clock::testing::HostClockAccess::create(*instance, clock);
        read = std::make_unique<rh::SnapshotRead>(configuration, *host_clock, "T");
        production->bind(*read);
        success(instance->start([](auto) {}), "FIXTURE: Host::start");
        require(QTest::qWaitFor(
                    [&] {
                        const auto s = instance->inspect();
                        return s.state == host::State::serving && s.storage_active;
                    },
                    wait_ms),
                "FIXTURE: serving with active storage");
        require(http_port != 0, "FIXTURE: actual HTTP listener");
    }
    ~WireHost() {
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
    std::string send(std::string_view text) { return s3::round_trip(http_port, text).bytes; }
    // A reference GET with Bearer Z and the given further lines.
    std::string get(std::string_view lines = {}) {
        return send(s3::request("GET", timer, s3::bearer(s3::token_z()) + std::string(lines)));
    }
};

// A loopback TCP connection the test reads without pumping Qt events (P06) or with (B2).
struct Socket {
    int fd = -1;
    explicit Socket(std::uint16_t port) {
        fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        require(fd >= 0, "FIXTURE: socket");
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        require(!::connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof(a)), "FIXTURE: connect");
    }
    ~Socket() {
        if (fd >= 0)
            ::close(fd);
    }
    Socket(const Socket &) = delete;
    Socket &operator=(const Socket &) = delete;
    void write(std::string_view text) {
        require(::send(fd, text.data(), text.size(), MSG_NOSIGNAL) == ssize_t(text.size()),
                "FIXTURE: send");
    }
    // Appends what is readable now; true once the peer closed.
    bool drain(std::string &out) {
        pollfd p{fd, POLLIN, 0};
        while (::poll(&p, 1, 0) == 1) {
            std::array<char, 4096> buffer{};
            const auto n = ::recv(fd, buffer.data(), buffer.size(), 0);
            if (n > 0) {
                out.append(buffer.data(), std::size_t(n));
                continue;
            }
            return n == 0 || errno == ECONNRESET;
        }
        return false;
    }
    // Reads until close for at most `ms` without pumping Qt events.
    std::string read_unpumped(int ms) {
        std::string out;
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!drain(out) && std::chrono::steady_clock::now() < end)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return out;
    }
};

// The internal native WebSocket path (the lifecycle suite's upgrade and masked binary frame).
inline std::string ws_upgrade() {
    const auto key = QByteArray(16, '\0').toBase64().toStdString(); // built at run time
    return "GET /api-host/ws HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n"
           "Connection: Upgrade\r\nSec-WebSocket-Key: " +
           key + "\r\nSec-WebSocket-Version: 13\r\n\r\n";
}
// One small masked binary frame (RFC 6455 §5.2, payload ≤ 125): correlation byte, route byte,
// input.
inline std::string ws_frame(std::uint8_t route) {
    const std::string body = std::string("P") + char(route) + "x";
    const std::array<std::uint8_t, 4> mask{1, 2, 3, 4};
    std::string out{char(0x82), char(0x80 | body.size())};
    out.append(mask.begin(), mask.end());
    for (std::size_t i = 0; i < body.size(); ++i)
        out += char(std::uint8_t(body[i]) ^ mask[i % 4]);
    return out;
}
} // namespace api010::wire
