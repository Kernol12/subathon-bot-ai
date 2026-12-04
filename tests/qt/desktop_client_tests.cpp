// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001A (#1154): desktop client models under Qt Test, against the in-process fake server.
// The handshake is simulated only; no live connection is made or claimed.
//
// Oracles: docs/contracts/http-api-v1.md §1, §3, §4, §6, §7 (A01-A09) and the reference-http-v1
// §1-§2 rules it imports; the committed examples in schemas/http/api-v1/examples/; the #410
// design-note classification table (only a valid negotiated 200 is Connected); specification
// §12; the committed catalog localization/messages.json. Never the implementation.
//
// clang-format off
// Examples table: one test row each; every classify row is one call with one input.
// Row                    Input                                  Expected
// request/*              required [] or [example.unregistered.  one POST to exactly /api/v1/negotiate,
//                        v1]                                    body == negotiate-minimum.json or
//                                                               negotiate-unknown-capability.json
// connected-empty        200 negotiated-empty.json (A01)        Connected, caps []
// connected-unknown-cap  200 negotiated-unknown-capability.json Connected, caps [] (unknown ignored)
//                        (A07)
// connected-registered   200 [api.timer-editorial.v1] (§6)      Connected, that capability
// connected-header-case  header name content-type               Connected (names case-insensitive)
// incompatible-version   409 failure-incompatible-version.json  Incompatible/NoMutualVersion,
//                        + upgrade header (A03, A05, A06)       code incompatible_version
// unsupported-capability 422 failure-unsupported-capability.    Incompatible/RequiredCapability-
//                        json + upgrade header (A04)            Missing, code unsupported_capability
// not-found              404 failure-not-found.json (A08)       Incompatible/RouteNotServed
// status-*               400 401 403 405 (A09) 406 413 415 431  Incompatible, a reason present
//                        500 502; 201 204 206 302 304
// 409-* / 422-*          no upgrade header; near-miss header    Incompatible/UnrecognizedResponse
//                        name or value; conflict; wrong code
// malformed-200/*        one defect: version token near-miss,   Incompatible/UnrecognizedResponse
//                        null, missing/extra/duplicate member,
//                        capability shape or identifier, 65
//                        entries, not JSON, trailing data, BOM,
//                        failure body, media type
// unavailable            503 failure-unavailable.json           Offline, code unavailable
// transport-failure      no response                            Offline
// 503-outcome-unknown,   503 with another or no body            Incompatible
// 503-empty-body
// model*                 ConnectionModel transitions            as connection_model.hpp states
// modelFailClosedPerState one invalid 200 from each state       Offline or Incompatible
// appearance-*           choice x system light/dark             default System; System follows the
//                                                               system; changes apply immediately
// language-*             detected/saved/explicit language       saved wins, else detected, else en;
//                                                               live Connected/Verbunden and
//                                                               Disconnected/Nicht verbunden
// clang-format on
#include "desktop_client_fake_server.hpp"

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/connection_model.hpp"
#include "subathon/desktop/language_model.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSignalSpy>
#include <QTest>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using Appearance = AppearanceModel::Appearance;

namespace {

constexpr int kAnyReason = -2;
constexpr int kNoReason = -1;
constexpr int kTransportFailure = 0; // status column value for "no response"
const QByteArray kUpgrade = "X-Subathon-Upgrade: compatible-client-or-server";
const QString kUnchecked = QStringLiteral("*");

int asInt(ConnectionState state) { return static_cast<int>(state); }
int asInt(IncompatibleReason reason) { return static_cast<int>(reason); }

// A 200 negotiate body with one defect; `members` is the inside of the JSON object.
QByteArray object200(const char *members) { return QByteArray("{") + members + "}"; }

QByteArray sixtyFiveCapabilities() {
    QByteArray list;
    for (int i = 0; i < 65; ++i)
        list += (i ? ",\"example.cap" : "\"example.cap") + QByteArray::number(i) + ".v1\"";
    return R"({"selected_version":"api.v1","capabilities":[)" + list + "]}";
}

QList<ConnectionState> recorded(const QSignalSpy &spy) {
    QList<ConnectionState> states;
    for (const QList<QVariant> &args : spy)
        states.append(args.at(0).value<ConnectionState>());
    return states;
}

const QByteArray kNearMissVersion = R"({"selected_version":"reference.v1","capabilities":[]})";

} // namespace

