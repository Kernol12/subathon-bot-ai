// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-WS (#1347): the Qt WebSockets adapter of the outbound WebSocket client port; the rules are
// in websocket_client.hpp. One QWebSocket per accepted Open, all on the port's thread. Every event
// goes through post(), a queued call, so the sink never runs inside execute (1347.1 Q7).
#include <QList>
#include <QMetaObject>
#include <QNetworkProxy>
#include <QObject>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QWebSocket>
#include <chrono>
#include <optional>
#include <subathon/server/detail/websocket_client_loopback.hpp>
#include <subathon/server/websocket_client.hpp>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace subathon::server::websocket_client {
namespace {

// Open's URL rule: an absolute wss URL with a host, without userinfo or fragment.
std::optional<QUrl> accepted_url(const std::string &text) {
    const QUrl url(QString::fromStdString(text), QUrl::StrictMode);
    if (!url.isValid() || url.scheme() != QStringLiteral("wss") || url.host().isEmpty() ||
        !url.userInfo().isEmpty() || url.hasFragment())
        return std::nullopt;
    return url;
}

class QtPort final : public Port {
  public:
    // trusted: the loopback seam's CA list; nullopt is the system trust store.
    QtPort(std::function<void(Event)> sink, std::optional<QList<QSslCertificate>> trusted)
        : sink_(std::move(sink)) {
        tls_ = QSslConfiguration::defaultConfiguration();
        if (trusted)
            tls_.setCaCertificates(*trusted);
        tls_.setPeerVerifyMode(QSslSocket::VerifyPeer);
        tls_.setProtocol(QSsl::SecureProtocols);
    }

    // Aborts every connection without reporting; pending events die with context_.
    ~QtPort() override {
        for (auto &[id, link] : links_) {
            QObject::disconnect(link.socket, nullptr, &context_, nullptr);
            link.socket->abort();
        }
    }

    void execute(const Command &command) override {
        std::visit([this](const auto &c) { run(c); }, command);
    }

  private:
    struct Link {
        QWebSocket *socket = nullptr; // a child of context_
        bool opened = false;          // connected() was seen
        bool closing = false;         // aboutToClose(): a closing handshake took place
        bool silenced = false;        // the caller sent Close
    };

    void run(const Open &open) {
        const auto url = accepted_url(open.url);
        const bool fresh = used_.insert(open.id).second;
        if (!url || !fresh) {
            post(Failed{open.id, {}});
            return;
        }
        const auto id = open.id;
        auto *socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, &context_);
        links_.emplace(id, Link{socket});
        socket->setProxy(QNetworkProxy::NoProxy);
        socket->setSslConfiguration(tls_);
        socket->setMaxAllowedIncomingMessageSize(max_message_bytes);
        socket->setMaxAllowedIncomingFrameSize(max_message_bytes);
        QObject::connect(socket, &QWebSocket::connected, &context_, [this, id] {
            links_.at(id).opened = true;
            post(Opened{id});
        });
        QObject::connect(socket, &QWebSocket::textMessageReceived, &context_,
                         [this, id](const QString &message) {
                             const auto utf8 = message.toUtf8();
                             post(Text{id, std::string(utf8.constData(),
                                                       static_cast<std::size_t>(utf8.size()))});
                         });
        QObject::connect(socket, &QWebSocket::binaryMessageReceived, &context_,
                         [this, id](const QByteArray &) { post(Binary{id}); });
        QObject::connect(socket, &QWebSocket::pong, &context_,
                         [this, id](quint64, const QByteArray &) { post(Pong{id}); });
        QObject::connect(socket, &QWebSocket::aboutToClose, &context_,
                         [this, id] { links_.at(id).closing = true; });
        // The terminal edge. finish() runs queued, once Qt has set error() and closeCode().
        QObject::connect(socket, &QWebSocket::stateChanged, &context_,
                         [this, id](QAbstractSocket::SocketState state) {
                             if (state == QAbstractSocket::UnconnectedState)
                                 QMetaObject::invokeMethod(
                                     &context_, [this, id] { finish(id); }, Qt::QueuedConnection);
                         });
        // Q4: the port's own open deadline. A precise timer: a coarse one may fire 5 % early.
        QTimer::singleShot(std::chrono::milliseconds(open_deadline_ms), Qt::PreciseTimer, socket,
                           [this, id, socket] {
                               const auto it = links_.find(id);
                               if (it != links_.end() && !it->second.opened)
                                   socket->abort();
                           });
        socket->open(*url);
    }

    void run(const Send &send) {
        if (auto *link = live(send.id))
            link->socket->sendTextMessage(
                QString::fromUtf8(send.text.data(), static_cast<qsizetype>(send.text.size())));
    }

    void run(const Ping &ping) {
        if (auto *link = live(ping.id))
            link->socket->ping(QByteArray());
    }

    void run(const Close &close) {
        const auto it = links_.find(close.id);
        if (it == links_.end() || it->second.silenced)
            return;
        auto &link = it->second;
        link.silenced = true;
        silenced_.insert(close.id);
        if (!link.opened) {
            link.socket->abort();
            return;
        }
        link.socket->close(QWebSocketProtocol::CloseCodeNormal);
        auto *socket = link.socket;
        QTimer::singleShot(std::chrono::milliseconds(close_deadline_ms), Qt::PreciseTimer, socket,
                           [socket] { socket->abort(); });
    }

    // The link of an Opened connection the caller has not closed, or nullptr.
    Link *live(std::uint64_t id) {
        const auto it = links_.find(id);
        return it != links_.end() && it->second.opened && !it->second.silenced ? &it->second
                                                                               : nullptr;
    }

    // Reports the end of `id` once. close_code only after a closing handshake: Qt reports 1000
    // for a plain TCP drop too (scope probe S2), which must stay absent.
    void finish(std::uint64_t id) {
        const auto it = links_.find(id);
        if (it == links_.end())
            return;
        const Link link = it->second;
        links_.erase(it);
        QObject::disconnect(link.socket, nullptr, &context_, nullptr);
        link.socket->deleteLater();
        if (link.silenced)
            return;
        if (!link.opened) {
            post(Failed{id, {}});
            return;
        }
        End end;
        if (link.closing && link.socket->error() != QAbstractSocket::RemoteHostClosedError)
            end.close_code = static_cast<std::uint16_t>(link.socket->closeCode());
        post(Closed{id, end});
    }

    // Queues one event for the sink; nothing is delivered for an id the caller has closed.
    void post(Event event) {
        QMetaObject::invokeMethod(
            &context_,
            [this, event = std::move(event)]() mutable {
                const auto id = std::visit([](const auto &e) { return e.id; }, event);
                if (!silenced_.contains(id))
                    sink_(std::move(event));
            },
            Qt::QueuedConnection);
    }

    std::function<void(Event)> sink_;
    QSslConfiguration tls_;
    std::unordered_map<std::uint64_t, Link> links_; // connections not yet finished
    std::unordered_set<std::uint64_t> used_;        // every id given to an Open
    std::unordered_set<std::uint64_t> silenced_;    // every id the caller closed
    QObject context_; // owns every socket and queued call; destroyed first
};

} // namespace

std::unique_ptr<Port> make_qt_port(std::function<void(Event)> sink) {
    return std::make_unique<QtPort>(std::move(sink), std::nullopt);
}

std::unique_ptr<Port> detail::make_loopback_port(std::function<void(Event)> sink,
                                                 std::string ca_pem) {
    return std::make_unique<QtPort>(
        std::move(sink), QSslCertificate::fromData(QByteArray::fromStdString(ca_pem), QSsl::Pem));
}

} // namespace subathon::server::websocket_client
