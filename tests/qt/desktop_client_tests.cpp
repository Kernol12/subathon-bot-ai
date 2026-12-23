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
// connected-64-capabilities 64 unique ids (bound 0..64, §3)       Connected, only the known one kept
// connected-escaped-version "api\u002ev1" (reference §2 escapes) Connected
// incompatible-version   409 failure-incompatible-version.json  Incompatible/NoMutualVersion,
//                        + upgrade header (A03, A05, A06)       code incompatible_version
// unsupported-capability 422 failure-unsupported-capability.    Incompatible/RequiredCapability-
//                        json + upgrade header (A04)            Missing, code unsupported_capability
// not-found              404 failure-not-found.json (A08)       Incompatible/RouteNotServed
// status-*               400 403 405 (A09) 406 413 415 431 500; Incompatible/UnrecognizedResponse
//                        204 206 302 304                        (only 404 is RouteNotServed)
// 409-upgrade-name-lower-case  x-subathon-upgrade              Incompatible/NoMutualVersion
// 409-* / 422-*          no upgrade header; near-miss header    Incompatible/UnrecognizedResponse
//                        name or value; conflict; wrong code
// malformed-200/*        one defect: version token near-miss,   Incompatible/UnrecognizedResponse
//                        null, missing/extra/duplicate member,
//                        capability shape or identifier, 65
//                        entries, not JSON, trailing data, BOM,
//                        failure body, media type, media type
//                        with a parameter
// unavailable            503 failure-unavailable.json           Offline, code unavailable
// transport-failure      no response                            Offline
// 503-outcome-unknown,   503 with another or no body            Incompatible/UnrecognizedResponse
// 503-empty-body
// model*                 ConnectionModel transitions            as connection_model.hpp states
// modelAutoRetry*        RetryPolicy {1000 ms, 2} and           Offline; at the interval Reconnecting;
//                        {250 ms, 3}, FakeClock                 exactly maxAttempts POSTs, then
//                                                               Offline; success resets the count
// modelRefusesUnbounded  maxAttempts <= 0 or interval <= 0      std::invalid_argument, no POST
// modelFailClosedPerState one invalid 200 from each state       Offline or Incompatible
// defaultRetryPolicy     default_retry_policy()                 {2000 ms, 15} (owner answer Z)
// qtimerClock*           QTimerClock, 50 ms, real event loop    fires once; a later call replaces;
//                                                               cancel prevents firing
// modelQTimerClockRetry  {50 ms, 1}, QTimerClock, no response   Offline, Reconnecting at the POST,
//                                                               one more POST, Offline, no more
// appearance-*           choice x system light/dark             default System; System follows the
//                                                               system; changes apply immediately
// language-*             detected/saved/explicit language       saved wins, else detected, else en;
//                                                               live Connected/Verbunden and
//                                                               Disconnected/Nicht verbunden
//
// Readings. Note §2 gives a bounded retry count and an injected clock but no values; the tests
// pass synthetic policies.
// 1. The "bounded retry count" belongs to the row "Offline, then Reconnecting with bounded
//    retries": it covers automatic reconnects only. An explicit retry() is one request per user
//    action, does not count toward it, and after exhaustion starts a fresh cycle (1154.3).
// 2. A non-positive interval is refused: it would collapse bounded retries into a burst (1154.3).
// 3. Fixed interval per attempt, no backoff; any backoff is a design-note change (1154.2).
// 4. retry() from Offline cancels the pending automatic attempt, as connection_model.hpp states.
// Open, deferred to #412: retry() while an automatic attempt is in flight (two POSTs at once).
// 5. QTimerClock rows wait with QTRY_* up to kGenerousMs and check "did not fire" only after
//    kQuietMs (10 intervals); no row depends on scheduler jitter (1154.6).
// clang-format on
#include "desktop_client_fake_server.hpp"

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/connection_model.hpp"
#include "subathon/desktop/language_model.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <stdexcept>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using Appearance = AppearanceModel::Appearance;

