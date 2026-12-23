// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembly_fixture.hpp"
#include "overlay_console.hpp"
#include <QLocalSocket>
#include <sys/stat.h>
#include <unistd.h>

using namespace assembly;
namespace {
namespace ov = subathon::server::overlay;
constexpr auto timerRequest = "issue-overlay-link timer\n";
const std::string base = "https://timer.example";
struct Result {
    int status;
    QByteArray out, err;
    bool refused(QByteArray reason = "unavailable\n") const {
        return status != 0 && out == reason && err.isEmpty();
    }
    bool link(const char *projection) const {
        const auto prefix =
            QByteArray::fromStdString(base) + "/overlay/" + projection + "#credential=ov1.";
        return status == 0 && err.isEmpty() && out.startsWith(prefix) && out.endsWith('\n') &&
               out.size() == prefix.size() + 65 &&
               QByteArray::fromHex(out.sliced(prefix.size(), 64)).toHex() ==
                   out.sliced(prefix.size(), 64);
    }
};
struct Local : AssemblyRig {
    QString path = QDir(run).filePath("overlay.sock");
    Result invoke(QString name = "timer") {
        Child cli;
        auto &p = cli.process;
        p.start(API_009A_HOST_SERVER, {"issue-overlay-link", name, "--runtime-directory", run});
        // stdin stays open.
        require(p.waitForStarted(5000) && cli.exited(40000), "Normal CLI exit");
        return {p.exitCode(), p.readAllStandardOutput(), p.readAllStandardError()};
    }
    void open(QLocalSocket &s, const QByteArray &line = timerRequest) {
        s.connectToServer(path);
        require(s.waitForConnected(5000) && s.write(line) == line.size(), "Local request");
        s.flush();
    }
    QByteArray read(QLocalSocket &s) {
        require(QTest::qWaitFor([&] { return s.state() == QLocalSocket::UnconnectedState; }, 5000),
                "One reply then close");
        return s.readAll();
    }
    bool unchanged() {
        return count("subathon_overlay_grants") == 1 && count("subathon_overlay_grant_audit") == 1;
    }
    void startDeployed() {
        configure();
        require(boot(), "Deployed server");
    }
};
} // namespace

