// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembly_fixture.hpp"
#include "program/intake.hpp"
#include "program/timer_ports.hpp"
#include <QTcpSocket>

using namespace assembly;
namespace {
using namespace subathon::server;
namespace ws = websocket_client;
namespace ci = connector_intake;

const std::string gift =
    R"({"metadata":{"message_id":"bundle","message_type":"notification","subscription_type":"channel.subscription.gift","subscription_version":"1"},)"
    R"("payload":{"subscription":{"type":"channel.subscription.gift","version":"1","condition":{"broadcaster_user_id":"1001"}},)"
    R"("event":{"broadcaster_user_id":"1001","user_id":"2001","user_name":"Viewer","tier":"1000","total":3,"is_anonymous":false}}})";

// Clock samples and external provider I/O are scripted. Identity, authorization,
// activation, event delivery, rule execution and the SQL writer are the real owners.
struct Providers : AssemblyRig, twitch::HttpPort {
    QThread thread;
    QObject worker;
    std::unique_ptr<pg::Intake> intake;
    struct Lane {
        std::function<void(ws::Event)> deliver;
        std::function<void()> tick;
        std::uint64_t id{};
        std::string nonce;
    } twitchLane, astroLane;
    std::atomic<int> opens{}, live{}, creates{}, effects{}, arms{};
    std::atomic<bool> committedAtOpen{true};
    QStringList events;
    bool providerDrain = false;

