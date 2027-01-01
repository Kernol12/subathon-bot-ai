// SPDX-License-Identifier: GPL-3.0-or-later
#include "../support/credential_key_fixture.hpp"
#include "assembly_fixture.hpp"
#include "expected_capabilities.hpp"
#include <QLocalSocket>
#include <algorithm>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace assembly;
namespace {
bool issued(AssemblyRig &r, const AssemblyRig::Reply &reply) {
    if (reply.status != 0 || !reply.quiet)
        return false;
    auto m = QRegularExpression("\\Asetup code: [0-9A-HJKMNP-TV-Z]{26}\nexpires: (\\S+)\n\\z")
                 .match(QString::fromStdString(reply.output));
    auto when = QDateTime::fromString(m.captured(1), Qt::ISODateWithMs);
    const auto expires =
        r.value("SELECT code_expires_utc_ms FROM subathon_identity_enrollment_control")
            .toLongLong();
    return m.hasMatch() && when.isValid() && when.timeSpec() == Qt::UTC &&
           expires >= when.toMSecsSinceEpoch() && expires - when.toMSecsSinceEpoch() < 1000 &&
           r.count("subathon_identity_enrollment_control WHERE "
                   "code_expires_utc_ms-code_issued_utc_ms=900000") == 1 &&
           r.audit("setup_code_issued") == 1;
}
bool noProviderWork(AssemblyRig &r) {
    return !r.count("subathon_provider_credentials") &&
           !r.count("subathon_twitch_management_audit") && !r.count("subathon_intake_sources") &&
           !r.count("subathon_receipts") && !r.count("subathon_contributions") &&
           !r.count("subathon_app_effects");
}
bool noProviders(AssemblyRig &r) {
    return !QFileInfo::exists(QDir(r.run).filePath("twitch.sock")) &&
           !QFileInfo::exists(QDir(r.run).filePath("streamelements.sock")) && noProviderWork(r);
}
bool consolesOnly(AssemblyRig &r) {
    for (auto name : {"twitch.sock", "streamelements.sock"}) {
        const auto path = QDir(r.run).filePath(name);
        struct stat st{};
        if (::lstat(QFile::encodeName(path).constData(), &st) || !S_ISSOCK(st.st_mode) ||
            st.st_uid != ::geteuid() || (st.st_mode & 0077))
            return false;
        QLocalSocket socket;
        socket.connectToServer(path);
        if (!socket.waitForConnected(5000))
            return false;
    }
    return noProviderWork(r);
}
// IE O1, I1 and C7 after the owner's first sign-in (#1563): issue-setup-code changes nothing and
// answers one line. Names the first predicate that failed, the line last, and no captured byte.
const char *refusal(AssemblyRig &r) {
    const auto images = [&r] {
        return std::tuple(r.control(), r.history(), r.image("subathon_permission_head"));
    };
    const auto before = images();
    if (std::get<2>(before).size() != 1 || r.audit("owner_permissions_provisioned") != 1 ||
        r.count("subathon_identity_enrollment_control WHERE bootstrap=1 AND code_digest IS NULL") !=
            1)
        return "FIXTURE: expected one closed enrollment and one provisioned head";
    QElapsedTimer clock;
    clock.start();
    const auto reply = r.issue();
    const auto ms = clock.elapsed();
    qInfo("issue-setup-code: exit %d, stdout %zu bytes, %lld ms", reply.status, reply.output.size(),
          qlonglong(ms));
    if (ms >= 30000)
        return "IE C8: the client waited for its read limit";
    if (reply.status == 0)
        return "IE C8: expected a nonzero exit";
    if (!reply.quiet)
        return "IE C7: expected an empty stderr";
    if (images() != before)
        return "IE I1: the refusal changed the store";
    if (reply.output.empty())
        return "IE E12: the line is missing, stdout is empty";
    return reply.output == "owner exists\n" ? "" : "IE E12: another output than the one line";
}
// IE C7, after the shutdown: neither server channel got a byte after the startup lines.
bool unlogged(AssemblyRig &r) {
    return r.server.process.readAllStandardError().isEmpty() &&
           r.server.process.readAllStandardOutput().isEmpty();
}
const auto offer = R"({"supported_versions":["api.v1"],"required_capabilities":[]})"sv;
} // namespace

