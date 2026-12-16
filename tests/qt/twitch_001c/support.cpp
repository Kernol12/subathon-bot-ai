// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001c (#1118) test support; see support.hpp.
#include "support.hpp"

#include <QFile>
#include <QMetaObject>
#include <QSslConfiguration>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <iostream>
#include <sstream>
#include <sys/socket.h>

namespace twitch_001c {

int failures = 0;

bool check(bool ok, std::string_view what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
    return ok;
}

std::string_view generated(std::array<char, 40> &out, std::uint32_t seed) {
    constexpr std::string_view alphabet = "ABCDEFGHJKLMNPQRSTUVWZabcdefghijkmnpqrstuvwz23456789";
    for (auto &c : out) {
        seed = seed * 1664525u + 1013904223u;
        c = alphabet[(seed >> 24) % alphabet.size()];
    }
    return {out.data(), out.size()};
}

namespace {
QByteArray read_file(const QString &name) {
    QFile file(QStringLiteral(TWITCH_001C_CERT_DIR "/") + name);
    if (!file.open(QIODevice::ReadOnly)) {
        check(false, "certificate fixture file missing: " + name.toStdString());
        return {};
    }
    return file.readAll();
}
} // namespace

Identity identity(const char *name) {
    const auto base = QString::fromLatin1(name);
    return {QSslCertificate(read_file(base + QStringLiteral(".pem")), QSsl::Pem),
            QSslKey(read_file(base + QStringLiteral(".key")), QSsl::Ec, QSsl::Pem)};
}

std::string ca_pem() { return read_file(QStringLiteral("ca.pem")).toStdString(); }

QByteArray bytes(std::string_view text) {
    return QByteArray(text.data(), static_cast<qsizetype>(text.size()));
}

namespace {
// The size of the first complete request in `buffer` (header block plus Content-Length body),
// or 0 while it is incomplete.
qsizetype request_size(const QByteArray &buffer) {
    const auto end = buffer.indexOf("\r\n\r\n");
    if (end < 0)
        return 0;
    qsizetype body = 0;
    for (const auto &line : buffer.left(end).split('\n')) {
        const auto field = line.trimmed();
        if (field.toLower().startsWith("content-length:"))
            body = field.mid(15).trimmed().toLongLong();
    }
    const auto total = end + 4 + body;
    return buffer.size() >= total ? total : 0;
}
} // namespace

struct Peer::Impl {
    PeerConfig config;
    QThread thread;
    QObject *context = nullptr; // lives on `thread`; owns the server and every socket
    std::uint16_t port = 0;
    // Touched only on the peer thread.
    struct Connection {
        QTcpSocket *socket = nullptr;
        QByteArray received;
        bool complete = false;
        bool answered = false;
    };
    std::vector<std::shared_ptr<Connection>> connections;
    Observed seen;
    int complete = 0;

    template <class F> void on_thread(F &&f) {
        QMetaObject::invokeMethod(context, std::forward<F>(f), Qt::BlockingQueuedConnection);
    }

    void answer(Connection &c) {
        c.answered = true;
        const auto out = config.answer ? config.answer(c.received) : Answer{};
        if (!out.bytes.isEmpty())
            c.socket->write(out.bytes);
        if (out.after == After::close) {
            c.socket->disconnectFromHost();
        } else if (out.after == After::reset) {
            c.socket->flush();
            const linger hard{1, 0}; // close with RST
            setsockopt(static_cast<int>(c.socket->socketDescriptor()), SOL_SOCKET, SO_LINGER, &hard,
                       sizeof hard);
            c.socket->abort();
        }
    }

    void read(const std::shared_ptr<Connection> &c) {
        c->received += c->socket->readAll();
        if (!c->complete && request_size(c->received) > 0) {
            c->complete = true;
            ++complete;
        }
        if (complete >= config.hold_until)
            for (auto &other : connections)
                if (other->complete && !other->answered)
                    answer(*other);
    }

    void adopt(QTcpSocket *socket) {
        auto c = std::make_shared<Connection>();
        c->socket = socket;
        socket->setParent(context);
        connections.push_back(c);
        QObject::connect(socket, &QIODevice::readyRead, context, [this, c] { read(c); });
        read(c);
    }

