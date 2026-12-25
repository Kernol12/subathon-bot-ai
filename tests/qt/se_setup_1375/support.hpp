// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1375 test support: a disposable credential store with the synthetic #270 key, the console
// under test on it (owned by the test thread), a local-socket client and a CLI runner.
#include "../support/credential_key_fixture.hpp"
#include "streamelements_console.hpp"
#include <QLocalSocket>
#include <QThread>
#include <atomic>
#include <sstream>
#include <subathon/server/sqlite_credential_catalog.hpp>
#include <subathon/server/sqlite_migrations.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
#include <sys/socket.h>

namespace se_setup {
namespace srv = subathon::server;
namespace sc = subathon::server::streamelements_console;
using qt_test_support::require;
inline constexpr int timeout = 20000;
inline constexpr std::string_view installation = "synthetic-installation";

// The scope the contract names (S5; CS l.23), written out here rather than taken from the code.
inline srv::CredentialScope expected_scope() {
    return {installation, srv::ConnectorProvider::streamelements, "streamelements",
            srv::InstallationSubject{}, "astro-jwt"};
}
// Every reply a client of this suite received (K12).
inline QList<QByteArray> replies;

inline void stop(srv::SqliteWriter &writer) {
    auto stopped = std::make_shared<bool>(false);
    if (writer.shutdown([stopped] { *stopped = true; }) == srv::StorageError::none)
        (void)QTest::qWaitFor([stopped] { return *stopped; }, timeout);
}
// Migrates the production credential manifest into a new store at `path` (writer limits as
// TWITCH-001's template).
inline void migrate(const QString &path) {
    srv::SqliteWriter writer;
    require(writer.open(path, {64, 16384, 4194304, 33554432, 65536, 33554432}) ==
                srv::StorageError::none,
            "Template writer opens");
    auto done = std::make_shared<std::optional<srv::MigrationResult>>();
    const auto admitted = srv::SqliteMigrationRunner::enqueue(
        writer,
        {srv::MigrationMode::advance, srv::provider_credentials_repository_manifest(), {}, {}},
        [done](auto result) { done->emplace(std::move(result)); });
    require(admitted.error == srv::StorageError::none &&
                QTest::qWaitFor([done] { return done->has_value(); }, 120000) && (*done)->report,
            "Template migrated");
    stop(writer);
}

// One load of the expected scope: kind 0 value, 1 missing, 2 CredentialError.
struct Loaded {
    int kind = -1;
    QByteArray value;
};
struct Setup {
    srv::StorageLimits limits{};
    bool pass_key = true;
    bool pass_audit = true;
    uid_t server_uid = ::geteuid();
    int deadline_ms = sc::default_request_deadline_ms;
};

// A copy of the migrated template, a writer, the key, and a listening console whose sink
// counts its calls (and runs `on_sink` first when set). The audit port notes each call with the
// record that its session then shows (and runs `on_audit` last when set).
class Rig final {
  public:
    Rig(const QString &migrated, Setup setup = {}) : store(dir.filePath("store.sqlite")) {
        require(dir.isValid() && QFile::copy(migrated, store), "Disposable store copy");
        const auto key_path = keys.file();
        credential_test_support::KeyFixture::write(key_path);
        auto provisioned = credential_test_support::provision_path(key_path);
        require(std::holds_alternative<srv::CredentialKey>(provisioned), "Synthetic key");
        key.emplace(std::get<srv::CredentialKey>(std::move(provisioned)));
        require(writer.open(store, setup.limits) == srv::StorageError::none, "Writer opens");
        sc::Options options{socket, setup.server_uid, std::string(installation),
                            setup.pass_key ? &*key : nullptr, setup.deadline_ms};
        if (setup.pass_audit)
            options.audit = [this](const srv::SqliteWorkSession &s, bool replaced) {
                const auto now =
                    s.execute({"SELECT record FROM main.subathon_provider_credentials", {}});
                audits.append({replaced, now.value(0).value(0).toByteArray()});
                if (on_audit)
                    on_audit();
            };
        console = std::make_unique<sc::Console>(writer, std::move(options), [this] {
            if (on_sink)
                on_sink();
            ++sink_calls;
        });
        require(console->listen(), "Console listens");
    }
    ~Rig() {
        console.reset();
        stop(writer);
    }
    template <class Body> srv::SqliteWorkResult unit(Body body) {
        return qt_test_support::run_work(
            writer,
            [body](srv::SqliteWorkContext c) -> QVariant {
                const auto session = c.begin();
                body(session);
                session.commit();
                return 1;
            },
            timeout);
    }
    void seed(const QByteArray &value) {
        const auto &k = *key;
        const auto bytes = std::span(reinterpret_cast<const unsigned char *>(value.constData()),
                                     static_cast<std::size_t>(value.size()));
        require(unit([&k, bytes](const srv::SqliteWorkSession &s) {
                    require(std::holds_alternative<srv::CredentialStaged>(
                                srv::CredentialRepository(s, k).stage_put(expected_scope(), bytes)),
                            "Seed staged");
                }).transaction == srv::TransactionOutcome::committed,
                "Seed committed");
    }
    Loaded load() {
        auto held = std::make_shared<std::optional<srv::CredentialLoadResult>>();
        const auto &k = *key;
        const auto work = unit([&k, held](const srv::SqliteWorkSession &s) {
            held->emplace(srv::CredentialRepository(s, k).load(expected_scope()));
        });
        require(held->has_value(), "Load ran");
        Loaded out{static_cast<int>((*held)->index()), {}};
        if (auto value = srv::finish_credential_load(std::move(*held), work))
            out.value = credential_test_support::blob(value->bytes());
        return out;
    }
    // Every stored row as {scope, record}, read by an independent reader.
    QList<std::pair<QByteArray, QByteArray>> rows() const {
        srv::SqliteReader reader;
        require(reader.open(store) == srv::StorageError::none, "Reader opens");
        const auto read =
            reader.read({"SELECT scope,record FROM main.subathon_provider_credentials", {}});
        require(read.error == srv::StorageError::none, "Reader reads");
        QList<std::pair<QByteArray, QByteArray>> out;
        for (const auto &row : read.rows)
            out.append({row.at(0).toByteArray(), row.at(1).toByteArray()});
        return out;
    }

