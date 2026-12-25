// SPDX-License-Identifier: GPL-3.0-or-later
// http-api-setup-time-v1 (#1716), examples V01–V09. The label api-1678-host also takes the rows of
// the save (#1678). Expected bytes come from the contract, never from the program.
#include "assembly_fixture.hpp"

using namespace assembly;
namespace {
constexpr auto timePath = "/api/v1/setup/time"sv;

QByteArray readFile(const QString &path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "read fixture");
    return input.readAll();
}

// Changes one place of a text and nothing else.
QByteArray edit(QByteArray text, const QByteArray &from, const QByteArray &to) {
    require(text.count(from) == 1, "one place to change");
    return text.replace(from, to);
}

// The package example: the values of deploy/server.example.json, never saved.
const std::string unsaved = readFile(SETUP_EXAMPLES "/setup-time.json").trimmed().toStdString();
std::string settled(std::string body) {
    const auto at = body.find("true");
    require(at != std::string::npos, "an editable example");
    return body.replace(at, 4, "false");
}

struct TimeRig : AssemblyRig {
    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "signed-in owner");
    }
    // The scripted clock with a server file of the row.
    void custom(const QByteArray &bytes) {
        writeOnce(file, bytes);
        auto d = deployment(true);
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(*this),
                                                entropy, static_cast<sd::LiveScheduler &>(*this));
        serving = std::make_unique<pg::Serving>(std::move(d));
        program->start(
            launchArgs(), limits,
            [this](const pg::Program::Bound &bound, auto proceed) {
                serving->start(bound, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    proceed(s == Serve::serving);
                });
            },
            [this](pg::Startup s) { startup = std::move(s); });
        require(QTest::qWaitFor([this] { return startup.has_value(); }, 60000) && ready() &&
                    owner(),
                "signed-in owner with custom file");
    }
    std::string time(std::string_view lines) { return wire(request("GET", timePath, lines)).bytes; }
    std::string time() { return time(auth()); }
    void row(const char *section, int revision, const QByteArray &document) {
        exec(QString("INSERT INTO subathon_setup_sections "
                     "VALUES(X'49','%1',%2,CAST(X'%3' AS TEXT),X'41',500)")
                 .arg(section)
                 .arg(revision)
                 .arg(document.toHex()));
    }
    // A second signed-in account B: its session is the owner's under another token.
    void other(const std::string &bearerToken) {
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(bearerToken));
        const auto hex = QByteArray(reinterpret_cast<const char *>(digest.data()), 32).toHex();
        exec("INSERT INTO subathon_accounts VALUES(X'49',X'42',1,X'45',X'52')");
        exec("INSERT INTO subathon_account_sessions SELECT installation_ref,X'42',X'5342',"
             "installation_epoch_ref,X'45',X'52',digest_format,X'" +
             hex +
             "',state,retention,lifetime_started_utc_ms,authenticated_utc_ms,expires_utc_ms "
             "FROM subathon_account_sessions LIMIT 1");
    }
};
} // namespace

#define REPLY(actual, expected) QCOMPARE(bytes_of(actual), bytes_of(expected))

