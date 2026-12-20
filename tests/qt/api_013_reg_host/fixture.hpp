// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B wire rig: the SESSION-003 native rig (real Host, shipping Drogon
// transport, real binding, S2 policy owner on the Qt thread, raw HTTP/1.1 over loopback) built
// through auth_routes::make_drogon_transport, with an AuthHost on the same Host and policy,
// bound through AuthBridge before Host::start. Admitted originals are kept by the rig (their
// handles hold the permit) and handed to a per-row hook. Expected bytes come from
// http-api-login-v1 (LG), http-api-owner-setup-v1 (OS), bounded-http-foundation-v1 (BF) and
// the owner answers EG/EH/EI (1280.5) and 1280.7, never from the host. Request bodies are built
// at run time from member names and values (owner item ED); every value is synthetic.
#pragma once
#include "../api_013/auth_access.hpp"
#include "../session_003/fixture.hpp"
#include "auth_routes.hpp"

#include <functional>
#include <map>

namespace api013reg {
using namespace session003;
namespace auth = host::auth;
namespace ar = subathon::server::auth_routes;
using AuthAccess = auth::testing::AuthAccess;

constexpr auto login_path = "/api/v1/login"sv;
constexpr auto setup_path = "/api/v1/owner-setup"sv;
constexpr auto reauth_path = "/api/v1/reauthenticate"sv;

// ---- bodies, assembled at run time ----
using Member = std::pair<std::string, std::string>; // member name, raw JSON value
inline std::string str(std::string_view s) { return '"' + std::string(s) + '"'; }
inline std::string obj(std::initializer_list<Member> members) {
    std::string out = "{";
    for (const auto &[name, value] : members)
        out += (out.size() > 1 ? "," : "") + str(name) + ':' + value;
    return out + '}';
}
inline std::string user() { return "streamer"; }
inline std::string pw8() { return std::string(8, 'a'); }
// The OS F01 setup code: ten digits, then the first 16 lower-case Crockford letters.
inline std::string code26() { return "0123456789" + std::string("abcdefghjkmnpqrs"); }
inline std::string login_body() {
    return obj({{"username", str(user())}, {"password", str(pw8())}});
}
inline std::string setup_body() {
    return obj(
        {{"setup_code", str(code26())}, {"username", str(user())}, {"password", str(pw8())}});
}
// One POST with a JSON body: the SESSION-003 request head plus Content-Type and Content-Length.
inline std::string post(std::string_view target, std::string_view body,
                        std::string_view lines = {}) {
    return request("POST", target,
                   std::string(lines) + "Content-Type: application/json\r\nContent-Length: " +
                       std::to_string(body.size()) + "\r\n") +
           std::string(body);
}
// A configured Origin field and a foreign one (ST §5 origin).
inline std::string origin_line() { return "Origin: " + std::string(origin) + "\r\n"; }
constexpr auto foreign_origin = "Origin: https://other.example\r\n"sv;
constexpr auto correlation = "0a1b2c"sv; // even lowercase hex, 2..512 (reference-http-v1 §1)
inline std::string correlation_line() {
    return "X-Subathon-Correlation-Id: " + std::string(correlation) + "\r\n";
}

// BF §5 success head with the K1 lines (LG l.36-40, BF l.1029-1058); `correlation` adds the
// echo line in table position 4.
inline std::string ok_reply(std::string_view body, std::string_view echoed = {}) {
    std::string out = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                      "\r\nConnection: close\r\nCache-Control: no-store\r\n"
                      "Content-Type: application/json\r\nX-Content-Type-Options: nosniff\r\n";
    if (!echoed.empty())
        out += "X-Subathon-Correlation-Id: " + std::string(echoed) + "\r\n";
    return out + "\r\n" + std::string(body);
}
// The 403 refusal with the correlation echoed in its body (LG l.38-40, l.151-154).
inline std::string forbidden_with(std::string_view echoed) {
    const std::string body =
        R"({"code":"not_authorized","correlation_id":")" + std::string(echoed) + "\"}";
    return "HTTP/1.1 403 Forbidden\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: application/json\r\n"
           "X-Content-Type-Options: nosniff\r\n\r\n" +
           body;
}
// BF l.1033, l.1116-1118: the fixed 413 control literal.
constexpr auto fixed_413 =
    "HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"sv;

