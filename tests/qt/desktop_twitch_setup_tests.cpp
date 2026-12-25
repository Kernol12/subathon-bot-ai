// SPDX-License-Identifier: GPL-3.0-or-later
// #1698: the Twitch application in the desktop program, http-api-twitch-setup-v1. Cases M1-M7 are
// the examples of the pull request. Every ID and secret is made up and never printed.
#include "desktop_twitch_setup_fixture.hpp"

#include <QScopeGuard>
#include <QTest>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using namespace std::chrono_literals;

namespace {

const QString kId(30, 'i'), kSecret(40, 'x');
const QString kAddress = "https://timer.example/twitch";
const QByteArray kBody = twitchBody("7", kId.toLatin1(), kSecret.toLatin1());

// Rows of texts under these columns: one to a line, " | " between the texts. "; " in the column
// `many` stands between texts that make a row each.
void table(const QByteArrayList &columns, const char *text, qsizetype many = -1) {
    for (const auto &column : columns)
        QTest::addColumn<QString>(column);
    for (const auto &line : QString::fromUtf8(text).trimmed().split('\n')) {
        const auto each = many < 0 ? QString() : line.section('|', many, many);
        for (const auto &one : each.split("; ")) {
            QStringList row;
            for (qsizetype i = 0; i < columns.size(); ++i)
                row << (i == many ? one : line.section('|', i, i)).trimmed();
            auto &data = QTest::newRow(qPrintable(row.join(", ")));
            for (const auto &value : std::as_const(row))
                data << value;
        }
    }
}

// Every refusal that the contract knows, and what the page shows for it.
constexpr auto kRefusals = R"(
    denied | refused denied
    callback_unconfigured | refused callback_missing
    transport | refused transport
    provider_unclassified; client_mismatch | refused pair
    credential_unreadable | refused unreadable
    store_failed | store
    resource_limit; invalid_input; application_missing; unknown_state; attempt_expired | refused
    authorization_not_completed; stale_application; clock_unavailable; account_changed | refused
    bot_is_broadcaster; scope_mismatch; grant_unavailable | refused)";

// States with one place changed: the place, each text that replaces it, and the state.
constexpr auto kInvalid = R"(
    ,"revision":"7" | | ready 7
    "revision":"7" | "revision":"7","note":""; "revision":"7","revision":"7" | ready 7
    "7" | 7; ""; "0"; "07"; "9223372036854775808" | ready 7
    "ready" | "linked"; true | ready 7
    {"login":null,"reason":null,"state":"none"} | null | ready 7
    "login":null, | | ready 7
    "login":null | "login":null,"note":1; "login":null,"login":null; "login":""; "login":7 | ready 7
    "reason":null | "reason":"lost" | ready 7
    "reason":null,"state":"none" | "reason":null,"state":"lost" | ready 7
    "address":null, | | ready 7
    "address":null | "address":null,"note":1; "address":null,"address":null; "address":"x" | ready 7
    "address":null,"state":"none" | "address":null,"state":"lost" | ready 7
    "address":null,"state":"none" | "address":"","state":"waiting" | ready 7
    "address":null,"state":"none" | "address":"x","state":"expired" | ready 7
    "last_command":null | "last_command":"done" | ready 7
    "refusal":null, | | ready 7 application done
    "refusal":null | "refusal":null,"note":1; "refusal":null,"refusal":null | ready 7 application done
    "refusal":null | "refusal":"sign_in_unavailable"; "refusal":false | ready 7 application done
    "kind":"application" | "kind":"bot" | ready 7 application done
    "done" | "lost"; "running" | ready 7 application done
    "ready" | "checking" | ready 7 application done
    "refusal":null | "refusal":"denied" | ready 7 start running
    "1" | "7" | missing
    "unknown" | "none" | missing
    "uncertain" | "none" | missing
    "reason":null | "reason":"rejected" | missing
    "login":null | "login":"x" | missing
    "none" | "waiting" | missing
    "last_command":null | "last_command":{"kind":"start","refusal":null,"state":"done"} | missing)";
