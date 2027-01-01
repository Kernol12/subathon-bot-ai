// SPDX-License-Identifier: GPL-3.0-or-later
#include "../support/credential_key_fixture.hpp"
#include "assembly_fixture.hpp"
#include "program/writer_profile.hpp"

using namespace assembly;
namespace p = pg::provider;
using namespace subathon::server;

QByteArray read978(QString path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "fixture");
    return input.readAll();
}

QJsonObject example978(QString name) {
    return QJsonDocument::fromJson(read978(SETUP_EXAMPLES "/provider-status-" + name + ".json"))
        .object();
}

inline bool tips978 = false; // #1936: that of the console rows
// The console rows use this same edge and writer, with local provider ports.
void open978(AssemblyRig &r, p::Reader reader, bool twitch) {
    auto config = read978(API_009A_SAMPLE);
    if (twitch)
        config.replace(
            "\"providers\": {",
            R"("providers": {"twitch":{"installation_callback_url":"https://example.test/privatecb"},)");
    config.replace("\"settlement_policy\"", R"("channel_id":"room-1","settlement_policy")");
    if (tips978) {
        const auto from = config.indexOf("\"triggers\""), to = config.indexOf("\"actions\"");
        config.replace(from, to - from, R"("triggers":[{"kind":"payment_received","condition":[
{"money":{"field":"source_amount","op":"at_least","amount":"4.20","currency":"EUR"}}]}],)");
    }
    r.writeOnce(r.file, config);
    auto d = r.deployment(true);
    d.providers = std::move(reader);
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
            "owner with configured providers");
}

namespace {
constexpr auto path978 = "/api/v1/providers/status"sv;
struct ProviderRig : AssemblyRig {
    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "owner");
    }
    void expect(const QJsonObject &body) {
        auto reply = wire(request("GET", path978, auth()));
        QVERIFY(reply.bytes == ok_reply(payload(reply)));
        QCOMPARE(QJsonDocument::fromJson(bytes_of(payload(reply))), QJsonDocument(body));
    }
};
} // namespace