// ---- an open request whose answer is read later ----
struct Open {
    int fd = -1;
    Open() = default;
    Open(const Open &) = delete;
    Open &operator=(const Open &) = delete;
    Open(Open &&o) noexcept : fd(std::exchange(o.fd, -1)) {}
    ~Open() {
        if (fd >= 0)
            ::close(fd);
    }
    // Every byte until the host closes (at most `ms`), pumping Qt events meanwhile.
    Exchange read(int ms = 5000) {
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
            ms);
        return out;
    }
};
inline Open open_request(std::uint16_t port, std::string_view text) {
    Open o;
    o.fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    require(o.fd >= 0, "FIXTURE: socket");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    require(!::connect(o.fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)),
            "FIXTURE: connect");
    require(::send(o.fd, text.data(), text.size(), MSG_NOSIGNAL) ==
                static_cast<ssize_t>(text.size()),
            "FIXTURE: send");
    return o;
}

// ---- test-owned auth seams (port behaviour only) ----
// ACCESS-001 directory: `streamer` is account A.
struct Directory final : auth::DirectoryPort {
    auth::DirectoryAnswer resolve(std::string_view, std::string_view s) override {
        if (s == user())
            return auth::DirectoryEntry{"A", "b1", "r1"};
        return AccountSessionReadFailure::missing;
    }
};
// The sign_in stage dispatcher: by default each stage reads the bound credential (an
// installation-comparing stage) and the completion finishes with `refusal` when set.
struct LoginStages final : auth::AuthStageDispatcher {
    std::optional<std::string> refusal;
    std::vector<std::optional<auth::AuthResult<host::Admitted>>> finished;
    std::optional<host::OwnedReply> execute(auth::AuthExecution &e, auth::StageView) override {
        if (!std::holds_alternative<auth::DirectoryAnswer>(
                e.directory().resolve_original_username()))
            return std::nullopt;
        (void)e.credentials().read_bound_local_credential();
        return host::OwnedReply{};
    }
    std::vector<auth::StageKind> kinds{auth::StageKind::initial_read,
                                       auth::StageKind::accept_verified};
    std::span<const auth::StageKind> stage_kinds() const noexcept override { return kinds; }
    void settle(const auth::AuthSettlementView &) override {}
    void complete(auth::AuthCompletion &c, const auth::StageResultView &) override {
        if (!refusal)
            return;
        const auto *b = reinterpret_cast<const std::byte *>(refusal->data());
        finished.emplace_back(c.finish_auth(auth::ReplyKind::refusal,
                                            {std::vector<std::byte>(b, b + refusal->size())}));
    }
};
// The initial_owner stage dispatcher: never reached by these rows (they act on the handle).
struct SetupStages final : auth::GuardedStageDispatcher {
    std::optional<host::OwnedReply> execute(auth::EnrollmentExecution &,
                                            auth::GuardedStageView) override {
        return std::nullopt;
    }
    void settle(const auth::GuardedSettlementView &) override {}
    void complete(auth::GuardedCompletion &, const auth::GuardedResultView &) override {}
};
// P7-P14: never called before admission; every port answers unavailable.
struct NoProducers final : auth::GuardedProducers {
    static constexpr auto u = AccountSessionReadFailure::unavailable;
    auth::PortRead<auth::PortWrite>
    compare_exchange_binding(const std::optional<auth::BindingFacts> &,
                             const auth::BindingFacts &) override {
        return u;
    }
    auth::PortRead<auth::EnrollmentControl> read_enrollment_control(std::string_view,
                                                                    std::string_view) override {
        return u;
    }
    auth::PortRead<auth::PortWrite>
    compare_exchange_enrollment_control(const auth::EnrollmentControl &,
                                        const auth::ControlTransition &) override {
        return u;
    }
    auth::PortRead<auth::AccessFacts> read_access(std::string_view, std::string_view,
                                                  std::string_view) override {
        return u;
    }
    auth::PortRead<auth::PortWrite> install_access(const auth::AccessAbsence &,
                                                   const auth::InitialAccess &) override {
        return u;
    }
    auth::PortRead<auth::RecoveryControl> read_recovery_control(std::string_view,
                                                                std::string_view) override {
        return u;
    }
    auth::PortRead<auth::PortWrite>
    compare_exchange_recovery_control(const auth::RecoveryControl &,
                                      const auth::RecoveryTransition &) override {
        return u;
    }
    auth::PortRead<auth::PortWrite> append_audit(const auth::AuditEvent &) override { return u; }
};
// P15: one candidate key per call (GE G5).
struct Keys final : auth::CandidateKeyPort {
    unsigned calls = 0;
    auth::AuthResult<auth::PortRead<auth::CandidateAccountKey>>
    next_candidate_account_key() override {
        ++calls;
        return auth::PortRead<auth::CandidateAccountKey>{auth::CandidateAccountKey{"C1"}};
    }
};