class DesktopClientTests : public QObject {
    Q_OBJECT

  private slots:
    void request_data() {
        QTest::addColumn<QStringList>("required");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("request/minimum") << QStringList{} << example("negotiate-minimum.json");
        QTest::newRow("request/required-capability")
            << QStringList{"example.unregistered.v1"}
            << example("negotiate-unknown-capability.json");
    }

    void request() {
        QFETCH(QStringList, required);
        QFETCH(QByteArray, expected);
        FakeServer server;
        server.replies = {negotiatedEmpty()};
        NegotiateClient(server, required).negotiate();
        QCOMPARE(server.calls.size(), 1);
        QCOMPARE(server.calls.at(0).path, QStringLiteral("/api/v1/negotiate"));
        QJsonParseError error{};
        const QJsonDocument sent = QJsonDocument::fromJson(server.calls.at(0).body, &error);
        QCOMPARE(error.error, QJsonParseError::NoError);
        QVERIFY(sent.isObject());
        QCOMPARE(sent.object(), QJsonDocument::fromJson(expected).object());
        // One occurrence per member: a duplicate key would be collapsed by the parser above.
        QCOMPARE(server.calls.at(0).body.count("\"supported_versions\""), 1);
        QCOMPARE(server.calls.at(0).body.count("\"required_capabilities\""), 1);
    }

    void classify_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QByteArray>("contentType");
        QTest::addColumn<QByteArrayList>("extra");
        QTest::addColumn<int>("state");
        QTest::addColumn<int>("reason");
        QTest::addColumn<QStringList>("caps");
        QTest::addColumn<QString>("code");
        const auto row = [](const char *tag, int status, const QByteArray &body,
                            ConnectionState state, int reason, const QString &code = kUnchecked,
                            const QByteArray &contentType = "application/json",
                            const QByteArrayList &extra = {}, const QStringList &caps = {}) {
            QTest::newRow(tag) << status << body << contentType << extra << asInt(state) << reason
                               << caps << code;
        };
        const auto C = ConnectionState::Connected;
        const auto I = ConnectionState::Incompatible;
        const auto O = ConnectionState::Offline;
        const int unrecognized = asInt(IncompatibleReason::UnrecognizedResponse);
        const QByteArray empty = example("negotiated-empty.json");

        // Only a valid negotiated 200 is Connected.
        row("connected-empty", 200, empty, C, kNoReason, QString());
        row("connected-unknown-cap", 200, example("negotiated-unknown-capability.json"), C,
            kNoReason, QString());
        row("connected-registered", 200,
            R"({"selected_version":"api.v1","capabilities":["api.timer-editorial.v1"]})", C,
            kNoReason, QString(), "application/json", {}, {"api.timer-editorial.v1"});
        QTest::newRow("connected-header-case")
            << 200 << empty << QByteArray() << QByteArrayList{"content-type: application/json"}
            << asInt(C) << kNoReason << QStringList{} << QString();

        // Recognized incompatibility (§3 selection order, §4 failure table).
        row("incompatible-version", 409, example("failure-incompatible-version.json"), I,
            asInt(IncompatibleReason::NoMutualVersion), "incompatible_version", "application/json",
            {kUpgrade});
        row("unsupported-capability", 422, example("failure-unsupported-capability.json"), I,
            asInt(IncompatibleReason::RequiredCapabilityMissing), "unsupported_capability",
            "application/json", {kUpgrade});
        row("not-found", 404, example("failure-not-found.json"), I,
            asInt(IncompatibleReason::RouteNotServed), "invalid_primitive");

