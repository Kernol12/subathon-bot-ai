// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-003 (#264) native rig: the real Host and the shipping Drogon transport over loopback,
// composed through session_access::make_drogon_transport (advisor 264.5 Q1/Q3 = A) with the real
// S2 policy owner on the test (Qt) thread, the S3 binding and the real current-session supplier
// over a synthetic session source and clock. Expected bytes come from session-transport-v1 §4-§5
// (ST), http-api-v1 §4 (H) and bounded-http-foundation-v1 §5 with correction 23 (BF), never from
// the host. One process per row: the native profile and the Drogon application install once.
#pragma once
#include "../support/api_host_fixture.hpp"
#include "session_access.hpp"
#include "session_host.hpp"

#include <QTemporaryDir>
#include <QtTest>
#include <arpa/inet.h>
#include <cerrno>
#include <poll.h>
#include <subathon/server/api_host_drogon.hpp>
#include <sys/socket.h>
#include <unistd.h>

namespace session003 {
using namespace api_host_fixture;
namespace sp = subathon::server::session_policy;
namespace si = subathon::server::session_ingress;
namespace sa = subathon::server::session_access;
namespace sh = subathon::server::session_host;
using namespace std::literals;
using subathon::server::AccountSessionResolution;
using subathon::server::ResolvedAccountSession;
using subathon::server::SessionLookupRequest;

// The #264 test-composed protected GET route, and a composed public route without a handler.
constexpr auto probe = "/api/session-003/v1/probe"sv;
constexpr auto public_target = "/public/synthetic"sv;

// ST §5: token Z is 64 ASCII zeros, built at run time.
inline std::string token_z() { return std::string(64, '0'); }
// ST l.554: the supplier digest of Z (the same bytes as the SESSION-010 S3 rig's digest_z).
constexpr subathon::server::AccountSessionDigest digest_z{
    0xa2, 0x26, 0xd5, 0x44, 0xff, 0x92, 0xf3, 0x24, 0x7d, 0xc7, 0x84, 0xe9, 0x49, 0xc8, 0x46, 0x99,
    0x9f, 0xde, 0x80, 0x1e, 0x45, 0x81, 0xc6, 0xbb, 0x21, 0x9f, 0xde, 0x07, 0x05, 0x91, 0xd3, 0xea};

// ST §5 configured origin and the #888 stock edge vector the S3 binding requires (AI §5; the
// SESSION-010 S3 rig's 103-byte forwarding projection).
constexpr auto origin = "https://timer.example"sv;
constexpr auto forwarding = "Via: 1.1 Caddy\r\nX-Forwarded-For: 127.0.0.1\r\n"
                            "X-Forwarded-Host: timer.example\r\nX-Forwarded-Proto: https\r\n"sv;
static_assert(forwarding.size() == 103);

// One raw request: the request line, Host, the given lines (each ending CRLF), Connection: close
// (so the effective close of BF §5 is fixed by the request), then the edge vector unless `edge`
// is false.
inline std::string request(std::string_view method, std::string_view target, std::string_view lines,
                           bool edge = true) {
    std::string out = std::string(method) + " " + std::string(target) +
                      " HTTP/1.1\r\nHost: timer.example\r\n" + std::string(lines) +
                      "Connection: close\r\n";
    if (edge)
        out += forwarding;
    return out + "\r\n";
}
inline std::string bearer(std::string_view token) {
    return "Authorization: Bearer " + std::string(token) + "\r\n";
}
inline std::string account_cookie(std::string_view token) {
    return "Cookie: __Host-subathon_session=" + std::string(token) + "\r\n";
}
constexpr auto marker = "X-Subathon-CSRF: 1\r\n"sv;

// The closed failure reply on the wire: BF §5 head (status line, framing, close, then the table
// lines in order), H §4 l.94-96 headers, ST §4 status/code/extra header, ST l.495-496 body.
inline std::string failure(std::string_view status_line, std::string_view code,
                           std::string_view extra = {}) {
    const std::string body = "{\"code\":\"" + std::string(code) + "\",\"correlation_id\":null}";
    return std::string(status_line) + "\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: application/json\r\n"
           "X-Content-Type-Options: nosniff\r\n" +
           std::string(extra) + "\r\n" + body;
}
inline const std::string unauthorized = failure("HTTP/1.1 401 Unauthorized", "not_authorized",
                                                "WWW-Authenticate: Bearer realm=\"subathon\"\r\n");
inline const std::string forbidden = failure("HTTP/1.1 403 Forbidden", "not_authorized");
inline const std::string unavailable = failure("HTTP/1.1 503 Service Unavailable", "unavailable");
inline const std::string header_limit =
    failure("HTTP/1.1 431 Request Header Fields Too Large", "resource_limit");
// BF l.1116-1118: the fixed 400 control literal (66 bytes).
constexpr auto fixed_400 =
    "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"sv;
static_assert(fixed_400.size() == 66);

// The probe handler's own reply (test-owned): 200 with the H §4 headers and a fixed body.
constexpr auto probe_body = R"({"probe":"ok"})"sv;
inline subathon::server::api_negotiation::Reply probe_reply() {
    return {200,
            {{"Cache-Control", "no-store"},
             {"Content-Type", "application/json"},
             {"X-Content-Type-Options", "nosniff"}},
            std::string(probe_body)};
}
inline const std::string probe_ok =
    "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(probe_body.size()) +
    "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: application/json\r\n"
    "X-Content-Type-Options: nosniff\r\n\r\n" +
    std::string(probe_body);

// Sends one request and returns every byte until the host closes (at most 5 s), pumping Qt
// events meanwhile (the policy owner and the access step run on this thread).
struct Exchange {
    std::string bytes;
    bool closed = false;
};
inline Exchange round_trip(std::uint16_t port, std::string_view text) {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    require(fd >= 0, "FIXTURE: socket");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    require(!::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)),
            "FIXTURE: connect");
    require(::send(fd, text.data(), text.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(text.size()),
            "FIXTURE: send");
    Exchange out;
    (void)QTest::qWaitFor(
        [&] {
            pollfd p{fd, POLLIN, 0};
            while (::poll(&p, 1, 0) == 1) {
                std::array<char, 4096> buffer{};
                const auto n = ::recv(fd, buffer.data(), buffer.size(), 0);
                if (n > 0) {
                    out.bytes.append(buffer.data(), static_cast<std::size_t>(n));
                    continue;
                }
                if (n == 0 || errno == ECONNRESET)
                    out.closed = true;
                break;
            }
            return out.closed;
        },
        5000);
    ::close(fd);
    return out;
}

