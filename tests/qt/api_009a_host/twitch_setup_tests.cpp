// SPDX-License-Identifier: GPL-3.0-or-later
// #1573 rows 14-19, 25-27 and 29 (http-api-twitch-setup-v1): the two Twitch setup routes over the
// real Host, writer and authorization thread with the scripted Twitch of #978. That suite's rig is
// shared by include. Its four hooks are defined here, and its main() starts the H rows below.
#include "provider_status_tests.cpp"

#include "program/writer_profile.hpp"
#include <QSemaphore>

QByteArray read978(QString path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "fixture");
    return input.readAll();
}
QJsonObject example978(QString name) {
    return QJsonDocument::fromJson(read978(SETUP_EXAMPLES "/" + name + ".json")).object();
}
// As in the provider status rows, and with the setup ports of the consoles under test.
void open978(AssemblyRig &r, p::Reader reader, bool twitch) {
    auto config = read978(API_009A_SAMPLE);
    if (twitch)
        config.replace(
            "\"providers\": {",
            R"("providers": {"twitch":{"installation_callback_url":"https://example.test/privatecb"},)");
    config.replace("\"settlement_policy\"", R"("channel_id":"room-1","settlement_policy")");
    r.writeOnce(r.file, config);
    auto d = r.deployment(true);
    d.providers = std::move(reader);
    // The consoles are made after the program and are replaced by a restart.
    auto &made = static_cast<Consoles &>(r).consoles;
    d.twitch.read = [&made] { return made ? made->setup().read() : std::nullopt; };
    d.twitch.enter = [&made](auto who, auto pair) {
        return made->setup().enter(std::move(who), std::move(pair));
    };
    r.program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(r), r.entropy,
                                              static_cast<sd::LiveScheduler &>(r));
    r.serving = std::make_unique<pg::Serving>(std::move(d));
    r.program->start(
        r.launchArgs(), pg::production_profile.writer,
        [&r](const pg::Program::Bound &bound, auto proceed) {
            r.writer = &bound.writer;
            r.serving->start(bound, [&r, proceed](Serve s, std::string reason) {
                r.served.emplace(s, std::move(reason));
                proceed(s == Serve::serving);
            });
        },
        [&r](auto s) { r.startup = std::move(s); });
    require(QTest::qWaitFor([&] { return r.startup.has_value(); }, 60000) && r.ready() && r.owner(),
            "owner with a configured callback");
}

namespace {
namespace setup1573 = pg::twitch_setup;
constexpr auto state_path = "/api/v1/providers/twitch/setup"sv,
               enter_path = "/api/v1/providers/twitch/application"sv;
const auto conflict = failure("HTTP/1.1 409 Conflict", "conflict");
const auto invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
const auto sign_in_again =
    failure("HTTP/1.1 403 Forbidden", "not_authorized", "X-Subathon-Reauthenticate: 1\r\n");
const QJsonObject no_link{{"state", "none"}, {"reason", {}}, {"login", {}}};

QJsonObject command(const char *state, QJsonValue refusal = {}) {
    return {{"kind", "application"}, {"state", state}, {"refusal", refusal}};
}
std::string body_of(QJsonObject fields) {
    return QJsonDocument(fields).toJson(QJsonDocument::Compact).toStdString();
}

// Holds one Twitch request until it is opened. Shared with the authorization thread.
struct Gate {
    std::atomic<bool> armed{};
    QSemaphore entered, leave;
};

struct SetupRig : Consoles {
    using Endpoint = tt::Endpoint;
    const std::string first = std::string(20, 'x'), second = std::string(20, 'y');
    std::shared_ptr<Gate> gate = std::make_shared<Gate>();
    std::vector<std::string> replies;