        // Every other status: closed failure, never best-effort decoding.
        row("status-400", 400, example("failure-invalid-json.json"), I, kAnyReason);
        row("status-401", 401, example("failure-not-authorized.json"), I, kAnyReason);
        row("status-403", 403, example("failure-not-authorized.json"), I, kAnyReason);
        row("status-405", 405, example("failure-not-found.json"), I, kAnyReason, kUnchecked,
            "application/json", {"Allow: POST"});
        row("status-406", 406, example("failure-not-found.json"), I, kAnyReason);
        row("status-413", 413, example("failure-resource-limit.json"), I, kAnyReason);
        row("status-415", 415, example("failure-not-found.json"), I, kAnyReason);
        row("status-431", 431, example("failure-resource-limit.json"), I, kAnyReason);
        row("status-500", 500, example("failure-unavailable.json"), I, kAnyReason);
        row("status-502", 502, example("failure-unavailable.json"), I, kAnyReason);
        row("status-201", 201, empty, I, kAnyReason);
        row("status-204", 204, QByteArray(), I, kAnyReason);
        row("status-206", 206, empty, I, kAnyReason);
        row("status-302", 302, empty, I, kAnyReason, kUnchecked, "application/json",
            {"Location: /api/v1/negotiate"});
        row("status-304", 304, empty, I, kAnyReason);

        // 409/422 must carry the closed code and the exact upgrade header token.
        row("409-no-upgrade", 409, example("failure-incompatible-version.json"), I, unrecognized);
        row("409-upgrade-name-near-miss", 409, example("failure-incompatible-version.json"), I,
            unrecognized, kUnchecked, "application/json",
            {"X-Subathon-Upgrades: compatible-client-or-server"});
        row("409-upgrade-value-prefix", 409, example("failure-incompatible-version.json"), I,
            unrecognized, kUnchecked, "application/json",
            {"X-Subathon-Upgrade: compatible-client"});
        row("409-upgrade-value-suffix", 409, example("failure-incompatible-version.json"), I,
            unrecognized, kUnchecked, "application/json",
            {"X-Subathon-Upgrade: compatible-client-or-server-v2"});
        row("409-command-conflict", 409, example("failure-conflict.json"), I, unrecognized,
            kUnchecked, "application/json", {kUpgrade});
        row("422-no-upgrade", 422, example("failure-unsupported-capability.json"), I, unrecognized);
        row("422-wrong-code", 422, example("failure-incompatible-version.json"), I, unrecognized,
            kUnchecked, "application/json", {kUpgrade});