// The running artifact and profile SHA-256, configured independently by CMake from the
// selected SDK's seal and profile manifest (the identities the admitted registry names).
inline si::Sha256 sha256(std::string_view hex) {
    require(hex.size() == 64, "FIXTURE: configured SHA-256");
    si::Sha256 out{};
    const auto nibble = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    for (std::size_t i = 0; i < out.size(); ++i) {
        const int hi = nibble(hex[2 * i]), lo = nibble(hex[2 * i + 1]);
        require(hi >= 0 && lo >= 0, "FIXTURE: configured SHA-256 hex");
        out[i] = std::byte(hi * 16 + lo);
    }
    return out;
}
inline si::AdmittedRegistry admitted() {
    return {{{1, sha256(SESSION_003_ARTIFACT_SHA256)}}, {{1, sha256(SESSION_003_PROFILE_SHA256)}}};
}

// Trusted deployment facts (the S3 rig's reference facts): R2 reference limits, loopback peer,
// proxied single hop, identities 1. The host fills `routes` and `listener` (session_access.hpp).
inline sp::Facts reference_facts() {
    sp::Facts f;
    f.installation = 1;
    f.origin = std::string(origin);
    f.peers = {"127.0.0.1"};
    f.limits = {64, 4096, 4096, 64, 1024, 4096, 4096};
    f.foundation = f.native_abi = f.native_artifact = f.profile = 1;
    f.listener = f.edge_artifact = f.edge_config = f.logging = 1;
    f.isolation = f.forwarding_grammar = f.normalization = 1;
    f.configuration = "configuration";
    f.address = "127.0.0.1";
    f.mode = sp::Facts::Mode::proxied;
    f.forwarded_metadata = true;
    return f;
}

// The readiness producer of the S2 owner: live for the acknowledged readiness until `live` is
// cleared (E2).
class Producer final : public sp::ReadinessProducer {
  public:
    bool live = true;
    void acknowledge(const sp::Readiness &ready) { pending_ = ready; }
    void settle(bool published) {
        if (published)
            active_ = std::move(pending_);
        pending_.reset();
    }
    sp::ReadinessState query(const sp::Readiness &request) noexcept override {
        return live && (request == active_ || request == pending_)
                   ? sp::ReadinessState::live
                   : sp::ReadinessState::unavailable;
    }

  private:
    std::optional<sp::Readiness> active_, pending_;
};
// The S2 policy owner on the Qt (test) thread, composed through the S4 entry.
struct PolicyOwner {
    QObject lifetime;
    std::shared_ptr<Producer> producer = std::make_shared<Producer>();
    std::unique_ptr<sp::Policy> policy;
    sp::Identity acknowledgment = 20;
    PolicyOwner() : policy(sh::compose_policy(lifetime, {11, 1}, producer, producer)) {
        require(policy != nullptr, "FIXTURE: S2 policy owner");
    }
    sp::Pin publish(si::Binding &binding, const sp::Facts &facts) {
        const auto pin =
            sh::publish(*policy, &binding, facts, {1, 1, 1}, {{1}, {1}, {1}}, ++acknowledgment,
                        false, [&](const sp::Readiness &ready) { producer->acknowledge(ready); });
        producer->settle(pin != nullptr);
        return pin;
    }
};

