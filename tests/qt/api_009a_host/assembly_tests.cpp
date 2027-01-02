// SPDX-License-Identifier: GPL-3.0-or-later
#include "../support/credential_key_fixture.hpp"
#include "assembly_fixture.hpp"
#include "expected_capabilities.hpp"
#include <QLocalSocket>
#include <algorithm>
#include <atomic>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace assembly;
namespace {
// #976: the time of the account sessions, for the rows that construct a StoppableTime first. From
// then on UTC is the boot time plus a constant, as session_clock.cpp expects, and a row can stop
// it.
constexpr qint64 second = 1000000000;
std::atomic<qint64> utc_offset{0}, stopped_at{0};
qint64 kernel(clockid_t id) {
    timespec t{};
    (void)::syscall(SYS_clock_gettime, id, &t);
    return t.tv_sec * second + t.tv_nsec;
}
} // namespace
// Before libc's own in this program. Without a StoppableTime it only asks the kernel.
extern "C" int clock_gettime(clockid_t id, timespec *out) noexcept {
    // Each value once: another thread may still ask while a StoppableTime ends.
    const qint64 offset = utc_offset, stopped = stopped_at;
    if (!offset || (id != CLOCK_REALTIME && id != CLOCK_BOOTTIME))
        return int(::syscall(SYS_clock_gettime, id, out));
    const qint64 at =
        (stopped ? stopped : kernel(CLOCK_BOOTTIME)) + (id == CLOCK_REALTIME ? offset : 0);
    *out = {at / second, at % second};
    return 0;
}
namespace {
struct StoppableTime {
    StoppableTime() { utc_offset = kernel(CLOCK_REALTIME) - kernel(CLOCK_BOOTTIME); }
    ~StoppableTime() {
        stopped_at = 0;
        utc_offset = 0;
    }
    // Stops both clocks `ms` after the last stop, or after now. The UTC milliseconds from then on.
    qint64 stop(qint64 ms = 0) {
        const qint64 stopped = stopped_at;
        const qint64 at = (stopped ? stopped : kernel(CLOCK_BOOTTIME)) + ms * 1000000;
        stopped_at = at;
        return (at + utc_offset) / 1000000;
    }
};

// http-api-own-sessions-v1: the two routes, their bodies and the bytes of their replies.
constexpr auto listPath = "/api/v1/sessions/list"sv, endPath = "/api/v1/sessions/end"sv;
constexpr auto firstPage = R"({"after_session_ref":null})"sv;
const std::string ended = ok_reply("{}"), helperToken(64, 'b'), secondToken(64, 'c');
std::string after(const QByteArray &ref) {
    return R"({"after_session_ref":")" + ref.toHex().toStdString() + "\"}";
}
std::string ending(const QByteArray &ref) {
    return R"({"session_ref":")" + ref.toHex().toStdString() + "\"}";
}
QByteArray digestOf(const std::string &token) {
    const auto digest =
        std::get<subathon::server::AccountSessionDigest>(prepare_account_session(token));
    return {reinterpret_cast<const char *>(digest.data()), qsizetype(digest.size())};
}
// One exchange. A reply that holds a stored digest or the bearer becomes another text, which no row
// expects and no row prints.
std::string own(AssemblyRig &r, std::string_view path, std::string_view body,
                std::string_view lines) {
    const auto reply = r.wire(AssemblyRig::post_json(path, body, lines)).bytes;
    if (reply == fixed_400)
        qInfo("The own-session route answered the no-route 400");
    const auto text = QByteArray::fromStdString(reply).toLower();
    const auto bearerAt = lines.find("Bearer ");
    bool secret =
        bearerAt != lines.npos && reply.find(lines.substr(bearerAt + 7, 64)) != reply.npos;
    for (const auto &stored : r.image("subathon_account_sessions"))
        secret = secret || text.contains(stored[7].toByteArray().toHex());
    return secret ? "a bearer or a digest is in the reply" : reply;
}
// The stored sessions, and the list entry of one of them (columns of sqlite-account-sessions-v1).
auto sessions(AssemblyRig &r) { return r.image("subathon_account_sessions ORDER BY session_ref"); }
QByteArray refOf(AssemblyRig &r, const std::string &token) {
    return r
        .value("SELECT session_ref FROM subathon_account_sessions WHERE digest=X'" +
               digestOf(token).toHex() + "'")
        .toByteArray();
}
std::string entry(const QByteArray &ref, qint64 started, qint64 authenticated, qint64 expires,
                  bool requesting) {
    const auto text = [](qint64 ms) { return '"' + std::to_string(ms) + '"'; };
    return R"({"session_ref":")" + ref.toHex().toStdString() + R"(","lifetime_started_utc_ms":)" +
           text(started) + R"(,"authenticated_utc_ms":)" + text(authenticated) +
           R"(,"expires_utc_ms":)" + text(expires) + R"(,"is_requesting_session":)" +
           (requesting ? "true}" : "false}");
}
std::string entry(AssemblyRig &r, const QByteArray &ref, bool requesting) {
    for (const auto &s : sessions(r))
        if (s[2].toByteArray() == ref)
            return entry(ref, s[10].toLongLong(), s[11].toLongLong(), s[12].toLongLong(),
                         requesting);
    return "no stored session";
}
std::string page(qint64 observed, const std::string &entries, const QByteArray &next = {}) {
    return ok_reply(R"({"observed_utc_ms":")" + std::to_string(observed) + R"(","sessions":[)" +
                    entries + R"(],"next_after_session_ref":)" +
                    (next.isEmpty() ? "null" : '"' + next.toHex().toStdString() + '"') + "}");
}
// An account B without any grant beside the owner, and one session of it from `at` on.
void helper(AssemblyRig &r) {
    r.exec("INSERT INTO subathon_accounts VALUES(X'49',X'42',1,X'45',X'52')");
}
void session(AssemblyRig &r, const std::string &token, const QByteArray &ref, qint64 at,
             qint64 expires) {
    r.exec("INSERT INTO subathon_account_sessions SELECT installation_ref,X'42',X'" + ref.toHex() +
           "',session_epoch_ref,X'45',X'72',1,X'" + digestOf(token).toHex() +
           QString("',0,0,%1,%1,%2 FROM subathon_account_installation").arg(at).arg(expires));
}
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

    // #976, http-api-own-sessions-v1 §§2–3. The first request of each row meets no route before it.
    void F16_list() {
        StoppableTime clock;
        AssemblyRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.libraryOwner() && r.signIn());
        const auto first = r.token;
        QVERIFY(r.signIn() && r.token != first);
        // Both are valid. The first is no longer fresh, which this list does not ask for.
        const auto now = clock.stop(300001);
        const auto refs = std::minmax({refOf(r, first), refOf(r, r.token)});
        const auto before = std::tuple(sessions(r), r.history(), r.snapshot());
        QVERIFY(std::get<0>(before).size() == 2 && !refs.first.isEmpty());
        const auto expected = page(now, entry(r, refs.first, refs.first == refOf(r, first)) + "," +
                                            entry(r, refs.second, refs.second == refOf(r, first)));
        QVERIFY2(own(r, listPath, firstPage, bearer(first)) == expected,
                 "expected both sign-ins in order, only the first one marked, and no next one");
        QVERIFY(std::tuple(sessions(r), r.history(), r.snapshot()) == before);
        QVERIFY(r.stop());
    }

    void F17_other() {
        StoppableTime clock;
        AssemblyRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.libraryOwner());
        const auto now = clock.stop();
        helper(r);
        session(r, helperToken, "h1", now - 2000, now + 1000);
        session(r, secondToken, "h2", now - 1000, now + 1000);
        auto stored = sessions(r);
        const auto history = r.history();
        QVERIFY(stored.size() == 2 && stored[1][2] == QByteArray("h2") && !history.isEmpty());
        // The client sees none of this first answer and asks again.
        QVERIFY2(own(r, endPath, ending("h2"), bearer(helperToken)) == ended,
                 "expected the end of another own sign-in without any grant");
        const auto changed = sessions(r), entered = r.history();
        const auto revision = changed[1][5].toByteArray();
        QVERIFY(!revision.isEmpty() && revision != stored[1][5].toByteArray());
        stored[1][5] = revision;
        stored[1][8] = 1;
        QVERIFY2(changed == stored, "expected one new state and revision and no other change");
        QVERIFY(entered.size() == history.size() + 1 && entered.first(history.size()) == history);
        const auto &row = entered.last();
        QVERIFY(row[0] == QByteArray("I") &&
                row[1].toLongLong() == history.last()[1].toLongLong() + 1 &&
                row[2] == "own_session_revoked" && row[4] == QByteArray("B") &&
                row[5] == QByteArray("B") && row[6].isNull() && row[7].toLongLong() == now);
        const auto operation = row[3].toByteArray();
        QVERIFY(!operation.isEmpty() && operation != "h2" && operation != revision);
        QVERIFY(own(r, endPath, ending("h2"), bearer(helperToken)) == ended);
        QVERIFY(sessions(r) == changed && r.history() == entered);
        QVERIFY(own(r, listPath, firstPage, bearer(secondToken)) == unauthorized);
        QVERIFY(own(r, listPath, firstPage, bearer(helperToken)) ==
                page(now, entry("h1", now - 2000, now - 2000, now + 1000, true)));
        QVERIFY(r.stop());
    }

    void F18_current() {
        StoppableTime clock;
        AssemblyRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.libraryOwner() && r.signIn());
        const auto first = r.token;
        QVERIFY(r.signIn() && r.token != first);
        QVERIFY(r.startTimer() && r.manual(true, "02") && r.manual(false, "03"));
        QCOMPARE(r.mainTime(false), 3600000);
        const auto checkpoint = r.image("subathon_clock_checkpoint");
        const auto now = clock.stop();
        QVERIFY2(own(r, endPath, ending(refOf(r, first)), bearer(first)) == ended,
                 "expected the end of the requesting sign-in");
        QVERIFY(r.audit("own_session_revoked") == 1);
        QVERIFY(own(r, endPath, ending(refOf(r, first)), bearer(first)) == unauthorized);
        QVERIFY(r.wire(AssemblyRig::get(bearer(first))).bytes == unauthorized);
        QVERIFY(own(r, listPath, firstPage, r.auth()) ==
                page(now, entry(r, refOf(r, r.token), true)));
        QVERIFY(r.audit("own_session_revoked") == 1);
        QCOMPARE(r.mainTime(false), 3600000);
        QVERIFY(r.image("subathon_clock_checkpoint") == checkpoint);
        QVERIFY(r.stop());
    }

    void F19_pages() {
        StoppableTime clock;
        AssemblyRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.libraryOwner());
        const auto now = clock.stop(), later = now + 3600000;
        helper(r);
        // Own rows 1 to 130 in reference order: the UTF-8 form of each number. 63 asks.
        const auto ref = [](char16_t n) { return QString(QChar(n)).toUtf8(); };
        session(r, helperToken, ref(63), 1, later);
        r.exec(QString("INSERT INTO subathon_account_sessions "
                       "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<130) "
                       "SELECT installation_ref,X'42',CAST(char(i) AS BLOB),session_epoch_ref,"
                       "CASE i WHEN 128 THEN X'44' ELSE X'45' END,X'72',1,"
                       "CAST(printf('%032d',i) AS BLOB),i=65,0,1,1,CASE "
                       "WHEN i IN (1,65,128,129,130) THEN %1 WHEN i=64 THEN %2 ELSE %2-1 END "
                       "FROM n,subathon_account_installation WHERE i<>63")
                   .arg(later)
                   .arg(now));
        const auto stored = sessions(r);
        QVERIFY(stored.size() == 130 && stored[63][2] == ref(64) && stored[129][2] == ref(130));
        const auto history = r.history();
        const auto shown = [&](char16_t n) { return entry(ref(n), 1, 1, later, n == 63); };
        QVERIFY2(own(r, listPath, firstPage, bearer(helperToken)) ==
                     page(now, shown(1) + "," + shown(63), ref(64)),
                 "expected the two active ones of 64 stored rows and the last of these as next");
        QVERIFY2(own(r, listPath, after(ref(64)), bearer(helperToken)) == page(now, "", ref(128)),
                 "expected an empty answer that names a next one");
        QVERIFY(own(r, listPath, after(ref(128)), bearer(helperToken)) ==
                page(now, shown(129) + "," + shown(130)));
        QVERIFY(sessions(r) == stored && r.history() == history);
        QVERIFY(r.stop());
    }

    void F20_scope() {
        StoppableTime clock;
        AssemblyRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.libraryOwner() && r.signIn());
        const auto now = clock.stop();
        helper(r);
        // One own session on each side of the owner's reference of 32 bytes.
        const QByteArray foreign = refOf(r, r.token), below(1, '\0'), above(33, '\xff');
        session(r, helperToken, below, now, now + 1000);
        session(r, secondToken, above, now, now + 1000);
        QVERIFY(foreign.size() == 32 && sessions(r).at(1)[2] == foreign);
        const auto before = std::tuple(sessions(r), r.history(), r.snapshot());
        const auto lines = bearer(helperToken) + "X-Subathon-Correlation-Id: 0a1b\r\n";
        const auto refused = own(r, endPath, ending(foreign), lines);
        QVERIFY2(refused.starts_with("HTTP/1.1 403 Forbidden\r\n") &&
                     refused.ends_with(R"({"code":"not_authorized","correlation_id":"0a1b"})") &&
                     refused.find("X-Subathon-Reauthenticate") == refused.npos,
                 "expected a refusal that does not tell whose sign-in it is");
        QVERIFY(own(r, endPath, ending("absent"), lines) == refused);
        QVERIFY(own(r, listPath, after(foreign), bearer(helperToken)) ==
                page(now, entry(above, now, now, now + 1000, false)));
        QVERIFY(r.wire(AssemblyRig::get(r.auth())).bytes == ok_reply(l01));
        QVERIFY(std::tuple(sessions(r), r.history(), r.snapshot()) == before);
        QVERIFY(r.stop());
    }

    void F21_guard() {
        StoppableTime clock;
        AssemblyRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.libraryOwner());
        const auto now = clock.stop();
        helper(r);
        session(r, helperToken, "h1", now, now + 1000);
        session(r, secondToken, "h2", now, now + 1000);
        const auto before = std::tuple(sessions(r), r.history(), r.snapshot());
        const auto invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
        QVERIFY2(own(r, listPath, firstPage, {}) == unauthorized,
                 "expected 401 and the Bearer challenge without a login");
        // The body comes before the login, so these need none. The last has one of 513 bytes.
        auto tooLong = after(QByteArray(256, 'j'));
        tooLong.insert(tooLong.size() - 2, "a");
        QVERIFY(own(r, listPath, R"({"after_session_ref":null,"account_ref":"42"})", {}) ==
                invalid);
        QVERIFY(own(r, endPath, R"({"session_ref":"683"})", {}) == invalid);
        QVERIFY(own(r, listPath, tooLong, {}) ==
                failure("HTTP/1.1 413 Payload Too Large", "resource_limit"));
        QVERIFY(own(r, endPath, ending("h2"), bearer(helperToken) + origin_line) == forbidden);
        QVERIFY(std::tuple(sessions(r), r.history(), r.snapshot()) == before);
        r.lose_next_commit();
        QCOMPARE(r.ending(AssemblyRig::post_json(endPath, ending("h2"), bearer(helperToken))),
                 closed_at_once);
        r.closeReader();
        QVERIFY(r.count("subathon_account_sessions WHERE state=1 AND session_ref=X'6832'") == 1 &&
                r.count("subathon_account_sessions WHERE state=1") == 1 &&
                r.audit("own_session_revoked") == 1);
        QVERIFY(r.stop());
    }
};
QTEST_GUILESS_MAIN(AssemblyTests)
#include "assembly_tests.moc"