    // A new reader on the calling thread sees only committed W1 and activation.
    bool activated(bool twitchSide) const {
        const auto name = twitchSide ? "twitch-cut" : "astro-cut";
        bool ok = false;
        {
            auto c = QSqlDatabase::addDatabase("QSQLITE", name);
            c.setDatabaseName(db);
            c.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=5000");
            if (c.open()) {
                QSqlQuery q(c);
                ok = q.exec("SELECT count(*) FROM subathon_intake_sources WHERE cut IS NOT NULL "
                            "AND frontier IS NULL AND EXISTS (SELECT 1 FROM "
                            "subathon_clock_checkpoint WHERE main_ms=80000)") &&
                     q.next() && q.value(0).toInt() == 2;
            }
        }
        QSqlDatabase::removeDatabase(name);
        return ok;
    }
    struct Socket : ws::Port {
        Providers &p;
        Lane &lane;
        Socket(Providers &owner, Lane &l) : p(owner), lane(l) { ++p.live; }
        ~Socket() override { --p.live; }
        void execute(const ws::Command &command) override {
            ++p.effects;
            if (auto open = std::get_if<ws::Open>(&command)) {
                if (!p.activated(&lane == &p.twitchLane))
                    p.committedAtOpen = false;
                lane.id = open->id;
                ++p.opens;
            } else if (auto send = std::get_if<ws::Send>(&command)) {
                auto body = QJsonDocument::fromJson(QByteArray::fromStdString(send->text)).object();
                if (body["type"] == "subscribe")
                    lane.nonce = body["nonce"].toString().toStdString();
            }
        }
    };
    std::variant<twitch::HttpResponse, twitch::TransportFailure>
    exchange(const twitch::HttpRequest &req) override {
        auto body = QJsonDocument::fromJson(QByteArray::fromStdString(req.form_body)).object();
        if (QThread::currentThread() != &thread ||
            body["condition"].toObject()["broadcaster_user_id"] != "1001")
            return twitch::TransportFailure::not_sent;
        ++creates;
        return twitch::HttpResponse{
            202,
            {},
            R"({"data":[{"type":")" + body["type"].toString().toStdString() +
                R"(","version":"1","status":"enabled","transport":{"session_id":"room"}}]})"};
    }
    Lane &lane() { return QThread::currentThread() == &thread ? twitchLane : astroLane; }
    void authorize(std::function<void(pg::BroadcasterGrant)> task) {
        QMetaObject::invokeMethod(
            &worker,
            [task] {
                task({[](auto) {},
                      [](const twitch::ScopeSet &scopes) -> twitch::Outcome<pg::TwitchLease> {
                          const std::vector<unsigned char> bytes(12, 't');
                          return pg::TwitchLease{
                              {twitch::SecretBytes::copy_of(bytes), 1, "1001", scopes}, "client"};
                      },
                      [](auto generation) { return generation == 1; }, [](auto) {}, [](auto) {},
                      [] { return ConnectorReport{}; }});
            },
            Qt::QueuedConnection);
    }
    void connectIntake() {
        worker.moveToThread(&thread);
        thread.start();
        pg::ProviderIO io{[this](auto sink) {
                              lane().deliver = std::move(sink);
                              return std::make_unique<Socket>(*this, lane());
                          },
                          *this, [] { return twitch_eventsub_session::Now{0, 1000}; },
                          [this](auto at, auto fn) {
                              if (at)
                                  ++arms;
                              lane().tick = at ? std::function<void()>(std::move(fn))
                                               : std::function<void()>{};
                          }};
        pg::IntakePolicy policy{"I",
                                [] { return std::optional<std::string>("1001"); },
                                nullptr,
                                rule_chain_state::ChainStoreLimits{},
                                [](auto use) { use(std::vector<unsigned char>(12, 's')); },
                                [this](auto fn) { authorize(std::move(fn)); }};
        intake = std::make_unique<pg::Intake>(*program, std::move(io), std::move(policy));
        intake->enroll();
    }
    void onTwitch(std::function<void()> task) {
        QMetaObject::invokeMethod(&worker, std::move(task), Qt::BlockingQueuedConnection);
    }
    bool open() {
        configure();
        auto d = deployment(true);
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        limits.statements_per_batch = 4096;
        limits.result_rows = 8192;
        limits.bound_value_bytes = limits.result_value_bytes = 33554432;
        program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(*this),
                                                entropy, static_cast<sd::LiveScheduler &>(*this));
        serving = std::make_unique<pg::Serving>(std::move(d));
        program->start(
            launchArgs(), limits,
            [this](const pg::Program::Bound &bound, auto proceed) {
                auto active = bound;
                // As in the shipped entry, the Host's drain first retires provider owners.
                active.drain = [this, drain = bound.drain](auto done) {
                    intake->stop([this, drain, done] {
                        providerDrain =
                            live == 0 && intake->status().state == pg::IntakeState::stopped;
                        events << "providers";
                        drain([this, done] {
                            events << "writer";
                            done();
                        });
                    });
                };
                serving->start(active, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    if (s == Serve::serving)
                        connectIntake();
                    proceed(s == Serve::serving);
                });
            },
            [this](auto status) { startup = std::move(status); });
        return QTest::qWaitFor([this] { return startup.has_value(); }, 60000) && ready() &&
               serving->host()->inspect().storage_active && libraryOwner() && signIn();
    }
    pg::IntakeResult drive() {
        auto reply = std::make_shared<std::optional<pg::IntakeResult>>();
        intake->drive([reply](auto value) { *reply = std::move(value); });
        require(QTest::qWaitFor([reply] { return reply->has_value(); }, 20000),
                "provider settlement");
        return std::move(**reply);
    }
    bool begin() {
        if (program->providers().is_open() || drive().state != pg::IntakeState::waiting || opens ||
            count("subathon_intake_sources") || count("subathon_clock_checkpoint") || !startTimer())
            return false;
        auto result = drive();
        auto owner = value("SELECT account_ref FROM subathon_accounts").toByteArray();
        if (owner.isEmpty() || result.state != pg::IntakeState::committed || !result.lanes ||
            !result.lanes->twitch || !result.lanes->astro ||
            result.lanes->activation.sources.size() != 2 ||
            result.lanes->configuration.execution_principal != owner ||
            !QTest::qWaitFor([this] { return opens == 2; }, 10000) || !committedAtOpen)
            return false;
        onTwitch([this] {
            auto &t = twitchLane;
            t.deliver(ws::Opened{t.id});
            t.deliver(ws::Text{
                t.id,
                R"({"metadata":{"message_type":"session_welcome"},"payload":{"session":{"id":"room","keepalive_timeout_seconds":10}}})"});
        });
        auto &a = astroLane;
        a.deliver(ws::Opened{a.id});
        a.deliver(ws::Text{a.id, R"({"type":"welcome"})"});
        if (a.nonce.empty())
            return false;
        a.deliver(ws::Text{a.id, R"({"type":"response","nonce":")" + a.nonce +
                                     R"(","data":{"topic":"channel.tips","room":"room-1"}})"});
        auto astro = intake->status().astro;
        return creates == 4 && astro &&
               astro->connector.connection == ConnectorConnection::connected &&
               mainTime(false) == 80000;
    }
    bool deliver(ci::IntakeStatus expected) {
        onTwitch([this] { twitchLane.deliver(ws::Text{twitchLane.id, gift}); });
        auto result = drive();
        return result.state == pg::IntakeState::committed && result.intake &&
               result.intake->result && result.intake->result->status == expected;
    }
    bool credited() {
        for (auto table :
             {"subathon_receipts", "subathon_contributions", "subathon_rule_chain_units",
              "subathon_app_operations", "subathon_app_effects"})
            if (count(table) != 1)
                return false;
        return audit("owner_permissions_provisioned") == 1 && !count("subathon_app_jobs") &&
               count(
                   "subathon_clock_checkpoint WHERE main_ms=85000 AND pending_revision IS NULL") ==
                   1 &&
               count(
                   R"(subathon_receipts r JOIN subathon_contributions c ON c.original_receipt_id=r.receipt_id
                JOIN subathon_rule_intake i ON i.receipt_id=r.receipt_id AND i.contribution_id=c.contribution_id
                JOIN subathon_app_operations o ON o.receipt_id=i.receipt_id AND o.contribution_id=i.contribution_id
                JOIN subathon_rule_chain_units u ON u.operation_scope=o.operation_scope
                  AND u.operation_ref=o.operation_ref AND u.receipt_id=r.receipt_id
                JOIN subathon_app_effects e ON e.operation_scope=o.operation_scope AND e.operation_ref=o.operation_ref
                  AND e.plan_ref=o.plan_ref AND e.plan_revision=o.plan_revision
                JOIN subathon_app_components k ON k.operation_scope=e.operation_scope AND k.operation_ref=e.operation_ref
                  AND k.request_ordinal=e.request_ordinal
                JOIN subathon_plan_requests q ON q.plan_ref=e.plan_ref AND q.revision=e.plan_revision AND q.ordinal=e.request_ordinal
                WHERE i.phase=4 AND q.target_ref=CAST('main' AS BLOB) AND q.requested_units=5000
                  AND e.requested_units=5000 AND k.units=5000)") == 1;
    }
    void release() {
        if (program && !stop())
            std::_Exit(90);
        intake.reset();
        if (thread.isRunning()) {
            auto qt = QThread::currentThread();
            onTwitch([this, qt] { worker.moveToThread(qt); });
            thread.quit();
            if (!thread.wait(10000))
                std::_Exit(90);
        }
        serving.reset();
        program.reset();
        closeReader();
    }
    ~Providers() { release(); }
};
} // namespace

