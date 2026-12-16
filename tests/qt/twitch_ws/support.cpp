// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-WS (#1347) test support; see support.hpp.
#include "support.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QFile>
#include <QSslConfiguration>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QThread>
#include <iostream>
#include <sstream>
#include <type_traits>

namespace twitch_ws {

int failures = 0;

bool check(bool ok, std::string_view what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
    return ok;
}

bool wait_until(const std::function<bool()> &done, int ms) {
    QDeadlineTimer deadline(ms);
    while (!done() && !deadline.hasExpired())
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return done();
}

void settle(int ms) {
    wait_until([] { return false; }, ms);
}

namespace {
QByteArray read_file(const QString &name) {
    QFile file(QStringLiteral(TWITCH_WS_CERT_DIR "/") + name);
    if (!file.open(QIODevice::ReadOnly)) {
        check(false, "certificate fixture file missing: " + name.toStdString());
        return {};
    }
    return file.readAll();
}

struct Identity {
    QSslCertificate certificate;
    QSslKey key;
};
Identity identity(const char *name) {
    const auto base = QString::fromLatin1(name);
    return {QSslCertificate(read_file(base + QStringLiteral(".pem")), QSsl::Pem),
            QSslKey(read_file(base + QStringLiteral(".key")), QSsl::Ec, QSsl::Pem)};
}
} // namespace

// --- Client

Client::Client(bool production) {
    QThread *const home = QThread::currentThread();
    auto sink = [this, home](ws::Event event) {
        if (executing_)
            ++inside_;
        if (QThread::currentThread() != home)
            ++foreign_;
        events.push_back(std::move(event));
    };
    port_ = production ? ws::make_qt_port(sink)
                       : ws::detail::make_loopback_port(sink, read_file("ca.pem").toStdString());
}

Client::~Client() {
    port_.reset();
    check(inside_ == 0, "no event reached the sink inside execute, got " + std::to_string(inside_));
    check(foreign_ == 0, "every event came on the port's thread, got " + std::to_string(foreign_) +
                             " on another thread");
}

void Client::execute(const ws::Command &command) {
    executing_ = true;
    port_->execute(command);
    executing_ = false;
}

std::vector<ws::Event> Client::events_for(std::uint64_t id) const {
    std::vector<ws::Event> out;
    for (const auto &event : events)
        if (std::visit([](const auto &e) { return e.id; }, event) == id)
            out.push_back(event);
    return out;
}

// --- Events

bool same(const ws::Event &a, const ws::Event &b) {
    if (a.index() != b.index())
        return false;
    return std::visit(
        [&b](const auto &x) {
            using T = std::decay_t<decltype(x)>;
            const auto &y = std::get<T>(b);
            if constexpr (std::is_same_v<T, ws::Text>)
                return x.id == y.id && x.frame == y.frame;
            else if constexpr (std::is_same_v<T, ws::Closed> || std::is_same_v<T, ws::Failed>)
                return x.id == y.id && x.end.close_code == y.end.close_code &&
                       x.end.http_status == y.end.http_status &&
                       x.end.retry_after == y.end.retry_after;
            else
                return x.id == y.id;
        },
        a);
}

namespace {
template <class T> std::string optional_text(const std::optional<T> &value) {
    if (!value)
        return "-";
    std::ostringstream out;
    out << *value;
    return out.str();
}
std::string describe(const ws::Event &event) {
    return std::visit(
        [](const auto &e) {
            using T = std::decay_t<decltype(e)>;
            const auto id = std::to_string(e.id);
            if constexpr (std::is_same_v<T, ws::Opened>)
                return "Opened{" + id + "}";
            else if constexpr (std::is_same_v<T, ws::Text>)
                return "Text{" + id + ", " + std::to_string(e.frame.size()) + " bytes" +
                       (e.frame.size() <= 40 ? " \"" + e.frame + "\"" : std::string()) + "}";
            else if constexpr (std::is_same_v<T, ws::Binary>)
                return "Binary{" + id + "}";
            else if constexpr (std::is_same_v<T, ws::Pong>)
                return "Pong{" + id + "}";
            else
                return std::string(std::is_same_v<T, ws::Closed> ? "Closed{" : "Failed{") + id +
                       ", {" + optional_text(e.end.close_code) + ", " +
                       optional_text(e.end.http_status) + ", " + optional_text(e.end.retry_after) +
                       "}}";
        },
        event);
}
} // namespace

std::string describe(const std::vector<ws::Event> &events) {
    std::string out = "[";
    for (const auto &event : events)
        out += (out.size() > 1 ? ", " : "") + describe(event);
    return out + "]";
}

void expect(const std::vector<ws::Event> &got, const std::vector<ws::Event> &want,
            std::string_view what) {
    bool ok = got.size() == want.size();
    for (std::size_t i = 0; ok && i < got.size(); ++i)
        ok = same(got[i], want[i]);
    check(ok, std::string(what) + ": got " + describe(got) + ", want " + describe(want));
}

ws::End absent() { return {}; }
ws::End code(std::uint16_t close_code) { return {close_code, std::nullopt, std::nullopt}; }

// --- Peer

Peer::Peer(Kind kind, const char *identity_name, QByteArray answer, bool close)
    : kind_(kind), answer_(std::move(answer)), close_(close) {
    if (kind_ == Kind::tcp_silent) {
        auto *server = new QTcpServer(&context_);
        QObject::connect(server, &QTcpServer::newConnection, &context_, [this, server] {
            while (server->hasPendingConnections()) {
                ++accepted_;
                adopt(server->nextPendingConnection());
            }
        });
        server->listen(QHostAddress::LocalHost, 0);
        port_ = server->serverPort();
    } else {
        auto *server = new QSslServer(&context_);
        const auto id = identity(identity_name);
        auto tls = QSslConfiguration::defaultConfiguration();
        tls.setLocalCertificate(id.certificate);
        tls.setPrivateKey(id.key);
        tls.setPeerVerifyMode(QSslSocket::VerifyNone);
        server->setSslConfiguration(tls);
        QObject::connect(server, &QSslServer::startedEncryptionHandshake, &context_,
                         [this](QSslSocket *) { ++accepted_; });
        QObject::connect(server, &QTcpServer::pendingConnectionAvailable, &context_,
                         [this, server] {
                             while (server->hasPendingConnections())
                                 adopt(server->nextPendingConnection());
                         });
        server->listen(QHostAddress::LocalHost, 0);
        port_ = server->serverPort();
    }
    check(port_ != 0, "peer listens on a loopback port");
}

Peer::~Peer() = default;

std::string Peer::url(std::string_view path) const {
    return "wss://127.0.0.1:" + std::to_string(port_) + std::string(path);
}

Connection *Peer::find(std::string_view target) {
    for (auto &c : connections_)
        if (c->target == QByteArray(target.data(), static_cast<qsizetype>(target.size())))
            return c.get();
    return nullptr;
}

void Peer::adopt(QTcpSocket *socket) {
    connections_.push_back(std::make_unique<Connection>());
    auto &c = *connections_.back();
    c.socket = socket;
    socket->setParent(&context_);
    QObject::connect(socket, &QAbstractSocket::disconnected, &context_, [&c] { c.ended = true; });
    if (kind_ == Kind::tcp_silent)
        return;
    QObject::connect(socket, &QIODevice::readyRead, &context_, [this, &c] { read(c); });
    read(c);
}

void Peer::send(Connection &connection, const QByteArray &frame_bytes) {
    if (!connection.socket)
        return; // the row already failed to reach this connection
    if (!frame_bytes.isEmpty() && (static_cast<unsigned char>(frame_bytes[0]) & 0x0f) == 0x8)
        connection.close_sent = true;
    connection.socket->write(frame_bytes);
}

void Peer::abort(Connection &connection) {
    if (connection.socket)
        connection.socket->abort();
}

namespace {
// The big-endian unsigned value of `size` bytes at `at`.
std::uint64_t big_endian(const QByteArray &bytes, qsizetype at, int size) {
    std::uint64_t value = 0;
    for (int i = 0; i < size; ++i)
        value = (value << 8) | static_cast<unsigned char>(bytes[at + i]);
    return value;
}
} // namespace

void Peer::read(Connection &c) {
    c.received += c.socket->readAll();
    if (!c.upgraded) {
        const auto end = c.received.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const auto head = c.received.left(end);
        c.target = head.left(head.indexOf("\r\n")).split(' ').value(1);
        if (kind_ == Kind::http_answer) {
            c.upgraded = true; // answered; nothing after it is read
            c.socket->write(answer_);
            if (close_)
                c.socket->disconnectFromHost();
            return;
        }
        QByteArray key;
        for (const auto &line : head.split('\n'))
            if (line.toLower().startsWith("sec-websocket-key:"))
                key = line.mid(18).trimmed();
        const auto accept = QCryptographicHash::hash(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11",
                                                     QCryptographicHash::Sha1)
                                .toBase64();
        c.socket->write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                        "Connection: Upgrade\r\nSec-WebSocket-Accept: " +
                        accept + "\r\n\r\n");
        c.upgraded = true;
        c.parsed = end + 4;
    }
    if (kind_ != Kind::websocket)
        return;
    // RFC 6455 5.2: decode every complete client frame.
    for (;;) {
        const auto &in = c.received;
        const auto available = in.size() - c.parsed;
        if (available < 2)
            return;
        const auto b0 = static_cast<unsigned char>(in[c.parsed]);
        const auto b1 = static_cast<unsigned char>(in[c.parsed + 1]);
        qsizetype header = 2;
        std::uint64_t length = b1 & 0x7f;
        if (length == 126) {
            if (available < 4)
                return;
            length = big_endian(in, c.parsed + 2, 2);
            header = 4;
        } else if (length == 127) {
            if (available < 10)
                return;
            length = big_endian(in, c.parsed + 2, 8);
            header = 10;
        }
        const bool masked = (b1 & 0x80) != 0;
        const qsizetype mask_at = c.parsed + header;
        if (masked)
            header += 4;
        if (static_cast<std::uint64_t>(available - header) < length)
            return;
        Frame f{b0 & 0x0f, (b0 & 0x80) != 0, masked,
                in.mid(c.parsed + header, static_cast<qsizetype>(length))};
        if (masked)
            for (qsizetype i = 0; i < f.payload.size(); ++i)
                f.payload[i] = static_cast<char>(f.payload[i] ^ in[mask_at + i % 4]);
        c.parsed += header + static_cast<qsizetype>(length);
        c.frames.push_back(f);
        if (f.opcode == 0x9) { // RFC 6455 5.5.3: pong with the ping's payload
            send(c, frame(0xA, f.payload));
        } else if (f.opcode == 0x8) { // RFC 6455 5.5.1: answer a Close, then end TCP
            if (!c.close_sent)
                send(c, frame(0x8, f.payload));
            c.socket->disconnectFromHost();
            return;
        }
    }
}