struct AuthSetup {
    bool budget = true; // false: the AuthHost never registers its budget (RB3 item 10)
};
// A real Host on the AUTH-composed shipping transport.
struct LiveAuthHost {
    Store store;
    QTemporaryDir scratch;
    std::shared_ptr<Log> log = std::make_shared<Log>();
    std::shared_ptr<Dispatcher> dispatch = std::make_shared<Dispatcher>();
    PolicyOwner owner;
    Sessions sessions;
    Clock clock;
    unsigned resolves = 0;
    std::shared_ptr<Directory> directory = std::make_shared<Directory>();
    std::shared_ptr<LoginStages> stages = std::make_shared<LoginStages>();
    std::shared_ptr<SetupStages> setup_stages = std::make_shared<SetupStages>();
    std::shared_ptr<NoProducers> producers = std::make_shared<NoProducers>();
    std::shared_ptr<Keys> keys = std::make_shared<Keys>();
    std::shared_ptr<ar::AuthBridge> bridge = std::make_shared<ar::AuthBridge>();
    // Admitted originals in admission order; a row's hook acts on the newest one.
    std::vector<auth::AuthRequestHandle> logins, setups;
    std::function<void(auth::AuthRequestHandle &)> on_login, on_setup;
    std::unique_ptr<host::Host> instance;
    std::unique_ptr<auth::AuthHost> auth_host;
    std::uint16_t http_port = 0;

