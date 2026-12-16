// SPDX-License-Identifier: GPL-3.0-or-later
// #977 tests stage: a fail-closed stub of the Twitch console (twitch_console.hpp, rows T1-T9).
// Every connection is answered `unavailable` and nothing is called; the CLI prints `unavailable`
// and exits 1. The implementation replaces this file.
#include "twitch_console.hpp"

#include <QLocalServer>
#include <QLocalSocket>

namespace subathon::server::twitch_console {

struct Console::Impl {
    explicit Impl(Options o) : options(std::move(o)) {}
    Options options;
    QLocalServer server;
};

Console::Console(twitch::Authorization &, Options options)
    : impl_(std::make_unique<Impl>(std::move(options))) {
    QObject::connect(&impl_->server, &QLocalServer::newConnection, this, [this] {
        while (auto *s = impl_->server.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            s->write(unavailable_line.data(), static_cast<qint64>(unavailable_line.size()));
            s->disconnectFromServer();
        }
    });
}
Console::~Console() = default;
bool Console::listen() { return impl_->server.listen(impl_->options.path); }
bool Console::invocation_live() const noexcept { return false; }

int run_client(const QString &, Command, int, std::ostream &out) {
    out << unavailable_line;
    out.flush();
    return 1;
}

} // namespace subathon::server::twitch_console