    explicit SetupRig(bool twitch = true) : Consoles(twitch) {
        script.http.on_exchange = [gate = gate, count = script.http.on_exchange](const auto &r) {
            count(r);
            if (gate->armed.exchange(false)) {
                gate->entered.release();
                gate->leave.acquire();
            }
        };
    }
    ~SetupRig() {
        gate->armed = false;
        open();
    }
    void open() { gate->leave.release(); }
    bool held() {
        return QTest::qWaitFor([&] { return gate->entered.tryAcquire(); }, 10000);
    }
    // Twitch accepts the next `times` pairs with this client ID.
    void answer(int times = 1, const std::string &client = "cid-A") {
        script.http.replies.clear();
        for (int i = 0; i < times; ++i) {
            script.http.reply(Endpoint::token, 200, R"({"access_token":"app-1"})");
            script.http.reply(
                Endpoint::validate, 200,
                R"({"client_id":")" + client +
                    R"(","login":null,"scopes":[],"user_id":null,"expires_in":5011271})");
        }
    }
    std::string ask(std::string_view text) {
        replies.push_back(wire(text).bytes);
        return replies.back();
    }
    std::string read(std::string_view lines) { return ask(request("GET", state_path, lines)); }
    // The state read's body; empty unless it is an exact 200 reply.
    QJsonObject state(std::string_view who = {}) {
        const auto bytes = read(bearer(who.empty() ? token : who));
        const auto at = bytes.find("\r\n\r\n");
        const auto body = at == std::string::npos ? std::string() : bytes.substr(at + 4);
        if (bytes != ok_reply(body))
            return {};
        return QJsonDocument::fromJson(bytes_of(body)).object();
    }
    // The state once the last command is done.
    QJsonObject settled(std::string_view who = {}) {
        QJsonObject now;
        (void)QTest::qWaitFor(
            [&] {
                now = state(who);
                return now.isEmpty() || now["last_command"].toObject()["state"] == "done";
            },
            10000);
        return now;
    }
    QString revision() { return state()["revision"].toString(); }
    static QString next(const QString &revision) {
        return QString::number(revision.toULongLong() + 1);
    }
    std::string enter(const QString &revision, const std::string &secret,
                      const std::string &client = "cid-A", std::string_view who = {}) {
        return ask(post_json(enter_path,
                             body_of({{"expected_revision", revision},
                                      {"client_id", QString::fromStdString(client)},
                                      {"client_secret", QString::fromStdString(secret)}}),
                             bearer(who.empty() ? token : who)));
    }
    static std::string accepted(const QString &revision) {
        return ok_reply(R"({"revision":")" + revision.toStdString() + R"("})");
    }
    // Enters a pair that Twitch and the server accept, and waits for its result.
    bool configured(const std::string &secret, const std::string &client = "cid-A") {
        answer(1, client);
        const auto before = revision();
        return !before.isEmpty() && enter(before, secret, client) == accepted(next(before)) &&
               settled()["last_command"] == command("done");
    }
    QJsonObject expected(const QString &revision, const char *application, QJsonValue last) {
        return {{"revision", revision},
                {"application", application},
                {"link", no_link},
                {"attempt", QJsonObject{{"state", "none"}, {"address", {}}}},
                {"last_command", last}};
    }
    auto stored() { return image("subathon_provider_credentials ORDER BY scope"); }
    auto audited() { return image("subathon_twitch_management_audit ORDER BY ordinal"); }
    void sql_unit(const QString &text, const SqlRow &values = {}) {
        account_sessions_fixture::run(*writer, [&](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            (void)s.execute({text, values});
            s.commit();
            return 1;
        });
    }
    // A session of `account` that signed in at `at`.
    void session(const std::string &bearer_token, const QByteArray &account, qint64 at) {
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(bearer_token));
        sql_unit(
            "INSERT INTO main.subathon_account_sessions SELECT a.installation_ref,"
            "a.account_ref,?,i.session_epoch_ref,a.session_epoch_ref,X'72',1,?,0,0,?,?,? "
            "FROM main.subathon_accounts a JOIN main.subathon_account_installation i "
            "ON i.installation_ref=a.installation_ref WHERE a.account_ref=?",
            {bytes_of(bearer_token.substr(0, 8)),
             QByteArray(reinterpret_cast<const char *>(digest.data()), qsizetype(digest.size())),
             at, at, at + 3600000, account});
    }
    QByteArray owner_account() {
        return image("subathon_account_sessions").at(0).at(1).toByteArray();
    }
    // Whether the whole value occurs in any reply, log line or audit row so far.
    bool disclosed(std::string_view value) {
        const auto in = [&](const std::string &text) {
            return text.find(value) != std::string::npos;
        };
        for (const auto &row : audited())
            for (const auto &cell : row)
                if (in(cell.toByteArray().toStdString()))
                    return true;
        return std::ranges::any_of(replies, in) || std::ranges::any_of(messages(), in);
    }
    bool clean() {
        return !disclosed(first) && !disclosed(second) && !disclosed(token) &&
               !disclosed("app-1") && !disclosed("privatecb");
    }
};

