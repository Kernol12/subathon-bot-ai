// SPDX-License-Identifier: GPL-3.0-or-later
// #1467 phase T: stubs for the production Host composition (host.hpp). Serving reports
// `serving`, and each capability answers a fixed wrong value: the production Host is built but
// never started, every HTTP request gets one fixed 200 reply, a WebSocket upgrade gets a fixed
// 101 and a data frame, the console answers a fixed setup-code-shaped line and writes nothing,
// and nothing is advertised. stop() hands over to the program's drain.
#include "host.hpp"

#include <QHostAddress>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <cstring>

namespace subathon::server::program {
namespace {
constexpr char fixed_http[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}";
constexpr char fixed_ws[] = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                            "Connection: Upgrade\r\n\r\n\x82\x01x";
constexpr char fixed_console[] = "setup code: 00000000000000000000000000\n"
                                 "expires: 1970-01-01T00:00:00.000Z\n";

struct NoDispatch final : api_host::CommandDispatcher {
    api_host::OwnedReply diagnostic(api_host::CommandView) override { return {}; }
    void execute(api_host::CommandHandle, api_host::CommandView) override {}
};

// One fixed reply per connection, written once the request head and its body arrived.
void answer(QTcpSocket *s) {
    const auto got = s->peek(1 << 16);
    const auto end = got.indexOf("\r\n\r\n");
    if (end < 0)
        return;
    qsizetype body = 0;
    if (const auto at = got.indexOf("Content-Length: "); at >= 0 && at < end)
        body = got.mid(at + 16, got.indexOf("\r\n", at) - at - 16).toLongLong();
    if (got.size() < end + 4 + body)
        return;
    s->readAll();
    s->write(got.contains("Upgrade: websocket") ? QByteArray(fixed_ws, sizeof fixed_ws - 1)
                                                : QByteArray(fixed_http));
    s->disconnectFromHost();
}
} // namespace

struct Serving::Impl {
    Deployment deployment;
    std::unique_ptr<api_host::Host> host;
    QTcpServer http;
    QLocalServer console;
    std::optional<api_host::ListenerEndpoints> endpoints;
    std::function<void(std::function<void()>)> drain;
};

Serving::Serving(Deployment d) : impl_(std::make_unique<Impl>()) {
    impl_->deployment = std::move(d);
}
Serving::~Serving() = default;

void Serving::start(const Program::Bound &bound, std::function<void(Serve, std::string)> done) {
    auto &i = *impl_;
    i.drain = bound.drain;
    auto transport = api_host::make_drogon_transport(i.deployment.listeners);
    if (auto *t = std::get_if<std::unique_ptr<api_host::Transport>>(&transport))
        i.host = std::make_unique<api_host::Host>(
            i.deployment.host, std::move(*t), std::make_unique<NoDispatch>(),
            api_host::ProductionStore{bound.writer, bound.drain});
    QObject::connect(&i.http, &QTcpServer::newConnection, &i.http, [&i] {
        while (auto *s = i.http.nextPendingConnection()) {
            QObject::connect(s, &QTcpSocket::readyRead, s, [s] { answer(s); });
            QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        }
    });
    if (i.http.listen(QHostAddress::LocalHost)) {
        api_host::ListenerEndpoints e;
        std::strcpy(e.address.data(), "127.0.0.1");
        e.port = e.http_port = i.http.serverPort();
        i.endpoints = e;
    }
    QObject::connect(&i.console, &QLocalServer::newConnection, &i.console, [&i] {
        while (auto *s = i.console.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::readyRead, s, [s] {
                s->readAll();
                s->write(fixed_console);
                s->disconnectFromServer();
            });
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
        }
    });
    (void)i.console.listen(bound.runtime_directory + "/" + console_socket_name);
    done(Serve::serving, "");
}

void Serving::stop(std::function<void()> drained) {
    impl_->http.close();
    impl_->console.close();
    if (impl_->drain)
        return impl_->drain(std::move(drained));
    drained();
}

const api_host::Host *Serving::host() const { return impl_->host.get(); }

std::optional<api_host::ListenerEndpoints> Serving::endpoints() const { return impl_->endpoints; }

std::vector<std::string> Serving::advertised() const { return {}; }

} // namespace subathon::server::program