// F11 (#1649). Outside the class, because moc reads these raw strings wrongly there.
static bool linked(Providers &r, std::string_view action, std::string_view seen) {
    const auto body = R"({"overlay":"timer","operation_id":"01","expected_revision":")" +
                      std::string(seen) + R"("})";
    const auto path = "/api/v1/overlay-links/" + std::string(action);
    return status_line(r.wire(Providers::post_json(path, body, r.auth()))) == "HTTP/1.1 200 OK";
}

// F12 (#1678): the owner saves another start value and a maximum. Outside for the same reason.
static bool saved(Providers &r) {
    const auto body =
        R"({"initial_main_ms":"80000","maximum_main_ms":"82000","hard_end_utc_ms":null,)"
        R"("end_mode":"grace","grace_duration_ms":"120000","grace_reuse":"fresh",)"
        R"("operation_id":"01","expected_revision":"0"})";
    return r.wire(Providers::post_json("/api/v1/setup/time/save", body, r.auth())).bytes ==
           ok_reply(R"({"revision":"1"})");
}

// F13 (#1761): the owner gives the rule 1500 ms. Outside for the same reason. Returns the reply and
// the one that the contract gives: the file with the compact rules in place of its own.
// F14 (#1792): the same rule gives 1.5 points on the track in place of the time.
static std::pair<QByteArray, QByteArray> ruleSaved(Providers &r, bool points = false) {
    const auto version = [](const QByteArray &file) {
        const auto digest = QCryptographicHash::hash(file, QCryptographicHash::Sha256);
        return ("server-file/2/" + digest.toHex()).toHex();
    };
    const auto begin = r.config.indexOf("\"rules\": ") + 9,
               end = r.config.indexOf("\n    }", begin) + 6;
    QByteArray rules =
        R"({"definitions":[)"
        R"({"rule_ref":"sub","name":"Three gifts","description":"","enabled":true,"priority":0,)"
        R"("exclusive_group_ref":null,"excluded_rule_refs":[],"common_condition":[],"triggers":[)"
        R"({"kind":"gift_bundle","condition":[{"count":{"field":"gift_count","op":"equal","value":3}}]}],)"
        R"("actions":[{"action_ref":"add","delta":{"unit":"milliseconds","target_ref":"main",)"
        R"("fixed":"1500"},"version_ref":"setup/1/0"}],"version_ref":"setup/1/0"}],)"
        R"("maximum_chain_depth":32,"maximum_generated_events":256})";
    QByteArray rule =
        R"({"rule_ref":"737562","name":"Three gifts","description":"","enabled":true,"priority":"0",)"
        R"("exclusive_group_ref":null,"excluded_rule_refs":[],"common_condition":[],"triggers":[)"
        R"({"kind":"gift_bundle","condition":[{"count":{"field":"gift_count","op":"equal","value":"3"}}]}],)"
        R"("actions":[{"action_ref":"616464","delta":{"unit":"milliseconds","target_ref":"6d61696e",)"
        R"("fixed":"1500"}}]})";
    if (points)
        for (auto *text : {&rules, &rule})
            text->replace("milliseconds", "micro_points")
                .replace("\x22main\x22", "\x22track\x22")
                .replace("6d61696e", "747261636b")
                .replace("1500", "1500000");
    const auto next = r.config.first(begin) + rules + r.config.sliced(end);
    const auto body = R"({"configuration_ref":")" + version(r.config) +
                      R"(","kind":"replace","index":"0","definition":")" +
                      rule.replace("\x22", "\x5c\x22") + // moc loses its place on \"
                      R"(","operation_id":"01","expected_revision":"0"})";
    const auto reply = R"({"accepted":true,"revision":"1","configuration_ref":")" + version(next) +
                       R"(","version_ref":"73657475702f312f30"})";
    const auto request =
        Providers::post_json("/api/v1/setup/rules/save", body.toStdString(), r.auth());
    return {bytes_of(r.wire(request).bytes), bytes_of(ok_reply(reply.toStdString()))};
}