    QTemporaryDir dir; // the store
    QString store;
    credential_test_support::KeyFixture keys; // its short 0700 folder also holds the socket,
    QString socket = keys.dir.filePath("c");  // as a socket path has at most 107 bytes
    std::optional<srv::CredentialKey> key;
    srv::SqliteWriter writer;
    int sink_calls = 0;
    std::function<void()> on_sink;
    QList<std::pair<bool, QByteArray>> audits; // replaced, record
    std::function<void()> on_audit;
    std::unique_ptr<sc::Console> console;
};

// Connects to `path`, writes `request` (then half-closes the write side if asked) and returns
// every byte received until the server closes. `client` lets a row act on the socket;
// `closed` reports whether the connection ended within the timeout.
inline QByteArray exchange(const QString &path, const QByteArray &request, bool half_close = false,
                           QLocalSocket **client = nullptr, bool *closed = nullptr) {
    QLocalSocket s;
    QByteArray got;
    QObject::connect(&s, &QLocalSocket::readyRead, [&] { got += s.readAll(); });
    s.connectToServer(path);
    require(s.waitForConnected(timeout), "Client connects");
    if (client)
        *client = &s;
    s.write(request);
    (void)QTest::qWaitFor([&] { return s.bytesToWrite() == 0 || !s.isOpen(); }, timeout);
    if (half_close)
        ::shutdown(static_cast<int>(s.socketDescriptor()), SHUT_WR);
    const bool ended =
        QTest::qWaitFor([&] { return s.state() == QLocalSocket::UnconnectedState; }, timeout);
    if (closed)
        *closed = ended;
    replies.append(got);
    return got;
}
inline QByteArray request(const QByteArray &jwt_line) {
    return QByteArray("streamelements-jwt\n") + jwt_line; // S3, line 1
}

// Runs the CLI on its own thread with `fd` as its input while this thread pumps events.
struct CliRun {
    int status = -1;
    QByteArray out;
};
inline CliRun run_cli(const QString &path, int fd, const std::function<void()> &meanwhile = {}) {
    auto result = std::make_shared<CliRun>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::unique_ptr<QThread> thread(QThread::create([path, fd, result, done] {
        std::ostringstream out;
        result->status = sc::run_client(path, fd, out);
        result->out = QByteArray::fromStdString(out.str());
        done->store(true);
    }));
    thread->start();
    if (meanwhile)
        meanwhile();
    if (!QTest::qWaitFor([done] { return done->load(); }, timeout)) {
        (void)thread.release(); // left running rather than destroyed while running
        require(false, "CLI returns");
    }
    thread->wait();
    replies.append(result->out);
    return *result;
}

} // namespace se_setup
