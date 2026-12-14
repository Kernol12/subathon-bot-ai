// SPDX-License-Identifier: GPL-3.0-or-later
// API-004 (#284) host rows H01, H04, S04 and S05 (../EXAMPLES.md): negotiate and the overlay
// pages composed as public routes on the real Host, the real Drogon transport and the real
// successor foundation over loopback. One process per row (the native profile and the Drogon
// application install once per process). Expected bytes are written out by hand from
// bounded-http-foundation §3/§5 (correction 21) and http-api-v1 §3/§7.
#include "../../support/api_host_fixture.hpp"

#include <QTemporaryDir>
#include <QtTest>
#include <arpa/inet.h>
#include <cerrno>
#include <poll.h>
#include <subathon/server/api_host_drogon.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/overlay_assets.hpp>
#include <sys/socket.h>
#include <unistd.h>

namespace {
using namespace api_host_fixture;
namespace an = subathon::server::api_negotiation;
namespace oa = subathon::server::overlay_assets;

// N01's 200 framed by the listener: status line, Content-Length 47, the close the request
// asked for, then no_store, json and nosniff, then the 47-byte body.
const std::string negotiated_200 = "HTTP/1.1 200 OK\r\nContent-Length: 47\r\nConnection: close\r\n"
                                   "Cache-Control: no-store\r\nContent-Type: application/json\r\n"
                                   "X-Content-Type-Options: nosniff\r\n\r\n"
                                   "{\"selected_version\":\"api.v1\",\"capabilities\":[]}";
// The listener's fixed 400 control literal (66 bytes), then close.
const std::string listener_400 =
    "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";

constexpr std::string_view p1 = "<!doctype html><title>P1</title><p>synthetic timer page</p>";
constexpr std::string_view p2 = "<!doctype html><title>P2</title><p>synthetic progress page</p>";
std::span<const std::byte> page_bytes(std::string_view s) {
    return {reinterpret_cast<const std::byte *>(s.data()), s.size()};
}
const std::array<oa::Asset, 2> synthetic{
    {{"/overlay/timer", page_bytes(p1)}, {"/overlay/progress", page_bytes(p2)}}};

// Negotiate with an empty enabled set (D4) and both synthetic pages, as composition does.
std::vector<host::PublicRoute> api_004_routes() {
    auto made = an::make_profile(true, {}, "https://subathon.example");
    require(std::holds_alternative<an::Profile>(made), "FIXTURE: profile");
    const auto profile = std::get<an::Profile>(std::move(made));
    std::vector<host::PublicRoute> routes;
    routes.push_back({"POST", "/api/v1/negotiate",
                      [profile](const an::Request &r) { return an::negotiate(profile, r); }});
    for (const auto target : oa::targets)
        routes.push_back({"GET", std::string(target),
                          [](const an::Request &r) { return oa::serve(synthetic, r); }});
    return routes;
}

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

// A real Host with the Drogon transport and the API-004 routes, on a store of `variant`.
struct LiveHost {
    Store store;
    QTemporaryDir scratch;
    std::shared_ptr<Log> log = std::make_shared<Log>();
    std::shared_ptr<Dispatcher> dispatch = std::make_shared<Dispatcher>();
    std::unique_ptr<host::Host> instance;
    std::uint16_t http_port = 0;

    explicit LiveHost(std::string_view variant = "current") : store(variant) {
        require(scratch.isValid(), "FIXTURE: scratch parent");
        host::Options o;
        o.store_path = store.path.toStdString();
        o.writer_limits = account_sessions_fixture::limits();
        o.writer_limits.pending_batches = 128;
        o.limits.associations = 2;
        o.limits.per_peer = 2;
        o.auth.requests = 2;
        o.public_routes = api_004_routes();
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
std::string negotiate_request() {
    const std::string body = R"({"supported_versions":["api.v1"],"required_capabilities":[]})";
    return "POST /api/v1/negotiate HTTP/1.1\r\nHost: localhost\r\n"
           "Content-Type: application/json\r\nContent-Length: " +
           std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
}
std::string bare(std::string_view method, std::string_view target) {
    return std::string(method) + " " + std::string(target) +
           " HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
}
} // namespace

class Api004HostTests : public QObject {
    Q_OBJECT
  private slots:
    // H01: the live negotiate route answers N01 byte for byte, framed by the listener.
    void H01_negotiate_live() {
        QCOMPARE(negotiated_200.size(), std::size_t(148 + 47));
        LiveHost live;
        const auto got = round_trip(live.http_port, negotiate_request());
        QCOMPARE(QByteArray::fromStdString(got.bytes), QByteArray::fromStdString(negotiated_200));
        QVERIFY(got.closed);
    }
    // H04: storage never becomes active on a store without the current catalog, and negotiate
    // still answers as H01: the route reads no authoritative state and uses no Qt queue (D3).
    void H04_negotiate_without_storage() {
        LiveHost live("fresh");
        QVERIFY(QTest::qWaitFor(
            [&] { return live.log->count(hooks::EventKind::inspection_completed) == 1; }, wait_ms));
        QVERIFY(live.log->terminal_refusal());
        QVERIFY(!live.instance->inspect().storage_active);
        const auto got = round_trip(live.http_port, negotiate_request());
        QCOMPARE(QByteArray::fromStdString(got.bytes), QByteArray::fromStdString(negotiated_200));
        QVERIFY(got.closed);
        QVERIFY(!live.instance->inspect().storage_active);
    }
    // S04: no POST route exists for a page; the listener refuses with its fixed 400 and close.
    void S04_page_post_refused_by_listener() {
        QCOMPARE(listener_400.size(), std::size_t(66));
        LiveHost live;
        const auto got = round_trip(live.http_port, bare("POST", "/overlay/timer"));
        QCOMPARE(QByteArray::fromStdString(got.bytes), QByteArray::fromStdString(listener_400));
        QVERIFY(got.closed);
    }
    // S05: a page target with a query is refused by the listener; no page bytes. The control
    // shows the same host serving P1 on the plain target.
    void S05_page_query_refused_by_listener() {
        LiveHost live;
        const auto got = round_trip(live.http_port, bare("GET", "/overlay/timer?k=00"));
        QCOMPARE(QByteArray::fromStdString(got.bytes), QByteArray::fromStdString(listener_400));
        QVERIFY(got.closed);
        const std::string served =
            "HTTP/1.1 200 OK\r\nContent-Length: 59\r\nConnection: close\r\n"
            "Cache-Control: no-store\r\nContent-Type: text/html; charset=utf-8\r\n"
            "X-Content-Type-Options: nosniff\r\n\r\n" +
            std::string(p1);
        QCOMPARE(p1.size(), std::size_t(59));
        const auto control = round_trip(live.http_port, bare("GET", "/overlay/timer"));
        QCOMPARE(QByteArray::fromStdString(control.bytes), QByteArray::fromStdString(served));
        QVERIFY(control.closed);
    }
};

QTEST_GUILESS_MAIN(Api004HostTests)
#include "host_tests.moc"