// F15 (#1834): the owner names the milestone m1 and gives it 1.5 points. Outside for the same
// reason. `last` is the reply of the save before, whose settings are in force.
static bool milestoneSaved(Providers &r, const QByteArray &last) {
    const auto body = [](const QByteArray &reply) {
        return QJsonDocument::fromJson(reply.sliced(reply.indexOf('{'))).object();
    };
    const QJsonObject change{
        {"operation_id", "02"},     {"configuration_ref", body(last)["configuration_ref"]},
        {"expected_revision", "0"}, {"kind", "set"},
        {"milestone_ref", "6d31"},  {"target_micro_points", "1500000"},
        {"name", "First"}};
    const auto text = QJsonDocument(change).toJson(QJsonDocument::Compact).toStdString();
    const auto e = r.wire(Providers::post_json("/api/v1/setup/milestones/save", text, r.auth()));
    if (status_line(e) != "HTTP/1.1 200 OK")
        return false;
    const auto reply = body(bytes_of(e.bytes));
    return reply["accepted"] == true && reply["revision"] == "1";
}

class CreditTests final : public QObject {
    Q_OBJECT
  private slots:
    void F02_simulated_providers() {
        Providers r;
        QVERIFY(r.open());
        QVERIFY(r.begin());
        QVERIFY(r.manual(true, "02") && r.mainTime(true) == 80000);
        QVERIFY(r.manual(false, "03") && r.mainTime(false) == 80000);
        QVERIFY(r.deliver(ci::IntakeStatus::committed));
        QVERIFY(r.credited() && r.mainTime(false) == 85000);
        const auto head = r.image("subathon_app_head");
        const auto effect = r.image("subathon_app_effects");
        QVERIFY(r.deliver(ci::IntakeStatus::exact_replay));
        QVERIFY(r.credited() && r.image("subathon_app_head") == head &&
                r.image("subathon_app_effects") == effect);
        QVERIFY(r.manual(true, "04") && r.mainTime(true) == 85000);
        auto sources = r.image("subathon_intake_sources ORDER BY provider");
        auto installation = r.image("subathon_account_installation");
        QVERIFY(r.stop() && r.providerDrain);
        r.release();
        QVERIFY(r.boot());
        QVERIFY(r.diagnostics.split('\n').contains("providers.unavailable"));
        QCOMPARE(r.mainTime(true), 85000);
        QVERIFY(r.credited() && r.image("subathon_app_effects") == effect &&
                r.image("subathon_intake_sources ORDER BY provider") == sources &&
                r.image("subathon_account_installation") == installation);
        QVERIFY2(r.logout(r.auth()) == ok_reply("{}"),
                 "LG: expected 200 logout on the restarted credited store (simulated providers)");
        QVERIFY(r.count("subathon_account_sessions WHERE state=1") == 1);
        QVERIFY(r.logout(r.auth()) == unauthorized);
        QVERIFY(r.shutdown());
        QVERIFY(r.credited() && r.image("subathon_app_effects") == effect);
    }

