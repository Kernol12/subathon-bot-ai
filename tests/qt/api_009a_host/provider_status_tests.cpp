// SPDX-License-Identifier: GPL-3.0-or-later
#include "../support/credential_key_fixture.hpp"
#include "../twitch_001/flows.hpp"
#include "assembly_fixture.hpp"
#include "program/intake.hpp"
#include <QUrlQuery>
#include <iostream>

using namespace assembly;
using namespace subathon::server;
namespace p = pg::provider;
namespace ws978 = websocket_client;
namespace tt = twitch_test;
using T = twitch_eventsub_session::GapReason;
using A = streamelements_astro_session::GapReason;
using Consent = ConnectorConsent;
using Conn = ConnectorConnection;
using Gap = ConnectorGap;
using Installation = ConnectorInstallation;

// Reaches the empty hooks of the consoles (#1924).
namespace subathon::server::program {
struct SwitchFixture {
    static IntakeHooks &hooks(ProviderConsoles &c) { return c.hooks(); }
    static void authorization(ProviderConsoles &c, std::function<void(twitch::Authorization &)> f) {
        c.on_authorization_thread(std::move(f));
    }
};
} // namespace subathon::server::program

void open978(AssemblyRig &, p::Reader, bool);
int runHost978(int, char **);
QJsonObject example978(QString);
QByteArray read978(QString);
// Set before a rig is made: the one rule gives the minute of the sample for a tip.
inline bool tips978 = false;