namespace {

constexpr int kNoReason = -1;
constexpr int kTransportFailure = 0; // status column value for "no response"
const QByteArray kUpgrade = "X-Subathon-Upgrade: compatible-client-or-server";
const QString kUnchecked = QStringLiteral("*");

int asInt(ConnectionState state) { return static_cast<int>(state); }
int asInt(IncompatibleReason reason) { return static_cast<int>(reason); }

// A 200 negotiate body with one defect; `members` is the inside of the JSON object.
QByteArray object200(const char *members) { return QByteArray("{") + members + "}"; }

// A 200 listing `count` unique valid identifiers; the last one is api.timer-editorial.v1.
QByteArray capabilities200(int count) {
    QByteArray list;
    for (int i = 1; i < count; ++i)
        list += "\"example.cap" + QByteArray::number(i) + ".v1\",";
    return R"({"selected_version":"api.v1","capabilities":[)" + list +
           "\"api.timer-editorial.v1\"]}";
}

std::chrono::milliseconds ms(int value) { return std::chrono::milliseconds(value); }
RetryPolicy policy(int intervalMs, int attempts) { return {ms(intervalMs), attempts}; }

// Two synthetic policies, so a hard-coded interval or attempt count fails one of them.
void addPolicyRows() {
    QTest::addColumn<int>("intervalMs");
    QTest::addColumn<int>("attempts");
    QTest::newRow("policy-1000ms-2") << 1000 << 2;
    QTest::newRow("policy-250ms-3") << 250 << 3;
    QTest::newRow("policy-1ms-1") << 1 << 1; // the smallest accepted policy
}

QList<ConnectionState> recorded(const QSignalSpy &spy) {
    QList<ConnectionState> states;
    for (const QList<QVariant> &args : spy)
        states.append(args.at(0).value<ConnectionState>());
    return states;
}

constexpr int kTimerMs = 50;      // QTimerClock rows: a short synthetic interval
constexpr int kQuietMs = 500;     // "did not fire" waits 10 intervals
constexpr int kGenerousMs = 5000; // upper bound for "fired"

const QByteArray kNearMissVersion = R"({"selected_version":"reference.v1","capabilities":[]})";

bool seedFile(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray fileBytes(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

// Inspect the bytes while the model is alive, independently of Qt's settings cache.
QByteArray savedValue(const QByteArray &bytes, const QByteArray &key) {
    for (const auto &line : bytes.split('\n')) {
        const auto parts = line.split('=');
        if (parts.size() == 2 && parts.first().trimmed() == key)
            return parts.last().trimmed();
    }
    return {};
}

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
        row("connected-64-capabilities", 200, capabilities200(64), C, kNoReason, QString(),
            "application/json", {}, {"api.timer-editorial.v1"});
        row("connected-escaped-version", 200,
            object200(R"("selected_version":"api\u002ev1","capabilities":[])"), C, kNoReason,
            QString());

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
        row("status-400", 400, example("failure-invalid-json.json"), I, unrecognized);
        row("status-403", 403, example("failure-not-authorized.json"), I, unrecognized);
        row("status-405", 405, example("failure-not-found.json"), I, unrecognized, kUnchecked,
            "application/json", {"Allow: POST"});
        row("status-406", 406, example("failure-not-found.json"), I, unrecognized);
        row("status-413", 413, example("failure-resource-limit.json"), I, unrecognized);
        row("status-415", 415, example("failure-not-found.json"), I, unrecognized);
        row("status-431", 431, example("failure-resource-limit.json"), I, unrecognized);
        row("status-500", 500, example("failure-unavailable.json"), I, unrecognized);
        row("status-204", 204, QByteArray(), I, unrecognized);
        row("status-206", 206, empty, I, unrecognized);
        row("status-302", 302, empty, I, unrecognized, kUnchecked, "application/json",
            {"Location: /api/v1/negotiate"});
        row("status-304", 304, empty, I, unrecognized);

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
        row("409-upgrade-name-lower-case", 409, example("failure-incompatible-version.json"), I,
            asInt(IncompatibleReason::NoMutualVersion), "incompatible_version", "application/json",
            {"x-subathon-upgrade: compatible-client-or-server"});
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
        row("malformed-200/65-capabilities", 200, capabilities200(65), I, unrecognized);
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
        row("malformed-200/charset-parameter", 200, empty, I, unrecognized, kUnchecked,
            "application/json; charset=utf-8");

        // Offline only for 503/unavailable and no response.
        row("unavailable", 503, example("failure-unavailable.json"), O, kNoReason, "unavailable");
        row("transport-failure", kTransportFailure, QByteArray(), O, kNoReason, QString());
        row("503-outcome-unknown", 503, example("failure-outcome-unknown.json"), I, unrecognized);
        row("503-empty-body", 503, QByteArray(), I, unrecognized);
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
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Connected);
        QCOMPARE(recorded(spy).last(), ConnectionState::Connected);
        QVERIFY(model.hasCapability("api.timer-editorial.v1"));
        QVERIFY(!model.hasCapability("example.future.v1"));
        QCOMPARE(model.capabilities(), QStringList{"api.timer-editorial.v1"});
    }