    // #1649: account rows of the overlay links leave the intake's evidence valid.
    void F11_overlay_links() {
        Providers r;
        QVERIFY(r.open());
        QVERIFY(linked(r, "issue", "0") && linked(r, "issue", "1") && linked(r, "revoke", "2"));
        QCOMPARE(r.count("subathon_identity_security_audit WHERE category LIKE 'overlay_link_%'"),
                 qint64(3));
        QVERIFY(r.begin() && r.deliver(ci::IntakeStatus::committed));
        QVERIFY(r.credited() && r.mainTime(false) == 85000);
    }

    // #1678: the maximum of a saved timer limits the credit, without a restart.
    void F12_saved_maximum() {
        Providers r;
        QVERIFY(r.open());
        QVERIFY2(saved(r), "The save answers 200 with revision 1");
        QVERIFY(r.begin());
        QVERIFY(r.deliver(ci::IntakeStatus::committed));
        QCOMPARE(r.mainTime(false), 82000);
        QCOMPARE(r.count("subathon_app_effects WHERE requested_units=5000"), qint64(1));
        QCOMPARE(r.count("subathon_app_components WHERE units=2000"), qint64(1));
    }

    // #1761: an event gets the credit of the saved rule, without a restart and only once.
    void F13_saved_rule() {
        Providers r;
        QVERIFY(r.open());
        const auto [reply, expected] = ruleSaved(r);
        QCOMPARE(reply, expected);
        QVERIFY(r.begin());
        QVERIFY(r.deliver(ci::IntakeStatus::committed));
        QCOMPARE(r.mainTime(false), 81500);
        const auto head = r.image("subathon_app_head"), effect = r.image("subathon_app_effects");
        QCOMPARE(effect.size(), 1);
        QCOMPARE(r.count("subathon_app_effects WHERE requested_units=1500"), qint64(1));
        QCOMPARE(r.count("subathon_app_components"), qint64(3));
        QCOMPARE(r.count("subathon_app_components WHERE component_kind=0 AND units=1500"),
                 qint64(1));
        QCOMPARE(r.count("subathon_app_components WHERE component_kind IN (1,5) AND units=0"),
                 qint64(2));
        QVERIFY(r.deliver(ci::IntakeStatus::exact_replay));
        QVERIFY(r.image("subathon_app_head") == head && r.image("subathon_app_effects") == effect);
        QCOMPARE(r.audit("owner_permissions_provisioned"), qint64(1));
    }