class TwitchSetup final : public QObject {
    Q_OBJECT
  private slots:
    // §4: every name of the body, and both examples.
    void H11() {
        using namespace subathon::server::twitch;
        const auto body = [](const setup1573::State &s) {
            const auto reply = setup1573::project(s);
            return reply.status == 200 ? QJsonDocument::fromJson(bytes_of(reply.body)).object()
                                       : QJsonObject{};
        };
        setup1573::State s;
        s.revision = 4096;
        s.application = ApplicationState::absent;
        QCOMPARE(body(s), example978("twitch-setup-empty"));
        s = {4097,
             ApplicationState::validated,
             GrantState::reauthorization_required,
             ReauthorizationReason::application_changed,
             "example_login",
             setup1573::Command{setup1573::Kind::application, false, {}}};
        QCOMPARE(body(s), example978("twitch-setup-linked"));

        const char *applications[]{"none", "ready", "unreadable", "unknown"};
        for (int i = 0; i < 4; ++i) {
            s.application = ApplicationState(i);
            QCOMPARE(body(s)["application"].toString(), applications[i]);
        }
        const char *links[]{"none", "linked", "unverified", "uncertain", "link_again"};
        for (int i = 0; i < 5; ++i) {
            s.link = GrantState(i);
            QCOMPARE(body(s)["link"].toObject()["state"].toString(), links[i]);
        }
        const char *reasons[]{"rejected", "application_changed", "refresh_uncertain"};
        for (int i = 0; i < 3; ++i) {
            s.reason = ReauthorizationReason(i + 1);
            QCOMPARE(body(s)["link"].toObject()["reason"].toString(), reasons[i]);
        }
        const char *kinds[]{"application", "start", "complete"};
        for (int i = 0; i < 3; ++i) {
            s.command = setup1573::Command{setup1573::Kind(i), true, {}};
            const QJsonObject running{
                {"kind", kinds[i]}, {"state", "running"}, {"refusal", QJsonValue()}};
            QCOMPARE(body(s)["last_command"].toObject(), running);
            QCOMPARE(body(s)["application"].toString(), i == 0 ? "checking" : "unknown");
        }
        const auto refusals =
            QString("denied resource_limit invalid_input callback_unconfigured application_missing "
                    "unknown_state attempt_expired authorization_not_completed stale_application "
                    "transport clock_unavailable provider_unclassified client_mismatch "
                    "account_changed bot_is_broadcaster scope_mismatch grant_unavailable "
                    "credential_unreadable store_failed")
                .split(' ');
        for (int i = 0; i < refusals.size(); ++i) {
            s.command = setup1573::Command{setup1573::Kind::application, false, Refusal(i)};
            QCOMPARE(body(s)["last_command"].toObject(), command("done", refusals[i]));
        }
    }
    void H14() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(before.toULongLong() >= 1 && before.toULongLong() <= (1ULL << 62));
        QCOMPARE(r.state(), r.expected(before, "none", {}));
        r.answer(2);
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(SetupRig::next(before)));
        QCOMPARE(r.settled(), r.expected(SetupRig::next(before), "ready", command("done")));
        const auto stored = r.stored(), audited = r.audited();
        QCOMPARE(stored.size(), 1);
        QCOMPARE(audited.size(), 1);
        QCOMPARE(audited.at(0).at(3).toString(), "configure_application");
        QVERIFY(audited.at(0).at(4).toByteArray() == r.owner_account());
        // The same pair again: checked once more, nothing stored and nothing audited.
        const auto again = SetupRig::next(before);
        QVERIFY(r.enter(again, r.first) == SetupRig::accepted(SetupRig::next(again)));
        QCOMPARE(r.settled(), r.expected(SetupRig::next(again), "ready", command("done")));
        QCOMPARE(r.calls.load(), 4);
        QVERIFY(r.stored() == stored && r.audited() == audited);
        QVERIFY(r.clean());
    }
    void H15() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const std::string other(64, 'b'), old(64, 'c'), unknown(64, 'd');
        r.sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        r.session(other, "B", now);
        r.session(old, r.owner_account(), now - 300001);
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        r.answer();
        QVERIFY(r.enter(before, r.first, "cid-A", unknown) == unauthorized);
        QVERIFY(r.enter(before, r.first, "cid-A", other) == forbidden);
        QVERIFY(r.enter(before, r.first, "cid-A", old) == sign_in_again);
        QVERIFY(r.read({}) == unauthorized);
        QVERIFY(r.read(bearer(other)) == forbidden);
        // The state read needs no fresh sign-in.
        QCOMPARE(r.state(old), r.expected(before, "none", {}));
        QCOMPARE(r.calls.load(), 0);
        QVERIFY(r.stored().isEmpty() && r.audited().isEmpty());
        QVERIFY(r.configured(r.first));
        QVERIFY(r.clean());
    }
    void H16() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        const QString value(8, 'v'), limit(256, 'v'), over(257, 'v');
        const QJsonObject valid{
            {"expected_revision", before}, {"client_id", value}, {"client_secret", value}};
        const auto with = [&](const char *name, QJsonValue v) {
            auto fields = valid;
            fields[name] = v;
            return fields;
        };
        const auto without = [&](const char *name) {
            auto fields = valid;
            fields.remove(name);
            return fields;
        };
        std::vector<QJsonObject> bodies{with("operation_id", "01"), with("expected_revision", 1),
                                        with("client_id", 1), with("client_secret", true)};
        for (const auto *name : {"expected_revision", "client_id", "client_secret"}) {
            bodies.push_back(without(name));
            bodies.push_back(with(name, ""));
        }
        for (const auto *name : {"client_id", "client_secret"})
            bodies.push_back(with(name, over));
        for (const auto &wrong : {QString("0"), "0" + before, QString("9223372036854775808")})
            bodies.push_back(with("expected_revision", wrong));
        for (const auto &fields : bodies)
            QVERIFY(r.ask(SetupRig::post_json(enter_path, body_of(fields), r.auth())) == invalid);
        QCOMPARE(r.calls.load(), 0);
        QCOMPARE(r.state(), r.expected(before, "none", {}));
        QVERIFY(r.configured(limit.toStdString(), limit.toStdString()));
        QCOMPARE(r.stored().size(), 1);
    }
    void H17() {
        SetupRig r;
        QVERIFY(r.listen());
        QVERIFY(r.configured(r.first));
        const auto stored = r.stored(), audited = r.audited();
        const auto refused = [&](const char *application, const char *name) {
            const auto before = r.revision();
            QVERIFY(r.enter(before, r.second) == SetupRig::accepted(SetupRig::next(before)));
            QCOMPARE(r.settled(),
                     r.expected(SetupRig::next(before), application, command("done", name)));
        };
        r.script.http.replies.clear();
        r.script.http.reply(SetupRig::Endpoint::token, 403, R"({"status":403})");
        refused("ready", "provider_unclassified");
        r.script.http.replies.clear();
        r.script.http.fail(SetupRig::Endpoint::token, tt::TransportFailure::not_sent);
        refused("ready", "transport");
        QVERIFY(r.stored() == stored);
        // A stored record that no longer opens.
        auto record = stored.at(0).at(1).toByteArray();
        record.back() = char(record.back() ^ 1);
        r.sql_unit("UPDATE main.subathon_provider_credentials SET record=?", {record});
        const auto damaged = r.stored();
        QVERIFY(damaged != stored);
        r.resetConsole();
        QVERIFY(r.listen());
        r.answer();
        const int calls = r.calls;
        refused("unreadable", "credential_unreadable");
        QCOMPARE(r.calls.load(), calls);
        QVERIFY(r.stored() == damaged && r.audited() == audited);
        QVERIFY(r.clean());
    }
    void H18() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(r.configured(r.first));
        QVERIFY(r.configured(r.second));
        const auto stored = r.stored();
        const auto calls = r.calls.load();
        const auto newest = SetupRig::next(SetupRig::next(before));
        r.answer();
        QVERIFY(r.enter(before, r.first) == conflict);
        QCOMPARE(r.state(), r.expected(newest, "ready", command("done")));
        r.resetConsole();
        QVERIFY(r.listen());
        const auto restarted = r.revision();
        QVERIFY(!restarted.isEmpty() && restarted != newest);
        QVERIFY(r.enter(newest, r.first) == conflict);
        QCOMPARE(r.state(), r.expected(restarted, "ready", {}));
        QCOMPARE(r.calls.load(), calls);
        QVERIFY(r.stored() == stored);
        QCOMPARE(r.audited().size(), 2);
        QVERIFY(r.clean());
    }
    void H19() {
        SetupRig r;
        QVERIFY(r.listen() && r.startTimer());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        r.answer();
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.held());
        QVERIFY(r.manual(true, "02"));
        QCOMPARE(r.state(), r.expected(SetupRig::next(before), "checking", command("running")));
        r.open();
        QCOMPARE(r.settled(), r.expected(SetupRig::next(before), "ready", command("done")));
        QVERIFY(r.clean());
    }
    // The console links an account and leaves another attempt waiting. Then a new secret.
    void H25() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        QVERIFY(r.linkUser());
        const auto attempt = r.client("twitch-link");
        const auto address = attempt.substr(11, attempt.size() - 12);
        const auto waiting =
            QUrlQuery(QUrl(QString::fromStdString(address))).queryItemValue("state").toStdString();
        QVERIFY(address.starts_with("https://") && !waiting.empty());
        // A console command does not count, and its attempt stays hidden.
        auto linked = r.expected(before, "ready", {});
        linked["link"] = QJsonObject{
            {"state", "linked"}, {"reason", {}}, {"login", QString::fromStdString(r.loginMarker)}};
        QTRY_COMPARE(r.state(), linked);
        QVERIFY(r.configured(r.first));
        const auto link = r.state()["link"].toObject();
        QCOMPARE(link["state"].toString(), "link_again");
        QCOMPARE(link["reason"].toString(), "application_changed");
        QCOMPARE(link["login"].toString(), QString::fromStdString(r.loginMarker));
        r.script.http.replies.clear();
        QVERIFY(r.enter(r.revision(), r.second) != conflict);
        QCOMPARE(r.settled()["last_command"].toObject()["refusal"].toString(), "transport");
        QVERIFY(r.enter(before, r.second) == conflict);

        // Positive controls: the search finds a value that belongs into the replies, and the
        // whole secret did reach Twitch.
        QVERIFY(r.disclosed(r.loginMarker));
        QVERIFY(std::ranges::any_of(r.script.http.seen, [&](const auto &sent) {
            return sent.request.form_body.find(r.first) != std::string::npos;
        }));
        const auto session = r.image("subathon_account_sessions").at(0);
        const std::vector<std::string> values{address,
                                              waiting,
                                              std::string(20, 'z'),
                                              std::string(12, 'q'),
                                              session.at(2).toByteArray().toStdString(),
                                              session.at(2).toByteArray().toHex().toStdString(),
                                              session.at(7).toByteArray().toStdString(),
                                              session.at(7).toByteArray().toHex().toStdString()};
        for (const auto &value : values)
            QVERIFY(!r.disclosed(value));
        QVERIFY(r.clean());
    }
    // Row 26, first half: without a key, and in H31 with a key but without a callback address.
    void H26() {
        SetupRig r;
        QVERIFY(r.read(r.auth()) == unavailable);
        QVERIFY(r.enter("1", r.first) == unavailable);
        QCOMPARE(r.calls.load(), 0);
        QVERIFY(r.listen());
        QVERIFY(r.configured(r.first));
    }
    void H31() {
        SetupRig r(false);
        QVERIFY(r.listen());
        QVERIFY(r.read(r.auth()) == unavailable);
        QVERIFY(r.enter("1", r.first) == unavailable);
        QCOMPARE(r.calls.load(), 0);
    }
    void H27() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision(), running = SetupRig::next(before);
        QVERIFY(!before.isEmpty());
        r.answer(2);
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(running));
        QVERIFY(r.held());
        QVERIFY(r.enter(running, r.second) == conflict);
        QCOMPARE(r.state(), r.expected(running, "checking", command("running")));
        r.open();
        QCOMPARE(r.settled(), r.expected(running, "ready", command("done")));
        QCOMPARE(r.calls.load(), 2);
        QCOMPARE(r.audited().size(), 1);
        QVERIFY(r.clean());
    }
    // Row 26, second half: the server stops while a command waits for Twitch.
    void H28() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        r.answer();
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.held());
        bool stopped = false;
        r.consoles->stop([&] { stopped = true; });
        QVERIFY(r.read(r.auth()) == unavailable);
        QVERIFY(r.enter(SetupRig::next(before), r.first) == unavailable);
        QVERIFY(!stopped);
        r.open();
        QTRY_VERIFY(stopped);
        QVERIFY(r.clean());
    }
    void H29() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e');
        r.session(second, r.owner_account(), QDateTime::currentMSecsSinceEpoch());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        r.answer(2);
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.held());
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        r.open();
        QCOMPARE(r.settled(second),
                 r.expected(SetupRig::next(before), "none", command("done", "denied")));
        QVERIFY(r.stored().isEmpty() && r.audited().isEmpty());
        // Control: the session that is still active may do the same.
        QVERIFY(r.enter(SetupRig::next(before), r.first, "cid-A", second) ==
                SetupRig::accepted(SetupRig::next(SetupRig::next(before))));
        QCOMPARE(r.settled(second)["application"].toString(), "ready");
        QCOMPARE(r.stored().size(), 1);
        QVERIFY(r.clean());
    }
    // The shipped server: 503 without a key, the state read with one. No command, so no request.
    void H30() {
        AssemblyRig r;
        r.configure();
        QVERIFY(r.boot() && r.libraryOwner() && r.signIn());
        const auto read = [&] { return r.wire(request("GET", state_path, r.auth())); };
        QVERIFY(read().bytes == unavailable);
        r.closeReader();
        QVERIFY(r.shutdown());
        QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
        const auto key = keys.filePath("key");
        credential_test_support::KeyFixture::write(QFile::encodeName(key));
        QVERIFY(r.boot(true, key, [&] {
            return r.diagnostics.contains("listening 127.0.0.1:") &&
                   QFileInfo::exists(QDir(r.run).filePath("twitch.sock"));
        }));
        QTRY_COMPARE(QJsonDocument::fromJson(bytes_of(payload(read())))["application"].toString(),
                     "none");
        QVERIFY(r.shutdown());
    }
};
} // namespace

int runHost978(int argc, char **argv) {
    TwitchSetup tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "twitch_setup_tests.moc"
