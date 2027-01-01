// SPDX-License-Identifier: GPL-3.0-or-later
// #1497 plan revision 2, decisions 1497.2 and 1497.4. Simulated operator mappings,
// real executable and loopback. No edge process or claim of deployment admission.
#include "../session_003/fixture.hpp"

#include <QCryptographicHash>
#include <QNetworkProxy>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <optional>
#include <sys/inotify.h>
#include <sys/stat.h>

namespace {
bool mode(const QString &path, mode_t bits) {
    return ::chmod(QFile::encodeName(path).constData(), bits) == 0;
}

QByteArray digest(const char *path) {
    QFile input(QString::fromLocal8Bit(path));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!input.open(QIODevice::ReadOnly) || !hash.addData(&input))
        return {};
    return hash.result();
}

struct Child {
    QProcess process;
    ~Child() {
        if (process.state() != QProcess::NotRunning) {
            process.kill();
            process.waitForFinished(5000);
        }
    }
};

bool connectLocal(QTcpSocket &socket, quint16 port) {
    socket.setProxy(QNetworkProxy::NoProxy);
    socket.connectToHost(QHostAddress::LocalHost, port);
    return socket.waitForConnected(500);
}

std::string negotiate(std::string origin) {
    const std::string body = R"({"supported_versions":["api.v1"],"required_capabilities":[]})";
    return session003::request("POST", "/api/v1/negotiate",
                               "Origin: " + origin +
                                   "\r\nContent-Type: application/json\r\nContent-Length: " +
                                   std::to_string(body.size()) + "\r\n") +
           body;
}

// Only name known diagnostics in failure output. Never print the child's streams.
QByteArray reason(const QByteArray &output) {
    for (const auto &line : output.split('\n'))
        if (line == "deployment.arguments" || line == "deployment.invalid" ||
            line == "deployment.unavailable")
            return line;
    return output.contains("Expected --configuration") ? "generic usage" : "no deployment reason";
}

void variants(std::initializer_list<const char *> names) {
    QTest::addColumn<QByteArray>("variant");
    for (auto name : names)
        QTest::newRow(name) << QByteArray(name);
}

void mutations() {
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("after");
}

void change(const char *name, QByteArray before, QByteArray after) {
    QTest::newRow(name) << before << after;
}
} // namespace

class DeploymentTests : public QObject {
    Q_OBJECT
    std::optional<QTemporaryDir> root;
    QString folder, file, runtime, storage;
    QStringList arguments;
    QByteArray record, artifact, profile;
    quint16 port = 0;

    void writeRecord(mode_t permissions = 0400) {
        QFile out(file);
        QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        QCOMPARE(out.write(record), record.size());
        QVERIFY(out.flush());
        out.close();
        QVERIFY(mode(file, permissions));
        struct stat st{};
        QVERIFY(::lstat(QFile::encodeName(file).constData(), &st) == 0 && st.st_nlink == 1);
    }

    void refuse(const QByteArray &expected, bool protectedInput = false) {
        if (!protectedInput)
            writeRecord();
        if (QTest::currentTestFailed())
            return;

        // Observe transient creations too, including a socket removed during shutdown.
        QFile events;
        QVERIFY(events.open(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK), QIODevice::ReadOnly,
                            QFileDevice::AutoCloseHandle));
        for (const auto &dir : {runtime, storage})
            QVERIFY(::inotify_add_watch(events.handle(), QFile::encodeName(dir).constData(),
                                        IN_CREATE | IN_MOVED_TO) >= 0);
        if (protectedInput)
            QVERIFY(::inotify_add_watch(events.handle(), QFile::encodeName(folder).constData(),
                                        IN_ACCESS) >= 0);