class SetupTimeTests final : public QObject {
    Q_OBJECT
  private slots:
    void V01() {
        TimeRig r;
        r.open();
        REPLY(r.time(), ok_reply(unsaved));
    }
    void V02() {
        TimeRig r;
        auto file = readFile(API_009A_SAMPLE);
        file = edit(file, "3600000", "9223372036854775807");
        file =
            edit(file, R"("maximum_main_ms": null)", R"("maximum_main_ms": 9223372036854775807)");
        file = edit(file, R"("end_mode": "grace")", R"("end_mode": "immediate")");
        file = edit(file, R"("grace_duration_ms": 120000)", R"("grace_duration_ms": 0)");
        file = edit(file, R"("fresh")", R"("shared")");
        file = edit(file, R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 1000)");
        r.now = {0, 5000}; // after the hard end
        r.custom(file);
        REPLY(r.time(),
              ok_reply(R"({"initial_main_ms":"9223372036854775807",)"
                       R"("maximum_main_ms":"9223372036854775807","hard_end_utc_ms":"1000",)"
                       R"("end_mode":"immediate","grace_duration_ms":"0","grace_reuse":"shared",)"
                       R"("revision":"0","editable":true})"));
    }
    void V03() {
        TimeRig r;
        const auto boot = [&] {
            return r.boot(true, {},
                          [&] { return r.diagnostics.contains("Twitch setup unavailable"); });
        };
        r.config = readFile(API_009A_SAMPLE);
        TimeRig::writeOnce(r.file, r.config);
        QVERIFY(boot() && r.libraryOwner() && r.signIn());
        REPLY(r.time(), ok_reply(unsaved));
        QVERIFY(r.shutdown());
        r.row("timer", 1,
              R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
              R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
              R"("hard_end_utc_ms":null})");
        r.row("timer", 2,
              R"({"timer_ref":"main","initial_main_ms":1000,"maximum_main_ms":1500,)"
              R"("end_mode":"grace","grace_duration_ms":7000,"grace_reuse":"shared",)"
              R"("hard_end_utc_ms":2000})");
        r.closeReader();
        r.file = r.dir.filePath("changed.json");
        r.config = edit(r.config, "3600000", "4000");
        TimeRig::writeOnce(r.file, r.config);
        QVERIFY(boot());
        REPLY(r.time(), ok_reply(R"({"initial_main_ms":"1000","maximum_main_ms":"1500",)"
                                 R"("hard_end_utc_ms":"2000","end_mode":"grace",)"
                                 R"("grace_duration_ms":"7000","grace_reuse":"shared",)"
                                 R"("revision":"2","editable":true})"));
        QVERIFY(r.shutdown());
    }
    void V04() {
        TimeRig r;
        r.open();
        REPLY(r.time(), ok_reply(unsaved));
        QVERIFY(r.startTimer());
        REPLY(r.time(), ok_reply(settled(unsaved)));
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        REPLY(r.exchange(TimeRig::get(r.auth())), ok_reply(l04)); // the remaining time differs
        REPLY(r.time(), ok_reply(settled(unsaved)));
    }
    void V05() {
        TimeRig r;
        r.open();
        const std::string token(64, 'b');
        r.other(token);
        REPLY(r.time(""), unauthorized);
        REPLY(r.time(bearer(token)), forbidden);
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        REPLY(r.time(), ok_reply(unsaved));
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        REPLY(r.time(), unauthorized);
    }
    void V06() {
        TimeRig r;
        r.open();
        REPLY(r.time(), ok_reply(unsaved));
        r.row("rules", 1, "{}");
        REPLY(r.time(), unavailable);
        // A newest timer that is damaged, and a sound one that is not in force. Both replies are
        // collected first, so that one run shows both. Each native listener needs its own process.
        // Closing the side connection is not enough: its next use would open the old store again.
        QSqlDatabase::removeDatabase("api009ahost");
        std::string lines, replies;
        for (const auto *timer :
             {"{}", R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
                    R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
                    R"("hard_end_utc_ms":null})"}) {
            TimeRig fresh;
            fresh.config = readFile(API_009A_SAMPLE);
            TimeRig::writeOnce(fresh.file, fresh.config);
            QVERIFY(fresh.boot(
                true, {}, [&] { return fresh.diagnostics.contains("Twitch setup unavailable"); }));
            QVERIFY(fresh.libraryOwner() && fresh.signIn());
            REPLY(fresh.time(), ok_reply(unsaved));
            fresh.row("timer", 1, timer);
            const auto reply = fresh.time();
            lines += reply.substr(0, reply.find("\r\n")) + '|';
            replies += reply;
        }
        REPLY(lines, "HTTP/1.1 503 Service Unavailable|HTTP/1.1 503 Service Unavailable|"s);
        REPLY(replies, unavailable + unavailable);
    }
    void V07() {
        TimeRig r;
        r.open();
        const auto repeated = [&](const std::string &body) {
            const auto db = readFile(r.db), wal = readFile(r.db + "-wal");
            for (int i = 0; i < 3; ++i)
                REPLY(r.time(), ok_reply(body));
            QVERIFY(readFile(r.db) == db && readFile(r.db + "-wal") == wal);
        };
        repeated(unsaved);
        QVERIFY(r.startTimer());
        repeated(settled(unsaved));
    }
    void V08() {
        TimeRig r;
        auto file = readFile(API_009A_SAMPLE);
        file.replace("Subscription or cheer", "SecretRule");
        file.replace("m1", "SecretGoal");
        file.replace("\"main\"", "\"SecretTimer\"");
        file.replace("\"settlement_policy\"", R"("channel_id":"SecretRoom","settlement_policy")");
        r.custom(file);
        const auto first = messages().size();
        const auto reply = r.time();
        REPLY(reply, ok_reply(unsaved)); // so no name is in it
        for (const auto &marker : {std::string("Secret"), r.token, std::string(origin)})
            for (auto i = first; i < messages().size(); ++i)
                QVERIFY(messages()[i].find(marker) == std::string::npos);
    }
    void V09() {
        const auto offer =
            post("/api/v1/negotiate",
                 R"({"supported_versions":["api.v1"],"required_capabilities":[]})", false);
        {
            TimeRig r;
            r.configure();
            QVERIFY(r.boot(false));
            REPLY(r.wire(offer).bytes,
                  ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(r.shutdown());
        }
        TimeRig r;
        pending_store(r.db);
        r.open();
        REPLY(r.exchange(TimeRig::get(r.auth())), unavailable); // the pending review
        REPLY(r.time(), ok_reply(settled(unsaved)));
        REPLY(
            r.exchange(offer),
            ok_reply(R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1",)"
                     R"("api.timer-lifecycle.v1","api.owner-setup.v1","api.login.v1",)"
                     R"("api.setup-status.v1","api.setup-trial.v1","api.provider-status.v1",)"
                     R"("api.overlay-links.v1","api.twitch-setup.v1",)"
                     R"("api.streamelements-setup.v1","api.contribution-review.v1",)"
                     R"("api.setup-time.v1"]})"));
    }
};
QTEST_GUILESS_MAIN(SetupTimeTests)
#include "setup_time_tests.moc"