    explicit LiveAuthHost(AuthSetup setup = {}) {
        require(scratch.isValid(), "FIXTURE: scratch parent");
        host::Options o;
        o.store_path = store.path.toStdString();
        o.writer_limits = account_sessions_fixture::limits();
        o.writer_limits.pending_batches = 128;
        o.limits.associations = 4;
        o.limits.per_peer = 2;
        o.auth.requests = 2;
        o.public_routes = {{"POST", std::string(reauth_path)}};
        host::DrogonOptions network;
        network.scratch_parent = QDir(scratch.path()).canonicalPath().toStdString();
        sa::Composition c;
        c.routes = {{std::string(probe), false,
                     [](const ResolvedAccountSession &) { return probe_reply(); }}};
        c.registry = admitted();
        c.facts = reference_facts();
        c.publish = [this](si::Binding &b, const sp::Facts &f) { return owner.publish(b, f); };
        c.policy = owner.policy.get();
        c.installation_ref = "i";
        c.resolve = [this](const SessionLookupRequest &r, bool fresh) -> AccountSessionResolution {
            ++resolves;
            return subathon::server::resolve_current_account_session(r, fresh, sessions, clock);
        };
        ar::Composition ac;
        ac.base.access = std::move(c);
        ac.auth = bridge;
        auto transport = ar::make_drogon_transport(
            network, [this](const host::ListenerEndpoints &e) { http_port = e.http_port; },
            std::move(ac));
        require(std::holds_alternative<std::unique_ptr<host::Transport>>(transport),
                "FIXTURE: AUTH-composed Drogon transport");
        instance = hooks::HostAccess::create(
            std::move(o), std::move(std::get<std::unique_ptr<host::Transport>>(transport)),
            std::make_unique<DispatcherOwner>(dispatch),
            {{}, [l = log](const auto &e) { l->add(e); }});
        auth::AuthPorts ports{{}, directory};
        ports.dispatchers[auth::AuthPurpose::sign_in] = stages;
        auth::GuardedPorts guarded;
        guarded.dispatchers[auth::GuardedPurpose::initial_owner] = setup_stages;
        guarded.producers[auth::GuardedPurpose::initial_owner] = producers;
        guarded.candidate_keys = keys;
        auth_host = std::make_unique<auth::AuthHost>(*instance, *owner.policy, std::move(ports),
                                                     std::move(guarded));
        if (setup.budget) // TB §3: the bundled edge of the reference facts (identities 1)
            require(std::holds_alternative<auth::BudgetRegistered>(
                        auth_host->register_budget({1, 1, 1})),
                    "FIXTURE: cold budget registration");
        bridge->bind(
            *auth_host,
            [this](auth::AuthRequestHandle h) {
                logins.push_back(std::move(h));
                if (on_login)
                    on_login(logins.back());
            },
            [this](auth::AuthRequestHandle h) {
                setups.push_back(std::move(h));
                if (on_setup)
                    on_setup(setups.back());
            });
        success(instance->start([this](auto r) {
            dispatch->failures.call([&] { success(std::move(r), "Startup completion"); });
        }),
                "Host::start");
        require(QTest::qWaitFor([&] { return instance->inspect().state == host::State::serving; },
                                wait_ms),
                "Actual serving");
        require(http_port != 0, "Actual HTTP listener");
    }
    ~LiveAuthHost() {
        log->set_observer({});
        logins.clear();
        setups.clear();
        instance->request_stop();
        if (!QTest::qWaitFor(
                [&] {
                    const auto s = instance->inspect();
                    return (s.state == host::State::stopped || s.state == host::State::failed) &&
                           s.writer_barrier && s.network_barrier && s.owner_cleanup;
                },
                wait_ms))
            std::_Exit(90); // fixture: no fabricated shutdown
        auth_host.reset();
    }
    Exchange send(std::string_view text) { return round_trip(http_port, text); }
    Open open(std::string_view text) { return open_request(http_port, text); }
    // Waits (bounded) until `n` originals of the kind were admitted.
    bool admitted_logins(std::size_t n) {
        return QTest::qWaitFor([&] { return logins.size() >= n; }, 5000);
    }
    bool admitted_setups(std::size_t n) {
        return QTest::qWaitFor([&] { return setups.size() >= n; }, 5000);
    }
};

// The 8 synthetic recovery codes of OS §7 (26 x `0` ... 26 x `7`), concatenated.
inline std::string codes_0_to_7() {
    std::string out;
    for (char c = '0'; c <= '7'; ++c)
        out += std::string(26, c);
    return out;
}
inline std::string recovery_body(const std::string &codes) {
    std::string out = "{\"recovery_codes\":[";
    for (int i = 0; i < 8; ++i)
        out += (i ? ",\"" : "\"") + codes.substr(std::size_t(i) * 26, 26) + "\"";
    return out + "]}";
}
} // namespace api013reg