// What the schema allows, however strange: only the contract's own contradictions count.
constexpr auto kValid = R"(
    "address":null,"state":"none" | "address":null,"state":"waiting" | ready 7
    "address":null,"state":"none" | "address":"x","state":"waiting" | ready 7
    "address":null,"state":"none" | "address":null,"state":"expired" | ready 7
    "login":null,"reason":null | "login":"x","reason":"rejected" | ready 7
    "reason":null,"state":"none" | "reason":"refresh_uncertain","state":"linked" | ready 7)";
QByteArray edited(const QString &spec, const QString &from, const QString &to) {
    const auto body = QString::fromUtf8(twitchSetup(spec));
    if (body.count(from) != 1)
        qFatal("nothing to change");
    return QString(body).replace(from, to).toUtf8();
}

// The text of this row in one column.
QString cell(const char *column) {
    return *static_cast<const QString *>(QTest::qData(column, qMetaTypeId<QString>()));
}

QStringList messages;
void capture(QtMsgType, const QMessageLogContext &, const QString &message) {
    messages.append(message);
}

} // namespace

class DesktopTwitchSetupTests : public QObject {
    Q_OBJECT

  private slots:
    // M1: the three examples of the contract, then every state for 3,001 ms.
    void M1_examples() {
        for (const QString row : {"empty none on", "linked ready on", "waiting ready on"}) {
            TwitchRig r;
            r.signIn();
            const auto file = "twitch-setup-" + row.section(' ', 0, 0) + ".json";
            QVERIFY(r.read(reply(200, example(qPrintable(file)))));
            QCOMPARE(r.at(), row.section(' ', 1));
            QCOMPARE(r.model.callback(), kAddress);
        }
    }
    void M1_states_data() {
        table({"spec", "seen"}, R"(
            none 1 | none on
            ready 9223372036854775807 | ready on
            checking 7 application running | checking running
            ready 7 start running | ready off running
            unreadable 7 | unreadable
            unknown 7 | unknown
            missing | callback_missing)");
    }
    void M1_states() {
        const auto spec = cell("spec"), seen = cell("seen");
        const QString address = spec == u"missing" ? "" : kAddress;
        TwitchRig r;
        QCOMPARE(r.at(), "absent");
        r.signIn();
        QCOMPARE(r.at(), "");
        QVERIFY(r.read(spec));
        r.poll.advance(999ms);
        QVERIFY(!r.twitch.elementPending);
        r.poll.advance(1ms);
        QVERIFY(r.twitch.elementOpen(false));
        r.poll.advance(2s);
        QCOMPARE(r.at(), seen);
        QCOMPARE(r.model.callback(), address);
        r.poll.advance(1ms);
        QCOMPARE(r.at(), "unavailable");
        QCOMPARE(r.model.callback(), "");
        QVERIFY(r.read(spec));
        QCOMPARE(r.at(), seen);
        r.model.enter();
        QCOMPARE(r.model.open(), seen.endsWith(" on"));
        QCOMPARE(r.model.replaces(), spec.startsWith("ready"));
        QCOMPARE(r.twitch.elementCalls.size(), 2);
    }

