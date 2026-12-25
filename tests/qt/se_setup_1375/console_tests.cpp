// SPDX-License-Identifier: GPL-3.0-or-later
// #1375: rows K01-K18, and #1688: rows K19-K21, of the StreamElements JWT console, one function per
// row (case table in the PR body). Expected values come from the contract rows S1-S9 in
// server/src/streamelements_console.hpp, docs/contracts/server-credential-storage-v1.md (CS)
// and the rulings 1375.2 and 374.2, never from the code. Synthetic values only.
#include "support.hpp"
#include <QLocalServer>
#include <fcntl.h>
#include <pty.h>
#include <termios.h>

using namespace se_setup;

namespace {
const QByteArray stored("stored\n"), busy("busy\n"), unavailable("unavailable\n");
const QByteArray jwt("synthetic-jwt"), jwt2("synthetic-jwt-2");
constexpr int missing = 1, unreadable = 2; // Loaded::kind

QStringList captured; // K12: every Qt message of the suite
QtMessageHandler previous = nullptr;
void capture(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    captured.append(message);
    if (previous)
        previous(type, context, message);
}

QByteArray line(const QByteArray &bytes) { return bytes + '\n'; }
QByteArray view(std::string_view s) { return {s.data(), static_cast<qsizetype>(s.size())}; }
// CS l.59-69: ref = u16 big-endian length || bytes; scope = ref(installation) || provider ||
// ref(connector) || subject || ref(slot). StreamElements is tag 05, installation subject 01.
QByteArray ref(const QByteArray &bytes) {
    return QByteArray(1, static_cast<char>(bytes.size() >> 8)) +
           QByteArray(1, static_cast<char>(bytes.size() & 0xff)) + bytes;
}
QByteArray canonical(char provider, char subject) {
    return ref("synthetic-installation") + QByteArray(1, provider) + ref("streamelements") +
           QByteArray(1, subject) + ref("astro-jwt");
}
// A read-only descriptor on a file holding `bytes`: the CLI's input.
struct Input {
    Input(const QString &path, const QByteArray &bytes) {
        QFile file(path);
        require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
                "Input file written");
        file.close();
        fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
        require(fd >= 0, "Input file opens");
    }
    ~Input() { ::close(fd); }
    int fd = -1;
};
} // namespace

class SeSetup1375 : public QObject {
    Q_OBJECT
    QTemporaryDir templates;
    QString migrated;

  private slots:
    void initTestCase() {
        previous = qInstallMessageHandler(capture);
        migrated = templates.filePath("migrated.sqlite");
        migrate(migrated);
    }
    void cleanupTestCase() { qInstallMessageHandler(previous); }

    // Control: every comparison below is on whole values; each near-miss is unequal.
    void ctrl_whole_tokens() {
        const std::pair<QByteArray, QList<QByteArray>> probes[] = {
            {stored, {"stored", "stored\n\n", "Stored\n", " stored\n", "stored\r\n"}},
            {busy, {"busy", "busy\n\n", "Busy\n"}},
            {unavailable, {"unavailable", "unavailable\n\n", "Unavailable\n", "unavailable\r\n"}},
            {jwt, {"synthetic-jwt\n", jwt2, "synthetic-jw", QByteArray("synthetic-jwt\0", 14)}},
            {"streamelements",
             {QByteArray("streamelements\0", 15), "StreamElements", "streamelement",
              "streamelements-jwt"}},
            {"astro-jwt", {QByteArray("astro-jwt\0", 10), "astro_jwt", "astro-jw", "Astro-jwt"}},
            {"synthetic-installation",
             {QByteArray("synthetic-installation\0", 23), "synthetic-installatio"}},
            {canonical(5, 1), {canonical(4, 1), canonical(6, 1), canonical(5, 2)}},
        };
        for (const auto &[token, misses] : probes)
            for (const auto &miss : misses)
                QVERIFY2(miss != token, miss.toHex().constData());
    }