class OverlayConsoleTests final : public QObject {
    Q_OBJECT
  private slots:
    void H01() {
        Local r;
        r.startDeployed();
        QCOMPARE(r.count("subathon_migration_history"), 32);
        auto result = r.invoke();
        QVERIFY(result.link("timer"));
        struct stat st{};
        QVERIFY(::lstat(QFile::encodeName(r.path).constData(), &st) == 0 && S_ISSOCK(st.st_mode) &&
                st.st_uid == ::geteuid() && !(st.st_mode & 077));
        QVERIFY(r.unchanged());
        QCOMPARE(r.count("subathon_overlay_grant_audit WHERE projection=1 AND generation=1 "
                         "AND operation='create'"),
                 1);
        QVERIFY(r.shutdown());
        r.diagnostics += r.server.process.readAllStandardError();
        QVERIFY(!r.diagnostics.contains("ov1.") && !r.diagnostics.contains("#credential=") &&
                r.server.process.readAllStandardOutput().isEmpty());
    }
    void H02() {
        Local r;
        r.startDeployed();
        auto t = r.invoke();
        QVERIFY(t.link("timer"));
        const auto sql = "SELECT digest FROM subathon_overlay_grants WHERE projection=1";
        const auto before = r.value(sql).toByteArray();
        auto p = r.invoke("progress");
        QVERIFY(p.link("progress") && p.out.right(69) != t.out.right(69));
        QVERIFY(before.size() == 32 && before == r.value(sql).toByteArray());
        QCOMPARE(r.count("subathon_overlay_grant_audit WHERE generation=1"), 2);
        QCOMPARE(r.audit("setup_code_issued"), 0);
    }
    void H03() {
        Local r;
        r.startDeployed();
        QVERIFY(r.invoke().link("timer") && r.shutdown());
        int calls = 0;
        auto issue = [&](auto, auto deliver) {
            ++calls;
            deliver({});
        };
        {
            ov::Console wrong(r.path, ::geteuid() + 1U, base, issue);
            QVERIFY(wrong.listen());
            QLocalSocket s;
            r.open(s);
            QVERIFY(r.read(s) == "unavailable\n" && calls == 0);
        }
        QVERIFY(QFile::setPermissions(r.run, QFile::ReadOwner | QFile::WriteOwner |
                                                 QFile::ExeOwner | QFile::ReadGroup));
        ov::Console exposed(r.path, ::geteuid(), base, issue);
        QVERIFY(!exposed.listen() && calls == 0);
        // Owner-write permits argument validation, but no directory search means
        // neither console can bind. The host scratch parent stays usable.
        QVERIFY(QFile::setPermissions(r.run, QFile::ReadOwner | QFile::WriteOwner));
        r.launch(r.deployment(false));
        QVERIFY(
            QFile::setPermissions(r.run, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY(r.served && r.served->first == Serve::console_unavailable &&
                r.served->second == "console.unavailable" && r.unchanged());
    }
    void H04() {
        Local r;
        r.startDeployed();
        QVERIFY(r.invoke().link("timer"));
        for (const auto &line : QList<QByteArray>{
                 "issue-overlay-link wrong\n", "issue-overlay-link timer trusted\n",
                 "issue-overlay-link timer https://other.test\n",
                 QByteArray(timerRequest) + timerRequest, QByteArray(64, 'x') + '\n'}) {
            QLocalSocket s;
            r.open(s, line);
            QVERIFY(r.read(s) == "unavailable\n" && r.unchanged());
        }
    }
    void H05() { held(false); }
    void H06() {
        Local r;
        r.configure();
        QVERIFY(r.boot(false));
        QVERIFY(r.invoke().refused());
        QCOMPARE(r.count("subathon_overlay_grants"), 0);
        QCOMPARE(r.count("subathon_overlay_grant_audit"), 0);
        QVERIFY(r.issue().status == 0 && r.shutdown());
        QVERIFY(r.invoke().refused());
        QVERIFY(r.boot() && r.invoke().link("timer"));
    }
    void H07() { held(true); }
    void H08() {
        Local r;
        r.startDeployed();
        QVERIFY(r.invoke().link("timer"));
        for (const auto *intent : {"public", "viewer-link", "expiry"}) {
            const auto result = r.invoke(intent);
            QVERIFY(result.status != 0 && result.out.isEmpty() &&
                    result.err ==
                        "Expected issue-overlay-link timer|progress --runtime-directory DIR\n");
            QVERIFY(r.unchanged());
        }
    }
    void H09() {
        Local r;
        r.configure();
        QVERIFY(QDir(r.run).mkdir("overlay.sock"));
        QVERIFY(!r.boot() && r.diagnostics.contains("console.unavailable") &&
                !r.diagnostics.contains("listening "));
        r.run = r.dir.filePath("control");
        QVERIFY(QDir().mkdir(r.run));
        QVERIFY(r.boot() && r.issue().status == 0 && r.invoke().link("timer"));
        QVERIFY(r.unchanged());
    }

  private:
    // Intercept the completion after the actual SQLite commit. No secret is
    // copied into the held closure. H07 retires the sink before releasing it.
    void held(bool lose) {
        Local r;
        r.startDeployed();
        QVERIFY(r.invoke("progress").link("progress"));
        QVERIFY(r.shutdown());
        const auto oneTimer = [&] {
            return r.count("subathon_overlay_grants WHERE projection=1 AND generation=1") == 1 &&
                   r.count("subathon_overlay_grant_audit WHERE projection=1") == 1;
        };
        subathon::server::SqliteWriter writer;
        QVERIFY(writer.open(r.db) == StorageError::none);
        std::function<void()> release;
        ov::Grants grants("I",
                          [&](auto work, auto done) {
                              return writer.enqueue_work(std::move(work), [&, done](auto result) {
                                  release = [done, result] { done(result); };
                              });
                          },
                          {[](auto &) { return 1000; }});
        ov::Console listener(r.path, ::geteuid(), base,
                             [&](auto p, auto reply) { grants.issue(p, std::move(reply)); });
        QVERIFY2(listener.listen(), "The overlay listener accepts a private runtime directory");
        QLocalSocket first, second;
        r.open(first);
        QVERIFY(QTest::qWaitFor([&] { return bool(release); }, 5000));
        QVERIFY(oneTimer() && !first.bytesAvailable());
        if (lose) {
            first.abort();
            QCoreApplication::processEvents();
        }
        r.open(second);
        if (!lose) {
            QVERIFY(r.read(second) == "busy\n" && oneTimer());
            release();
            Result single{0, r.read(first), {}};
            QVERIFY(single.link("timer") && oneTimer());
            return;
        }
        auto stale = std::exchange(release, {});
        QVERIFY(QTest::qWaitFor([&] { return bool(release); }, 5000));
        stale();
        QVERIFY(!second.bytesAvailable());
        release();
        Result fresh{0, r.read(second), {}};
        QVERIFY(fresh.link("timer"));
        QCOMPARE(r.count("subathon_overlay_grant_audit WHERE projection=1"), 2);
        QCOMPARE(r.count("subathon_overlay_grants WHERE generation=2"), 1);
    }
};
QTEST_GUILESS_MAIN(OverlayConsoleTests)
#include "overlay_console_tests.moc"
