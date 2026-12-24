// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_console.hpp"
#include "session_transport.hpp"

#include <QDeadlineTimer>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QScopeGuard>
#include <QTimer>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sodium.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace subathon::server::overlay {
namespace {
using View = std::string_view;
constexpr View unavailable = "unavailable\n", busy = "busy\n";
constexpr View timer = "issue-overlay-link timer\n", progress = "issue-overlay-link progress\n";
constexpr View timerPath = "/overlay/timer#credential=",
               progressPath = "/overlay/progress#credential=";
constexpr auto limit = View("https://").size() + 253 + progressPath.size() + 68 + 1;
struct Line {
    char data[limit + 1]{};
    ~Line() { sodium_memzero(data, sizeof data); }
};

bool peer(int fd, uid_t uid) {
    ucred cred{};
    socklen_t size = sizeof cred;
    return fd >= 0 && getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &size) == 0 &&
           size == sizeof cred && cred.uid == uid;
}

bool private_directory(const QString &path) {
    struct stat st{};
    return stat(QFile::encodeName(QFileInfo(path).absolutePath()).constData(), &st) == 0 &&
           S_ISDIR(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 077);
}

bool valid_token(View token) {
    return token.size() == 68 && token.starts_with("ov1.") &&
           token.find_first_not_of("0123456789abcdef", 4) == View::npos;
}

View path_for(Projection p) { return p == Projection::timer ? timerPath : progressPath; }

// Never let Qt retain a queued copy of a link. Short delivery closes the
// invocation too. The client accepts only a complete line followed by EOF.
void answer(QLocalSocket &s, View line) {
    if (s.state() != QLocalSocket::ConnectedState)
        return;
    (void)::send(static_cast<int>(s.socketDescriptor()), line.data(), line.size(),
                 MSG_NOSIGNAL | MSG_DONTWAIT);
    s.disconnectFromServer();
}

struct Sink {
    QPointer<QLocalSocket> socket;
    QDeadlineTimer deadline{12000, Qt::PreciseTimer};

    void finish(View origin, Projection p, View token) {
        if (!socket || socket->state() != QLocalSocket::ConnectedState)
            return;
        if (deadline.hasExpired() || !valid_token(token) || socket->bytesAvailable())
            return answer(*socket, unavailable);
        Line line;
        auto *end = line.data;
        for (const auto part : link_parts(origin, p, token))
            end = std::copy(part.begin(), part.end(), end);
        *end++ = '\n';
        answer(*socket, {line.data, static_cast<std::size_t>(end - line.data)});
    }
};
} // namespace

std::array<View, 3> link_parts(View origin, Projection p, View token) {
    return {origin, path_for(p), token};
}
bool valid_origin(View origin) {
    return session_transport_detail::canonical_origin(origin) && origin.find('.') != View::npos;
}

struct Console::Impl {
    QString path;
    uid_t uid;
    std::string origin;
    Issue issue;
    std::shared_ptr<Sink> active;
    QLocalServer server;

    Impl(QString name, uid_t user, std::string base, Issue start)
        : path(std::move(name)), uid(user), origin(std::move(base)), issue(std::move(start)) {
        QObject::connect(&server, &QLocalServer::newConnection, &server, [this] {
            while (auto *s = server.nextPendingConnection())
                accept(s);
        });
    }

    void accept(QLocalSocket *s) {
        QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
        if (!peer(static_cast<int>(s->socketDescriptor()), uid))
            return answer(*s, unavailable);
        if (active)
            return answer(*s, busy);
        s->setReadBufferSize(65);
        QObject::connect(s, &QLocalSocket::disconnected, &server, [this, s] {
            if (active && active->socket == s)
                active.reset();
        });
        QObject::connect(s, &QLocalSocket::readyRead, &server, [this, s] { read(*s); });
        QTimer::singleShot(12000, Qt::PreciseTimer, s, [this, s] {
            if (!active || active->socket != s)
                answer(*s, unavailable);
        });
        if (s->bytesAvailable())
            read(*s);
    }

    void read(QLocalSocket &s) {
        if (s.bytesAvailable() > 64 || (active && active->socket == &s))
            return answer(s, unavailable);
        if (!s.canReadLine())
            return;
        if (active)
            return answer(s, busy);
        const auto request = s.readAll();
        const View line(request.constData(), static_cast<std::size_t>(request.size()));
        if ((line != timer && line != progress) || !valid_origin(origin))
            return answer(s, unavailable);
        const auto p = line == timer ? Projection::timer : Projection::progress;
        active = std::make_shared<Sink>();
        active->socket = &s;
        QTimer::singleShot(12000, Qt::PreciseTimer, &s,
                           [socket = &s] { answer(*socket, unavailable); });
        issue(p, [sink = std::weak_ptr(active), base = origin, p](View token) {
            if (auto live = sink.lock())
                live->finish(base, p, token);
        });
    }
};

Console::Console(QString path, uid_t uid, std::string origin, Issue issue)
    : impl_(std::make_unique<Impl>(std::move(path), uid, std::move(origin), std::move(issue))) {}
Console::~Console() = default;
bool Console::listen() {
    if (!private_directory(impl_->path))
        return false;
    impl_->server.setSocketOptions(QLocalServer::UserAccessOption);
    return impl_->server.listen(impl_->path);
}

namespace {
View exchange_line(const QString &path, Projection p, Line &reply) {
    const auto name = QFile::encodeName(path);
    sockaddr_un addr{};
    struct stat st{};
    if (!private_directory(path) || std::size_t(name.size()) >= sizeof addr.sun_path ||
        lstat(name.constData(), &st) != 0 || !S_ISSOCK(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 077))
        return unavailable;
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, name.constData(), std::size_t(name.size()));
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return unavailable;
    const auto closeSocket = qScopeGuard([fd] { ::close(fd); });
    if (::connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof addr) != 0 ||
        !peer(fd, geteuid()))
        return unavailable;
    const auto request = p == Projection::timer ? timer : progress;
    if (::send(fd, request.data(), request.size(), MSG_NOSIGNAL) != ssize_t(request.size()) &&
        errno != EPIPE)
        return unavailable;
    QDeadlineTimer deadline(12000, Qt::PreciseTimer);
    std::size_t used = 0;
    while (used <= limit && !deadline.hasExpired()) {
        pollfd wait{fd, POLLIN, 0};
        if (::poll(&wait, 1, static_cast<int>(deadline.remainingTime())) <= 0)
            return unavailable;
        const auto n = ::recv(fd, reply.data + used, sizeof reply.data - used, 0);
        if (n < 0)
            return unavailable;
        if (n == 0) {
            View line(reply.data, used);
            if (line == busy)
                return busy;
            const auto suffix = path_for(p);
            if (!line.ends_with('\n') || used <= suffix.size() + 69)
                return unavailable;
            const auto start = used - suffix.size() - 69;
            return valid_origin(line.substr(0, start)) &&
                           line.substr(start, suffix.size()) == suffix &&
                           valid_token(line.substr(used - 69, 68))
                       ? line
                       : unavailable;
        }
        used += static_cast<std::size_t>(n);
    }
    return unavailable;
}
} // namespace

int run_client(const QString &path, Projection p) {
    Line reply;
    const auto line = exchange_line(path, p, reply);
    const auto n = ::write(STDOUT_FILENO, line.data(), line.size());
    return n == ssize_t(line.size()) && line != busy && line != unavailable ? 0 : 1;
}
} // namespace subathon::server::overlay
