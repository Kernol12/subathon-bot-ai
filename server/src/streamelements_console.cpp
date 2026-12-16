// SPDX-License-Identifier: GPL-3.0-or-later
// #1375: fail-closed stubs of the StreamElements JWT console (tests commit). Every connection
// is answered `unavailable` and nothing is written; the CLI prints `unavailable` and exits 1.
#include "streamelements_console.hpp"

#include <QLocalServer>
#include <QLocalSocket>

namespace subathon::server::streamelements_console {

CredentialScope streamelements_credential_scope(std::string_view) {
    return {{}, ConnectorProvider::twitch, {}, InstallationSubject{}, {}};
}

CredentialPutResult stage_streamelements_jwt(const ConsoleOperator &, const CredentialRepository &,
                                             std::string_view, std::span<const unsigned char>) {
    return CredentialError::feature_not_implemented;
}

struct Console::Impl {
    Options options;
    QLocalServer server;
};

Console::Console(SqliteWriter &, Options options, GenerationSink)
    : impl_(std::make_unique<Impl>()) {
    impl_->options = std::move(options);
    QObject::connect(&impl_->server, &QLocalServer::newConnection, this, [this] {
        while (auto *s = impl_->server.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            s->write(unavailable_line.data(), static_cast<qint64>(unavailable_line.size()));
            s->disconnectFromServer();
        }
    });
}
Console::~Console() = default;

bool Console::listen() {
    impl_->server.setSocketOptions(QLocalServer::UserAccessOption);
    return impl_->server.listen(impl_->options.path);
}
bool Console::invocation_live() const noexcept { return false; }

int run_client(const QString &, int, std::ostream &out) {
    out << unavailable_line;
    out.flush();
    return 1;
}

} // namespace subathon::server::streamelements_console
