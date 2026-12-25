// SPDX-License-Identifier: GPL-3.0-or-later
// #977: the Twitch console and its CLI client mode (twitch_console.hpp, rows T1-T9).
#include "twitch_console.hpp"

#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <optional>
#include <sodium.h>
#include <subathon/server/twitch_authorization.hpp>
#include <sys/socket.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <vector>

namespace subathon::server {
namespace twitch_console::detail {
struct AdapterTag {};
} // namespace twitch_console::detail
// T2: this adapter's mint; used only after the peer-uid check.
template <> struct ConsoleOperatorMint<twitch_console::detail::AdapterTag> {
    static ConsoleOperator make() { return {}; }
};
} // namespace subathon::server

namespace subathon::server::twitch_console {
namespace {
using namespace twitch;
using Mint = ConsoleOperatorMint<detail::AdapterTag>;
using Bytes = std::span<const unsigned char>;
// T3: the longest request is `twitch-complete`, the URL and its LF; one more byte shows a
// request above the bound.
constexpr std::size_t request_limit = complete_line.size() + url_limit + 1;
constexpr int client_wait_ms = 30000;

struct Command_ {
    std::string_view line;
    std::size_t values; // lines after line 1
    std::size_t bound;  // each value's bound
};
constexpr std::array<Command_, 4> commands{{{application_line, 2, credential_limit},
                                            {link_line, 0, 0},
                                            {complete_line, 1, url_limit},
                                            {status_line, 0, 0}}};

// T2 (copied from streamelements_console.cpp, 977.4 point 7): the peer's uid from SO_PEERCRED.
std::optional<uid_t> peer_uid(const QLocalSocket &s) {
    ucred cred{};
    socklen_t size = sizeof cred;
    const auto fd = s.socketDescriptor();
    if (fd < 0 || getsockopt(static_cast<int>(fd), SOL_SOCKET, SO_PEERCRED, &cred, &size) != 0 ||
        size != sizeof cred)
        return std::nullopt;
    return cred.uid;
}
// Answers and closes the connection.
void answer(QLocalSocket &s, std::string_view reply) {
    s.write(reply.data(), static_cast<qint64>(reply.size()));
    s.disconnectFromServer();
}

// T5: one guarded buffer (libsodium guarded allocation) for a request with its values; wipe()
// zeroes it, and the destructor wipes and frees it.
class Guarded final {
  public:
    Guarded()
        : bytes_(sodium_init() < 0 ? nullptr
                                   : static_cast<unsigned char *>(sodium_malloc(capacity))) {}
    ~Guarded() {
        wipe();
        sodium_free(bytes_);
    }
    Guarded(const Guarded &) = delete;
    Guarded &operator=(const Guarded &) = delete;
    void wipe() noexcept {
        if (bytes_)
            sodium_memzero(bytes_, capacity);
        size = 0;
    }
    [[nodiscard]] unsigned char *data() const noexcept { return bytes_; }
    [[nodiscard]] Bytes view() const noexcept { return {bytes_, size}; }
    static constexpr std::size_t capacity = request_limit + 1;
    std::size_t size = 0;