    // M2: no state is shown until the next good read, and an open form cannot be sent.
    void M2_badReads_data() {
        table({"answer", "seen"}, R"(
            401 | absent
            403 | denied
            503 unavailable | unavailable
            400 invalid_json; 431 resource_limit | protocol
            405 invalid_primitive; 406 invalid_primitive | protocol
            302; 404; 409; 429; 500 | protocol
            lost; 0 | unavailable)",
              0);
    }
    void M2_badReads() {
        const auto answer = cell("answer"), code = answer.section(' ', 1);
        const int status = answer.section(' ', 0, 0).toInt();
        TwitchRig r;
        QVERIFY(r.first("ready 7"));
        const auto negotiated = r.server.calls.size();
        QVERIFY(r.read(answer == u"lost" ? twitchReply(answer)
                       : code.isEmpty()  ? reply(status, twitchSetup("ready 7"))
                                         : elementsFailure(status, code.toLatin1())));
        QCOMPARE(r.at(), cell("seen"));
        QCOMPARE(r.server.calls.size(), negotiated + (status == 0 ? 1 : 0));
        QCOMPARE(r.login.canSignIn(), status == 401);
        if (status == 401)
            return;
        QVERIFY(r.read("ready 7"));
        QCOMPARE(r.at(), "ready on");
    }
    void M2_invalid_data() { table({"from", "to", "spec"}, kInvalid, 1); }
    void M2_invalid() {
        for (const bool open : {false, true}) {
            TwitchRig r;
            QVERIFY(r.first("ready 7"));
            if (open)
                r.model.enter();
            QVERIFY(r.read(reply(200, edited(cell("spec"), cell("from"), cell("to")))));
            QCOMPARE(r.at(), open ? "protocol form" : "protocol");
            r.model.save(kId, kSecret);
            QCOMPARE(r.twitch.elementPosts(), 0);
            QVERIFY(r.read("ready 7"));
            QCOMPARE(r.at(), open ? "ready form" : "ready on");
        }
    }
    void M2_otherReplies() {
        const auto body = twitchSetup("ready 7");
        for (const auto &answer :
             {reply(200, edited("ready 7", kAddress, "")),
              reply(200, edited("ready 7", '"' + kAddress + '"', "[]")),
              reply(200, body.chopped(1)), reply(200, body, "text/html"), reply(200, body, ""),
              reply(200, body, "application/json", {"Content-Type: application/json"})}) {
            TwitchRig r;
            QVERIFY(r.first("ready 7") && r.read(answer));
            QCOMPARE(r.at(), "protocol");
        }
    }
    void M2_valid_data() { table({"from", "to", "spec"}, kValid); }
    void M2_valid() {
        TwitchRig r;
        r.signIn();
        QVERIFY(r.read(reply(200, edited(cell("spec"), cell("from"), cell("to")))));
        QCOMPARE(r.at(), "ready on");
    }

    // M3: the exact body; the bearer is checked by TwitchPeer.
    void M3_body_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("sent");
        const QString mixed = QStringLiteral("a \"b\\c/\u00fc\u20ac\U0001F600");
        const std::pair<const char *, QString> rows[]{{"one", "x"},
                                                      {"longest", QString(256, 'x')},
                                                      {"longest of 128", QString(128, u'\u00fc')},
                                                      {"every kind", mixed},
                                                      {"controls", QString("a\tb\nc") + QChar(1)}};
        for (const auto &[name, text] : rows)
            QTest::newRow(name) << text << text;
        QTest::newRow("surrounded") << "  \r\nx x\n " << "x x";
        QTest::newRow("longest surrounded") << ' ' + QString(256, 'x') + '\n' << QString(256, 'x');
    }
    void M3_body() {
        QFETCH(QString, typed);
        QFETCH(QString, sent);
        const auto other = QStringLiteral("example-value");
        for (const bool secret : {false, true}) {
            TwitchRig r;
            QVERIFY(r.first("none 4096"));
            QVERIFY(r.send(secret ? other : typed, secret ? typed : other));
            const auto &body = r.twitch.elementCalls.last();
            const QJsonObject wanted{{"expected_revision", "4096"},
                                     {"client_id", secret ? other : sent},
                                     {"client_secret", secret ? sent : other}};
            QVERIFY(QJsonDocument::fromJson(body).object() == wanted);
            QVERIFY(std::ranges::none_of(body, [](char c) { return c >= 0 && c < ' '; }));
        }
    }
    void M3_example() {
        TwitchRig r;
        QVERIFY(r.first("none 4096") && r.send("example-client", "example-value"));
        const auto text = twitchBody("4096", "example-client", "example-value");
        QVERIFY(r.twitch.elementCalls.last() == text);
        QVERIFY(QJsonDocument::fromJson(text) ==
                QJsonDocument::fromJson(example("twitch-application-request.json")));
    }
    void M3_unusable() {
        for (const QString &typed :
             {QString(), QString(" \r\n "), QString(257, 'x'), QString(129, u'\u00fc')}) {
            for (const bool secret : {false, true}) {
                TwitchRig r;
                QVERIFY(r.first("none 7"));
                r.model.enter();
                QCOMPARE(r.at(), "none form");
                r.model.save(secret ? kId : typed, secret ? typed : kSecret);
                QCOMPARE(r.at(), "none form invalid");
                r.model.dismiss();
                QCOMPARE(r.at(), "none on");
                QCOMPARE(r.twitch.elementPosts(), 0);
            }
        }
    }
    // From four minutes after the sign-in on no form opens. One that is open can still be sent.
    void M3_fourMinutes_data() {
        table({"age", "between", "seen"}, R"(
            239999 |  | none form
            240000 |  | none on again
            240000 | loss | none on again
            240000 | sign-in | none form)");
    }
    void M3_fourMinutes() {
        const auto between = cell("between"), seen = cell("seen");
        TwitchRig r;
        QVERIFY(r.first("none 7"));
        r.poll.advance(2min);
        if (between == u"loss")
            r.connection.transportLost();
        if (between == u"sign-in") {
            r.login.invalidateSession();
            r.signIn();
        }
        QVERIFY(r.read("none 7"));
        r.poll.advance(std::chrono::milliseconds(cell("age").toInt()) - 2min);
        QVERIFY(r.read("none 7"));
        r.model.enter();
        QCOMPARE(r.at(), seen);
        QVERIFY(r.read("none 7")); // a second later
        r.model.save(kId, kSecret);
        QCOMPARE(r.twitch.elementPosts(), seen == u"none form" ? 1 : 0);
    }

    // M4: accepted as revision 8. Only a command of that revision and kind is the own one.
    void M4_result_data() {
        table({"reads", "seen"}, R"(
            checking 8 application running | checking running
            ready 8 application done | ready on checked
            checking 8 application running, ready 8 application done | ready on checked
            none 8 application done | none on checked
            ready 8 application done, ready 8 application done | ready on checked
            ready 8 application done, 503 | unavailable checked
            ready 8 application done, ready 9 start done | ready on
            503; lost; ready 9 application done, 503 | unavailable
            403 | denied
            404, ready 8 application done; lost, ready 8 application done | ready on checked
            ready 9 application done; ready 8 start done | ready on open
            checking 9 application running | checking running open
            none 8; none 7 | none on open
            missing | callback_missing open
            ready 9 application done, ready 8 application done | ready on open
            ready 9 application done, 503, ready 9 application done | ready on open
            ready 8 application store_failed, 503 | unavailable store
            unreadable 8 application credential_unreadable | unreadable refused
            ready 8 application callback_unconfigured, missing | callback_missing refused
            ready 8 application denied, 403 | denied refused
            ready 8 application denied, checking 9 application running | checking running refused denied)",
              0);
    }
    void M4_result() {
        for (const QString before : {"none 7", "ready 7"}) {
            TwitchRig r;
            QVERIFY(r.sent(before) && r.twitch.elementAnswer(twitchAccepted("8")));
            QCOMPARE(r.at(), before.section(' ', 0, 0) + " off running");
            QVERIFY(r.twitch.elementOpen(false));
            for (const auto &spec : cell("reads").split(", "))
                QVERIFY(r.read(spec));
            QTEST(r.at(), "seen");
            QCOMPARE(r.twitch.elementPosts(), 1);
        }
    }
    // The own refusal stays although the state is good again; the same of another command is only
    // read.
    void M4_refusals_data() { table({"refusal", "seen"}, kRefusals, 0); }
    void M4_refusals() {
        const auto refusal = cell("refusal"), seen = cell("seen");
        TwitchRig other;
        QVERIFY(other.first("ready 8 application " + refusal));
        QCOMPARE(other.at(), "ready on");
        QVERIFY(other.read("ready 9 complete " + refusal));
        QCOMPARE(other.at(), "ready on");
        TwitchRig r;
        QVERIFY(r.sent("ready 7") && r.twitch.elementAnswer(twitchAccepted("8")));
        QVERIFY(r.read("ready 8 application " + refusal));
        QCOMPARE(r.at(), "ready on " + seen);
        QVERIFY(r.read("ready 9 application done"));
        QCOMPARE(r.at(), "ready on " + seen);
        r.model.enter();
        QCOMPARE(r.at(), "ready form");
    }

    // M5: A2 to A7; `then` is the next read.
    void M5_refused_data() {
        table({"answer", "then", "seen"}, R"(
            400 invalid_encoding; 400 invalid_json; 400 invalid_primitive | ready 7 | ready on refused
            413 resource_limit; 431 resource_limit | ready 7 | ready on refused
            401 not_authorized | | absent
            403 not_authorized | | denied refused
            403 not_authorized 1 | | ready off running
            403 not_authorized 1 | ready 7 | ready on refused again
            403 not_authorized; 403 not_authorized 1+1 | ready 7 | ready on refused
            403 not_authorized 1,1; 403 not_authorized 0 | ready 7 | ready on refused
            409 conflict 1 | ready 7 | ready on conflict
            409 conflict | ready 9 application done | ready on conflict
            409 conflict | checking 8 application running | checking running conflict)",
              0);
    }
    void M5_refused() {
        const auto answer = cell("answer"), then = cell("then");
        const auto words = answer.toLatin1().split(' ');
        const int status = words[0].toInt();
        QByteArrayList headers;
        for (const auto &value : words.value(2).split('+'))
            if (!value.isEmpty())
                headers << "X-Subathon-Reauthenticate:  " + value + ' ';
        TwitchRig r;
        QVERIFY(r.sent("ready 7"));
        QVERIFY(r.twitch.elementAnswer(elementsFailure(status, words[1], headers)));
        QCOMPARE(r.twitch.elementOpen(false), status != 401);
        QCOMPARE(r.login.canSignIn(), status == 401);
        QVERIFY(then.isEmpty() || r.read(then));
        QTEST(r.at(), "seen");
        QCOMPARE(r.twitch.elementPosts(), 1);
    }
    // The page is left between the answer and the read after it, or while the server checks: the
    // result waits for the next visit.
    void M5_unseen_data() {
        table({"answer", "then", "seen"}, R"(
            stored | ready 8 application done | checked
            again | ready 7 | refused again
            conflict | ready 9 | conflict)");
    }
    void M5_unseen() {
        const auto answer = cell("answer"), then = cell("then");
        TwitchRig r;
        QVERIFY(r.sent("ready 7"));
        QVERIFY(r.twitch.elementAnswer(answer == u"again"    ? elementsTooOld()
                                       : answer == u"stored" ? twitchAccepted("8")
                                                             : elementsFailure(409, "conflict")));
        QVERIFY(r.twitch.elementOpen(false));
        r.model.dismiss();
        QCOMPARE(r.at(), "ready off running");
        QVERIFY(r.read("checking 8 application running"));
        r.model.dismiss();
        QVERIFY(r.read(then));
        QCOMPARE(r.at(), "ready on " + cell("seen"));
        r.model.dismiss();
        QCOMPARE(r.at(), "ready on");
        QCOMPARE(r.twitch.elementPosts(), 1);
    }

    // M6: A8 to A10. Only the reads tell more, and none of them proves the own command.
    void M6_open_data() {
        table({"status", "body"}, R"(
            302; 404; 429; 500 | {"revision":"8"}
            405; 406; 415 | {"code":"invalid_primitive","correlation_id":null}
            503 | {"code":"unavailable","correlation_id":null}
            503 |
            400 | {"code":"conflict","correlation_id":null}
            413 | {"code":"invalid_json","correlation_id":null}
            431 | {"code":"unavailable","correlation_id":null}
            400 | {"code":"invalid_json"}
            400 | invalid_json
            200 | {"revision":"7"}
            200 | {"revision":"9"}
            200 | {"revision":"08"}
            200 | {"revision":8}
            200 | {"revision":"8","application":"ready"})",
              0);
    }
    void M6_open() {
        const auto answer = reply(cell("status").toInt(), cell("body").toUtf8());
        const std::pair<const char *, const char *> reads[]{
            {"none 7", "none on unsure"},
            {"ready 8 application done", "ready on open"},
            {"checking 8 application running", "checking running open"},
            {"none 900", "none on open"},
            {"missing", "callback_missing open"},
            {"503", "unavailable unread"},
            {"403", "denied unread"},
            {"404", "protocol unread"},
            {"lost", "unavailable unread"}};
        for (const auto &[then, seen] : reads) {
            TwitchRig r;
            QVERIFY(r.sent() && r.twitch.elementAnswer(answer));
            QCOMPARE(r.at(), "none off running");
            QVERIFY(r.twitch.elementOpen(false) && r.read(then));
            QCOMPARE(r.at(), seen);
            r.model.dismiss(); // leaving the page settles nothing
            QCOMPARE(r.at(), seen);
            QVERIFY(r.read("none 7"));
            QCOMPARE(r.at(), "none on unsure");
            QVERIFY(r.read("ready 8 application done")); // the write came late
            QCOMPARE(r.at(), "ready on open");
            QCOMPARE(r.twitch.elementPosts(), 1);
        }
    }
    // No number follows the largest one.
    void M6_largest() {
        for (const auto *next : {"9223372036854775808", "-9223372036854775808"}) {
            TwitchRig r;
            QVERIFY(r.sent("none 9223372036854775807") &&
                    r.twitch.elementAnswer(twitchAccepted(next)));
            QVERIFY(r.read("none 9223372036854775807"));
            QCOMPARE(r.at(), "none on unsure");
        }
    }
    // Only a new entry sends again, at the revision then shown. The doubt stays until then, also
    // when the open form closes because the old write came late.
    void M6_again() {
        TwitchRig r;
        QVERIFY(r.sent() && r.twitch.elementAnswer(unavailable()) && r.read("none 7"));
        r.model.enter();
        QCOMPARE(r.at(), "none form unsure");
        QVERIFY(r.read("ready 8 application done"));
        QCOMPARE(r.at(), "ready on open");
        QVERIFY(r.send() && r.twitch.elementCalls.last() ==
                                twitchBody("8", kId.toLatin1(), kSecret.toLatin1()));
        QVERIFY(r.twitch.elementAnswer(twitchAccepted("9")) && r.read("ready 9 application done"));
        QCOMPARE(r.at(), "ready on checked");
        QCOMPARE(r.twitch.elementPosts(), 2);
    }
    void M6_lost_data() { table({"event"}, "none; status 0; offline; another request", 0); }
    void M6_lost() {
        const auto event = cell("event");
        TwitchRig r;
        QVERIFY(r.sent());
        const auto negotiated = r.server.calls.size();
        const auto offer = r.server.replies;
        if (event == u"offline")
            r.server.replies.clear();
        if (event == u"another request")
            r.connection.transportLost();
        else
            QVERIFY(r.twitch.elementAnswer(event == u"status 0" ? TransportResult(HttpReply{})
                                                                : TransportFailure{}));
        QCOMPARE(r.at(), "unavailable unread");
        QCOMPARE(r.server.calls.size(), negotiated + 1);
        if (event == u"offline") {
            QVERIFY(!r.twitch.elementPending);
            r.server.replies = offer;
            r.reconnect.advance(2s);
        }
        QVERIFY(r.read("none 7"));
        QCOMPARE(r.at(), "none on unsure");
        QCOMPARE(r.twitch.elementPosts(), 1);
    }

    // M7: while a command runs, and until the read after it, a second press does nothing.
    void M7_secondPress() {
        TwitchRig r;
        QVERIFY(r.sent());
        const auto press = [&r] {
            r.model.save(kId, kSecret);
            r.model.enter();
            r.model.save(kId, kSecret);
            r.poll.advance(5s);
        };
        for (const bool command : {true, false}) {
            press();
            QCOMPARE(r.at(), "none off running");
            QVERIFY(r.twitch.elementOpen(command));
            QVERIFY(r.twitch.elementAnswer(
                command ? twitchAccepted("8") : reply(200, twitchSetup("none 8 start running"))));
        }
        press(); // another command runs now, and its state is too old
        QCOMPARE(r.at(), "unavailable");
        QCOMPARE(r.twitch.elementPosts(), 1);
    }
    // With the session or the server the command is forgotten, and its late answer is ignored.
    void M7_lateAnswer_data() {
        QTest::addColumn<bool>("session");
        QTest::addColumn<int>("status"); // 0: no answer
        for (const bool session : {true, false})
            for (int status : {200, 403, 503, 0})
                QTest::addRow("%s %d", session ? "session" : "server", status) << session << status;
    }
    void M7_lateAnswer() {
        QFETCH(bool, session);
        QFETCH(int, status);
        TwitchRig r;
        QVERIFY(r.sent());
        session ? r.login.invalidateSession() : r.model.detach();
        QCOMPARE(r.at(), "absent");
        session ? r.signIn() : r.model.bind(r.connection, r.login, r);
        const auto negotiated = r.server.calls.size();
        QVERIFY(r.twitch.elementLate);
        r.twitch.elementLate(!status ? TransportResult(TransportFailure{})
                                     : reply(status, twitchAccepted("8").body));
        QCOMPARE(r.at(), "");
        QVERIFY(r.twitch.elementOpen(false) && r.server.calls.size() == negotiated);
        QVERIFY(r.read("ready 8 application done"));
        QCOMPARE(r.at(), "ready on");
        QCOMPARE(r.twitch.elementPosts(), 1);
    }
    // Destroyed while the command runs, or by a listener just before it leaves.
    void M7_destroyed() {
        for (const bool before : {false, true}) {
            TwitchRig r;
            r.model.detach();
            auto model = std::make_unique<TwitchSetupModel>(r.poll, [&r] { return r.poll.now(); });
            model->bind(r.connection, r.login, r);
            QVERIFY(r.first("none 7"));
            model->enter();
            QVERIFY(model->open());
            if (before)
                connect(model.get(), &TwitchSetupModel::changed, this, [&] { model.reset(); });
            model->save(kId, kSecret);
            model.reset();
            QCOMPARE(r.twitch.elementPosts(), before ? 0 : 1);
            QCOMPARE(bool(r.twitch.elementLate), !before);
            if (r.twitch.elementLate)
                r.twitch.elementLate(twitchAccepted("8"));
            r.poll.advance(5s);
            QCOMPARE(r.twitch.elementCalls.size(), before ? 1 : 2);
        }
    }
    // The form belongs to the state it was opened for.
    void M7_moved_data() {
        table({"then", "seen"}, R"(
            none 7 | none form
            none 8; callback | none on conflict
            ready 7 | ready on conflict
            none 7 start running | none off running conflict
            checking 8 application running | checking running conflict
            unreadable 7 | unreadable conflict
            missing | callback_missing conflict
            slow; 503 | unavailable form
            403 | denied form
            lost | unavailable
            session | absent)",
              0);
    }
    void M7_moved() {
        const auto then = cell("then"), seen = cell("seen");
        TwitchRig r;
        QVERIFY(r.first("none 7"));
        r.model.enter();
        if (then == u"session")
            r.login.invalidateSession();
        else if (then == u"slow")
            r.poll.advance(3001ms);
        else if (then == u"callback")
            QVERIFY(r.read(reply(200, twitchSetup("none 7").replace("timer.", "other."))));
        else
            QVERIFY(r.read(then));
        QCOMPARE(r.at(), seen);
        r.model.save(kId, kSecret);
        QCOMPARE(r.twitch.elementPosts(), then == u"none 7" ? 1 : 0);
        if (seen.endsWith("form") && then != u"none 7") {
            QVERIFY(r.read("none 7"));
            QCOMPARE(r.at(), "none form");
            r.model.save(kId, kSecret);
            QCOMPARE(r.twitch.elementPosts(), 1);
        }
    }
    // K2 to K4: no property at any change, no message and no later request holds an input or
    // Twitch's address of an attempt.
    void M7_noTrace() {
        messages.clear();
        const auto previous = qInstallMessageHandler(capture);
        const auto restore = qScopeGuard([previous] { qInstallMessageHandler(previous); });
        TwitchRig r;
        int traces = 0, looks = 0;
        connect(&r.model, &TwitchSetupModel::changed, this, [&] {
            QString text = messages.join('\n');
            const auto *meta = r.model.metaObject();
            for (int i = 0; i < meta->propertyCount(); ++i)
                text += QJsonDocument::fromVariant(QVariantList{meta->property(i).read(&r.model)})
                            .toJson();
            traces += text.contains(kId) || text.contains(kSecret) || text.contains("id.twitch.tv");
            ++looks;
        });
        r.signIn();
        QVERIFY(r.read(reply(200, example("twitch-setup-waiting.json"))) && r.read("none 7"));
        const TransportResult answers[]{twitchAccepted(kSecret.toLatin1()), elementsTooOld(),
                                        unavailable(), TransportFailure{}};
        for (const auto &answer : answers) {
            r.model.enter();
            r.model.save(kId, kSecret.repeated(7));
            QVERIFY(r.model.open());
            r.model.save(kId, kSecret);
            QVERIFY(r.twitch.elementOpen(true) && r.twitch.elementCalls.last() == kBody);
            QVERIFY(r.twitch.elementAnswer(answer) && r.read("none 7"));
        }
        QVERIFY(looks > 20 && traces == 0);
        QCOMPARE(r.twitch.elementCalls.count(kBody), 4);
        QCOMPARE(r.twitch.elementPosts(), 4);
    }
};

QTEST_GUILESS_MAIN(DesktopTwitchSetupTests)
#include "desktop_twitch_setup_tests.moc"