class ProviderHost final : public QObject {
    Q_OBJECT
  private slots:
    void H01() {
        ProviderRig r;
        r.open();
        auto read = [&](std::string_view fields) {
            return r.exchange(request("GET", path978, fields));
        };
        QVERIFY(read({}) == unauthorized);
        std::string other(64, 'b');
        account_sessions_fixture::run(*r.writer, [&](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            SqliteAccountSessionUnit accounts(s, {});
            auto epoch = std::get<StoredInstallationFacts>(accounts.read_installation("I"))
                             .current.session_epoch_ref;
            auto time = QDateTime::currentMSecsSinceEpoch();
            auto digest = std::get<AccountSessionDigest>(prepare_account_session(other));
            AcceptedSessionAuthentication accepted{
                "I",      "B",        "attempt",
                epoch,    "epoch",    "revision",
                "source", "accepted", AcceptedSignInMethod::verified_twitch,
                time};
            SessionRecordFacts record{"I",     "B",      "session",    epoch,
                                      "epoch", "record", digest,       SessionRecordState::active,
                                      time,    time,     time + 600000};
            require(accounts.insert_account({{"I", "B", "epoch", true}, "revision"}) ==
                            LifecycleWriteResult::staged &&
                        accounts.insert_session(record, SessionRetention::normal, accepted) ==
                            LifecycleWriteResult::staged,
                    "second enrolled account");
            s.commit();
            return 1;
        });
        QVERIFY(read(bearer(other)) == forbidden);
        QVERIFY(r.logout(bearer(other)) == ok_reply("{}"));
        r.expect(example978("unknown"));
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        QVERIFY(read(r.auth()) == unauthorized);
    }
    void H02() {
        ProviderRig r;
        r.open();
        r.expect(example978("unknown"));
    }
    void H03() {
        ProviderRig r;
        int reads = 0;
        open978(
            r,
            [&] {
                ++reads;
                p::Snapshot s;
                using F = ConnectorFeature;
                using S = ConnectorSupport;
                s.grant = {ConnectorConsent::granted,
                           ConnectorInstallation::validated,
                           false,
                           false,
                           {{F::application_registration, S::supported},
                            {F::browser_link, S::supported},
                            {F::public_client_setup, S::unsupported}}};
                s.twitch.features = {{F::gap_replay, S::unsupported}};
                s.twitch.connection = ConnectorConnection::connected;
                s.twitch.gap = ConnectorGap::unrecoverable;
                s.twitch.records.push_back({twitch_eventsub_session::GapReason::restart, {}, 1000});
                s.token = false;
                return s;
            },
            true);
        r.expect(example978("known"));
        QCOMPARE(reads, 1);
        auto setup = r.wire(request("GET", "/api/v1/setup/status", r.auth()));
        QVERIFY(setup.bytes == ok_reply(payload(setup)));
        auto body = QJsonDocument::fromJson(bytes_of(payload(setup))).object();
        auto providers = body["providers"].toArray();
        QCOMPARE(providers.at(0).toObject()["linked"], QJsonValue(true));
        QCOMPARE(providers.at(1).toObject()["linked"], QJsonValue(false));
        QCOMPARE(body["steps"].toArray().at(5).toObject()["state"].toString(), "not_available");
        QCOMPARE(reads, 2);
    }
    void H04() {
        {
            ProviderRig r;
            r.configure();
            QVERIFY(r.boot() && r.libraryOwner() && r.signIn() && r.startTimer());
            auto expected = example978("unknown");
            auto rows = expected["providers"].toArray();
            for (int i = 0; i < 2; ++i) {
                auto item = rows.at(i).toObject();
                item["configured"] = true;
                rows[i] = item;
            }
            expected["providers"] = rows;
            r.expect(expected);
            if (QTest::currentTestFailed())
                return;
            QVERIFY(r.manual(true, "02"));
            r.closeReader();
            QVERIFY(r.shutdown());
            QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
            auto key = keys.filePath("key");
            credential_test_support::KeyFixture::write(QFile::encodeName(key));
            QVERIFY(r.boot(true, key, [&] {
                return r.diagnostics.contains("listening 127.0.0.1:") &&
                       QFileInfo::exists(QDir(r.run).filePath("twitch.sock"));
            }));
            auto fresh = [&] {
                auto reply = r.wire(request("GET", path978, r.auth()));
                auto data = QJsonDocument::fromJson(bytes_of(payload(reply))).object();
                auto items = data["providers"].toArray();
                return reply.bytes == ok_reply(payload(reply)) && items.size() == 2 &&
                       items.at(0).toObject()["linked"] == false &&
                       items.at(1).toObject()["linked"] == false;
            };
            QTRY_VERIFY(fresh());
            QVERIFY(r.shutdown());
        }
        ProviderRig pending;
        pending_store(pending.db);
        pending.open();
        QVERIFY(pending.exchange(request("GET", path978, pending.auth())) == unavailable);
    }
    void H05() {
        ProviderRig r;
        r.open();
        QVERIFY(r.startTimer());
        auto timer = ProviderRig::get(r.auth());
        QVERIFY(r.exchange(timer) == ok_reply(l02));
        auto bytes = read978(r.db), wal = read978(r.db + "-wal");
        for (int i = 0; i < 3; ++i)
            r.expect(example978("unknown"));
        QVERIFY(read978(r.db) == bytes && read978(r.db + "-wal") == wal);
        QVERIFY(r.exchange(timer) == ok_reply(l02));
    }
    void H07() {
        auto offer = post("/api/v1/negotiate",
                          R"({"supported_versions":["api.v1"],"required_capabilities":[]})", false);
        {
            ProviderRig r;
            r.configure();
            QVERIFY(r.boot(false));
            QVERIFY(r.wire(offer).bytes ==
                    ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(r.shutdown());
        }
        ProviderRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        QVERIFY(
            r.exchange(offer) ==
            ok_reply(
                R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1","api.timer-lifecycle.v1","api.owner-setup.v1","api.login.v1","api.setup-status.v1","api.setup-trial.v1","api.provider-status.v1","api.overlay-links.v1","api.twitch-setup.v1","api.streamelements-setup.v1","api.contribution-review.v1","api.setup-time.v1","api.setup-rules.v1","api.milestone-details.v1","api.setup-milestones.v1","api.backup-status.v1","api.backup-settings.v1","api.backup-now.v1","api.timer-adjustment.v1","api.credited-support.v1","api.timer-debt.v1"]})"));
    }
};

int runHost978(int argc, char **argv) {
    ProviderHost tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "provider_host_tests.moc"