namespace {
auto file978(bool tw = true, bool se = true) {
    auto f = std::get<ServerFileConfiguration>(decode_server_file(read978(API_009A_SAMPLE)));
    if (tw)
        f.twitch_installation_callback_url = "https://example.test/cb";
    if (se)
        f.streamelements_channel_id = "room-1";
    return f;
}
QJsonObject row(const p::Snapshot &s, int i = 0) {
    auto reply = p::project(file978(), s);
    return QJsonDocument::fromJson(bytes_of(reply.body))
        .object()["providers"]
        .toArray()
        .at(i)
        .toObject();
}
QJsonArray both{"bits:read", "channel:read:subscriptions"};
struct Consoles : AssemblyRig {
    QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
    tt::Harness script;
    bool hold = false;
    // #1801: false leaves the answer to a StreamElements subscription to the test.
    bool answer = true;
    struct Asked {
        std::uint64_t id;
        std::string nonce;
    };
    std::optional<Asked> asked;
    // #1924: the hooks of the consoles once `hook` has run, the healthy Twitch sign-ins that they
    // got, and the one step that waits in a hook. It goes on at the latest before the end.
    pg::IntakeHooks hooks{.before_healthy_update = [this] { ++healthy; }};
    int healthy = 0;
    std::function<void()> paused;
    void go() {
        if (const auto next = std::exchange(paused, {}))
            next();
    }
    std::unique_ptr<pg::ProviderConsoles> consoles;
    // The callback address of a bound launch (#1844). Without one the server file alone decides.
    std::optional<std::string> callback_address;
    std::atomic<int> calls{}, sends{}, closes{}, tick{}; // sends counts the closes too
    const std::string user = std::string(9, '7'), loginMarker = std::string(9, 'l'),
                      scope = std::string(9, 's'), jwt = std::string(24, 'x');
    struct Lane {
        std::function<void(ws978::Event)> receive;
        std::function<void()> retry;
        std::optional<std::int64_t> due; // of the armed retry
        std::atomic<QObject *> port{};
        std::atomic<uint64_t> id{};
        std::atomic<int> opens{}, closes{};
        std::vector<std::string> tokens; // of each StreamElements subscription; never printed
        void invoke(std::function<void()> f) {
            if (port.load()->thread() == QThread::currentThread())
                f();
            else
                QMetaObject::invokeMethod(port.load(), f, Qt::BlockingQueuedConnection);
        }
        void lose() {
            invoke([&] { receive(ws978::Closed{id.load(), {}}); });
        }
        void resume() {
            invoke([&] {
                auto wake = retry;
                wake();
            });
        }
    } tw, se;
    struct Socket : QObject, ws978::Port {
        Consoles &r;
        Lane &lane;
        Socket(Consoles &owner, Lane &l) : r(owner), lane(l) { lane.port = this; }
        ~Socket() {
            lane.port = nullptr;
            lane.id = 0;
        }
        void execute(const ws978::Command &cmd) override {
            ++r.sends;
            if (std::holds_alternative<ws978::Close>(cmd)) {
                ++r.closes;
                ++lane.closes;
            }
            if (auto o = std::get_if<ws978::Open>(&cmd)) {
                ++lane.opens;
                lane.id = o->id;
                if (&lane == &r.se && r.hold)
                    return;
                QTimer::singleShot(0, this, [this, id = o->id] {
                    lane.receive(ws978::Opened{id});
                    lane.receive(ws978::Text{
                        id,
                        &lane == &r.tw
                            ? R"({"metadata":{"message_type":"session_welcome"},"payload":{"session":{"id":"room","keepalive_timeout_seconds":10}}})"
                            : R"({"type":"welcome"})"});
                });
            } else if (auto send = std::get_if<ws978::Send>(&cmd)) {
                const auto sent = QJsonDocument::fromJson(bytes_of(send->text)).object();
                auto nonce = sent["nonce"].toString().toStdString();
                lane.tokens.push_back(sent["data"]["token"].toString().toStdString());
                if (!r.answer) {
                    r.asked = {send->id, nonce};
                    return;
                }
                QTimer::singleShot(0, this, [this, nonce, id = send->id] {
                    lane.receive(ws978::Text{
                        id, R"({"type":"response","nonce":")" + nonce +
                                R"(","data":{"topic":"channel.tips","room":"room-1"}})"});
                });
            }
        }
    };
    Lane &lane() { return QThread::currentThread() == qApp->thread() ? se : tw; }
    explicit Consoles(bool twitch = true) {
        open978(*this, [this] { return consoles ? consoles->providers() : p::Snapshot{}; }, twitch);
        using namespace credential_test_support;
        KeyFixture::write(QFile::encodeName(keys.filePath("key")));
        auto other = blob(v::key_file);
        other.back() ^= 1;
        KeyFixture::write(QFile::encodeName(keys.filePath("wrong")), other);
        using E = tt::Endpoint;
        auto &http = script.http;
        http.on_exchange = [&](const auto &request) {
            ++calls;
            if (tt::endpoint_of(request.url) == E::other) {
                auto type = QJsonDocument::fromJson(bytes_of(request.form_body))
                                .object()["type"]
                                .toString()
                                .toStdString();
                script.http.reply(
                    E::other, 202,
                    R"({"data":[{"type":")" + type +
                        R"(","version":"1","status":"enabled","transport":{"session_id":"room"}}]})");
            }
        };
        http.reply(E::token, 200, R"({"access_token":"app-1"})");
        http.reply(
            E::validate, 200,
            R"({"client_id":"cid-A","login":null,"scopes":[],"user_id":null,"expires_in":5011271})");
        auto validate = [&](std::string scopes) {
            http.reply(E::validate, 200,
                       R"({"client_id":"cid-A","login":")" + loginMarker + R"(","scopes":)" +
                           scopes + R"(,"user_id":")" + user + R"(","expires_in":5011271})");
        };
        auto full = R"(["bits:read","channel:read:subscriptions"])";
        tt::link_ok(script, user, full, loginMarker);
        validate("[\"" + scope + "\"]");
        tt::link_ok(script, user, full, loginMarker);
        validate(full);
        resetConsole();
    }
    void drain() {
        bool done = false;
        consoles->stop([&] { done = true; });
        if (!QTest::qWaitFor([&] { return go(), done; }, 30000))
            std::_Exit(90);
    }
    ~Consoles() {
        drain();
        consoles.reset();
    }
    void resetConsole() {
        if (consoles) {
            drain();
            consoles.reset();
        }
        pg::ProviderIO io{
            [this](auto sink) {
                lane().receive = std::move(sink);
                return std::make_unique<Socket>(*this, lane());
            },
            script.http,
            [this] { return twitch_eventsub_session::Now{tick.load(), 1000 + tick.load()}; },
            [this](auto at, auto callback) {
                lane().due = at;
                lane().retry = std::move(callback);
            }};
        pg::Program::Bound bound{"I", run, *program->configuration(), *writer, {}, *program, db};
        consoles = std::make_unique<pg::ProviderConsoles>(
            bound, io, rule_chain_state::ChainStoreLimits{}, callback_address);
        hook();
    }
    void hook() { pg::SwitchFixture::hooks(*consoles) = hooks; }
    std::optional<pg::ConsoleReport> report;
    void beginListen(const QString &key = "key") {
        report.reset();
        consoles->listen({"--credential-key", keys.filePath(key)}, [this](auto r) { report = r; });
    }
    bool listen(const QString &key = "key") {
        beginListen(key);
        return listened();
    }
    bool listened() {
        require(QTest::qWaitFor([&] { return report.has_value(); }, 10000), "listen");
        if (report->state != pg::IntakeState::admitted)
            return false;
        return QTest::qWaitFor([&] { return consoles->status().loads > 0; }, 10000);
    }
    std::string client(QString name, std::string input = {}) {
        QProcess child;
        child.start(qApp->applicationFilePath(), {name, "--runtime-directory", run});
        require(child.waitForStarted(), "client");
        child.write(bytes_of(input));
        child.closeWriteChannel();
        require(QTest::qWaitFor([&] { return child.state() == QProcess::NotRunning; }, 30000) &&
                    child.exitCode() == 0,
                "command");
        return child.readAllStandardOutput().toStdString();
    }
    bool linkUser(bool first = true) {
        if (first &&
            client("twitch-application", "cid-A\n" + std::string(20, 'z') + "\n") != "validated\n")
            return false;
        auto url = client("twitch-link");
        QUrlQuery query(QUrl(QString::fromStdString(url.substr(11, url.size() - 12))));
        auto state = query.queryItemValue("state").toStdString();
        return client("twitch-complete",
                      "https://example.test/privatecb?code=" + std::string(12, 'q') +
                          "&state=" + state + "\n") == "linked: " + loginMarker + "\n";
    }
    QJsonObject statusOf(int i) {
        auto reply = p::project(*program->configuration(), consoles->providers(),
                                callback_address.has_value());
        return QJsonDocument::fromJson(bytes_of(reply.body))
            .object()["providers"]
            .toArray()
            .at(i)
            .toObject();
    }
    bool connected() {
        return QTest::qWaitFor(
            [&] {
                return statusOf(0)["health"] == "connected" && statusOf(1)["health"] == "connected";
            },
            10000);
    }
    bool connectBoth() {
        return listen() && linkUser() && client("streamelements-jwt", jwt + "\n") == "stored\n" &&
               startTimer() && connected();
    }
    // Sends the tip `id` of 4.20 EUR.
    void send(const std::string &id = "one") {
        se.receive(ws978::Text{
            se.id, R"({"type":"message","topic":"channel.tips","room":"room-1","id":"event-)" + id +
                       R"(","data":{"channel":"room-1","_id":")" + id +
                       R"(","transactionId":"paid-)" + id +
                       R"(","createdAt":"2026-01-02T03:04:05.123Z","status":"success","donation":{)"
                       R"("amount":4.20,"currency":"EUR","user":{"username":"Viewer"}}}})"});
    }
    // Sends the same tip of 4.20 EUR, the n-th of this connection, and waits for its result. After
    // it `total` tips count.
    bool tip(std::uint64_t n, streamelements_astro::Status verdict, const std::string &id = "one",
             int total = 1) {
        send(id);
        return tipped(n, verdict, total);
    }
    // Waits for the result of the n-th tip. Every event that counts is a StreamElements tip.
    bool tipped(std::uint64_t n, streamelements_astro::Status verdict, int total) {
        return QTest::qWaitFor(
                   [&] {
                       const auto seen = consoles->intake().astro;
                       return seen && seen->completions == n && seen->terminal &&
                              seen->terminal->verdict == verdict;
                   },
                   10000) &&
               counted(total) &&
               count("subathon_intake_entries WHERE receipt_id IS NOT NULL AND "
                     "provider=CAST('streamelements' AS BLOB)") == total;
    }
    // Waits until `total` events count, and until the writer has nothing left before that.
    bool counted(int total) {
        return QTest::qWaitFor([&] { return credited(total); }, 10000) &&
               through_writer("SELECT 1") && credited(total);
    }
    // Each event counted once: 3600000 + 60000 ms for each.
    bool credited(int total = 1) {
        return std::ranges::all_of(
                   QStringList{"receipts", "contributions", "rule_intake",
                               "rule_intake WHERE phase=4", "app_claims", "app_effects"},
                   [&](const auto &rows) { return count("subathon_" + rows) == total; }) &&
               count("subathon_clock_checkpoint WHERE main_ms=" +
                     QString::number(3600000 + 60000 * total)) == 1;
    }
    void checkLinks(QJsonValue a, QJsonValue b, bool repeated) {
        const auto before = read978(db), wal = read978(db + "-wal");
        int requests = calls + sends;
        auto loads = consoles->status().loads;
        for (int j = 0; j < (repeated ? 50 : 1); ++j) {
            auto snap = consoles->providers();
            QCOMPARE(row(snap).value("linked"), a);
            QCOMPARE(row(snap, 1).value("linked"), b);
        }
        QCOMPARE(calls + sends, requests);
        QCOMPARE(consoles->status().loads, loads);
        QVERIFY(read978(db) == before && read978(db + "-wal") == wal);
    }
};
// #1936: the StreamElements connection at this moment. A call says whether nothing replaced it.
struct Unmoved {
    Consoles &r;
    QPointer<QObject> port = r.se.port.load();
    std::uint64_t id = r.se.id;
    int opens = r.se.opens, closes = r.se.closes;
    std::size_t subscriptions = r.se.tokens.size(), gaps = count();
    std::size_t count() const { return r.consoles->providers().astro.records.size(); }
    bool operator()() const {
        return port && port == r.se.port.load() && r.se.id == id && r.se.opens == opens &&
               r.se.closes == closes && r.se.tokens.size() == subscriptions && count() == gaps;
    }
};
void lifecycle(bool repeat) {
    Consoles r;
    QJsonValue unknown(QJsonValue::Null);
    r.checkLinks(unknown, unknown, repeat);
    if (QTest::currentTestFailed())
        return;
    QVERIFY(r.listen());
    r.checkLinks(false, false, repeat);
    QVERIFY(r.linkUser());
    QTRY_VERIFY(r.statusOf(0)["linked"] == true);
    r.checkLinks(true, false, repeat);
    QVERIFY(r.client("streamelements-jwt", r.jwt + "\n") == "stored\n");
    QTRY_VERIFY(r.statusOf(1)["linked"] == true);
    r.checkLinks(true, true, repeat);
    if (repeat) {
        QVERIFY(r.startTimer() && r.connected());
        r.hold = true;
        QVERIFY(r.client("streamelements-jwt", std::string(24, 'y') + "\n") == "stored\n");
        QVERIFY(r.statusOf(1)["health"] != "connected");
        QTRY_VERIFY(r.statusOf(1)["linked"] == true);
        r.checkLinks(true, true, true);
    }
    r.tick = 3600000;
    QTRY_VERIFY(r.statusOf(0)["linked"].isNull());
    r.checkLinks(unknown, true, repeat);
    QTRY_VERIFY(r.statusOf(0)["linked"] == false);
    r.checkLinks(false, true, repeat);
    r.resetConsole();
    QVERIFY(r.listen("wrong"));
    r.checkLinks(unknown, unknown, repeat);
    r.resetConsole();
    QVERIFY(r.listen());
    r.checkLinks(false, true, repeat);
}
// #1801: why StreamElements refused, until the next attempt.
void refused() {
    Consoles r(false);
    r.answer = false;
    const std::string marker(10, 'm'), data = R"("data":{"topic":"channel.tips","room":"room-1"})";
    std::uint64_t last = 0;
    // The next subscription, on a connection of its own, and no word any more.
    auto subscribed = [&] {
        if (!QTest::qWaitFor([&] { return r.asked.has_value(); }, 10000))
            return false;
        return std::exchange(last, r.asked->id) != last && !r.statusOf(1).contains("refusal");
    };
    auto reply = [&](const std::string &rest) {
        const auto to = *std::exchange(r.asked, {});
        r.se.receive(ws978::Text{to.id, R"({"type":"response","nonce":")" + to.nonce + R"(",)" +
                                            rest + "}"});
    };
    auto refusal = [&] { return r.statusOf(1)["refusal"].toString(); };
    QVERIFY(r.listen() && r.client("streamelements-jwt", r.jwt + "\n") == "stored\n" &&
            r.startTimer());
    QVERIFY(subscribed());
    const int closes = r.closes;
    reply(R"("error":"apricot","data":{"message":")" + marker + R"("})");
    QCOMPARE(r.closes - closes, 1);
    for (std::string path : {"/api/v1/setup/status", "/api/v1/providers/status"}) {
        auto got = r.wire(request("GET", path, r.auth()));
        for (auto secret : {std::string("apricot"), marker, r.jwt}) {
            QVERIFY(got.bytes.find(secret) == std::string::npos);
            for (auto &line : messages())
                QVERIFY(line.find(secret) == std::string::npos);
        }
        QVERIFY(got.bytes == ok_reply(payload(got)));
        if (path == "/api/v1/setup/status") {
            QVERIFY(got.bytes.find("refusal") == std::string::npos);
            continue;
        }
        const auto body = QJsonDocument::fromJson(bytes_of(payload(got))).object();
        QVERIFY(!body["providers"][0].toObject().contains("refusal"));
        const auto se = body["providers"][1].toObject();
        QCOMPARE(se["configured"], QJsonValue(true));
        QCOMPARE(se["linked"], QJsonValue(true));
        QCOMPARE(se["health"], QJsonValue("disconnected"));
        QCOMPARE(se["gap"], QJsonValue("unknown"));
        QCOMPARE(se["gap_count"], QJsonValue(QJsonValue::Null));
        QCOMPARE(se["recent_gaps"], QJsonValue(QJsonArray{}));
        QCOMPARE(se["refusal"], QJsonValue("other"));
    }
    auto masked = r.consoles->providers();
    masked.token.reset();
    QVERIFY(row(masked, 1)["linked"].isNull() && !row(masked, 1).contains("refusal"));

    // The same token once more: a new attempt without waiting.
    QVERIFY(r.client("streamelements-jwt", r.jwt + "\n") == "stored\n");
    QVERIFY(subscribed());
    reply(R"("error":"err_internal_error")");
    QCOMPARE(refusal(), "internal");
    r.tick = 999;
    r.se.resume();
    QCOMPARE(r.statusOf(1)["health"], QJsonValue("disconnected"));
    QCOMPARE(refusal(), "internal");
    r.tick = 1000;
    r.se.resume();
    QCOMPARE(r.statusOf(1)["health"], QJsonValue("connecting"));
    QVERIFY(subscribed());
    reply(data);
    QCOMPARE(r.statusOf(1)["health"], QJsonValue("connected"));
    QVERIFY(!r.statusOf(1).contains("refusal"));
}
// #1813: StreamElements names another channel than the server file.
void mismatched() {
    Consoles r(false);
    r.answer = false;
    const std::string longest(64, 'a');
    QVERIFY(r.listen() && r.client("streamelements-jwt", r.jwt + "\n") == "stored\n" &&
            r.startTimer());
    auto named = [&](const std::string &id) {
        const auto to = *std::exchange(r.asked, {});
        r.se.receive(ws978::Text{to.id, R"({"type":"response","nonce":")" + to.nonce +
                                            R"(","data":{"topic":"channel.tips","room":")" + id +
                                            R"("}})"});
    };
    // Neither another ID nor the configured one, in any Qt message or cell of the audit.
    auto traces = [&] {
        int found = 0;
        for (const std::string &id :
             {std::string("other-room"), longest, longest + 'a', std::string("a b"),
              std::string("\u00e9"), std::string("room-1")}) {
            for (auto &line : messages())
                found += line.find(id) != std::string::npos;
            for (const auto &cells : r.history())
                for (const auto &cell : cells)
                    found += cell.toByteArray().contains(bytes_of(id));
        }
        return found;
    };
    for (const auto &[id, shown] : {std::pair{std::string("other-room"), true},
                                    {longest, true},
                                    {longest + 'a', false},
                                    {"a b", false},
                                    {"\u00e9", false}}) {
        QTRY_VERIFY_WITH_TIMEOUT(r.asked, 10000);
        QCOMPARE(r.statusOf(1)["health"], QJsonValue("connecting"));
        QVERIFY(!r.statusOf(1).contains("refusal") &&
                !r.statusOf(1).contains("reported_channel_id"));
        const auto audit = r.history();
        const int closes = r.closes, sends = r.sends, calls = r.calls;
        const auto loads = r.consoles->status().loads;
        named(id);
        QCOMPARE(r.closes - closes, 1);
        auto expected = example978("unknown");
        auto providers = expected["providers"].toArray();
        auto se = providers[1].toObject();
        se["configured"] = se["linked"] = true;
        se["health"] = "disconnected";
        se["refusal"] = "channel_mismatch";
        if (shown)
            se["reported_channel_id"] = QString::fromStdString(id);
        providers[1] = se;
        expected["providers"] = providers;
        const auto got = r.wire(request("GET", "/api/v1/providers/status", r.auth()));
        QVERIFY(got.bytes == ok_reply(payload(got)));
        QCOMPARE(QJsonDocument::fromJson(bytes_of(payload(got))), QJsonDocument(expected));
        const auto setup = r.wire(request("GET", "/api/v1/setup/status", r.auth()));
        QVERIFY(setup.bytes == ok_reply(payload(setup)));
        for (const auto &text : {id, std::string("room-1"), std::string("channel_mismatch")})
            QVERIFY(setup.bytes.find(text) == std::string::npos);
        auto masked = r.consoles->providers();
        masked.token.reset();
        QVERIFY(row(masked, 1)["linked"].isNull() && !row(masked, 1).contains("refusal") &&
                !row(masked, 1).contains("reported_channel_id"));
        QCOMPARE(r.sends - sends, 1); // the close
        QCOMPARE(r.calls, calls);
        QCOMPARE(r.consoles->status().loads, loads);
        QVERIFY(!audit.isEmpty() && r.history() == audit);
        // The same token once more: a new attempt.
        QVERIFY(r.client("streamelements-jwt", r.jwt + "\n") == "stored\n");
        QCOMPARE(traces(), 0);
    }
    QTRY_VERIFY_WITH_TIMEOUT(r.asked, 10000);
    named("room-1");
    QCOMPARE(r.statusOf(1)["health"], QJsonValue("connected"));
    QVERIFY(!r.statusOf(1).contains("refusal") && !r.statusOf(1).contains("reported_channel_id"));
    QCOMPARE(traces(), 0);
}
// #1813, #1936: every refusal outlasts a change of the Twitch sign-in, and only `internal` retries.
void rebuilt(const std::string &rest, const QString &word, bool kept) {
    tips978 = !kept;
    Consoles r;
    r.answer = false;
    QVERIFY(r.listen() && r.linkUser() &&
            r.client("streamelements-jwt", r.jwt + "\n") == "stored\n" && r.startTimer());
    QTRY_VERIFY_WITH_TIMEOUT(r.asked && r.statusOf(0)["health"] == "connected", 10000);
    const auto to = *std::exchange(r.asked, {});
    r.se.receive(
        ws978::Text{to.id, R"({"type":"response","nonce":")" + to.nonce + R"(",)" + rest + "}"});
    const auto before = r.statusOf(1);
    QCOMPARE(before["health"], QJsonValue("disconnected"));
    QCOMPARE(before["refusal"], QJsonValue(word));
    QCOMPARE(before.contains("reported_channel_id"), word == "channel_mismatch");
    const Unmoved still{r};
    const auto due = r.se.due;
    QCOMPARE(due, kept ? std::nullopt : std::optional<std::int64_t>(1000));
    // Every read on the way to a fact of Twitch.
    bool same = true;
    auto twitch = [&](const char *key, const QJsonValue &value) {
        return QTest::qWaitFor(
            [&] {
                same = same && r.statusOf(1) == before;
                return r.statusOf(0)[key] == value;
            },
            10000);
    };
    // The grant ends by itself and is linked again. The StreamElements driver would start before
    // the Twitch driver, so an attempt would be here once Twitch is connected.
    r.tick = 3600000;
    QVERIFY(twitch("linked", false));
    QVERIFY(r.linkUser(false) && twitch("health", "connected"));
    QVERIFY(!r.asked);
    QCOMPARE(r.statusOf(1), before);
    QVERIFY(same);
    if (!kept) {
        // Its own retry, still the one from the refusal: one Open and one subscription.
        QVERIFY(still() && r.se.due == due);
        const int sends = r.sends;
        r.se.resume();
        QTRY_VERIFY_WITH_TIMEOUT(r.asked, 10000);
        QVERIFY(r.sends - sends == 2 && r.se.opens == still.opens + 1);
        QVERIFY(still.port && still.port == r.se.port.load());
        const auto next = *std::exchange(r.asked, {});
        r.se.receive(
            ws978::Text{next.id, R"({"type":"response","nonce":")" + next.nonce +
                                     R"(","data":{"topic":"channel.tips","room":"room-1"}})"});
        QCOMPARE(r.statusOf(1)["health"], QJsonValue("connected"));
        QVERIFY(!r.statusOf(1).contains("refusal"));
        using enum streamelements_astro::Status;
        QVERIFY(r.tip(1, admitted) && r.tip(2, retry));
        QCOMPARE(r.sends - sends, 2);
        return;
    }
    QVERIFY(r.se.opens == still.opens && r.se.closes == r.se.opens);
    // The same token once more: one attempt, that is one Open and one subscription.
    const int sends = r.sends;
    QVERIFY(r.client("streamelements-jwt", r.jwt + "\n") == "stored\n");
    QTRY_VERIFY_WITH_TIMEOUT(r.asked, 10000);
    QCOMPARE(r.sends - sends, 2);
    QCOMPARE(r.statusOf(1)["health"], QJsonValue("connecting"));
    QVERIFY(!r.statusOf(1).contains("refusal") && !r.statusOf(1).contains("reported_channel_id"));
}
} // namespace
class ProviderTests final : public QObject {
    Q_OBJECT
  private slots:
    void P01() {
        for (bool tw : {false, true})
            for (bool se : {false, true}) {
                auto expected = example978("unknown");
                auto rows = expected["providers"].toArray();
                for (int i = 0; i < 2; ++i) {
                    auto obj = rows.at(i).toObject();
                    obj["configured"] = i ? se : tw;
                    rows[i] = obj;
                }
                expected["providers"] = rows;
                auto reply = p::project(file978(tw, se), {});
                QCOMPARE(reply.status, 200);
                QCOMPARE(QJsonDocument::fromJson(bytes_of(reply.body)), QJsonDocument(expected));
            }
    }
    void P02() {
        p::Snapshot s;
        for (auto [consent, value] : {std::pair<Consent, QJsonValue>{Consent::granted, true},
                                      {Consent::missing, false},
                                      {Consent::unknown, QJsonValue::Null}}) {
            s.grant.consent = consent;
            QCOMPARE(row(s)["linked"], value);
        }
    }
    void P03() {
        p::Snapshot s;
        auto missing = [&](Consent c, bool bits, bool subs) {
            s.grant = {c, Installation::validated, bits, subs, {}};
            return row(s).value("missing_grants");
        };
        QCOMPARE(missing(Consent::granted, false, false), QJsonValue(QJsonArray{}));
        QCOMPARE(missing(Consent::granted, true, false), QJsonValue(QJsonArray{"bits:read"}));
        QCOMPARE(missing(Consent::granted, false, true),
                 QJsonValue(QJsonArray{"channel:read:subscriptions"}));
        QCOMPARE(missing(Consent::granted, true, true), QJsonValue(both));
        QCOMPARE(missing(Consent::missing, true, true), QJsonValue(both));
        QVERIFY(missing(Consent::unknown, true, true).isNull());
    }
    void P04() {
        p::Snapshot s;
        for (auto v : {std::optional<bool>{true}, {false}, {}}) {
            s.token = v;
            auto se = row(s, 1);
            QCOMPARE(se["linked"], v ? QJsonValue(*v) : QJsonValue(QJsonValue::Null));
            QVERIFY(se["missing_grants"].isNull());
        }
    }
    void P05() {
        p::Snapshot s;
        s.grant.installation = Installation::validated;
        for (auto [c, code] : {std::pair{Conn::unknown, "unknown"},
                               {Conn::connecting, "connecting"},
                               {Conn::connected, "connected"},
                               {Conn::disconnected, "disconnected"}}) {
            s.twitch.connection = c;
            QCOMPARE(row(s)["health"].toString(), code);
        }
        s.grant.installation = Installation::unknown;
        QCOMPARE(row(s)["health"].toString(), "disconnected");
        s.twitch.connection = Conn::connected;
        s.grant.installation = Installation::missing;
        QCOMPARE(row(s)["health"].toString(), "setup_required");
    }
    void P06() {
        tt::Harness h;
        auto grant = h.auth->report(twitch::GrantRole::broadcaster);
        p::Snapshot s;
        s.grant.features = grant.capabilities.features;
        s.twitch.features = twitch_eventsub_session::Session{}.report(grant).capabilities.features;
        s.astro.features =
            streamelements_astro_session::Session{}.report({true}).capabilities.features;
        auto expected = example978("known")["providers"].toArray();
        for (int i : {0, 1})
            QCOMPARE(row(s, i)["capabilities"], expected.at(i).toObject()["capabilities"]);
    }
    void P07() {
        p::Snapshot s;
        s.twitch.connection = Conn::connected;
        for (auto [gap, code] : {std::pair{Gap::unknown, "unknown"},
                                 {Gap::none, "none"},
                                 {Gap::open, "open"},
                                 {Gap::unrecoverable, "unrecoverable"},
                                 {Gap::recovered, "recovered"}}) {
            s.twitch.gap = gap;
            if (gap != Gap::none && gap != Gap::unknown)
                s.twitch.records = {{T::closed, 1, 2}};
            QCOMPARE(row(s)["gap"].toString(), code);
        }
    }
    void P08() {
        p::Snapshot s;
        for (auto [n, count] :
             {std::pair{0, "0"}, {1, "1"}, {16, "16"}, {17, "17"}, {256, "259"}}) {
            auto &d = s.twitch;
            d.gap = n ? Gap::unrecoverable : Gap::none;
            d.dropped = n == 256 ? 3 : 0;
            d.records.clear();
            for (int i = 1; i <= n; ++i)
                d.records.push_back({T::closed, i, i + 1});
            auto out = row(s);
            QCOMPARE(out["gap_count"].toString(), count);
            auto list = out["recent_gaps"].toArray();
            QCOMPARE(list.size(), std::min(n, 16));
            for (int i = 0; i < list.size(); ++i)
                QCOMPARE(list.at(i).toObject()["started_at_ms"].toString(), QString::number(n - i));
        }
        s.astro.gap = Gap::unrecoverable;
        s.item_gaps = 2;
        QCOMPARE(row(s, 1)["gap_count"].toString(), "2");
        QCOMPARE(row(s, 1)["recent_gaps"], QJsonValue(QJsonArray{}));
        s.astro.records = {{A::closed, {}, {}, true}};
        ++s.item_gaps;
        auto se = row(s, 1);
        QCOMPARE(se["gap_count"].toString(), "3");
        auto last = se["recent_gaps"].toArray().first().toObject();
        QVERIFY(last["open"].toBool() && last["started_at_ms"].isNull() &&
                last["ended_at_ms"].isNull());
        s.astro_restart = true;
        s.astro.dropped = 1;
        s.astro.records.assign(256, {A::closed, 1, 2});
        s.item_gaps = 258;
        QCOMPARE(row(s, 1)["gap_count"].toString(), "259");
    }
    void P09() {
        p::Snapshot s;
        s.twitch.gap = s.astro.gap = Gap::unrecoverable;
        auto reason = [&](int i) {
            return row(s, i)["recent_gaps"].toArray().at(0).toObject()["reason"].toString();
        };
        for (auto [v, code] : {std::pair{T::closed, "closed"},
                               {T::keepalive_expired, "keepalive_expired"},
                               {T::welcome_expired, "welcome_expired"},
                               {T::protocol_error, "protocol_error"},
                               {T::revoked, "revoked"},
                               {T::token_ended, "token_ended"},
                               {T::create_failed, "create_failed"},
                               {T::restart, "restart"}}) {
            s.twitch.records = {{v, {}, 1}};
            QCOMPARE(reason(0), code);
        }
        for (auto [v, code] : {std::pair{A::closed, "closed"},
                               {A::deadline, "deadline"},
                               {A::reconnect_rejected, "reconnect_rejected"},
                               {A::handoff_lost, "handoff_lost"},
                               {A::restart, "restart"}}) {
            s.astro.records = {{v, {}, 1}};
            s.astro_restart = v == A::restart;
            s.item_gaps = s.astro_restart ? 0 : 1;
            QCOMPARE(reason(1), code);
        }
    }
    void P10() {
        p::Snapshot s;
        s.grant = {Consent::missing, Installation::missing, true, true, {}};
        s.token = false;
        s.twitch.gap = s.astro.gap = Gap::unrecoverable;
        s.twitch.dropped = s.item_gaps = UINT64_MAX - 256;
        s.twitch.records.assign(256, {T::keepalive_expired, INT64_MIN, INT64_MIN});
        s.astro.records.assign(256, {A::reconnect_rejected, INT64_MIN, INT64_MIN});
        for (int i = 0; i < 9; ++i)
            s.grant.features[ConnectorFeature(i)] = s.astro.features[ConnectorFeature(i)] =
                ConnectorSupport::unsupported;
        auto reply = p::project(file978(), s);
        QCOMPARE(reply.status, 200);
        // The two optional members (#1813), although this state cannot have them.
        const auto members =
            64 + sizeof R"(,"refusal":"channel_mismatch","reported_channel_id":"")" - 1;
        qInfo("Maximum provider reply: %zu + %zu bytes", reply.body.size(), members);
        QVERIFY(reply.body.size() + members < 65536);
    }
    void C01() { lifecycle(false); }
    void C02() {
        using enum streamelements_astro::Status;
        tips978 = true;
        Consoles r;
        QCOMPARE(r.statusOf(0)["health"].toString(), "unknown");
        QVERIFY(r.connectBoth());
        QCOMPARE(r.statusOf(0)["missing_grants"], QJsonValue(QJsonArray{}));
        // StreamElements does not notice any of it (#1936).
        const Unmoved still{r};
        const auto shown = r.statusOf(1);
        r.tick = 3600000;
        QTRY_VERIFY(r.statusOf(0)["linked"].isNull());
        QCOMPARE(r.statusOf(1), shown);
        QTRY_VERIFY(r.statusOf(0)["linked"] == false);
        QCOMPARE(r.statusOf(0)["missing_grants"], QJsonValue(both));
        QCOMPARE(r.statusOf(1), shown);
        QVERIFY(r.tip(1, admitted) && still());
        QVERIFY(r.linkUser(false) && r.connected());
        QCOMPARE(r.statusOf(1), shown);
        QVERIFY(still() && r.tip(2, retry));
        QCOMPARE(r.statusOf(0)["gap"].toString(), "unrecoverable");
        QCOMPARE(r.statusOf(0)["recent_gaps"].toArray().at(0).toObject()["reason"].toString(),
                 "restart");
    }
    void C03() {
        Consoles r(false);
        QVERIFY(r.statusOf(1)["linked"].isNull() && r.listen());
        QVERIFY(r.statusOf(1)["linked"] == false);
        QVERIFY(r.client("streamelements-jwt", r.jwt + "\n") == "stored\n" && r.startTimer());
        QTRY_VERIFY(r.statusOf(1)["health"] == "connected");
        QVERIFY(r.statusOf(1)["linked"] == true);
        r.hold = true;
        QVERIFY(r.client("streamelements-jwt", std::string(24, 'y') + "\n") == "stored\n");
        QVERIFY(r.statusOf(1)["health"] != "connected");
        QTRY_VERIFY(r.statusOf(1)["linked"] == true);
        QVERIFY(r.statusOf(1)["health"] != "connected");
        r.resetConsole();
        QVERIFY(r.listen("wrong") && r.statusOf(1)["linked"].isNull());
    }
    void C04() {
        Consoles r(false);
        QVERIFY(!r.listen("missing"));
        for (int i : {0, 1}) {
            QVERIFY(r.statusOf(i)["linked"].isNull());
            QCOMPARE(r.statusOf(i)["health"].toString(), "unknown");
        }
        r.resetConsole();
        QVERIFY(r.listen());
        QVERIFY(r.statusOf(0)["linked"].isNull() && r.statusOf(1)["linked"] == false);
        QCOMPARE(r.statusOf(1)["health"].toString(), "setup_required");
    }
    void C05() {
        Consoles r;
        QCOMPARE(r.statusOf(0)["health"].toString(), "unknown");
        QVERIFY(r.connectBoth());
        r.tw.lose();
        r.se.lose();
        QTRY_VERIFY(r.statusOf(0)["health"] == "disconnected" &&
                    r.statusOf(1)["health"] == "disconnected");
        r.tick = 2000;
        r.tw.resume();
        r.se.resume();
        QVERIFY(r.connected());
        for (int i : {0, 1}) {
            auto o = r.statusOf(i);
            QCOMPARE(o["gap"].toString(), "unrecoverable");
            QCOMPARE(o["gap_count"].toString(), "1");
            auto gaps = o["recent_gaps"].toArray();
            QCOMPARE(gaps.size(), 1);
            QCOMPARE(gaps.at(0).toObject()["open"], QJsonValue(false));
        }
    }
    void C06() { lifecycle(true); }
    void C07() {
        Consoles r;
        QVERIFY(r.listen() && r.linkUser());
        r.drain();
        for (int i : {0, 1}) {
            QCOMPARE(r.statusOf(i)["health"].toString(), "unknown");
            QVERIFY(r.statusOf(i)["linked"].isNull());
        }
    }
    void C08() { refused(); }
    void C09() { mismatched(); }
    void C10_data() {
        QTest::addColumn<QByteArray>("rest");
        QTest::addColumn<bool>("kept");
        QTest::newRow("internal") << QByteArray(R"("error":"err_internal_error")") << false;
        QTest::newRow("channel_mismatch")
            << QByteArray(R"("data":{"topic":"channel.tips","room":"other-room"})") << true;
        QTest::newRow("unauthorized") << QByteArray(R"("error":"err_unauthorized")") << true;
    }
    void C10() {
        QFETCH(QByteArray, rest);
        QFETCH(bool, kept);
        rebuilt(rest.toStdString(), QTest::currentDataTag(), kept);
    }
    void H06() {
        Consoles r;
        QVERIFY(r.listen() && r.linkUser() &&
                r.client("streamelements-jwt", r.jwt + "\n") == "stored\n");
        auto check = [&] {
            for (auto path : {"/api/v1/providers/status", "/api/v1/setup/status"}) {
                auto reply = r.wire(request("GET", path, r.auth()));
                QVERIFY(reply.bytes == ok_reply(payload(reply)));
                for (auto marker : {r.jwt, r.user, r.scope, r.loginMarker, std::string("privatecb"),
                                    std::string("room-1"), r.token}) {
                    QVERIFY(reply.bytes.find(marker) == std::string::npos);
                    for (auto &line : messages())
                        QVERIFY(line.find(marker) == std::string::npos);
                }
            }
        };
        check();
        if (QTest::currentTestFailed())
            return;
        r.tick = 3600000;
        QTRY_VERIFY(r.statusOf(0)["linked"] == false);
        check();
    }
};
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    auto args = app.arguments().mid(1);
    if (args.contains("--runtime-directory"))
        return std::get<std::optional<int>>(pg::provider_client(args, STDIN_FILENO, std::cout))
            .value_or(2);
    if (args.value(0).startsWith("H") && args.value(0) != "H06")
        return runHost978(argc, argv);
    ProviderTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "provider_status_tests.moc"
