// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): the server-console adapter and its CLI client mode,
// identity-enrollment-v1.md §8 (C1-C8).
#include "identity_console.hpp"

#include <QDateTime>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QTimeZone>
#include <QTimer>
#include <cstring>
#include <sodium.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

// identity C5: the key source the host befriends; defined here only, used only by the adapter.
namespace subathon::server::api_host::auth::detail {
struct ConsoleAdapterKeySource {
    static ConsoleAdapterKey make() noexcept { return {}; }
};
} // namespace subathon::server::api_host::auth::detail

namespace subathon::server::identity {
namespace {
constexpr std::size_t request_limit = 64; // C3
constexpr std::string_view code_head = "setup code: ";

// C2: the peer's uid from SO_PEERCRED, or nullopt.
std::optional<uid_t> peer_uid(const QLocalSocket &s) {
    ucred cred{};
    socklen_t size = sizeof cred;
    const auto fd = s.socketDescriptor();
    if (fd < 0 || getsockopt(static_cast<int>(fd), SOL_SOCKET, SO_PEERCRED, &cred, &size) != 0 ||
        size != sizeof cred)
        return std::nullopt;
    return cred.uid;
}
// Answers one line and closes the connection.
void answer(QLocalSocket &s, std::string_view line) {
    s.write(line.data(), static_cast<qint64>(line.size()));
    s.disconnectFromServer();
}

// C4: the invocation's sink. The host writes it once on its Qt thread, through C6; the code
// line passes through one 64-byte guarded buffer that is wiped after the write.
struct Sink final : auth::ConsoleSink {
    QPointer<QLocalSocket> socket;
    bool wrote = false;
    bool write(const auth::ConsoleOutput &out) override {
        if (wrote || !socket || socket->state() != QLocalSocket::ConnectedState)
            return false;
        wrote = true;
        if (out.kind == auth::ConsoleOutput::Kind::owner_exists) {
            answer(*socket, owner_exists_line);
            return true;
        }
        const auto length = code_head.size() + out.code.size() + 1;
        if (out.code.size() != core::enrollment::code_length || length > request_limit ||
            sodium_init() < 0)
            return false;
        auto *line = static_cast<char *>(sodium_malloc(request_limit));
        if (!line)
            return false;
        std::memcpy(line, code_head.data(), code_head.size());
        std::memcpy(line + code_head.size(), out.code.data(), out.code.size());
        line[length - 1] = '\n';
        socket->write(line, static_cast<qint64>(length));
        sodium_memzero(line, request_limit);
        sodium_free(line);
        const auto expires = QDateTime::fromMSecsSinceEpoch(out.expires_utc_ms, QTimeZone::UTC)
                                 .toString(Qt::ISODateWithMs)
                                 .toLatin1();
        socket->write("expires: " + expires + "\n");
        socket->disconnectFromServer();
        return true;
    }
};
// C4: one accepted request: its connection, sink, lease and original.
struct Invocation {
    std::uint64_t serial = 0;
    QPointer<QLocalSocket> socket;
    std::shared_ptr<Sink> sink = std::make_shared<Sink>();
    std::optional<auth::ConsoleLease> lease;
    std::optional<auth::AuthRequestHandle> handle;
};
} // namespace

struct ConsoleAdapter::Impl {
    ConsoleAdapter &self;
    auth::AuthHost &host;
    SetupIssuer &issuer;
    ConsoleOptions options;
    QLocalServer server;
    QTimer poll;
    std::unique_ptr<Invocation> live;
    std::uint64_t serials = 0;