    void listen() {
        if (config.kind == PeerConfig::Kind::tls) {
            auto *server = new QSslServer(context);
            auto tls = QSslConfiguration::defaultConfiguration();
            tls.setLocalCertificate(config.identity.certificate);
            tls.setPrivateKey(config.identity.key);
            tls.setPeerVerifyMode(QSslSocket::VerifyNone);
            server->setSslConfiguration(tls);
            QObject::connect(server, &QSslServer::startedEncryptionHandshake, context,
                             [this](QSslSocket *) { ++seen.accepted; });
            QObject::connect(server, &QTcpServer::pendingConnectionAvailable, context,
                             [this, server] {
                                 while (server->hasPendingConnections()) {
                                     ++seen.encrypted;
                                     adopt(server->nextPendingConnection());
                                 }
                             });
            server->listen(QHostAddress::LocalHost, 0);
            port = server->serverPort();
            return;
        }
        auto *server = new QTcpServer(context);
        QObject::connect(server, &QTcpServer::newConnection, context, [this, server] {
            while (server->hasPendingConnections()) {
                auto *socket = server->nextPendingConnection();
                socket->setParent(context);
                ++seen.accepted;
                if (config.kind == PeerConfig::Kind::tcp_client_hello)
                    QObject::connect(socket, &QIODevice::readyRead, context, [this, socket] {
                        if (!seen.client_hello.isEmpty())
                            return;
                        auto &hello = seen.client_hello;
                        const auto chunk = socket->peek(socket->bytesAvailable());
                        if (chunk.size() < 5)
                            return;
                        const auto length = (static_cast<unsigned char>(chunk[3]) << 8) |
                                            static_cast<unsigned char>(chunk[4]);
                        if (chunk.size() < 5 + length)
                            return;
                        hello = chunk.left(5 + length);
                        socket->abort();
                    });
            }
        });
        server->listen(QHostAddress::LocalHost, 0);
        port = server->serverPort();
    }
};

Peer::Peer(PeerConfig config) : impl_(std::make_unique<Impl>()) {
    impl_->config = std::move(config);
    impl_->context = new QObject;
    impl_->context->moveToThread(&impl_->thread);
    impl_->thread.start();
    impl_->on_thread([this] { impl_->listen(); });
    check(impl_->port != 0, "peer listens on a loopback port");
}

Peer::~Peer() {
    impl_->on_thread([this] {
        delete impl_->context;
        impl_->context = nullptr;
    });
    impl_->thread.quit();
    impl_->thread.wait();
}

std::uint16_t Peer::port() const { return impl_->port; }

Observed Peer::observed() {
    QThread::msleep(150);
    Observed out;
    impl_->on_thread([&] {
        out = impl_->seen;
        for (const auto &c : impl_->connections)
            if (impl_->config.kind == PeerConfig::Kind::tls)
                out.received.push_back(c->received);
    });
    return out;
}

PeerConfig answering(const char *name, QByteArray answer, After after) {
    PeerConfig config;
    config.identity = identity(name);
    config.answer = [answer, after](const QByteArray &) { return Answer{answer, after}; };
    return config;
}

std::uint16_t closed_port() {
    QTcpServer probe;
    probe.listen(QHostAddress::LocalHost, 0);
    const auto port = probe.serverPort();
    probe.close();
    return port;
}

std::unique_ptr<tw::TwitchHttpAdapter> adapter_for(std::uint16_t port, std::string host) {
    std::vector<tw::detail::LoopbackRoute> routes;
    routes.push_back({std::move(host), port});
    return tw::detail::TwitchHttpLoopback::make(std::move(routes), ca_pem());
}

bool same(const std::variant<tw::HttpResponse, tw::TransportFailure> &got,
          const std::variant<tw::HttpResponse, tw::TransportFailure> &want) {
    if (got.index() != want.index())
        return false;
    if (const auto *g = std::get_if<tw::TransportFailure>(&got))
        return *g == std::get<tw::TransportFailure>(want);
    const auto &g = std::get<tw::HttpResponse>(got);
    const auto &w = std::get<tw::HttpResponse>(want);
    return g.status == w.status && g.headers == w.headers && g.body == w.body;
}

std::string describe(const std::variant<tw::HttpResponse, tw::TransportFailure> &value) {
    if (const auto *f = std::get_if<tw::TransportFailure>(&value))
        return *f == tw::TransportFailure::not_sent ? "not_sent" : "outcome_unknown";
    const auto &r = std::get<tw::HttpResponse>(value);
    std::ostringstream out;
    out << '{' << r.status << ", [";
    for (const auto &[name, field] : r.headers)
        out << "(\"" << name << "\",\"" << field << "\")";
    out << "], " << r.body.size() << " body bytes}";
    return out.str();
}

} // namespace twitch_001c