// The current-session source and clock behind the real supplier: one session of installation i,
// account a, session s, epoch e, revision r, snapshot p (session-lifecycle-v1 l.610-612) for the
// digest of Z, authenticated at 1000 ms, expiring at 2000000 ms; the clock reads 1500 ms.
struct Sessions final : subathon::server::CurrentSessionSource {
    subathon::server::SessionRecordState state = subathon::server::SessionRecordState::active;
    subathon::server::SessionLookup load_current(const SessionLookupRequest &request,
                                                 const subathon::server::SessionLimits &) override {
        if (request.digest != digest_z)
            return subathon::server::SessionMissing{};
        subathon::server::CompleteSessionFacts f;
        f.session = {"i", "a", "s", "e", "e", "r", digest_z, state, 1000, 1000, 2000000};
        f.account = {"i", "a", "e", true};
        f.installation = {"i", "e"};
        f.snapshot_ref = "p";
        return f;
    }
};
struct Clock final : subathon::server::CurrentSessionClock {
    std::int64_t now = 1500;
    subathon::server::SessionClockResolution sample_current() override {
        return subathon::server::SessionClockSample{now};
    }
};

// A real Host on the composed shipping transport.
struct Setup {
    sp::Facts facts = reference_facts();
    std::vector<host::PublicRoute> public_routes{{"GET", std::string(public_target)}};
    std::uint64_t response_bytes = 0; // 0 keeps the host default
};
struct LiveHost {
    Store store;
    QTemporaryDir scratch;
    std::shared_ptr<Log> log = std::make_shared<Log>();
    std::shared_ptr<Dispatcher> dispatch = std::make_shared<Dispatcher>();
    PolicyOwner owner;
    Sessions sessions;
    Clock clock;
    unsigned resolves = 0, handled = 0;
    std::vector<SessionLookupRequest> lookups;
    si::Binding *binding = nullptr;
    std::unique_ptr<host::Host> instance;
    std::uint16_t http_port = 0;

    explicit LiveHost(Setup setup = {}) {
        require(scratch.isValid(), "FIXTURE: scratch parent");
        host::Options o;
        o.store_path = store.path.toStdString();
        o.writer_limits = account_sessions_fixture::limits();
        o.writer_limits.pending_batches = 128;
        o.limits.associations = 2;
        o.limits.per_peer = 2;
        if (setup.response_bytes)
            o.limits.response_bytes = setup.response_bytes;
        o.auth.requests = 2;
        o.public_routes = std::move(setup.public_routes);
        host::DrogonOptions network;
        network.scratch_parent = QDir(scratch.path()).canonicalPath().toStdString();
        sa::Composition c;
        c.routes = {{std::string(probe), false, [this](const ResolvedAccountSession &) {
                         ++handled;
                         return probe_reply();
                     }}};
        c.registry = admitted();
        c.facts = std::move(setup.facts);
        c.publish = [this](si::Binding &b, const sp::Facts &f) {
            binding = &b;
            return owner.publish(b, f);
        };
        c.policy = owner.policy.get();
        c.installation_ref = "i";
        c.resolve = [this](const SessionLookupRequest &r, bool fresh) -> AccountSessionResolution {
            ++resolves;
            lookups.push_back(r);
            return subathon::server::resolve_current_account_session(r, fresh, sessions, clock);
        };
        auto transport = sa::make_drogon_transport(
            network, [this](const host::ListenerEndpoints &e) { http_port = e.http_port; },
            std::move(c));
        require(std::holds_alternative<std::unique_ptr<host::Transport>>(transport),
                "FIXTURE: composed Drogon transport");
        instance = hooks::HostAccess::create(
            std::move(o), std::move(std::get<std::unique_ptr<host::Transport>>(transport)),
            std::make_unique<DispatcherOwner>(dispatch),
            {{}, [l = log](const auto &e) { l->add(e); }});
        success(instance->start([this](auto r) {
            dispatch->failures.call([&] { success(std::move(r), "Startup completion"); });
        }),
                "Host::start");
        require(QTest::qWaitFor([&] { return instance->inspect().state == host::State::serving; },
                                wait_ms),
                "Actual serving");
        require(http_port != 0, "Actual HTTP listener");
    }
    ~LiveHost() {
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
    Exchange send(std::string_view text) { return round_trip(http_port, text); }
    // No command reached the host's internal ingress (#264 comment 7245466744).
    bool no_internal_dispatch() const {
        return dispatch->executions == 0 && dispatch->diagnostics == 0;
    }
};
} // namespace session003