        // Malformed 200: one defect each.
        row("malformed-200/reference-version", 200, kNearMissVersion, I, unrecognized);
        row("malformed-200/api-v2", 200,
            object200(R"("selected_version":"api.v2","capabilities":[])"), I, unrecognized);
        row("malformed-200/api-v10", 200,
            object200(R"("selected_version":"api.v10","capabilities":[])"), I, unrecognized);
        row("malformed-200/upper-case", 200,
            object200(R"("selected_version":"API.v1","capabilities":[])"), I, unrecognized);
        row("malformed-200/trailing-space", 200,
            object200(R"("selected_version":"api.v1 ","capabilities":[])"), I, unrecognized);
        row("malformed-200/null-version", 200,
            object200(R"("selected_version":null,"capabilities":[])"), I, unrecognized);
        row("malformed-200/missing-version", 200, object200(R"("capabilities":[])"), I,
            unrecognized);
        row("malformed-200/missing-capabilities", 200, object200(R"("selected_version":"api.v1")"),
            I, unrecognized);
        row("malformed-200/extra-member", 200,
            object200(R"("selected_version":"api.v1","capabilities":[],"lease":"00")"), I,
            unrecognized);
        row("malformed-200/duplicate-key", 200,
            object200(
                R"("selected_version":"api.v1","selected_version":"api.v1","capabilities":[])"),
            I, unrecognized);
        row("malformed-200/capabilities-string", 200,
            object200(R"("selected_version":"api.v1","capabilities":"api.timer-editorial.v1")"), I,
            unrecognized);
        row("malformed-200/duplicate-capability", 200,
            object200(
                R"("selected_version":"api.v1","capabilities":["example.future.v1","example.future.v1"])"),
            I, unrecognized);
        row("malformed-200/invalid-identifier", 200,
            object200(R"("selected_version":"api.v1","capabilities":["Example.Future.v1"])"), I,
            unrecognized);
        row("malformed-200/number-identifier", 200,
            object200(R"("selected_version":"api.v1","capabilities":[1])"), I, unrecognized);
        row("malformed-200/65-capabilities", 200, sixtyFiveCapabilities(), I, unrecognized);
        row("malformed-200/top-level-array", 200, "[]", I, unrecognized);
        row("malformed-200/not-json", 200, "selected_version=api.v1", I, unrecognized);
        row("malformed-200/empty-body", 200, QByteArray(), I, unrecognized);
        row("malformed-200/trailing-data", 200, empty + "x", I, unrecognized);
        row("malformed-200/bom", 200, "\xEF\xBB\xBF" + empty, I, unrecognized);
        row("malformed-200/failure-body", 200, example("failure-unavailable.json"), I,
            unrecognized);
        row("malformed-200/no-content-type", 200, empty, I, unrecognized, kUnchecked, QByteArray());
        row("malformed-200/text-json", 200, empty, I, unrecognized, kUnchecked, "text/json");
        row("malformed-200/jsonp", 200, empty, I, unrecognized, kUnchecked, "application/jsonp");
        row("malformed-200/json-seq", 200, empty, I, unrecognized, kUnchecked,
            "application/json-seq");