    void modelStartIncompatible() {
        FakeServer server;
        server.replies = {reply(409, example("failure-incompatible-version.json"),
                                "application/json", {kUpgrade})};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Incompatible);
        QVERIFY(model.reason() == IncompatibleReason::NoMutualVersion);
        QVERIFY(!model.hasCapability("api.timer-editorial.v1"));
        clock.advance(ms(10000)); // Incompatible never retries, automatically or explicitly
        model.retry();
        QCOMPARE(server.calls.size(), 1);
        QCOMPARE(model.state(), ConnectionState::Incompatible);
    }

    void modelTransportLostRenegotiates() {
        FakeServer server;
        server.replies = {negotiatedEmpty()};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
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
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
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
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        model.retry();
        QCOMPARE(recorded(spy), (QList<ConnectionState>{ConnectionState::Reconnecting,
                                                        ConnectionState::Connected}));
        clock.advance(ms(1000)); // retry() cancelled the pending automatic attempt
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(model.state(), ConnectionState::Connected);
    }

    void modelAutoRetryAtInterval_data() { addPolicyRows(); }
    void modelAutoRetryAtInterval() {
        QFETCH(int, intervalMs);
        QFETCH(int, attempts);
        FakeServer server;
        server.replies = {TransportFailure{}, negotiatedEmpty()};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(intervalMs, attempts), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        clock.advance(ms(intervalMs - 1)); // no POST before the interval
        QCOMPARE(server.calls.size(), 1);
        QCOMPARE(model.state(), ConnectionState::Offline);
        int observed = -1;
        server.onPost = [&] { observed = asInt(model.state()); };
        clock.advance(ms(1)); // first automatic attempt succeeds
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(observed, asInt(ConnectionState::Reconnecting));
        QCOMPARE(model.state(), ConnectionState::Connected);
    }

    // Exactly `attempts` automatic POSTs; then Offline for good until an explicit retry().
    void modelAutoRetryIsBounded_data() { addPolicyRows(); }
    void modelAutoRetryIsBounded() {
        QFETCH(int, intervalMs);
        QFETCH(int, attempts);
        FakeServer server; // every call fails
        FakeClock clock;
        ConnectionModel model(server, {}, policy(intervalMs, attempts), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        for (int attempt = 1; attempt < attempts; ++attempt) {
            clock.advance(ms(intervalMs));
            QCOMPARE(server.calls.size(), 1 + attempt);
            QCOMPARE(model.state(), ConnectionState::Reconnecting);
        }
        clock.advance(ms(intervalMs)); // the last attempt
        QCOMPARE(server.calls.size(), 1 + attempts);
        QCOMPARE(model.state(), ConnectionState::Offline);
        clock.advance(ms(intervalMs * 10));
        QCOMPARE(server.calls.size(), 1 + attempts);
        model.retry(); // explicit retry still works and starts a fresh cycle
        QCOMPARE(server.calls.size(), 2 + attempts);
        QCOMPARE(model.state(), ConnectionState::Offline);
        clock.advance(ms(intervalMs));
        QCOMPARE(server.calls.size(), 3 + attempts);
    }

    // Success on the last attempt connects and restores the full attempt budget.
    void modelAutoRetrySuccessResetsAttempts_data() { addPolicyRows(); }
    void modelAutoRetrySuccessResetsAttempts() {
        QFETCH(int, intervalMs);
        QFETCH(int, attempts);
        FakeServer server;
        for (int i = 0; i < attempts; ++i)
            server.replies.append(TransportFailure{});
        server.replies.append(negotiatedEmpty());
        server.replies.append(TransportFailure{}); // repeats from here on
        FakeClock clock;
        ConnectionModel model(server, {}, policy(intervalMs, attempts), clock);
        model.start();
        for (int attempt = 1; attempt <= attempts; ++attempt)
            clock.advance(ms(intervalMs));
        QCOMPARE(model.state(), ConnectionState::Connected);
        QCOMPARE(server.calls.size(), 1 + attempts);
        model.transportLost();
        QCOMPARE(model.state(), ConnectionState::Offline);
        for (int attempt = 1; attempt <= attempts + 1; ++attempt)
            clock.advance(ms(intervalMs));
        QCOMPARE(server.calls.size(), 2 + 2 * attempts);
        QCOMPARE(model.state(), ConnectionState::Offline);
    }

    void modelRefusesUnboundedPolicy_data() {
        QTest::addColumn<int>("intervalMs");
        QTest::addColumn<int>("attempts");
        QTest::newRow("zero-attempts") << 1000 << 0;
        QTest::newRow("negative-attempts") << 1000 << -1;
        QTest::newRow("zero-interval") << 0 << 2;
        QTest::newRow("negative-interval") << -1 << 2;
    }

    void modelRefusesUnboundedPolicy() {
        QFETCH(int, intervalMs);
        QFETCH(int, attempts);
        FakeServer server;
        FakeClock clock;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 ConnectionModel(server, {}, policy(intervalMs, attempts), clock));
        QCOMPARE(server.calls.size(), 0);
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
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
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
        if (start == ConnectionState::Incompatible) // retry() does not leave Incompatible
            QCOMPARE(server.calls.size(), 1);
        QVERIFY(!model.hasCapability("api.timer-editorial.v1"));
    }

    // Source: owner answer Z (#1154 decision 1154.5): "the RetryPolicy defaults are every 2 s,
    // up to 15 attempts, then Offline with Retry."
    void defaultRetryPolicy() {
        const RetryPolicy defaults = default_retry_policy();
        QCOMPARE(defaults.interval, ms(2000));
        QCOMPARE(defaults.maxAttempts, 15);
    }

    void qtimerClockFiresOnce() {
        QTimerClock clock;
        int fired = 0;
        clock.singleShot(ms(kTimerMs), [&] { ++fired; });
        QCOMPARE(fired, 0); // never inside singleShot()
        QTRY_COMPARE_WITH_TIMEOUT(fired, 1, kGenerousMs);
        QTest::qWait(kQuietMs);
        QCOMPARE(fired, 1);
    }

    void qtimerClockLaterCallReplaces() {
        QTimerClock clock;
        int first = 0;
        int second = 0;
        clock.singleShot(ms(kTimerMs), [&] { ++first; });
        clock.singleShot(ms(kTimerMs), [&] { ++second; });
        QTRY_COMPARE_WITH_TIMEOUT(second, 1, kGenerousMs);
        QTest::qWait(kQuietMs);
        QCOMPARE(first, 0);
        QCOMPARE(second, 1);
    }

    void qtimerClockCancelPreventsFiring() {
        QTimerClock clock;
        int cancelled = 0;
        int later = 0;
        clock.singleShot(ms(kTimerMs), [&] { ++cancelled; });
        clock.cancel();
        QTest::qWait(kQuietMs);
        QCOMPARE(cancelled, 0);
        clock.singleShot(ms(kTimerMs), [&] { ++later; }); // the clock still works after cancel
        QTRY_COMPARE_WITH_TIMEOUT(later, 1, kGenerousMs);
        QCOMPARE(cancelled, 0);
    }

    // The real clock drives one automatic retry; the FakeClock rows above pin the counts.
    void modelQTimerClockRetry() {
        FakeServer server; // empty queue: every POST is a transport failure
        QTimerClock clock;
        ConnectionModel model(server, {}, policy(kTimerMs, 1), clock);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        int observed = -1;
        server.onPost = [&] { observed = asInt(model.state()); };
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        QCOMPARE(server.calls.size(), 1); // the retry waits for the event loop
        QTRY_COMPARE_WITH_TIMEOUT(server.calls.size(), 2, kGenerousMs);
        QCOMPARE(observed, asInt(ConnectionState::Reconnecting));
        QCOMPARE(server.calls.at(1).path, QStringLiteral("/api/v1/negotiate"));
        QCOMPARE(recorded(spy),
                 (QList<ConnectionState>{ConnectionState::Offline, ConnectionState::Reconnecting,
                                         ConnectionState::Offline}));
        QTest::qWait(kQuietMs); // maxAttempts 1: nothing more is sent
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(model.state(), ConnectionState::Offline);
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

    void explicitAppearance_data() {
        QTest::addColumn<Appearance>("choice");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<QByteArray>("value");
        QTest::newRow("light") << Appearance::Light << false << QByteArray("light");
        QTest::newRow("dark") << Appearance::Dark << true << QByteArray("dark");
    }

    void explicitAppearance() {
        QFETCH(Appearance, choice);
        QFETCH(bool, dark);
        QFETCH(QByteArray, value);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("profile/preferences.ini");
        AppearanceModel model(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light, path);
        model.setAppearance(choice);
        QCOMPARE(savedValue(fileBytes(path), "appearance"), value);
        AppearanceModel reopened(dark ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark, path);
        QCOMPARE(reopened.appearance(), choice);
        QCOMPARE(reopened.dark(), dark);
    }

    void savedSystemAppearance() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        QVERIFY(seedFile(path, "[General]\nappearance=dark\nother=keep\n"));
        AppearanceModel model(Qt::ColorScheme::Unknown, path);
        QCOMPARE(model.appearance(), Appearance::Dark);
        QVERIFY(model.dark());
        model.setAppearance(Appearance::System);
        QCOMPARE(model.appearance(), Appearance::System);
        QVERIFY(!model.dark());
        const auto bytes = fileBytes(path);
        QCOMPARE(savedValue(bytes, "appearance"), QByteArray("system"));
        QCOMPARE(savedValue(bytes, "other"), QByteArray("keep"));
        AppearanceModel reopened(Qt::ColorScheme::Unknown, path);
        QCOMPARE(reopened.appearance(), Appearance::System);
        QVERIFY(!reopened.dark());
        reopened.setSystemDark(true);
        QVERIFY(reopened.dark());
        QCOMPARE(fileBytes(path), bytes);
    }

    void appearanceFallback_data() {
        QTest::addColumn<QByteArray>("input");
        QTest::addColumn<bool>("blocked");
        QTest::newRow("missing-file") << QByteArray{} << false;
        QTest::newRow("missing-key") << QByteArray("[General]\nother=keep\n") << false;
        QTest::newRow("unknown") << QByteArray("[General]\nappearance=Dark\n") << false;
        QTest::newRow("malformed") << QByteArray("[unfinished\n") << false;
        QTest::newRow("inaccessible") << QByteArray("regular file") << true;
    }

    void appearanceFallback() {
        QFETCH(QByteArray, input);
        QFETCH(bool, blocked);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto firstPath = dir.filePath("first.ini");
        AppearanceModel first(Qt::ColorScheme::Dark, firstPath);
        first.setAppearance(Appearance::Light);
        const auto seed = dir.filePath("second");
        if (!input.isEmpty())
            QVERIFY(seedFile(seed, input));
        const auto path = blocked ? seed + "/preferences.ini" : seed;
        AppearanceModel second(Qt::ColorScheme::Dark, path);
        QCOMPARE(second.appearance(), Appearance::System);
        QVERIFY(second.dark());
        QCOMPARE(QFile::exists(seed), !input.isEmpty());
        QCOMPARE(fileBytes(seed), input);
        second.setAppearance(Appearance::Light);
        QCOMPARE(second.appearance(), Appearance::Light);
        QVERIFY(!second.dark());
        if (blocked) {
            QVERIFY(!QFile::exists(path));
            QCOMPARE(fileBytes(seed), input);
        }
        QCOMPARE(savedValue(fileBytes(firstPath), "appearance"), QByteArray("light"));
        AppearanceModel reopened(Qt::ColorScheme::Dark, firstPath);
        QCOMPARE(reopened.appearance(), Appearance::Light);
        QVERIFY(!reopened.dark());
    }

    void independentAppearances() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a = dir.filePath("a.ini");
        const auto b = dir.filePath("b.ini");
        AppearanceModel first(Qt::ColorScheme::Dark, a);
        AppearanceModel second(Qt::ColorScheme::Dark, b);
        first.setAppearance(Appearance::Light);
        second.setAppearance(Appearance::Dark);
        QCOMPARE(first.appearance(), Appearance::Light);
        QVERIFY(!first.dark());
        QCOMPARE(second.appearance(), Appearance::Dark);
        QVERIFY(second.dark());
        first.setAppearance(Appearance::System);
        QCOMPARE(first.appearance(), Appearance::System);
        QVERIFY(first.dark());
        QCOMPARE(second.appearance(), Appearance::Dark);
        QVERIFY(second.dark());
        QCOMPARE(savedValue(fileBytes(a), "appearance"), QByteArray("system"));
        QCOMPARE(savedValue(fileBytes(b), "appearance"), QByteArray("dark"));
        AppearanceModel reopenedA(Qt::ColorScheme::Dark, a);
        AppearanceModel reopenedB(Qt::ColorScheme::Dark, b);
        QCOMPARE(reopenedA.appearance(), Appearance::System);
        QCOMPARE(reopenedB.appearance(), Appearance::Dark);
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