  private:
    unsigned char *bytes_;
};

bool visible(unsigned char b) { return b >= 0x21 && b <= 0x7e; }
std::string_view text(Bytes b) { return {reinterpret_cast<const char *>(b.data()), b.size()}; }
// T6: a variable value with every byte outside 0x21-0x7E printed as `?`.
std::string shown(std::string_view value) {
    std::string out(value);
    for (auto &c : out)
        if (!visible(static_cast<unsigned char>(c)))
            c = '?';
    return out;
}
// T6: the enumerator names of twitch::Refusal, in declaration order.
constexpr std::array<std::string_view, 21> refusal_names{"denied",
                                                         "resource_limit",
                                                         "invalid_input",
                                                         "callback_unconfigured",
                                                         "application_missing",
                                                         "unknown_state",
                                                         "attempt_expired",
                                                         "authorization_not_completed",
                                                         "stale_application",
                                                         "transport",
                                                         "clock_unavailable",
                                                         "provider_unclassified",
                                                         "client_mismatch",
                                                         "account_changed",
                                                         "bot_is_broadcaster",
                                                         "scope_mismatch",
                                                         "grant_unavailable",
                                                         "credential_unreadable",
                                                         "store_failed",
                                                         "sign_in_unavailable",
                                                         "binding_mismatch"};
std::string refused(Refusal r) {
    return "refused: " + std::string(refusal_names.at(static_cast<std::size_t>(r))) + "\n";
}
constexpr std::array<std::string_view, 4> application_names{"absent", "validated", "unreadable",
                                                            "unknown"};
constexpr std::array<std::string_view, 5> grant_names{"absent", "healthy", "unverified",
                                                      "uncertain", "reauthorization_required"};

// T3: the command of a complete request and its values, or nullopt to refuse; `wait` is set
// while the request may still grow.
struct Parsed {
    std::size_t command = 0;
    std::vector<Bytes> values;
};
std::optional<Parsed> parse(Bytes got, bool &wait) {
    wait = false;
    const auto lf1 = std::ranges::find(got, static_cast<unsigned char>('\n'));
    if (lf1 == got.end()) {
        wait = got.size() < application_line.size();
        return std::nullopt;
    }
    const auto head = text(got.first(static_cast<std::size_t>(lf1 - got.begin()) + 1));
    const auto it = std::ranges::find(commands, head, &Command_::line);
    if (it == commands.end())
        return std::nullopt;
    Parsed out{static_cast<std::size_t>(it - commands.begin()), {}};
    auto rest = got.subspan(head.size());
    while (out.values.size() < it->values) {
        const auto lf = std::ranges::find(rest, static_cast<unsigned char>('\n'));
        const auto line = rest.first(static_cast<std::size_t>(lf - rest.begin()));
        if (line.size() > it->bound || !std::ranges::all_of(line, visible))
            return std::nullopt;
        if (lf == rest.end()) {
            wait = true;
            return std::nullopt;
        }
        if (line.empty())
            return std::nullopt;
        out.values.push_back(line);
        rest = rest.subspan(line.size() + 1);
    }
    if (!rest.empty())
        return std::nullopt;
    return out;
}

// T4: one live invocation, from the T2 check to its end.
struct Invocation {
    Invocation(QLocalSocket *s, ConsoleOperator o) : socket(s), op(std::move(o)) {}
    QPointer<QLocalSocket> socket;
    ConsoleOperator op;
    Guarded request;
    bool calling = false;
    QTimer deadline;
};
using Live = std::shared_ptr<Invocation>;
} // namespace

struct Console::Impl {
    Impl(Console &c, Authorization &a, Options o) : self(c), auth(a), options(std::move(o)) {}
    Console &self;
    Authorization &auth;
    Options options;
    QLocalServer server;
    Live live;

