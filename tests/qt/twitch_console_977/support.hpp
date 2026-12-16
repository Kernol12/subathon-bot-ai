// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #977 test support: the TWITCH-001 fake ports (tests/qt/twitch_001/fixture.hpp) under a real
// Twitch console on a real local socket (owned by the test thread, which plays the
// authorization thread), a local-socket client and a CLI runner. Synthetic values only.
#include "../twitch_001/fixture.hpp"
#include "twitch_console.hpp"
#include <QDir>
#include <QFile>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include <fcntl.h>
#include <sstream>
#include <stdexcept>
#include <unistd.h>

namespace twitch_console_test {
using namespace twitch_test;
namespace tc = subathon::server::twitch_console;
inline constexpr int timeout = 20000;
inline constexpr auto client_id = "synthetic-client-id";
inline constexpr auto client_secret = "synthetic-client-secret";
inline constexpr auto code = "synthetic-code";
inline constexpr auto cb_url = "https://synthetic.invalid/twitch/callback";

// A fixture precondition; a failure here is never a red.
inline void need(bool condition, const char *what) {
    if (!condition)
        throw std::runtime_error(what);
}
// Every reply a client of this suite received (W19).
inline QList<QByteArray> replies;

struct Setup {
    uid_t server_uid = ::geteuid();
    bool with_callback = true;
    int deadline_ms = tc::default_request_deadline_ms;
    bool start = true;       // h.auth->start()
    bool stored_app = false; // the synthetic application stored before start()
};

// The fakes, and a listening console in a short owner-only folder (a socket path has at most
// 107 bytes). The authority fake knows no session, so any call to it would deny and count.
class Rig final {
  public:
    explicit Rig(Setup s = {}) : dir(QDir::homePath() + "/.t977-XXXXXX") {
        need(dir.isValid(), "Socket folder");
        h.authority.sessions.clear();
        if (s.stored_app)
            h.store.values[Slot::application] = application_bytes(client_id, client_secret);
        if (s.start)
            h.auth->start();
        h.auth->register_required_scopes(GrantRole::broadcaster, "c1", ScopeSet{{"chat:read"}});
        subathon::server::ConnectorSetupContext context;
        if (s.with_callback)
            context.installation_callback_url = cb_url;
        console = std::make_unique<tc::Console>(
            *h.auth, tc::Options{socket, s.server_uid, context, s.deadline_ms});
        need(console->listen(), "Console listens");
    }
    // Nothing reached a port: no HTTP, no unit, no authority call, no audit fact.
    [[nodiscard]] bool no_call() const {
        return h.http.seen.empty() && h.store.staged.empty() && h.authority.current_calls == 0 &&
               h.authority.unit_calls == 0 && h.audit.facts.empty();
    }
    Harness h;
    QTemporaryDir dir;
    QString socket = dir.filePath("c");
    std::unique_ptr<tc::Console> console;
};

// A clean probe of the synthetic pair (state §4 Probe).
inline void script_probe(Harness &h, const std::string &id = client_id) {
    h.http.reply(Endpoint::token, 200, json({{"access_token", "\"app-1\""}}));
    h.http.reply(Endpoint::validate, 200,
                 json({{"client_id", "\"" + id + "\""},
                       {"login", "null"},
                       {"scopes", "[]"},
                       {"user_id", "null"},
                       {"expires_in", "5011271"}}));
}

// Connects, writes `request` and returns every byte received until the server closes. `client`
// lets a row act on the socket while it is open.
inline QByteArray exchange(const QString &path, const QByteArray &request,
                           QLocalSocket **client = nullptr) {
    QLocalSocket s;
    QByteArray got;
    QObject::connect(&s, &QLocalSocket::readyRead, [&] { got += s.readAll(); });
    s.connectToServer(path);
    need(s.waitForConnected(timeout), "Client connects");
    if (client)
        *client = &s;
    s.write(request);
    (void)QTest::qWaitFor([&] { return s.bytesToWrite() == 0 || !s.isOpen(); }, timeout);
    (void)QTest::qWaitFor([&] { return s.state() == QLocalSocket::UnconnectedState; }, timeout);
    if (client)
        *client = nullptr;
    replies.append(got);
    return got;
}

// A file holding `bytes`, opened read-only as a CLI's input.
struct Input {
    Input(const QString &path, const QByteArray &bytes) {
        QFile file(path);
        need(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "Input file");
        file.close();
        fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
        need(fd >= 0, "Input file opens");
    }
    ~Input() { ::close(fd); }
    int fd = -1;
};
// Runs the CLI on its own thread with `fd` as its input while this thread pumps events.
struct CliRun {
    int status = -1;
    QByteArray out;
};
inline CliRun run_cli(const QString &path, tc::Command command, int fd,
                      const std::function<void()> &meanwhile = {}) {
    auto result = std::make_shared<CliRun>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::unique_ptr<QThread> thread(QThread::create([path, command, fd, result, done] {
        std::ostringstream out;
        result->status = tc::run_client(path, command, fd, out);
        result->out = QByteArray::fromStdString(out.str());
        done->store(true);
    }));
    thread->start();
    if (meanwhile)
        meanwhile();
    if (!QTest::qWaitFor([done] { return done->load(); }, timeout)) {
        (void)thread.release(); // left running rather than destroyed while running
        need(false, "CLI returns");
    }
    thread->wait();
    replies.append(result->out);
    return *result;
}
} // namespace twitch_console_test