class AssemblyTests final : public QObject {
    Q_OBJECT
  private slots:
    void F01_restart() {
        AssemblyRig r;
        r.configure();
        QVERIFY(r.boot());
        const auto result = r.issue();
        QVERIFY2(issued(r, result),
                 "C8: expected a successful shipped setup-code client and one expiring code");
        QVERIFY(r.enrollCode(AssemblyRig::code_of(result.output)));
        QVERIFY(r.signIn());
        const auto installation = r.image("subathon_account_installation");
        const auto accounts = r.image("subathon_accounts");
        QVERIFY(installation.size() == 1 && accounts.size() == 1);
        QVERIFY(r.wire(AssemblyRig::get(r.auth())).bytes == ok_reply(l01));
        QVERIFY(r.startTimer());
        QVERIFY(r.manual(true, "02"));
        const auto paused = r.mainTime(true);
        QVERIFY(paused > 0 && paused <= 80000);
        r.closeReader();
        QVERIFY(r.shutdown());
        QVERIFY(r.boot());
        QVERIFY(r.image("subathon_account_installation") == installation &&
                r.image("subathon_accounts") == accounts);
        QVERIFY(r.audit("owner_permissions_provisioned") == 1);
        QVERIFY(r.count("subathon_clock_checkpoint WHERE pending_revision IS NULL AND "
                        "pending_ordinal IS NULL") == 1);
        QCOMPARE(r.mainTime(true), paused);
        const auto *refused = refusal(r);
        QVERIFY(r.manual(false, "03"));
        const auto running = r.mainTime(false);
        QVERIFY(running > 0 && running <= paused);
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        QVERIFY(r.count("subathon_account_sessions WHERE state=1") == 1);
        QVERIFY(r.logout(r.auth()) == unauthorized);
        QVERIFY(r.shutdown());
        QVERIFY(unlogged(r));
        QVERIFY2(!*refused, refused);
    }

