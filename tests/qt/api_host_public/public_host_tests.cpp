// SPDX-License-Identifier: GPL-3.0-or-later
// #1338 rows G01-G04: the host's public routes (bounded-http-foundation correction 21, §5
// "Host public routes") on the real Host, the real Drogon transport and the real successor
// foundation over loopback. One process per row (the native profile and the Drogon
// application install once per process). Expected bytes are written out from the contract.
// Row G04 is #1670 (correction 24).
#include "../support/api_host_fixture.hpp"

#include <QTemporaryDir>
#include <QtTest>
#include <arpa/inet.h>
#include <cerrno>
#include <poll.h>
#include <subathon/server/api_host_drogon.hpp>
#include <sys/socket.h>
#include <unistd.h>

namespace {
using namespace api_host_fixture;

// G01's 503: status line, framing, close, then no_store, json and nosniff (165 bytes),
// then the fixed 44-byte body.
const std::string unavailable_503 =
    "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 44\r\nConnection: close\r\n"
    "Cache-Control: no-store\r\nContent-Type: application/json\r\n"
    "X-Content-Type-Options: nosniff\r\n\r\n"
    "{\"code\":\"unavailable\",\"correlation_id\":null}";

// Sends one request to the host's HTTP listener and returns every byte until the host closes
// (at most 5 s), pumping Qt events meanwhile. `closed` reports whether the close was seen.
struct Exchange {
    std::string bytes;
    bool closed = false;
};
Exchange round_trip(std::uint16_t port, std::string_view request) {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    require(fd >= 0, "FIXTURE: socket");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    require(!::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)),
            "FIXTURE: connect");
    require(::send(fd, request.data(), request.size(), MSG_NOSIGNAL) ==
                static_cast<ssize_t>(request.size()),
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

// A real Host with the Drogon transport. `configure` adjusts the host Options.
struct LiveHost {
    Store store;
    QTemporaryDir scratch;
    std::shared_ptr<Log> log = std::make_shared<Log>();
    std::shared_ptr<Dispatcher> dispatch = std::make_shared<Dispatcher>();
    std::unique_ptr<host::Host> instance;
    std::uint16_t http_port = 0;

    explicit LiveHost(const std::function<void(host::Options &)> &configure) {
        require(scratch.isValid(), "FIXTURE: scratch parent");
        host::Options o;
        o.store_path = store.path.toStdString();
        o.writer_limits = account_sessions_fixture::limits();
        o.writer_limits.pending_batches = 128;
        o.limits.associations = 2;
        o.limits.per_peer = 2;
        o.auth.requests = 2;
        configure(o);
        host::DrogonOptions network;
        network.scratch_parent = QDir(scratch.path()).canonicalPath().toStdString();
        auto transport = host::make_drogon_transport(
            network, [this](const host::ListenerEndpoints &e) { http_port = e.http_port; });
        require(std::holds_alternative<std::unique_ptr<host::Transport>>(transport),
                "FIXTURE: Drogon transport");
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
};
std::string request(std::string_view method, std::string_view target) {
    return std::string(method) + " " + std::string(target) + " HTTP/1.1\r\nHost: localhost\r\n\r\n";
}
} // namespace

class PublicHostTests : public QObject {
    Q_OBJECT
  private slots:
    // G01: an admitted request on a public route without a composed handler gets the 503.
    void G01_public_route_503() {
        QCOMPARE(unavailable_503.size(), std::size_t(165 + 44));
        LiveHost live([](host::Options &o) { o.public_routes = {{"GET", "/public/synthetic"}}; });
        const auto got = round_trip(live.http_port, request("GET", "/public/synthetic"));
        QCOMPARE(QByteArray::fromStdString(got.bytes), QByteArray::fromStdString(unavailable_503));
        QVERIFY(got.closed);
    }
    // G02: the 503 does not fit W = 64 + 128 = 192 < 209, so the host closes with no byte.
    void G02_reservation_refused_closes() {
        LiveHost live([](host::Options &o) {
            o.public_routes = {{"GET", "/public/synthetic"}};
            o.limits.response_bytes = 64;
        });
        const auto got = round_trip(live.http_port, request("GET", "/public/synthetic"));
        QCOMPARE(QByteArray::fromStdString(got.bytes), QByteArray());
        QVERIFY(got.closed);
    }
    // G03: an internal route without a valid internal correlation still closes with no byte.
    void G03_internal_route_unchanged() {
        LiveHost live([](host::Options &o) { o.public_routes = {{"GET", "/public/synthetic"}}; });
        const auto got = round_trip(live.http_port, request("POST", "/api-host/diagnostic"));
        QCOMPARE(QByteArray::fromStdString(got.bytes), QByteArray());
        QVERIFY(got.closed);
    }
    // G04 (#1670): the four internal routes and 124 public ones fill the table of 128 (§3,
    // correction 24). The host starts and the last route answers. No access policy here.
    void G04_last_of_128_routes() {
        namespace negotiation = subathon::server::api_negotiation;
        std::vector<host::PublicRoute> routes;
        for (int i = 4; i < 128; ++i)
            routes.push_back({"GET", "/r" + std::to_string(i)});
        QCOMPARE(4 + routes.size(), std::size_t(128));
        routes.back().handler = [](const negotiation::Request &) {
            return negotiation::Reply{200,
                                      {{"Cache-Control", "no-store"},
                                       {"Content-Type", "application/json"},
                                       {"X-Content-Type-Options", "nosniff"}},
                                      "{\"route\":127}"};
        };
        std::optional<LiveHost> live;
        QVERIFY_THROWS_NO_EXCEPTION(
            live.emplace([&](host::Options &o) { o.public_routes = routes; }));
        const auto got = round_trip(
            live->http_port, "GET /r127 HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
        QCOMPARE(QByteArray::fromStdString(got.bytes),
                 QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 13\r\nConnection: close\r\n"
                            "Cache-Control: no-store\r\nContent-Type: application/json\r\n"
                            "X-Content-Type-Options: nosniff\r\n\r\n{\"route\":127}"));
        QVERIFY(got.closed);
    }
};

QTEST_GUILESS_MAIN(PublicHostTests)
#include "public_host_tests.moc"