QByteArray frame(int opcode, const QByteArray &payload, bool fin) {
    QByteArray out;
    out.append(static_cast<char>((fin ? 0x80 : 0x00) | opcode));
    const auto size = static_cast<std::uint64_t>(payload.size());
    if (size < 126) {
        out.append(static_cast<char>(size));
    } else if (size < 65536) {
        out.append(static_cast<char>(126));
        for (int shift = 8; shift >= 0; shift -= 8)
            out.append(static_cast<char>((size >> shift) & 0xff));
    } else {
        out.append(static_cast<char>(127));
        for (int shift = 56; shift >= 0; shift -= 8)
            out.append(static_cast<char>((size >> shift) & 0xff));
    }
    return out + payload;
}

QByteArray close_payload(std::uint16_t status, const QByteArray &reason) {
    QByteArray out;
    out.append(static_cast<char>(status >> 8));
    out.append(static_cast<char>(status & 0xff));
    return out + reason;
}

Connection &opened(Peer &peer, Client &client, std::uint64_t id, std::string_view path) {
    client.execute(ws::Open{id, peer.url(path)});
    const bool ok = wait_until([&] {
        for (const auto &e : client.events_for(id))
            if (std::holds_alternative<ws::Opened>(e))
                return peer.find(path) != nullptr;
        return false;
    });
    check(ok, "Opened{" + std::to_string(id) + "} for " + std::string(path) + ", events " +
                  describe(client.events));
    static Connection none; // a row without its connection fails above and reads an empty one
    auto *c = peer.find(path);
    return c ? *c : none;
}

std::uint16_t closed_port() {
    QTcpServer probe;
    probe.listen(QHostAddress::LocalHost, 0);
    const auto port = probe.serverPort();
    probe.close();
    return port;
}

} // namespace twitch_ws
