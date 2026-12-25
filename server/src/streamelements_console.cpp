// SPDX-License-Identifier: GPL-3.0-or-later
// #1375: the StreamElements JWT console and its CLI client mode (streamelements_console.hpp,
// rows S1-S9).
#include "streamelements_console.hpp"

#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <optional>
#include <sodium.h>
#include <subathon/server/sqlite_writer.hpp>
#include <sys/socket.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

namespace subathon::server {
namespace streamelements_console::detail {
struct AdapterTag {};
} // namespace streamelements_console::detail
// S2: this adapter's mint; used only after the peer-uid check.
template <> struct ConsoleOperatorMint<streamelements_console::detail::AdapterTag> {
    static ConsoleOperator make() { return {}; }
};
} // namespace subathon::server

namespace subathon::server::streamelements_console {
namespace {
using Mint = ConsoleOperatorMint<detail::AdapterTag>;
// S3: line 1, the longest JWT and its LF; one more byte shows a request above the bound.
constexpr std::size_t request_limit = request_line.size() + jwt_limit + 1;
constexpr int client_wait_ms = 30000;

// S2 (copied from identity_console.cpp, 1375.2 Q6): the peer's uid from SO_PEERCRED, or nullopt.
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

// S3: one guarded buffer (libsodium guarded allocation) for the request with the JWT; wipe()
// zeroes it, and the destructor wipes and frees it.
class Guarded final {
  public:
    Guarded()
        : bytes_(sodium_init() < 0
                     ? nullptr
                     : static_cast<unsigned char *>(sodium_malloc(request_limit + 1))) {}
    ~Guarded() {
        wipe();
        sodium_free(bytes_);
    }
    Guarded(const Guarded &) = delete;
    Guarded &operator=(const Guarded &) = delete;
    void wipe() noexcept {
        if (bytes_)
            sodium_memzero(bytes_, request_limit + 1);
        size = 0;
    }
    [[nodiscard]] unsigned char *data() const noexcept { return bytes_; }
    [[nodiscard]] std::span<const unsigned char> view() const noexcept { return {bytes_, size}; }
    static constexpr std::size_t capacity = request_limit + 1;
    std::size_t size = 0;

  private:
    unsigned char *bytes_;
};

// S3: the JWT of a complete request (line 1 exactly, then the JWT line ending in its LF and
// nothing after it), or nullopt when the JWT is empty, too long or holds a byte outside
// 0x21-0x7E. `line2` is everything after line 1 up to and including the first LF.
std::optional<std::span<const unsigned char>> jwt_of(std::span<const unsigned char> line2) {
    const auto jwt = line2.first(line2.size() - 1);
    if (jwt.empty() || jwt.size() > jwt_limit ||
        !std::ranges::all_of(jwt, [](unsigned char b) { return b >= 0x21 && b <= 0x7e; }))
        return std::nullopt;
    return jwt;
}

// S4: one live invocation, from the S2 check to its end.
struct Invocation {
    Invocation(QLocalSocket *s, ConsoleOperator o) : socket(s), op(std::move(o)) {}
    QPointer<QLocalSocket> socket;
    ConsoleOperator op;
    Guarded request;
    std::span<const unsigned char> jwt;
    bool writing = false;
    QTimer deadline;
};
using Live = std::shared_ptr<Invocation>;
} // namespace

CredentialScope streamelements_credential_scope(std::string_view installation_ref) {
    return {installation_ref, ConnectorProvider::streamelements, connector_ref,
            InstallationSubject{}, slot_ref};
}

CredentialPutResult stage_streamelements_jwt(const ConsoleOperator &,
                                             const CredentialRepository &repository,
                                             std::string_view installation_ref,
                                             std::span<const unsigned char> jwt) {
    return repository.stage_put(streamelements_credential_scope(installation_ref), jwt);
}

struct Console::Impl {
    Console &self;
    SqliteWriter &writer;
    Options options;
    GenerationSink sink;
    QLocalServer server;
    Live live;