    Impl(ConsoleAdapter &a, auth::AuthHost &h, SetupIssuer &i, ConsoleOptions o)
        : self(a), host(h), issuer(i), options(std::move(o)) {
        poll.setInterval(10);
        QObject::connect(&poll, &QTimer::timeout, &self, [this] { check(); });
        QObject::connect(&server, &QLocalServer::newConnection, &self, [this] { accept(); });
    }
    ~Impl() {
        if (live)
            end_invocation();
    }
    void accept() {
        while (auto *s = server.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            // C2: the peer must be the server's own user, before anything else exists.
            const auto uid = peer_uid(*s);
            if (!uid || *uid != options.server_uid) {
                answer(*s, unavailable_line);
                continue;
            }
            if (live) { // C4: one live invocation
                answer(*s, busy_line);
                continue;
            }
            QObject::connect(s, &QLocalSocket::readyRead, &self,
                             [this, socket = QPointer(s)] { read(socket); });
            if (s->bytesAvailable() > 0)
                read(s);
        }
    }
    // C3: one line of at most 64 bytes, exactly the request line; one request per connection.
    void read(const QPointer<QLocalSocket> &s) {
        if (!s || s->property("answered").toBool())
            return;
        const auto buffered = s->property("request").toByteArray() + s->readAll();
        s->setProperty("request", buffered);
        if (buffered.size() > static_cast<qsizetype>(request_limit))
            return refuse(*s, unavailable_line);
        if (!buffered.contains('\n'))
            return;
        s->setProperty("answered", true);
        if (std::string_view(buffered.constData(), static_cast<std::size_t>(buffered.size())) !=
            request_line)
            return refuse(*s, unavailable_line);
        if (live)
            return refuse(*s, busy_line);
        begin(s);
    }
    void refuse(QLocalSocket &s, std::string_view line) {
        s.setProperty("answered", true);
        answer(s, line);
    }
    // C4/C5: one invocation record with its sink, its scope for one admission, its original.
    void begin(const QPointer<QLocalSocket> &s) {
        auto inv = std::make_unique<Invocation>();
        inv->serial = ++serials;
        inv->socket = s;
        inv->sink->socket = s;
        auto grant =
            host.console_invocation(auth::detail::ConsoleAdapterKeySource::make(), inv->sink);
        inv->lease.emplace(std::move(grant.lease));
        auto q = host.try_begin_console(grant.scope, auth::GuardedPurpose::issue_setup);
        auto *handle = std::get_if<auth::AuthRequestHandle>(&q);
        if (!handle) {
            inv->lease->end();
            const auto *f = std::get_if<auth::AuthFailure>(&q);
            return answer(*s, f && *f == auth::AuthFailure::busy ? busy_line : unavailable_line);
        }
        inv->handle.emplace(std::move(*handle));
        if (!std::holds_alternative<std::uint64_t>(
                inv->handle->try_guarded_stage(auth::GuardedStage::select_issue, {}))) {
            inv->lease->end();
            return answer(*s, unavailable_line);
        }
        // C4: a disconnect ends the invocation; the original then ends at its next use
        // (GE G4) and a commit already made stands (IE I5).
        QObject::connect(s.data(), &QLocalSocket::disconnected, &self,
                         [this, serial = inv->serial] {
                             if (!live || live->serial != serial)
                                 return;
                             live->lease->end();
                             issuer.discard();
                         });
        live = std::move(inv);
        poll.start();
    }
    // Ends the invocation once its original is no longer live.
    void check() {
        if (!live || (live->handle && live->handle->status().state == auth::RequestState::live))
            return;
        end_invocation();
    }
    void end_invocation() {
        poll.stop();
        auto inv = std::move(live);
        if (inv->lease)
            inv->lease->end();
        issuer.discard();
        if (inv->handle && inv->handle->status().state == auth::RequestState::live)
            inv->handle->cancel();
        // C09: an original that ended without output closes the connection with nothing.
        if (inv->socket && !inv->sink->wrote)
            inv->socket->disconnectFromServer();
    }
};

ConsoleAdapter::ConsoleAdapter(auth::AuthHost &host, SetupIssuer &issuer, ConsoleOptions options)
    : impl_(std::make_unique<Impl>(*this, host, issuer, std::move(options))) {}
ConsoleAdapter::~ConsoleAdapter() = default;
// C1: the socket's folder must belong to this process's user with no group or other access;
// the socket itself is created user-only.
bool ConsoleAdapter::listen() {
    const auto folder = QFileInfo(impl_->options.path).absolutePath().toLocal8Bit();
    struct stat st{};
    if (stat(folder.constData(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 077) != 0)
        return false;
    impl_->server.setSocketOptions(QLocalServer::UserAccessOption);
    return impl_->server.listen(impl_->options.path);
}
bool ConsoleAdapter::invocation_live() const noexcept {
    return impl_->live && impl_->live->lease && impl_->live->lease->live();
}

int run_console_client(const QString &path, std::ostream &out) {
    QLocalSocket s;
    s.connectToServer(path);
    if (!s.waitForConnected(5000)) {
        out << unavailable_line;
        return 1;
    }
    s.write(request_line.data(), static_cast<qint64>(request_line.size()));
    s.waitForBytesWritten(5000);
    QByteArray got; // the reply, until the server closes (C7 bounds it)
    while (got.size() < 256 && s.waitForReadyRead(30000))
        got += s.readAll();
    if (s.bytesAvailable() > 0) // a failed write closes the socket: Qt warns on a read then
        got += s.readAll();
    out.write(got.constData(), got.size());
    out.flush();
    return got.startsWith(QByteArray(code_head.data(), static_cast<qsizetype>(code_head.size())))
               ? 0
               : 1;
}
} // namespace subathon::server::identity