    // #1792: the owner signed in with a file that gives only time. A rule for points that is
    // saved later gets its credit, without a restart and only once.
    void F14_saved_points() {
        Providers r;
        QVERIFY(r.open());
        const auto [reply, expected] = ruleSaved(r, true);
        QCOMPARE(reply, expected);
        QVERIFY(r.begin());
        QVERIFY(r.deliver(ci::IntakeStatus::committed));
        QCOMPARE(r.mainTime(false), 80000);
        const auto head = r.image("subathon_app_head"), effect = r.image("subathon_app_effects");
        QCOMPARE(effect.size(), 1);
        QCOMPARE(r.count("subathon_app_components"), qint64(1));
        // Unit 1 is micro-points. Component and balance kind 2 are the score.
        QCOMPARE(r.count("subathon_app_effects e JOIN subathon_app_components k "
                         "USING(operation_scope,operation_ref,request_ordinal) "
                         "WHERE e.unit=1 AND e.requested_units=1500000 AND k.component_kind=2 "
                         "AND k.units=1500000 AND k.target_ref=CAST('track' AS BLOB)"),
                 qint64(1));
        const auto balance = [&] {
            return r.image("subathon_app_head h JOIN subathon_app_balances b USING(token) "
                           "WHERE b.balance_kind=2 AND b.units=1500000 "
                           "AND b.target_ref=CAST('track' AS BLOB)");
        };
        const auto score = balance();
        QCOMPARE(score.size(), 1);
        QVERIFY(r.deliver(ci::IntakeStatus::exact_replay));
        QVERIFY(r.image("subathon_app_head") == head && r.image("subathon_app_effects") == effect &&
                balance() == score);
        QCOMPARE(r.mainTime(false), 80000);
        QCOMPARE(r.audit("owner_permissions_provisioned"), qint64(1));
    }

    // #1834: that credit reaches the saved milestone, under its name and only once.
    void F15_saved_milestone() {
        Providers r;
        QVERIFY(r.open());
        const auto [reply, expected] = ruleSaved(r, true);
        QCOMPARE(reply, expected);
        QVERIFY2(milestoneSaved(r, reply), "The save answers 200 with revision 1");
        QVERIFY(r.begin());
        QVERIFY(r.deliver(ci::IntakeStatus::committed));
        const auto details = [&] {
            const auto text = request("GET", "/api/v1/milestones/details", r.auth());
            return QJsonDocument::fromJson(bytes_of(payload(r.wire(text)))).object();
        };
        const auto first = details();
        QCOMPARE(first["completed_count"], QJsonValue("1"));
        QCOMPARE(first["score_micro_points"], QJsonValue("1500000"));
        const QJsonArray wanted{QJsonObject{{"milestone_ref", "6d31"},
                                            {"target_micro_points", "1500000"},
                                            {"name", "First"},
                                            {"reached_utc_ms", QString::number(r.now.utc_ms)}},
                                QJsonObject{{"milestone_ref", "6d32"},
                                            {"target_micro_points", "250500000"},
                                            {"name", QJsonValue::Null},
                                            {"reached_utc_ms", QJsonValue::Null}}};
        QCOMPARE(first["milestones"].toArray(), wanted);
        const auto head = r.image("subathon_app_head");
        QVERIFY(r.deliver(ci::IntakeStatus::exact_replay));
        QVERIFY(r.image("subathon_app_head") == head && details() == first);
    }