    // K01 (S5; CS l.23): the scope's five fields; K02 checks its stored canonical bytes.
    void K01_scope() {
        const std::string installation_ref = "synthetic-installation";
        const auto scope = sc::streamelements_credential_scope(installation_ref);
        QCOMPARE(view(scope.installation_ref), QByteArray("synthetic-installation"));
        QVERIFY(scope.provider == srv::ConnectorProvider::streamelements);
        QCOMPARE(view(scope.connector_ref), QByteArray("streamelements"));
        QVERIFY(std::holds_alternative<srv::InstallationSubject>(scope.subject));
        QCOMPARE(view(scope.slot_ref), QByteArray("astro-jwt"));
    }
    // K02 (S3-S7; CS l.33-35, l.60-69): one store into an empty slot.
    void K02_store_into_empty_slot() {
        Rig r(migrated);
        QCOMPARE(exchange(r.socket, request(line(jwt))), stored);
        const auto got = r.load();
        QCOMPARE(got.kind, 0);
        QCOMPARE(got.value, jwt);
        QCOMPARE(r.sink_calls, 1);
        const auto rows = r.rows();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.front().first, canonical(5, 1));
    }
    // K03 (S5, S6): a second store replaces the first and calls the sink again.
    void K03_replace() {
        Rig r(migrated);
        QCOMPARE(exchange(r.socket, request(line(jwt))), stored);
        QCOMPARE(exchange(r.socket, request(line(jwt2))), stored);
        const auto got = r.load();
        QCOMPARE(got.kind, 0);
        QCOMPARE(got.value, jwt2);
        QCOMPARE(r.sink_calls, 2);
    }
    // K04 (S2; IE C2): a peer of another uid is refused before it sends a byte.
    void K04_peer_uid_differs() {
        Rig r(migrated, {.server_uid = ::geteuid() + 1});
        QCOMPARE(exchange(r.socket, {}), unavailable);
        const auto got = r.load();
        QCOMPARE(got.kind, missing);
        QCOMPARE(got.value, QByteArray());
        QCOMPARE(r.sink_calls, 0);
    }
    // K05 (S3): request line 1 other than `streamelements-jwt`.
    void K05_request_line_data() {
        QTest::addColumn<QByteArray>("head");
        QTest::newRow("issue-setup-code") << QByteArray("issue-setup-code\n");
        QTest::newRow("extra-field") << QByteArray("streamelements-jwt extra\n");
        QTest::newRow("upper-case") << QByteArray("STREAMELEMENTS-JWT\n");
        QTest::newRow("65-bytes") << line(QByteArray(65, 'a'));
    }
    void K05_request_line() {
        QFETCH(QByteArray, head);
        Rig r(migrated);
        QCOMPARE(exchange(r.socket, head + line(jwt)), unavailable);
        const auto got = r.load();
        QCOMPARE(got.kind, missing);
        QCOMPARE(got.value, QByteArray());
        QCOMPARE(r.sink_calls, 0);
    }
    // K06 (S3; 1375.2 Q7): JWT lines outside 1 byte or more of 0x21-0x7E.
    void K06_jwt_bytes_data() {
        QTest::addColumn<QByteArray>("jwt_line");
        QTest::newRow("empty") << QByteArray("\n");
        QTest::newRow("space") << QByteArray("synthetic jwt\n");
        QTest::newRow("0x1f") << QByteArray("synthetic\x1fjwt\n");
        QTest::newRow("0x7f") << QByteArray("synthetic\x7fjwt\n");
        QTest::newRow("utf8-e-acute") << QByteArray("synth\xc3\xa9tic-jwt\n");
        QTest::newRow("cr-lf") << QByteArray("synthetic-jwt\r\n");
    }
    void K06_jwt_bytes() {
        QFETCH(QByteArray, jwt_line);
        Rig r(migrated);
        QCOMPARE(exchange(r.socket, request(jwt_line)), unavailable);
        const auto got = r.load();
        QCOMPARE(got.kind, missing);
        QCOMPARE(got.value, QByteArray());
        QCOMPARE(r.sink_calls, 0);
    }
    // K07 (S3; CS l.35; 1375.2 Q4): 65,536 bytes is the bound.
    void K07_at_bound_stored() {
        Rig r(migrated);
        const QByteArray longest(65536, 'a');
        QCOMPARE(exchange(r.socket, request(line(longest))), stored);
        const auto got = r.load();
        QCOMPARE(got.kind, 0);
        QCOMPARE(got.value, longest);
        QCOMPARE(r.sink_calls, 1);
    }
    void K07_over_bound_refused() {
        Rig r(migrated);
        QCOMPARE(exchange(r.socket, request(line(QByteArray(65537, 'a')))), unavailable);
        const auto got = r.load();
        QCOMPARE(got.kind, missing);
        QCOMPARE(got.value, QByteArray());
        QCOMPARE(r.sink_calls, 0);
    }
    // K08 (S3, S4): the request does not end exactly after the JWT line. At EOF before the LF
    // no reply can be written (S4, transport: no writable peer after EOF; advisor 1375.4).
    void K08_request_end_data() {
        QTest::addColumn<QByteArray>("input");
        QTest::addColumn<bool>("half_close");
        QTest::addColumn<QByteArray>("reply");
        QTest::newRow("bytes-after-jwt-line") << request(line(jwt) + "x") << false << unavailable;
        QTest::newRow("eof-before-lf") << request(jwt) << true << QByteArray();
        QTest::newRow("no-jwt-line-by-deadline") << request({}) << false << unavailable;
    }
    void K08_request_end() {
        QFETCH(QByteArray, input);
        QFETCH(bool, half_close);
        QFETCH(QByteArray, reply);
        Rig r(migrated, {.deadline_ms = 300});
        bool closed = false;
        QCOMPARE(exchange(r.socket, input, half_close, nullptr, &closed), reply);
        QVERIFY(closed);
        const auto got = r.load();
        QCOMPARE(got.kind, missing);
        QCOMPARE(got.value, QByteArray());
        QCOMPARE(r.sink_calls, 0);
    }
    // K09 (S4; IE C4, C11): a second entitled connection while one invocation is live.
    void K09_busy() {
        Rig r(migrated);
        QLocalSocket first;
        QByteArray first_got;
        QObject::connect(&first, &QLocalSocket::readyRead, [&] { first_got += first.readAll(); });
        first.connectToServer(r.socket);
        require(first.waitForConnected(timeout), "First client connects");
        (void)QTest::qWaitFor([&] { return r.console->invocation_live(); }, 2000);
        QCOMPARE(exchange(r.socket, request(line(jwt2))), busy);
        first.write(request(line(jwt)));
        (void)QTest::qWaitFor([&] { return first.state() == QLocalSocket::UnconnectedState; },
                              timeout);
        QCOMPARE(first_got, stored);
        const auto got = r.load();
        QCOMPARE(got.value, jwt);
        QCOMPARE(r.sink_calls, 1);
    }
    // K10 (CS l.26, l.28-30): a prior record that does not authenticate stays as stored.
    void K10_unauthenticated_record_kept() {
        Rig r(migrated);
        r.seed(jwt);
        auto rows = r.rows();
        require(rows.size() == 1, "One seeded record");
        auto record = rows.front().second;
        record[record.size() - 1] = static_cast<char>(record.back() ^ 0x01); // AEAD tag
        const auto scope = rows.front().first;
        require(r.unit([&](const srv::SqliteWorkSession &s) {
                     (void)s.execute(
                         {"UPDATE main.subathon_provider_credentials SET record=? WHERE scope=?",
                          {record, scope}});
                 }).transaction == srv::TransactionOutcome::committed,
                "Record altered");
        const auto before = r.rows();
        QCOMPARE(exchange(r.socket, request(line(jwt2))), unavailable);
        QVERIFY(r.rows() == before);
        QCOMPARE(r.load().kind, unreadable);
        QCOMPARE(r.sink_calls, 0);
    }
    // K11 (S5, S6; CS l.46-47): a rolled-back work and an unknown outcome.
    void K11_writer_outcome_data() {
        QTest::addColumn<bool>("unknown");
        QTest::newRow("rollback") << false;
        QTest::newRow("outcome-unknown") << true;
    }
    void K11_writer_outcome() {
        QFETCH(bool, unknown);
        srv::StorageLimits limits;
        if (!unknown)
            limits.bound_value_bytes = 2048; // a 4000-byte JWT then fails inside the work
        Rig r(migrated, {.limits = limits});
        r.seed(jwt);
        if (unknown)
            require(srv::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        r.writer, srv::testing::WorkControlFault::lose_next_commit_ack) ==
                        srv::StorageError::none,
                    "Commit acknowledgement loss installed");
        const auto jwt_line = line(unknown ? jwt2 : QByteArray(4000, 'a'));
        QCOMPARE(exchange(r.socket, request(jwt_line)), unavailable);
        QCOMPARE(r.sink_calls, 0);
        QCOMPARE(r.audits.size(), unknown ? 1 : 0); // a failed write never reaches the port
        if (unknown)
            return; // the writer is closed after an unknown outcome
        const auto got = r.load();
        QCOMPARE(got.kind, 0);
        QCOMPARE(got.value, jwt);
    }
    // K12 (I; S7): no JWT in any Qt message of this suite so far or in any reply.
    void K12_no_leak() {
        Rig r(migrated);
        QCOMPARE(exchange(r.socket, request(line(jwt))), stored);
        const QList<QByteArray> secrets{jwt, QByteArray(4000, 'a')};
        for (qsizetype i = 0; i < captured.size(); ++i)
            for (const auto &secret : secrets)
                QVERIFY2(!captured.at(i).toLatin1().contains(secret),
                         qPrintable(QString("message %1").arg(i)));
        for (qsizetype i = 0; i < replies.size(); ++i)
            for (const auto &secret : secrets)
                QVERIFY2(!replies.at(i).contains(secret), qPrintable(QString("reply %1").arg(i)));
    }
    // K13 (S6; IE C06): the client is gone after the commit and before the reply.
    void K13_disconnect_after_commit() {
        Rig r(migrated);
        QLocalSocket *client = nullptr;
        r.on_sink = [&client] {
            if (client)
                client->abort();
        };
        const auto received = exchange(r.socket, request(line(jwt)), false, &client);
        client = nullptr;
        QCOMPARE(received, QByteArray());
        QCOMPARE(r.sink_calls, 1);
        const auto got = r.load();
        QCOMPARE(got.kind, 0);
        QCOMPARE(got.value, jwt);
        QVERIFY(QTest::qWaitFor([&] { return !r.console->invocation_live(); }, timeout));
    }
    // K14 (S5; CS l.154): no key handle.
    void K14_no_key() {
        Rig r(migrated, {.pass_key = false});
        QCOMPARE(exchange(r.socket, request(line(jwt))), unavailable);
        const auto got = r.load();
        QCOMPARE(got.kind, missing);
        QCOMPARE(got.value, QByteArray());
        QCOMPARE(r.sink_calls, 0);
        QCOMPARE(r.audits.size(), 0);
    }
    // K15 (S1; IE C1): the socket folder must have no group or other access.
    void K15_folder_access() {
        const credential_test_support::KeyFixture dir; // short 0700 folder for sockets
        srv::SqliteWriter writer;                      // never opened: listen() does not use it
        const auto listens = [&](const char *name, mode_t mode) {
            const auto folder = QFile::encodeName(dir.dir.filePath(name));
            require(::mkdir(folder.constData(), 0700) == 0 &&
                        ::chmod(folder.constData(), mode) == 0,
                    "Socket folder made");
            sc::Console console(
                writer, {dir.dir.filePath(name) + "/c", ::geteuid(), "synthetic-installation"}, {});
            return console.listen();
        };
        QCOMPARE(listens("owner-only", 0700), true);
        QCOMPARE(listens("group", 0750), false);
        QCOMPARE(listens("other", 0705), false);
    }
    // K16 (S8; IE C8, C12): the CLI against a live listener and against a refusal.
    void K16_cli() {
        Rig r(migrated);
        const Input in(r.dir.filePath("in-1"), line(jwt));
        const auto ok = run_cli(r.socket, in.fd);
        QCOMPARE(ok.out, stored);
        QCOMPARE(ok.status, 0);
        QCOMPARE(r.load().value, jwt);
        QCOMPARE(r.sink_calls, 1);
        Rig refusing(migrated, {.pass_key = false});
        const Input again(refusing.dir.filePath("in-2"), line(jwt));
        const auto no = run_cli(refusing.socket, again.fd);
        QCOMPARE(no.out, unavailable);
        QCOMPARE(no.status, 1);
    }
    // K17 (I; S8; 1375.2 Q8): echo is off on a terminal while the line is read.
    void K17_cli_echo_off() {
        Rig r(migrated);
        int master = -1, slave = -1;
        require(::openpty(&master, &slave, nullptr, nullptr, nullptr) == 0, "Pseudo-terminal");
        termios mode{};
        require(::tcgetattr(slave, &mode) == 0, "Terminal mode read");
        mode.c_lflag |= ECHO | ICANON;
        require(::tcsetattr(slave, TCSANOW, &mode) == 0, "Echo on before the CLI");
        bool echo_off = false;
        const auto run = run_cli(r.socket, slave, [&] {
            echo_off = QTest::qWaitFor(
                [&] {
                    termios now{};
                    return ::tcgetattr(slave, &now) == 0 && (now.c_lflag & ECHO) == 0;
                },
                5000);
            require(::write(master, "synthetic-jwt\n", 14) == 14, "Line typed");
        });
        QVERIFY(echo_off);
        termios after{};
        QVERIFY(::tcgetattr(slave, &after) == 0 && (after.c_lflag & ECHO) != 0);
        QCOMPARE(run.out, stored);
        QCOMPARE(run.status, 0);
        QByteArray shown(256, '\0');
        (void)::fcntl(master, F_SETFL, O_NONBLOCK);
        const auto n = ::read(master, shown.data(), shown.size());
        shown.resize(n > 0 ? n : 0);
        QVERIFY(!shown.contains(jwt));
        ::close(slave);
        ::close(master);
    }
    // K18 (S8): input above the bound: refused locally, no connection made.
    void K18_cli_over_bound() {
        const credential_test_support::KeyFixture dir; // short 0700 folder for sockets
        QLocalServer listener;
        require(listener.listen(dir.dir.filePath("c")), "Listener");
        const Input in(dir.dir.filePath("in"), line(QByteArray(65537, 'a')));
        const auto run = run_cli(dir.dir.filePath("c"), in.fd);
        QCOMPARE(run.out, unavailable);
        QCOMPARE(run.status, 1);
        QVERIFY(!listener.waitForNewConnection(100));
    }
    // K19 (S5): the audit port runs once in each unit, after the write and before the commit.
    void K19_audit_in_the_unit() {
        Rig r(migrated);
        QCOMPARE(exchange(r.socket, request(line(jwt))), stored);
        QCOMPARE(r.audits.size(), 1);
        QCOMPARE(r.audits.at(0).first, false);
        QVERIFY(r.audits.at(0).second == r.rows().at(0).second);
        QCOMPARE(exchange(r.socket, request(line(jwt2))), stored);
        QCOMPARE(r.audits.size(), 2);
        QCOMPARE(r.audits.at(1).first, true);
        QVERIFY(r.audits.at(1).second == r.rows().at(0).second);
    }
    // K20 (S5, S6): the row cannot be staged, so the token is not stored either.
    void K20_audit_throws() {
        Rig r(migrated);
        r.seed(jwt);
        const auto before = r.rows();
        r.on_audit = [] { throw std::runtime_error("synthetic"); };
        QCOMPARE(exchange(r.socket, request(line(jwt2))), unavailable);
        QCOMPARE(r.sink_calls, 0);
        QVERIFY(r.rows() == before);
        r.on_audit = {};
        QCOMPARE(exchange(r.socket, request(line(jwt2))), stored);
        QCOMPARE(r.sink_calls, 1);
        QCOMPARE(r.load().value, jwt2);
        QCOMPARE(r.audits.size(), 2);
        QVERIFY(r.audits.at(0).first && r.audits.at(1).first);
    }
    // K21 (S5): no audit port.
    void K21_no_audit_port() {
        Rig r(migrated, {.pass_audit = false});
        QCOMPARE(exchange(r.socket, request(line(jwt))), unavailable);
        QCOMPARE(r.load().kind, missing);
        QCOMPARE(r.sink_calls, 0);
    }
};

QTEST_GUILESS_MAIN(SeSetup1375)
#include "console_tests.moc"