    ~Impl() {
        if (live)
            end(live);
    }
    void accept() {
        while (auto *s = server.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            // S2: the peer must be the server's own user, before any byte is read.
            const auto uid = peer_uid(*s);
            if (!uid || *uid != options.server_uid) {
                answer(*s, unavailable_line);
                continue;
            }
            if (live) { // S4
                answer(*s, busy_line);
                continue;
            }
            begin(s);
        }
    }
    void begin(QLocalSocket *s) {
        auto inv = std::make_shared<Invocation>(s, Mint::make());
        if (!inv->request.data())
            return answer(*s, unavailable_line);
        live = inv;
        const std::weak_ptr<Invocation> weak = inv;
        inv->deadline.setSingleShot(true);
        QObject::connect(&inv->deadline, &QTimer::timeout, &self, [this, weak] {
            if (const auto i = weak.lock(); i && i == live && !i->writing)
                finish(i, unavailable_line);
        });
        QObject::connect(s, &QLocalSocket::readyRead, &self, [this, weak] {
            if (const auto i = weak.lock())
                read(i);
        });
        // S4: a peer gone before the request is complete ends the invocation; once the work
        // is admitted, its completion ends it (S6).
        QObject::connect(s, &QLocalSocket::disconnected, &self, [this, weak] {
            if (const auto i = weak.lock(); i && i == live && !i->writing)
                end(i);
        });
        inv->deadline.start(options.request_deadline_ms);
        if (s->bytesAvailable() > 0)
            read(inv);
    }
    // S3: reads into the guarded buffer until the request is complete or refused.
    void read(const Live &inv) {
        if (inv != live || inv->writing || !inv->socket)
            return;
        auto &buf = inv->request;
        while (inv->socket->bytesAvailable() > 0 && buf.size < Guarded::capacity) {
            const auto n = inv->socket->read(reinterpret_cast<char *>(buf.data() + buf.size),
                                             static_cast<qint64>(Guarded::capacity - buf.size));
            if (n <= 0)
                break;
            buf.size += static_cast<std::size_t>(n);
        }
        const auto got = buf.view();
        const auto head = std::min(got.size(), request_line.size());
        if (std::memcmp(got.data(), request_line.data(), head) != 0)
            return finish(inv, unavailable_line);
        const auto rest = got.subspan(head);
        const auto lf = std::ranges::find(rest, static_cast<unsigned char>('\n'));
        if (lf == rest.end()) {
            if (buf.size == Guarded::capacity) // above the bound
                finish(inv, unavailable_line);
            return;
        }
        const auto line2 = rest.first(static_cast<std::size_t>(lf - rest.begin()) + 1);
        const auto jwt = jwt_of(line2);
        if (line2.size() != rest.size() || inv->socket->bytesAvailable() > 0 || !jwt)
            return finish(inv, unavailable_line);
        inv->jwt = *jwt;
        write(inv);
    }
    // S5: one writer work stages the JWT under the invocation's ConsoleOperator and its audit row,
    // and commits.
    void write(const Live &inv) {
        if (!options.key || !options.audit)
            return finish(inv, unavailable_line);
        inv->writing = true;
        inv->deadline.stop();
        const CredentialKey &key = *options.key;
        auto work = [inv, &key, installation = options.installation_ref,
                     audit = options.audit](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            const CredentialRepository repository(session, key);
            const auto put = stage_streamelements_jwt(inv->op, repository, installation, inv->jwt);
            const auto *staged = std::get_if<CredentialStaged>(&put);
            if (!staged) {
                session.rollback();
                return {};
            }
            audit(session, staged->replaced);
            session.commit();
            return true;
        };
        auto done = [guard = QPointer<Console>(&self), this, inv](SqliteWorkResult result) {
            // S6: stored only after an acknowledged COMMIT and normal completion.
            const bool stored = result.transaction == TransactionOutcome::committed &&
                                result.error == WorkError::none && result.value.has_value();
            if (!guard)
                return inv->request.wipe();
            if (stored && sink)
                sink();
            finish(inv, stored ? stored_line : unavailable_line);
        };
        if (writer.enqueue_work(std::move(work), std::move(done)) != StorageError::none)
            finish(inv, unavailable_line);
    }
    // S7: one reply line when the peer is still there, then the end of the invocation.
    void finish(const Live &inv, std::string_view line) {
        if (inv->socket && inv->socket->state() == QLocalSocket::ConnectedState)
            answer(*inv->socket, line);
        end(inv);
    }
    void end(const Live &inv) {
        inv->deadline.stop();
        inv->request.wipe();
        inv->jwt = {};
        if (live == inv)
            live.reset();
    }
};

Console::Console(SqliteWriter &writer, Options options, GenerationSink sink)
    : impl_(std::make_unique<Impl>(*this, writer, std::move(options), std::move(sink))) {
    QObject::connect(&impl_->server, &QLocalServer::newConnection, this,
                     [this] { impl_->accept(); });
}
Console::~Console() = default;

// S1 (copied from identity_console.cpp, 1375.2 Q6): the socket's folder must belong to this
// process's user with no group or other access; the socket itself is created user-only.
bool Console::listen() {
    const auto folder = QFileInfo(impl_->options.path).absolutePath().toLocal8Bit();
    struct stat st{};
    if (stat(folder.constData(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 077) != 0)
        return false;
    impl_->server.setSocketOptions(QLocalServer::UserAccessOption);
    return impl_->server.listen(impl_->options.path);
}
bool Console::invocation_live() const noexcept { return impl_->live != nullptr; }

namespace {
// S8: terminal echo off while the line is read from a terminal; restored on every return.
struct EchoOff {
    explicit EchoOff(int input) : fd(input) {
        termios mode{};
        if (!::isatty(fd))
            return;
        ok = ::tcgetattr(fd, &mode) == 0;
        if (!ok)
            return;
        saved = mode;
        mode.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        if (::tcsetattr(fd, TCSANOW, &mode) != 0) {
            saved.reset();
            ok = false;
        }
    }
    ~EchoOff() {
        if (saved)
            (void)::tcsetattr(fd, TCSANOW, &*saved);
    }
    EchoOff(const EchoOff &) = delete;
    EchoOff &operator=(const EchoOff &) = delete;
    int fd;
    bool ok = true;
    std::optional<termios> saved;
};
} // namespace

int run_client(const QString &path, int input_fd, std::ostream &out) {
    const auto print = [&out](std::string_view line) {
        out.write(line.data(), static_cast<std::streamsize>(line.size()));
        out.flush();
        return line == stored_line ? 0 : 1;
    };
    Guarded request;
    if (!request.data())
        return print(unavailable_line);
    std::memcpy(request.data(), request_line.data(), request_line.size());
    request.size = request_line.size();
    {
        // S8: one line, up to its LF or EOF; refused locally above the bound.
        const EchoOff echo(input_fd);
        if (!echo.ok)
            return print(unavailable_line);
        for (unsigned char byte = 0;;) {
            const auto n = ::read(input_fd, &byte, 1);
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0)
                return print(unavailable_line);
            if (n == 0 || byte == '\n')
                break;
            if (request.size == request_limit - 1)
                return print(unavailable_line);
            request.data()[request.size++] = byte;
        }
    }
    request.data()[request.size++] = '\n';
    QLocalSocket s;
    s.connectToServer(path);
    if (!s.waitForConnected(client_wait_ms))
        return print(unavailable_line);
    s.write(reinterpret_cast<const char *>(request.data()), static_cast<qint64>(request.size));
    while (s.bytesToWrite() > 0 && s.waitForBytesWritten(client_wait_ms)) {
    }
    request.wipe();
    QByteArray got; // the reply, until the server closes (S7 bounds it)
    while (got.size() <= 64 && s.waitForReadyRead(client_wait_ms))
        got += s.readAll();
    if (s.bytesAvailable() > 0) // a failed write closes the socket: Qt warns on a read then
        got += s.readAll();
    // S7: print one of the three lines once; anything else counts as unavailable.
    for (const auto line : {stored_line, busy_line, unavailable_line})
        if (got == QByteArray(line.data(), static_cast<qsizetype>(line.size())))
            return print(line);
    return print(unavailable_line);
}

} // namespace subathon::server::streamelements_console