    void accept() {
        while (auto *s = server.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            const auto uid = peer_uid(*s); // T2, before any byte is read
            if (!uid || *uid != options.server_uid) {
                answer(*s, unavailable_line);
                continue;
            }
            if (live) { // T4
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
            if (const auto i = weak.lock(); i && i == live && !i->calling)
                finish(i, unavailable_line);
        });
        QObject::connect(s, &QLocalSocket::readyRead, &self, [this, weak] {
            if (const auto i = weak.lock())
                read(i);
        });
        QObject::connect(s, &QLocalSocket::disconnected, &self, [this, weak] {
            if (const auto i = weak.lock(); i && i == live && !i->calling)
                end(i);
        });
        inv->deadline.start(options.request_deadline_ms);
        if (s->bytesAvailable() > 0)
            read(inv);
    }
    // T3: reads into the guarded buffer until the request is complete or refused.
    void read(const Live &inv) {
        if (inv != live || inv->calling || !inv->socket)
            return;
        auto &buf = inv->request;
        while (inv->socket->bytesAvailable() > 0 && buf.size < Guarded::capacity) {
            const auto n = inv->socket->read(reinterpret_cast<char *>(buf.data() + buf.size),
                                             static_cast<qint64>(Guarded::capacity - buf.size));
            if (n <= 0)
                break;
            buf.size += static_cast<std::size_t>(n);
        }
        bool wait = false;
        const auto parsed = parse(buf.view(), wait);
        if (wait && buf.size < Guarded::capacity)
            return;
        if (!parsed || inv->socket->bytesAvailable() > 0)
            return finish(inv, unavailable_line);
        inv->calling = true;
        inv->deadline.stop();
        const auto reply = call(*inv, *parsed);
        finish(inv, reply);
    }
    // T3, T5, T6: one call on this thread and its reply.
    std::string call(const Invocation &inv, const Parsed &p) {
        const auto &ctx = options.context;
        switch (p.command) {
        case 0: { // twitch-application
            const auto out = auth.submit_application(inv.op, text(p.values[0]), p.values[1], ctx);
            const auto *r = std::get_if<Refusal>(&out);
            return r ? refused(*r) : std::string(validated_line);
        }
        case 1: { // twitch-link
            const auto out = auth.begin_authorization(inv.op, AuthorizationIntent::link, ctx);
            const auto *r = std::get_if<Refusal>(&out);
            return r ? refused(*r) : "authorize: " + shown(std::get<std::string>(out)) + "\n";
        }
        case 2: { // twitch-complete: the query between the first `?` and the first `#`
            const auto url = text(p.values[0]);
            const auto q = url.find('?');
            if (q == std::string_view::npos)
                return std::string(unavailable_line);
            const auto query = url.substr(q + 1, url.find('#', q) - q - 1);
            CallbackQuery cq{std::string(query)};
            const auto out = auth.complete_callback(cq);
            sodium_memzero(cq.raw_query.data(), cq.raw_query.size()); // T5
            const auto *r = std::get_if<Refusal>(&out);
            return r ? refused(*r)
                     : "linked: " + shown(std::get<GrantHealth>(out).login.value_or("")) + "\n";
        }
        default: { // twitch-status
            const auto g = auth.guidance(ctx);
            const auto h = auth.health(GrantRole::broadcaster);
            std::string out = "application: ";
            out += application_names.at(static_cast<std::size_t>(g.state));
            out += g.callback_url ? "\ncallback: configured" : "\ncallback: unconfigured";
            out += "\nbroadcaster: ";
            out += grant_names.at(static_cast<std::size_t>(h.state));
            out += h.login ? "\nlogin: " + shown(*h.login) + "\n" : "\n";
            return out;
        }
        }
    }
    // T6: the reply when the peer is still there, then the end of the invocation.
    void finish(const Live &inv, std::string_view reply) {
        if (inv->socket && inv->socket->state() == QLocalSocket::ConnectedState)
            answer(*inv->socket, reply);
        end(inv);
    }
    void end(const Live &inv) {
        inv->deadline.stop();
        inv->request.wipe();
        if (live == inv)
            live.reset();
    }
};

Console::Console(Authorization &authorization, Options options)
    : impl_(std::make_unique<Impl>(*this, authorization, std::move(options))) {
    QObject::connect(&impl_->server, &QLocalServer::newConnection, this,
                     [this] { impl_->accept(); });
}
Console::~Console() {
    if (impl_->live)
        impl_->end(impl_->live);
}

// T1 (copied from streamelements_console.cpp): the socket's folder must belong to this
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
// T8: terminal echo off while the values are read from a terminal; restored on every return.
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
// T8: one line up to its LF or EOF, appended with its LF; false on a read error or above `bound`.
bool read_line(int fd, Guarded &into, std::size_t bound) {
    std::size_t length = 0;
    for (unsigned char byte = 0;;) {
        const auto n = ::read(fd, &byte, 1);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return false;
        if (n == 0 || byte == '\n')
            break;
        if (++length > bound)
            return false;
        into.data()[into.size++] = byte;
    }
    into.data()[into.size++] = '\n';
    return true;
}
// T8: a printable reply: 1-reply_limit bytes of 0x20-0x7E and LF, ending in LF.
bool printable(const QByteArray &r) {
    return !r.isEmpty() && std::size_t(r.size()) <= reply_limit && r.endsWith('\n') &&
           std::ranges::all_of(r, [](char c) { return c == '\n' || (c >= 0x20 && c <= 0x7e); });
}
} // namespace

int run_client(const QString &path, Command command, int input_fd, std::ostream &out) {
    const auto print = [&out](const QByteArray &reply) {
        out.write(reply.constData(), static_cast<std::streamsize>(reply.size()));
        out.flush();
        for (const char *ok : {"validated\n", "authorize: ", "linked: ", "application: "})
            if (reply.startsWith(ok))
                return 0;
        return 1;
    };
    const QByteArray refused_locally(unavailable_line.data(), unavailable_line.size());
    const auto &c = commands.at(static_cast<std::size_t>(command));
    Guarded request;
    if (!request.data())
        return print(refused_locally);
    std::memcpy(request.data(), c.line.data(), c.line.size());
    request.size = c.line.size();
    if (c.values > 0) {
        const EchoOff echo(input_fd);
        if (!echo.ok)
            return print(refused_locally);
        for (std::size_t i = 0; i < c.values; ++i)
            if (!read_line(input_fd, request, c.bound))
                return print(refused_locally);
    }
    QLocalSocket s;
    s.connectToServer(path);
    if (!s.waitForConnected(client_wait_ms))
        return print(refused_locally);
    s.write(reinterpret_cast<const char *>(request.data()), static_cast<qint64>(request.size));
    while (s.bytesToWrite() > 0 && s.waitForBytesWritten(client_wait_ms)) {
    }
    request.wipe();
    QByteArray got; // the reply, until the server closes
    while (std::size_t(got.size()) <= reply_limit && s.waitForReadyRead(client_wait_ms))
        got += s.readAll();
    if (s.bytesAvailable() > 0) // a failed write closes the socket: Qt warns on a read then
        got += s.readAll();
    return print(printable(got) ? got : refused_locally);
}

} // namespace subathon::server::twitch_console