    void F10_drain() {
        std::optional<SqliteWorkResult> result;
        Providers r;
        QVERIFY(r.open() && r.begin());
        const auto clock = r.wake, astro = r.astroLane.tick, tw = r.twitchLane.tick;
        QVERIFY(clock && astro && tw && r.live == 2);
        auto checkpoint = r.image("subathon_clock_checkpoint");
        auto host = r.serving->host();
        QVERIFY(QTest::qWaitFor([&] { return host->inspect().associations == 0; }, 5000));
        QTcpSocket late;
        late.setProxy(QNetworkProxy::NoProxy);
        late.connectToHost(QHostAddress::LocalHost, r.port());
        QVERIFY(late.waitForConnected(5000));
        QTcpSocket pending;
        pending.setProxy(QNetworkProxy::NoProxy);
        QSignalSpy ended(&pending, &QTcpSocket::disconnected);
        pending.connectToHost(QHostAddress::LocalHost, r.port());
        QVERIFY(pending.waitForConnected(5000));
        const auto login = QByteArray::fromStdString(r.loginRequest());
        QVERIFY(pending.write(login) == login.size() && pending.waitForBytesWritten(5000));
        // Pump one batch at a time. Stop as soon as the login owns an association,
        // before returning control to the writer for the next turn.
        QDeadlineTimer deadline(5000);
        while (!host->inspect().associations && !deadline.hasExpired())
            QCoreApplication::processEvents();
        QVERIFY(host->inspect().associations == 1 && pending.bytesAvailable() == 0 &&
                ended.isEmpty());
        auto submit = [&] {
            return r.program->enqueue(
                [&](SqliteWorkContext c) -> QVariant {
                    r.events << "body";
                    auto s = c.begin();
                    auto rows = s.execute({"SELECT main_ms FROM subathon_clock_checkpoint", {}});
                    s.commit();
                    return rows.value(0).value(0);
                },
                [&](SqliteWorkResult work) {
                    r.events << "done";
                    result = std::move(work);
                });
        };
        QCOMPARE(submit(), StorageError::none);
        QVERIFY(!result && r.events.isEmpty() && !host->inspect().stop_fences);
        bool terminal = false, clean = false;
        r.stopped = true;
        r.serving->stop([&] {
            auto s = host->inspect();
            clean = s.state == host::State::stopped && s.stop_fences == 1 && s.network_barrier &&
                    s.writer_barrier && s.owner_cleanup && !s.associations && !s.accepted_units &&
                    QThread::currentThread() == thread();
            r.events << "terminal";
            terminal = true;
        });
        // A fresh connection opened before stop can already be closed at the fence.
        // Otherwise try a timer mutation on it after the fence and check durable state below.
        QDeadlineTimer fence(5000);
        while (!host->inspect().stop_fences && !fence.hasExpired())
            QCoreApplication::processEvents();
        if (late.state() == QTcpSocket::ConnectedState)
            late.write(QByteArray::fromStdString(
                AssemblyRig::post_json(pause_path, pause_body, r.auth())));
        if (!QTest::qWaitFor([&] { return terminal; }, 30000))
            std::_Exit(90);
        QVERIFY(
            QTest::qWaitFor([&] { return late.state() == QTcpSocket::UnconnectedState; }, 5000));
        QVERIFY(!late.readAll().startsWith("HTTP/1.1 200"));
        QVERIFY(clean && r.providerDrain);
        QVERIFY(QTest::qWaitFor([&] { return !ended.isEmpty(); }, 5000));
        QVERIFY(ended.size() == 1 && !pending.readAll().contains("session_token"));
        QCOMPARE(submit(), StorageError::shutting_down);
        QVERIFY(result && result->transaction == TransactionOutcome::committed &&
                result->error == WorkError::none && result->value &&
                result->value->toLongLong() == 80000);
        const auto effects = r.effects.load(), arms = r.arms.load();
        QVERIFY(!r.wake && !r.live);
        clock();
        astro();
        r.onTwitch([&] {
            tw();
            r.twitchLane.deliver(ws::Text{r.twitchLane.id, gift});
        });
        QCoreApplication::processEvents();
        QVERIFY(!r.wake && effects == r.effects && arms == r.arms);
        QVERIFY(r.events.count("body") == 1 && r.events.count("done") == 1 &&
                r.events.indexOf("body") < r.events.indexOf("done") &&
                r.events.indexOf("done") < r.events.indexOf("writer") &&
                r.events.count("terminal") == 1 && r.events.endsWith("terminal") &&
                r.events.count("providers") == 1 && r.events.count("writer") == 1 &&
                r.events.indexOf("providers") < r.events.indexOf("writer"));
        r.release();
        QVERIFY(r.image("subathon_clock_checkpoint") == checkpoint &&
                !r.count("subathon_receipts"));
        QVERIFY(r.count("subathon_account_sessions") == 1);
    }
};
QTEST_GUILESS_MAIN(CreditTests)
#include "assembly_credit_tests.moc"