        // Offline only for 503/unavailable and no response.
        row("unavailable", 503, example("failure-unavailable.json"), O, kNoReason, "unavailable");
        row("transport-failure", kTransportFailure, QByteArray(), O, kNoReason, QString());
        row("503-outcome-unknown", 503, example("failure-outcome-unknown.json"), I, kAnyReason);
        row("503-empty-body", 503, QByteArray(), I, kAnyReason);
    }

    void classify() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QByteArray, contentType);
        QFETCH(QByteArrayList, extra);
        QFETCH(int, state);
        QFETCH(int, reason);
        QFETCH(QStringList, caps);
        QFETCH(QString, code);
        FakeServer server;
        if (status != kTransportFailure)
            server.replies = {reply(status, body, contentType, extra)};
        const NegotiateOutcome outcome = NegotiateClient(server, {}).negotiate();
        QCOMPARE(asInt(outcome.state), state);
        QCOMPARE(server.calls.size(), 1);
        if (reason == kNoReason)
            QVERIFY(!outcome.reason.has_value());
        else if (reason == kAnyReason)
            QVERIFY(outcome.reason.has_value());
        else
            QCOMPARE(asInt(outcome.reason.value_or(IncompatibleReason{-1})), reason);
        QCOMPARE(outcome.capabilities, caps);
        if (code != kUnchecked)
            QCOMPARE(outcome.failureCode, code);
    }

    void modelStartConnectedGatesCapabilities() {
        FakeServer server;
        server.replies = {reply(
            200,
            R"({"selected_version":"api.v1","capabilities":["api.timer-editorial.v1","example.future.v1"]})")};
        ConnectionModel model(server, {}, 2);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Connected);
        QCOMPARE(recorded(spy).last(), ConnectionState::Connected);
        QVERIFY(model.hasCapability("api.timer-editorial.v1"));
        QVERIFY(!model.hasCapability("example.future.v1"));
        QCOMPARE(model.capabilities(), QStringList{"api.timer-editorial.v1"});
    }

    void modelStartOffline() {
        FakeServer server; // no reply queued: transport failure
        ConnectionModel model(server, {}, 2);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        QCOMPARE(server.calls.size(), 1);
    }

    void modelStartIncompatible() {
        FakeServer server;
        server.replies = {reply(409, example("failure-incompatible-version.json"),
                                "application/json", {kUpgrade})};
        ConnectionModel model(server, {}, 2);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Incompatible);
        QVERIFY(model.reason() == IncompatibleReason::NoMutualVersion);
        QVERIFY(!model.hasCapability("api.timer-editorial.v1"));
    }

    void modelTransportLostRenegotiates() {
        FakeServer server;
        server.replies = {negotiatedEmpty()};
        ConnectionModel model(server, {}, 2);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Connected);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        model.transportLost();
        QCOMPARE(recorded(spy), (QList<ConnectionState>{ConnectionState::Reconnecting,
                                                        ConnectionState::Connected}));
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(server.calls.at(1).path, QStringLiteral("/api/v1/negotiate"));
    }

    void modelLosingConnectionHidesCapabilities() {
        FakeServer server;
        server.replies = {reply(
            200, R"({"selected_version":"api.v1","capabilities":["api.timer-editorial.v1"]})")};
        ConnectionModel model(server, {}, 2);
        model.start();
        QVERIFY(model.hasCapability("api.timer-editorial.v1"));
        server.replies = {TransportFailure{}};
        model.transportLost();
        QCOMPARE(model.state(), ConnectionState::Offline);
        QVERIFY(!model.hasCapability("api.timer-editorial.v1"));
        QVERIFY(model.capabilities().isEmpty());
    }

    void modelRetryRecovers() {
        FakeServer server;
        server.replies = {TransportFailure{}, negotiatedEmpty()};
        ConnectionModel model(server, {}, 2);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        model.retry();
        QCOMPARE(recorded(spy), (QList<ConnectionState>{ConnectionState::Reconnecting,
                                                        ConnectionState::Connected}));
    }

    void modelRetriesAreBounded() {
        FakeServer server; // every call fails
        ConnectionModel model(server, {}, 2);
        model.start();
        model.retry();
        model.retry();
        QCOMPARE(server.calls.size(), 3);
        model.retry(); // budget spent: nothing is sent
        QCOMPARE(server.calls.size(), 3);
        QCOMPARE(model.state(), ConnectionState::Offline);
    }

    // One invalid reply (a near-miss selected_version) arriving from each of the five states.
    // Reconnecting is the state in which the reply arrives for the connected and offline rows.
    void modelFailClosedPerState_data() {
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("seenAtPost");
        const auto R = asInt(ConnectionState::Reconnecting);
        QTest::newRow("from-connecting")
            << asInt(ConnectionState::Connecting) << asInt(ConnectionState::Connecting);
        QTest::newRow("from-connected-via-reconnecting") << asInt(ConnectionState::Connected) << R;
        QTest::newRow("from-offline-via-reconnecting") << asInt(ConnectionState::Offline) << R;
        QTest::newRow("from-incompatible") << asInt(ConnectionState::Incompatible) << -1;
    }

    void modelFailClosedPerState() {
        QFETCH(int, from);
        QFETCH(int, seenAtPost);
        const auto start = static_cast<ConnectionState>(from);
        FakeServer server;
        ConnectionModel model(server, {}, 2);
        if (start == ConnectionState::Connected)
            server.replies = {negotiatedEmpty()};
        if (start == ConnectionState::Incompatible)
            server.replies = {reply(409, example("failure-incompatible-version.json"),
                                    "application/json", {kUpgrade})};
        if (start != ConnectionState::Connecting) {
            model.start();
            QCOMPARE(model.state(), start);
        }
        int observed = -1;
        server.onPost = [&] { observed = asInt(model.state()); };
        server.replies = {reply(200, kNearMissVersion)};
        if (start == ConnectionState::Connecting)
            model.start();
        else if (start == ConnectionState::Connected)
            model.transportLost();
        else
            model.retry();
        const ConnectionState after = model.state();
        QVERIFY(after == ConnectionState::Offline || after == ConnectionState::Incompatible);
        if (seenAtPost != -1)
            QCOMPARE(observed, seenAtPost);
        QVERIFY(!model.hasCapability("api.timer-editorial.v1"));
    }

    void appearance_data() {
        QTest::addColumn<bool>("systemDark");
        QTest::addColumn<int>("choice"); // -1 keeps the default
        QTest::addColumn<bool>("flipTo");
        QTest::addColumn<int>("expectedChoice");
        QTest::addColumn<bool>("darkBefore");
        QTest::addColumn<bool>("darkAfter");
        QTest::addColumn<int>("darkSignals");
        const int S = int(Appearance::System), L = int(Appearance::Light),
                  D = int(Appearance::Dark);
        // System follows the system appearance immediately.
        QTest::newRow("appearance-default-follows-dark")
            << false << -1 << true << S << false << true << 1;
        QTest::newRow("appearance-default-follows-light")
            << true << -1 << false << S << true << false << 1;
        // An explicit choice ignores the system appearance.
        QTest::newRow("appearance-light-under-dark-system")
            << true << L << false << L << false << false << 1;
        QTest::newRow("appearance-dark-under-light-system")
            << false << D << true << D << true << true << 1;
        QTest::newRow("appearance-system-chosen-again")
            << true << S << false << S << true << false << 1;
    }

    void appearance() {
        QFETCH(bool, systemDark);
        QFETCH(int, choice);
        QFETCH(bool, flipTo);
        QFETCH(int, expectedChoice);
        QFETCH(bool, darkBefore);
        QFETCH(bool, darkAfter);
        QFETCH(int, darkSignals);
        AppearanceModel model(systemDark);
        QSignalSpy spy(&model, &AppearanceModel::darkChanged);
        if (choice != -1)
            model.setAppearance(static_cast<Appearance>(choice));
        QCOMPARE(int(model.appearance()), expectedChoice);
        QCOMPARE(model.dark(), darkBefore);
        model.setSystemDark(flipTo);
        QCOMPARE(model.dark(), darkAfter);
        QCOMPARE(spy.count(), darkSignals);
    }

    void language_data() {
        QTest::addColumn<QString>("detected");
        QTest::addColumn<QString>("saved"); // empty: nothing saved
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("connected");
        QTest::newRow("language-detected-de") << "de_DE" << QString() << "de" << "Verbunden";
        QTest::newRow("language-detected-de-ch") << "de_CH" << QString() << "de" << "Verbunden";
        QTest::newRow("language-fallback-en") << "fr_FR" << QString() << "en" << "Connected";
        QTest::newRow("language-saved-en-wins") << "de_DE" << "en" << "en" << "Connected";
        QTest::newRow("language-saved-de-wins") << "en_US" << "de" << "de" << "Verbunden";
    }

    void language() {
        QFETCH(QString, detected);
        QFETCH(QString, saved);
        QFETCH(QString, language);
        QFETCH(QString, connected);
        LanguageModel model(detected, saved.isEmpty() ? std::nullopt : std::optional(saved));
        QCOMPARE(model.language(), language);
        QCOMPARE(qtTrId("connection.status.connected"), connected);
    }

    void languageSwitchesLiveWithoutChangingLocale() {
        const QLocale before;
        LanguageModel model("en_US", std::nullopt);
        QCOMPARE(qtTrId("connection.status.disconnected"), QStringLiteral("Disconnected"));
        QSignalSpy spy(&model, &LanguageModel::languageChanged);
        QVERIFY(model.setLanguage("de"));
        QCOMPARE(model.language(), QStringLiteral("de"));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(qtTrId("connection.status.disconnected"), QStringLiteral("Nicht verbunden"));
        QCOMPARE(QLocale().name(), before.name());
    }

    void languageRefusesUnsupported() {
        LanguageModel model("en_US", std::nullopt);
        QCOMPARE(model.language(), QStringLiteral("en"));
        QVERIFY(!model.setLanguage("fr"));
        QVERIFY(!model.setLanguage("DE"));
        QCOMPARE(model.language(), QStringLiteral("en"));
        QCOMPARE(qtTrId("connection.status.connected"), QStringLiteral("Connected"));
    }
};

QTEST_GUILESS_MAIN(DesktopClientTests)
#include "desktop_client_tests.moc"