    void F03_logout() {
        AssemblyRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.libraryOwner() && r.signIn());
        const auto first = r.auth();
        QVERIFY(r.signIn() && r.auth() != first);
        QVERIFY(r.count("subathon_account_sessions WHERE state=0") == 2);
        QVERIFY(r.startTimer() && r.manual(true, "02") && r.manual(false, "03"));
        QCOMPARE(r.mainTime(false), 3600000);
        auto checkpoint = r.image("subathon_clock_checkpoint");
        QVERIFY2(r.logout(first) == ok_reply("{}"),
                 "LG: logout must acknowledge revocation with 200 and an empty object");
        QVERIFY(r.count("subathon_account_sessions WHERE state=1") == 1 &&
                r.count("subathon_account_sessions WHERE state=0") == 1);
        QVERIFY(r.logout(first) == unauthorized);
        QVERIFY(r.wire(AssemblyRig::get(first)).bytes == unauthorized);
        QCOMPARE(r.mainTime(false), 3600000);
        QVERIFY(r.image("subathon_clock_checkpoint") == checkpoint);
        QVERIFY(r.audit("owner_permissions_provisioned") == 1);
        QVERIFY(r.stop());
    }

    void F04_missing_bearer() {
        AssemblyRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        auto before = r.snapshot();
        QVERIFY2(r.logout({}) == unauthorized,
                 "LG: missing bearer must return 401 not_authorized and Bearer challenge");
        QVERIFY(r.snapshot() == before);
        QVERIFY(r.stop());
    }

    void F05_owner_exists() {
        AssemblyRig r;
        r.configure();
        QVERIFY(r.boot() && r.libraryOwner());
        const auto closed = r.control(), audit = r.history();
        QVERIFY(
            r.audit("setup_code_issued") == 1 &&
            r.count(
                "subathon_identity_enrollment_control WHERE bootstrap=1 AND code_digest IS NULL") ==
                1);
        const auto reply = r.issue();
        QVERIFY(r.control() == closed && r.history() == audit);
        QVERIFY(r.signIn());
        const auto *refused = refusal(r);
        QVERIFY(r.shutdown());
        QVERIFY2(reply.status != 0 && reply.quiet && reply.output == "owner exists\n",
                 "IE E12: expected only the owner exists refusal");
        QVERIFY(unlogged(r));
        QVERIFY2(!*refused, refused);
    }

    void F06_unavailable() {
        AssemblyRig r;
        QFile events;
        QVERIFY(events.open(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK), QIODevice::ReadOnly,
                            QFileDevice::AutoCloseHandle));
        for (const auto &path : {r.dir.path(), r.run})
            QVERIFY(::inotify_add_watch(events.handle(), QFile::encodeName(path).constData(),
                                        IN_CREATE | IN_MOVED_TO) >= 0);
        const auto reply = r.issue();
        pollfd watcher{events.handle(), POLLIN, 0};
        QVERIFY(::poll(&watcher, 1, 0) == 0 && QDir(r.run).isEmpty() && !QFileInfo::exists(r.db));
        QVERIFY2(reply.status != 0 && reply.quiet && reply.output == "unavailable\n",
                 "IE C8: expected only unavailable without a server");
    }

    // #889 (889.5) retains the selector. Both consoles now open, without any grant or intake.
    void F08_unqualified() {
        AssemblyRig r;
        r.configure();
        QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
        QVERIFY(keys.isValid());
        const auto key = QFile::encodeName(keys.filePath("synthetic"));
        credential_test_support::KeyFixture::write(key);
        QVERIFY(std::holds_alternative<subathon::server::CredentialKey>(
            credential_test_support::provision_path(key)));
        const QRegularExpression listening(R"((?m)^listening 127\.0\.0\.1:\d+\n)");
        const QRegularExpression unavailable(R"((?m)^providers\.unavailable.*\n)");
        const auto ready = [&] {
            if (r.server.process.state() == QProcess::NotRunning)
                return true;
            const auto lines = QString::fromUtf8(r.diagnostics);
            const QDir run(r.run);
            return listening.match(lines).hasMatch() &&
                   (unavailable.match(lines).hasMatch() ||
                    (QFileInfo::exists(run.filePath("twitch.sock")) &&
                     QFileInfo::exists(run.filePath("streamelements.sock"))));
        };
        QVERIFY(r.boot(true, QFile::decodeName(key), ready));
        const bool consolesReady = consolesOnly(r);
        r.diagnostics += r.server.process.readAllStandardError();
        QVERIFY(std::ranges::none_of(r.diagnostics.split('\n'), [](const auto &line) {
            return line.startsWith("providers.unavailable");
        }));
        QVERIFY(consolesReady);
        QVERIFY(r.wire(post("/api/v1/negotiate", offer)).bytes == ok_reply(expected_offer::body()));
        QVERIFY(r.libraryOwner() && r.signIn() && r.startTimer());
        QVERIFY(r.mainTime(false) > 0 && consolesOnly(r));
        QVERIFY(r.shutdown());
        QVERIFY(noProviders(r));
    }

    void F09_public() {
        AssemblyRig r;
        r.configure();
        QVERIFY(r.boot(false));
        QVERIFY(r.diagnostics.contains("auth.unavailable:") &&
                r.diagnostics.split('\n').contains("providers.unavailable"));
        const auto before = r.snapshot();
        QVERIFY(r.wire(post(logoutPath, "{}", false)).bytes == fixed_400);
        QVERIFY(r.wire(post(start_path, start_body, false)).bytes == fixed_400);
        QVERIFY(
            r.wire(post(login_path,
                        QJsonDocument(r.credentials).toJson(QJsonDocument::Compact).toStdString(),
                        false))
                .bytes == fixed_400);
        QVERIFY(r.wire(post("/api/v1/negotiate", offer, false)).bytes ==
                ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
        QFile page(QString(API_009A_HOST_PAGES) + "/timer.html");
        QVERIFY(page.open(QIODevice::ReadOnly));
        const auto result = r.wire(request("GET", "/overlay/timer", "", false));
        QVERIFY(status_line(result) == "HTTP/1.1 200 OK" &&
                payload(result) == page.readAll().toStdString());
        QVERIFY(noProviders(r) && r.snapshot() == before);
        QVERIFY(r.shutdown());
    }
};
QTEST_GUILESS_MAIN(AssemblyTests)
#include "assembly_tests.moc"