        Child child;
        auto &server = child.process;
        server.start(API_009A_HOST_SERVER, arguments);
        QVERIFY(server.waitForStarted(5000));
        QVERIFY(server.waitForFinished(10000));
        QCOMPARE(server.exitStatus(), QProcess::NormalExit);
        QVERIFY(server.exitCode() != 0);
        const auto out = server.readAllStandardOutput();
        const auto err = server.readAllStandardError();
        const auto output = out + '\n' + err;
        pollfd watcher{events.handle(), POLLIN, 0};
        QCOMPARE(::poll(&watcher, 1, 0), 0);
        QVERIFY(!QFileInfo::exists(storage + "/timer.db"));
        QVERIFY(!QFileInfo::exists(runtime + "/identity-console.sock"));
        QVERIFY(!output.contains("listening "));
        QTcpSocket probe;
        QVERIFY(!connectLocal(probe, port));
        QCOMPARE(reason(output), expected);
        // Check both streams without exposing any supplied paths or data on failure.
        for (const auto &arg : arguments)
            if (!arg.startsWith("--"))
                QVERIFY(!output.contains(arg.toUtf8()));
        QVERIFY(!output.contains("distinctive-operator-input"));
        QVERIFY(!output.contains("private-marker"));
        for (const auto &line : record.split('\n')) {
            const auto value = line.mid(line.indexOf('=') + 1);
            if (!value.isEmpty())
                QVERIFY(!output.contains(value));
        }
    }

    void invalidRecord() {
        QFETCH(QByteArray, before);
        QFETCH(QByteArray, after);
        QCOMPARE(record.count(before), 1);
        record.replace(before, after);
        refuse("deployment.invalid");
    }

    void wire(const std::string &request, int expected) {
        writeRecord();
        if (QTest::currentTestFailed())
            return;
        Child child;
        auto &server = child.process;
        server.start(API_009A_HOST_SERVER, arguments);
        QVERIFY(server.waitForStarted(5000));

        // Wait for the serving log, then connect and send once.
        // Observe the first HTTP reply, even if it is 503.
        QTcpSocket socket;
        QDeadlineTimer deadline(60000);
        server.setReadChannel(QProcess::StandardError);
        const auto listening = "listening 127.0.0.1:" + QByteArray::number(port) + '\n';
        const bool listeningOrExited = QTest::qWaitFor(
            [&] {
                if (server.state() == QProcess::NotRunning)
                    return true;
                const auto log = server.peek(server.bytesAvailable());
                return log.startsWith(listening) || log.contains('\n' + listening);
            },
            deadline);
        QVERIFY2(listeningOrExited, "server connection timeout");
        while (server.state() != QProcess::NotRunning && !connectLocal(socket, port)) {
            socket.abort();
            if (server.state() == QProcess::NotRunning || server.waitForFinished(20))
                break;
            QVERIFY2(!deadline.hasExpired(), "server connection timeout");
        }
        QByteArray reply;
        if (socket.state() == QAbstractSocket::ConnectedState) {
            const auto bytes = QByteArray::fromStdString(request);
            QCOMPARE(socket.write(bytes), bytes.size());
            QVERIFY(socket.waitForDisconnected(20000));
            reply = socket.readAll();
        } else {
            QCOMPARE(server.exitStatus(), QProcess::NormalExit);
            qInfo("No HTTP reply, child diagnostic: %s",
                  reason(server.readAllStandardError()).constData());
        }
        const int status = reply.split(' ').value(1).toInt(); // zero when no response
        QCOMPARE(status, expected);
        const auto split = reply.indexOf("\r\n\r\n");
        QVERIFY(split > 0);
        const auto body = QJsonDocument::fromJson(reply.mid(split + 4)).object();
        if (expected == 200) {
            QCOMPARE(body.value("selected_version").toString(), QString("api.v1"));
            const QJsonArray capabilities{
                "api.milestone-progress.v1",  "api.timer-lifecycle.v1",
                "api.owner-setup.v1",         "api.login.v1",
                "api.setup-status.v1",        "api.setup-trial.v1",
                "api.provider-status.v1",     "api.overlay-links.v1",
                "api.twitch-setup.v1",        "api.streamelements-setup.v1",
                "api.contribution-review.v1", "api.setup-time.v1",
                "api.setup-rules.v1",         "api.milestone-details.v1",
                "api.setup-milestones.v1",    "api.backup-status.v1",
                "api.backup-settings.v1",     "api.backup-now.v1",
                "api.timer-adjustment.v1",    "api.credited-support.v1",
                "api.timer-debt.v1"};
            QCOMPARE(body.value("capabilities").toArray(), capabilities);
        } else {
            QCOMPARE(body.value("code").toString(), QString("not_authorized"));
            if (expected == 401) {
                const auto head = reply.left(split + 2).toLower();
                QVERIFY(head.contains("\r\nwww-authenticate: bearer realm=\"subathon\"\r\n"));
                QVERIFY(!head.contains("\r\nset-cookie:"));
                QCOMPARE(body.size(), 2);
                QVERIFY(body.value("correlation_id").isNull());
            }
        }
        QVERIFY(server.state() == QProcess::Running);
        server.terminate();
        QVERIFY(server.waitForFinished(30000));
        QCOMPARE(server.exitStatus(), QProcess::NormalExit);
        QCOMPARE(server.exitCode(), 0);
        QTcpSocket probe;
        QVERIFY(!connectLocal(probe, port));
        QCOMPARE(probe.error(), QAbstractSocket::ConnectionRefusedError);
    }

  private slots:
    void init() {
        const auto tmp = qgetenv("TMPDIR");
        QVERIFY2(tmp.startsWith('/'), "fixture.ancestors: TMPDIR");
        QByteArray path;
        for (const auto &part : tmp.split('/')) {
            if (!path.isEmpty() && part.isEmpty())
                continue;
            if (!path.endsWith('/'))
                path += '/';
            path += part;
            struct stat st{};
            QVERIFY2(::lstat(path.constData(), &st) == 0 && S_ISDIR(st.st_mode) &&
                         (st.st_uid == 0 || st.st_uid == ::geteuid()) &&
                         (!(st.st_mode & 0022) || (st.st_uid == 0 && (st.st_mode & S_ISVTX))),
                     ("fixture.ancestors: " + path).constData());
        }

        root.emplace(QFile::decodeName(tmp) + "/" + QCoreApplication::applicationName() +
                     "-XXXXXX");
        QVERIFY(root->isValid() && mode(root->path(), 0700));
        folder = root->filePath("records");
        runtime = root->filePath("run");
        storage = root->filePath("state");
        for (const auto &dir : {folder, runtime, storage})
            QVERIFY(QDir().mkdir(dir) && mode(dir, 0700));
        file = folder + "/distinctive-operator-input";
        arguments = {"--configuration",     API_009A_SAMPLE,
                     "--database",          storage + "/timer.db",
                     "--installation",      "demo-installation",
                     "--runtime-directory", runtime,
                     "--deployment",        file};

        QTcpServer candidate;
        candidate.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(candidate.listen(QHostAddress::LocalHost, 0));
        port = candidate.serverPort();
        QVERIFY(port != 0);
        candidate.close();
        artifact = digest(DEPLOYMENT_ARTIFACT_INPUT);
        profile = digest(DEPLOYMENT_PROFILE_INPUT);
        if (artifact.size() != 32 || profile.size() != 32)
            QFAIL("fixture.digest_input");
        record =
            "version=1\ninstallation_ref=" + QByteArray("demo-installation").toHex() +
            "\ninstallation=101\nauthority=timer.example\nupstream=127.0.0.1:" +
            QByteArray::number(port) +
            "\npeer=127.0.0.1\nfoundation=202\nnative_abi=303\nnative_artifact=404\n"
            "artifact_sha256=" +
            artifact.toHex() + "\nprofile=505\nprofile_sha256=" + profile.toHex() +
            "\nedge_artifact=606\nedge_config=707\nforwarding_grammar=808\n"
            "logging=909\nisolation=1001\nnormalization=1102\nconfiguration=synthetic-launch\n";
    }

    void P01() { wire(negotiate("https://timer.example"), 200); }

    void P02() {
        arguments = {"--deployment",        file,
                     "--runtime-directory", runtime,
                     "--credential-key",    root->filePath("absent-key"),
                     "--installation",      "demo-installation",
                     "--database",          storage + "/timer.db",
                     "--configuration",     API_009A_SAMPLE};
        wire(negotiate("https://localhost"), 403);
    }

    void P03_data() { variants({"repeated", "missing", "extra"}); }
    void P03() {
        QFETCH(QByteArray, variant);
        if (variant == "repeated")
            arguments << "--deployment" << file;
        else if (variant == "missing")
            arguments.removeLast();
        else
            arguments << "--unknown" << "extra";
        refuse("deployment.arguments");
    }

    void P04_data() {
        variants({"missing", "writable", "shared", "parent-mode", "symlink", "symlink-parent",
                  "hard-link", "fifo", "alias"});
    }
    void P04() {
        QFETCH(QByteArray, variant);
        const auto name = QFile::encodeName(file);
        if (variant == "fifo") {
            QVERIFY(::mkfifo(name.constData(), 0400) == 0 && mode(file, 0400));
        } else if (variant != "missing") {
            writeRecord(variant == "writable" ? 0600 : variant == "shared" ? 0440 : 0400);
            if (QTest::currentTestFailed())
                return;
            if (variant == "parent-mode") {
                QVERIFY(mode(folder, 0750));
            } else if (variant == "symlink") {
                arguments.last() = folder + "/link";
                QVERIFY(QFile::link(file, arguments.last()));
            } else if (variant == "symlink-parent") {
                const auto link = root->filePath("alias");
                QVERIFY(QFile::link(folder, link));
                arguments.last() = link + "/" + QFileInfo(file).fileName();
            } else if (variant == "hard-link") {
                QVERIFY(::link(name.constData(), (name + ".alias").constData()) == 0);
            } else if (variant == "alias") {
                arguments << "--credential-key" << file;
            }
        }
        refuse("deployment.unavailable", true);
    }

    void P05_data() {
        mutations();
        change("version", "version=1", "version=2");
        change("missing", "configuration=synthetic-launch\n", "");
        change("duplicate", "version=1\n", "version=1\nversion=1\n");
        change("routes", "synthetic-launch\n", "synthetic-launch\nroutes=alternate\n");
        change("trailing", "synthetic-launch\n", "synthetic-launch\n!");
        change("oversize", "synthetic-launch", QByteArray(12289, 'x'));
    }
    void P05() { invalidRecord(); }

    void P06_data() {
        mutations();
        for (auto authority : {"https://timer.example", "timer.example:443", "Timer.example",
                               "timer.example.", "timer.123"})
            change(authority, "timer.example", authority);
    }
    void P06() { invalidRecord(); }

    void P07_data() { variants({"wildcard", "nonloopback", "zero", "padded", "overflow", "peer"}); }
    void P07() {
        QFETCH(QByteArray, variant);
        const auto number = QByteArray::number(port);
        if (variant == "peer")
            record.replace("peer=127.0.0.1", "peer=127.0.0.2");
        else if (variant == "wildcard" || variant == "nonloopback")
            record.replace("upstream=127.0.0.1",
                           variant == "wildcard" ? "upstream=0.0.0.0" : "upstream=192.0.2.1");
        else
            record.replace(":" + number, variant == "zero"     ? QByteArray(":0")
                                         : variant == "padded" ? ":0" + number
                                                               : QByteArray(":65536"));
        refuse("deployment.invalid");
    }

    void P08_data() {
        mutations();
        change("zero", "installation=101", "installation=0");
        change("overflow", "profile=505", "profile=18446744073709551616");
        change("absent", "native_abi=303\n", "");
        change("width", "artifact_sha256=", "artifact_sha256=0");
        change("empty", "configuration=synthetic-launch", "configuration=");
        change("artifact", "edge_artifact=606\n", "");
        change("config", "edge_config=707\n", "");
        change("grammar", "forwarding_grammar=808\n", "");
        change("selector", "edge_config=707\n", "edge_config=707\nedge_config=708\n");
    }
    void P08() { invalidRecord(); }

    void P09() {
        record.replace(QByteArray("demo-installation").toHex(), QByteArray("other").toHex());
        refuse("deployment.unavailable");
    }

    void P10_data() { variants({"artifact", "profile"}); }
    void P10() {
        QFETCH(QByteArray, variant);
        auto bytes = variant == "artifact" ? artifact : profile;
        const auto original = bytes.toHex();
        bytes[0] = static_cast<char>(bytes.at(0) ^ 1);
        record.replace(original, bytes.toHex());
        refuse("deployment.unavailable");
    }

    void P11() {
        record.replace("synthetic-launch", "private-marker!");
        refuse("deployment.invalid");
    }

    void P12() { wire(session003::request("GET", "/api/v1/timer", ""), 401); }
};

QTEST_GUILESS_MAIN(DeploymentTests)
#include "deployment_tests.moc"
