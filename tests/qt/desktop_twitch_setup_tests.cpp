// SPDX-License-Identifier: GPL-3.0-or-later
// #1698: the Twitch application in the desktop program, http-api-twitch-setup-v1. Cases M1-M7 are
// the examples of the pull request, told in the steps of TwitchRig; M8 is the link (#1707) and
// M9-M19 are linking
// (#1702). Every ID, secret and address is made up and never printed.
#include "desktop_twitch_setup_fixture.hpp"

#include <QScopeGuard>
#include <QTest>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using namespace std::chrono_literals;

namespace {

const QString kAddress = "https://timer.example/twitch";

// One row to a line: what is done, what the card says then and how many commands were sent, with
// " | " between them. "; " stands between texts that make a row each with the same end.
void table(const char *text) {
    for (const char *column : {"steps", "seen", "sent"})
        QTest::addColumn<QString>(column);
    for (const auto &line : QString::fromUtf8(text).trimmed().split('\n'))
        for (const auto &steps : line.section('|', 0, 0).split("; "))
            QTest::newRow(qPrintable((steps + line.section('|', 1, 1)).simplified()))
                << steps.trimmed() << line.section('|', 1, 1).trimmed()
                << line.section('|', 2, 2).trimmed();
}
// The text of this row in one column.
QString cell(const char *column) {
    return *static_cast<const QString *>(QTest::qData(column, qMetaTypeId<QString>()));
}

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
    "address":null,"state":"none" | "address":"","state":"waiting"; "address":"x","state":"waiting" | ready 7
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
// What the schema allows, however strange: only the contract's own contradictions count. ATTEMPT is
// Twitch's example address (moc cannot read a raw string with "//").
constexpr auto kValid = R"(
    "address":null,"state":"none" | "address":null,"state":"waiting" | ready 7
    "address":null,"state":"none" | "address":"ATTEMPT","state":"waiting" | ready 7
    "address":null,"state":"none" | "address":null,"state":"expired" | ready 7
    "login":null,"reason":null | "login":"x","reason":"rejected" | ready 7
    "reason":null,"state":"none" | "reason":"refresh_uncertain","state":"linked" | ready 7)";
HttpReply edited(const QString &spec, const QString &from, const QString &to) {
    const auto body = QString::fromUtf8(twitchSetup(spec));
    if (body.count(from) != 1)
        qFatal("nothing to change");
    return reply(200, QString(body).replace(from, to).toUtf8());
}
// Each state of such a table.
QList<HttpReply> editions(const char *text) {
    QList<HttpReply> all;
    for (const auto &line : QString::fromUtf8(text).trimmed().split('\n'))
        for (const auto &to : line.section('|', 1, 1).split("; "))
            all << edited(line.section('|', 2, 2).trimmed(), line.section('|', 0, 0).trimmed(),
                          to.trimmed().replace("ATTEMPT", kAttempt));
    return all;
}

QString withLink(QString steps) {
    const QString parts = "link_again application_changed example_login";
    return steps.replace("LINK", "ready 7 with " + parts)
        .replace("SHOWN", "@ twitch." + QString(parts).replace(" app", " twitch.app"));
}

// The words of the rows about linking. SEND is each of the two commands and KIND its name.
QString atLink(QString steps, bool finish = false) {
    const std::pair<const char *, const char *> words[]{
        {"ASK", "OWN, paste, finish, > accepted 8, CHANGED, = ready ask on link_refused account"},
        {"CHANGED", "ready 8 complete account_changed with linked - example_login"},
        {"OWN", "ready 7 try own"},
        {"USABLE", "# waiting usable linkable"},
        {"HELD", "# waiting linkable, no open"},
        {"GONE", "#, no open"},
        {"SEND", finish ? "paste, finish" : "start"},
        {"KIND", finish ? "complete" : "start"}};
    for (const auto &[word, meaning] : words)
        steps.replace(word, meaning);
    return steps;
}
// ASKED: the button was pressed four minutes after the sign-in.
QString asked(QString steps) {
    return steps.replace("ASKED", "none 7, +120000, none 7, +120000, none 7, enter, = none "
                                  "question on");
}
HttpReply attempted(const QString &address) {
    auto body = QJsonDocument::fromJson(twitchSetup("ready 7")).object();
    body["attempt"] = QJsonObject{{"state", "waiting"}, {"address", address}};
    return reply(200, QJsonDocument(body).toJson());
}

QStringList messages;
void capture(QtMsgType, const QMessageLogContext &, const QString &message) {
    messages.append(message);
}

} // namespace

class DesktopTwitchSetupTests : public QObject {
    Q_OBJECT

    // Plays this row after `before`, and then what comes `after`.
    void play(const QString &before = {}, const QString &after = {}) {
        TwitchRig r;
        r.signIn();
        QCOMPARE(r.play(asked(before + cell("steps"))), cell("seen"));
        QVERIFY(after.isEmpty() || !r.play(after.sliced(2)).startsWith("failed"));
        QCOMPARE(r.twitch.elementPosts(), cell("sent").toInt());
    }
    // The same about linking; a row with SEND or KIND is played with both commands.
    void playLink(const QString &before = {}, const QString &after = {}) {
        const auto steps = before + cell("steps") + after;
        for (const bool finish : {false, true}) {
            TwitchRig r;
            r.signIn();
            QCOMPARE(r.play(atLink(steps, finish)), cell("seen"));
            QCOMPARE(r.twitch.elementPosts(), cell("sent").toInt());
            QVERIFY(steps.contains("open") || r.opened.isEmpty());
        }
    }

  private slots:
    // M1: the three examples of the contract, then every state for 3,001 ms.
    void M1_states_data() {
        table(R"(
            example empty; none 1 | none on
            example linked; example waiting; ready 9223372036854775807 | ready on
            checking 7 application running | checking running
            ready 7 start running | ready off running
            unreadable 7 | unreadable
            unknown 7 | unknown
            missing | callback_missing)");
    }
    void M1_states() {
        const auto seen = cell("seen");
        TwitchRig r;
        QCOMPARE(r.at(), "absent");
        r.signIn();
        QCOMPARE(r.at(), "");
        const auto steps = QString("%1, +999, idle, +1, reading, +2000").arg(cell("steps"));
        QCOMPARE(r.play(steps), seen);
        QCOMPARE(r.model.callback(), seen == u"callback_missing" ? "" : kAddress);
        QCOMPARE(r.play("+1"), "unavailable");
        QCOMPARE(r.model.callback(), "");
        QCOMPARE(r.play(cell("steps")), seen);
        QCOMPARE(r.model.replaces(), seen.startsWith("ready"));
        r.model.enter();
        QCOMPARE(r.model.open(), seen.endsWith(" on"));
        QCOMPARE(r.twitch.elementCalls.size(), 2);
    }

    // M2: no state is shown until the next good read, and an open form cannot be sent.
    void M2_badReads_data() {
        table(R"(
            ready 7, 401, ended | absent | 0
            ready 7, 403, = denied, ready 7; ready 7, 503 unavailable, = unavailable, ready 7 | ready on | 0
            ready 7, 400 invalid_json, = protocol, ready 7 | ready on | 0
            ready 7, 431 resource_limit, = protocol, ready 7 | ready on | 0
            ready 7, 405 invalid_primitive, = protocol, ready 7 | ready on | 0
            ready 7, 406 invalid_primitive, = protocol, ready 7 | ready on | 0
            ready 7, 302, = protocol, ready 7; ready 7, 404, = protocol, ready 7 | ready on | 0
            ready 7, 409, = protocol, ready 7; ready 7, 429, = protocol, ready 7 | ready on | 0
            ready 7, 500, = protocol, ready 7 | ready on | 0
            ready 7, lost, = unavailable, dialled 2, ready 7 | ready on | 0
            ready 7, 0, = unavailable, dialled 2, ready 7 | ready on | 0)");
    }
    void M2_badReads() {
        TwitchRig r;
        r.signIn();
        const auto calls = r.server.calls.size();
        QCOMPARE(r.play(cell("steps")), cell("seen"));
        QCOMPARE(r.twitch.elementPosts(), 0);
        // Only a lost connection is dialled again.
        QCOMPARE(r.server.calls.size() - calls, cell("steps").contains("dialled") ? 1 : 0);
    }
    void M2_invalid() {
        const auto body = twitchSetup("ready 7");
        auto bad = editions(kInvalid);
        bad << edited("ready 7", kAddress, "") << edited("ready 7", '"' + kAddress + '"', "[]")
            << reply(200, body.chopped(1)) << reply(200, body, "text/html") << reply(200, body, "")
            << reply(200, body, "application/json", {"Content-Type: application/json"});
        for (const auto &answer : std::as_const(bad)) {
            for (const QString open : {"", " form"}) {
                TwitchRig r;
                r.signIn();
                r.play(open.isEmpty() ? "ready 7" : "ready 7, enter");
                QVERIFY2(r.read(answer), "No state of the Twitch setup is read");
                QVERIFY2(r.at() == "protocol" + open, answer.body);
                QCOMPARE(r.play("save, ready 7"), open.isEmpty() ? "ready on" : "ready form");
                QCOMPARE(r.twitch.elementPosts(), 0);
            }
        }
    }
    void M2_valid() {
        for (const auto &answer : editions(kValid)) {
            TwitchRig r;
            r.signIn();
            QVERIFY2(r.read(answer), "No state of the Twitch setup is read");
            QVERIFY2(r.at() == "ready on", answer.body);
        }
    }

    // M3: the exact body; the bearer is checked by ElementsPeer.
    void M3_body_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("sent"); // nothing: unusable
        const QString mixed = QStringLiteral("a \"b\\c/\u00fc\u20ac\U0001F600\tb\nc") + QChar(1);
        const QString full(256, 'x'), umlauts(128, u'\u00fc');
        const std::tuple<const char *, QString, QString> rows[]{
            {"one", "x", "x"},
            {"every kind", mixed, mixed},
            {"longest", full, full},
            {"longest of two bytes", umlauts, umlauts},
            {"longest surrounded", " \r\n" + full + "\n ", full},
            {"spaces", "  x x\r\n", "x x"},
            {"empty", "", ""},
            {"only spaces", " \r\n ", ""},
            {"too long", full + 'x', ""},
            {"too long in bytes", umlauts + u'\u00fc', ""}};
        for (const auto &[name, typed, sent] : rows)
            QTest::newRow(name) << typed << sent;
    }
    void M3_body() {
        const auto typed = cell("typed"), sent = cell("sent");
        for (const bool secret : {false, true}) {
            TwitchRig r;
            r.signIn();
            QCOMPARE(r.play("none 4096, enter"), "none form");
            r.model.save(secret ? r.id : typed, secret ? typed : r.secret);
            QCOMPARE(r.at(), sent.isEmpty() ? "none form invalid" : "none off running");
            QCOMPARE(r.twitch.elementPosts(), sent.isEmpty() ? 0 : 1);
            if (sent.isEmpty()) {
                QCOMPARE(r.play("leave"), "none on");
                QCOMPARE(r.twitch.elementPosts(), 0);
                continue;
            }
            const auto &body = r.twitch.elementCalls.last();
            const QJsonObject wanted{{"expected_revision", "4096"},
                                     {"client_id", secret ? r.id : sent},
                                     {"client_secret", secret ? sent : r.secret}};
            QVERIFY(QJsonDocument::fromJson(body).object() == wanted);
            QVERIFY(std::ranges::none_of(body, [](char c) { return c >= 0 && c < ' '; }));
        }
    }
    void M3_example() {
        TwitchRig r;
        r.signIn();
        QCOMPARE(r.play("none 4096, enter"), "none form");
        r.model.save("example-client", "example-value");
        const auto text = twitchBody("4096", "example-client", "example-value");
        QVERIFY(r.twitch.elementCalls.last() == text);
        QVERIFY(QJsonDocument::fromJson(text) ==
                QJsonDocument::fromJson(example("twitch-application-request.json")));
    }
    // From four minutes after the sign-in on the button asks for the password first. A form that is
    // open can still be sent.
    void M3_fourMinutes_data() {
        table(R"(
            none 7, +120000, none 7, +119999, none 7, enter, = none form, none 7, save | none off running | 1
            none 7, +120000, none 7, +120000, none 7, enter, save | none question on | 0
            none 7, +120000, loss, none 7, +120000, none 7, enter, save | none question on | 0
            none 7, +120000, sign-out, sign-in, none 7, +120000, none 7, enter, = none form, none 7, save | none off running | 1)");
    }
    void M3_fourMinutes() { play(); }

    // M4: accepted as revision 8. Only a command of that revision and kind is the own one, and the
    // state can lag behind its result.
    void M4_result_data() {
        table(R"(
            checking 8 application running | checking running | 1
            ready 8 application done; checking 8 application running, ready 8 application done | ready on checked | 1
            none 8 application done | none on checked | 1
            ready 8 application done, ready 8 application done | ready on checked | 1
            404, ready 8 application done; lost, ready 8 application done | ready on checked | 1
            ready 8 application done, 503 | unavailable checked | 1
            ready 8 application done, ready 9 start done | ready on | 1
            503; lost; ready 9 application done, 503 | unavailable | 1
            403 | denied | 1
            ready 9 application done; ready 8 start done | ready on open | 1
            checking 9 application running | checking running open | 1
            none 8; none 7 | none on open | 1
            missing | callback_missing open | 1
            ready 9 application done, ready 8 application done | ready on open | 1
            ready 9 application done, 503, ready 9 application done | ready on open | 1
            ready 8 application store_failed, 503 | unavailable store | 1
            unreadable 8 application credential_unreadable | unreadable refused | 1
            ready 8 application callback_unconfigured, missing | callback_missing refused | 1
            ready 8 application denied, 403 | denied refused | 1
            ready 8 application denied, checking 9 application running | checking running refused denied | 1)");
    }
    void M4_result() {
        for (const QString before : {"none", "ready"})
            play(QString("%1 7, send, > accepted 8, = %1 off running, reading, ").arg(before));
    }
    // Every refusal of the contract. The own one stays although the state is good again; the same
    // of another command is only read.
    void M4_refusals_data() {
        table(R"(
            denied | refused denied
            callback_unconfigured | refused callback_missing
            transport | refused transport
            provider_unclassified; client_mismatch | refused pair
            credential_unreadable | refused unreadable
            store_failed | store
            resource_limit; invalid_input; application_missing; unknown_state | refused
            attempt_expired; authorization_not_completed; stale_application | refused
            clock_unavailable; account_changed; bot_is_broadcaster | refused
            scope_mismatch; grant_unavailable | refused)");
    }
    void M4_refusals() {
        const auto steps =
            QString("ready 6 application %1, = ready on, ready 7 complete %1, = ready on, send, "
                    "> accepted 8, reading, ready 8 application %1, = ready on %2, "
                    "ready 9 application done, = ready on %2, enter");
        TwitchRig r;
        r.signIn();
        QCOMPARE(r.play(steps.arg(cell("steps"), cell("seen"))), "ready form");
    }

    // M5: A2 to A7, then the read after the answer.
    void M5_refused_data() {
        table(R"(
            400 invalid_encoding, reading, ready 7; 400 invalid_json, reading, ready 7 | ready on refused | 1
            400 invalid_primitive, reading, ready 7; 413 resource_limit, reading, ready 7 | ready on refused | 1
            431 resource_limit, reading, ready 7 | ready on refused | 1
            401 not_authorized, ended | absent | 1
            403 not_authorized, reading | denied refused | 1
            403 not_authorized, reading, ready 7; 403 not_authorized 1+1, reading, ready 7 | ready on refused | 1
            403 not_authorized 1,1, reading, ready 7; 403 not_authorized 0, reading, ready 7 | ready on refused | 1
            403 not_authorized 1, reading, = ready off running, ready 7 | ready question on refused | 1
            409 conflict 1, reading, ready 7; 409 conflict, reading, ready 9 application done | ready on conflict | 1
            409 conflict, reading, checking 8 application running | checking running conflict | 1)");
    }
    void M5_refused() { play("ready 7, send, > "); }
    // The page is left between the answer and the read after it, or while the server checks: the
    // result waits for the next visit, and is gone after that.
    void M5_unseen_data() {
        table(R"(
            accepted 8, reading, leave, = ready off running, checking 8 application running, leave, ready 8 application done, = ready on checked, leave | ready on | 1
            403 not_authorized 1, reading, leave, = ready off running, checking 8 application running, leave, ready 9, = ready question on refused, leave | ready on | 1
            409 conflict, reading, leave, = ready off running, checking 8 application running, leave, ready 9, = ready on conflict, leave | ready on | 1)");
    }
    void M5_unseen() { play("ready 7, send, > "); }

    // M6: A8 to A10. Only the reads tell more, and none of them proves the own command.
    void M6_open_data() {
        table(R"(
            302; 404; 429; 500; 503 | {"revision":"8"}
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
            200 | {"revision":"8","application":"ready"})");
    }
    void M6_open() {
        const auto answer = reply(cell("steps").toInt(), cell("seen").toUtf8());
        for (const QString then :
             {"none 7, = none on unsure", "ready 8 application done, = ready on open",
              "checking 8 application running, = checking running open", "none 900, = none on open",
              "missing, = callback_missing open", "503, = unavailable unread",
              "403, = denied unread", "404, = protocol unread", "lost, = unavailable unread"}) {
            TwitchRig r;
            r.signIn();
            QCOMPARE(r.play("none 7, send"), "none off running");
            QVERIFY(r.twitch.elementAnswer(answer));
            // Leaving the page settles nothing, and the write can still come late.
            QCOMPARE(r.play("reading, = none off running, " + then + ", leave, " +
                            then.section(", ", 1) +
                            ", none 7, = none on unsure, ready 8 application done"),
                     "ready on open");
            QCOMPARE(r.twitch.elementPosts(), 1);
        }
    }
    // The connection is lost, no number follows the largest one, and only a new entry sends again,
    // at the revision then shown. The doubt stays until then, also when the open form closes.
    void M6_lost_data() {
        table(R"(
            none 7, send, > lost, = unavailable unread, dialled 2, none 7 | none on unsure | 1
            none 7, send, > 0, = unavailable unread, dialled 2, none 7 | none on unsure | 1
            none 7, send, loss, = unavailable unread, dialled 2, none 7 | none on unsure | 1
            none 7, send, offline, = unavailable unread, idle, online, none 7 | none on unsure | 1
            none 9223372036854775807, send, > accepted 9223372036854775808, none 9223372036854775807 | none on unsure | 1
            none 9223372036854775807, send, > accepted -9223372036854775808, none 9223372036854775807 | none on unsure | 1
            none 7, send, > 503, none 7, enter, = none form unsure, ready 8 application done, = ready on open, send, > accepted 9, ready 9 application done | ready on checked | 2)");
    }
    void M6_lost() { play(); }

    // M7: while a command runs, and until the read after it, a second press does nothing. With the
    // session or the server the command is forgotten, and its late answer is ignored. The form
    // belongs to the state it was opened for; without a current one it waits.
    void M7_session_data() {
        table(R"(
            send, save, enter, save, +5000, = none off running, > accepted 8, save, enter, save, +5000, = none off running, none 8 start running, save, enter, save, = none off running open, +5000 | unavailable | 1
            send, sign-out, = absent, sign-in, late accepted 8, = , reading, dialled 1, ready 8 application done | ready on | 1
            send, sign-out, = absent, sign-in, late 403, = , reading, dialled 1, ready 8 application done | ready on | 1
            send, sign-out, = absent, sign-in, late 503, = , reading, dialled 1, ready 8 application done | ready on | 1
            send, sign-out, = absent, sign-in, late lost, = , reading, dialled 1, ready 8 application done | ready on | 1
            send, detach, = absent, bind, late accepted 8, = , reading, dialled 1, ready 8 application done | ready on | 1
            send, detach, = absent, bind, late 403, = , reading, dialled 1, ready 8 application done | ready on | 1
            send, detach, = absent, bind, late 503, = , reading, dialled 1, ready 8 application done | ready on | 1
            send, detach, = absent, bind, late lost, = , reading, dialled 1, ready 8 application done | ready on | 1
            enter, none 7, = none form, save | none off running | 1
            enter, none 8, save | none on conflict | 0
            enter, ready 7, save | ready on conflict | 0
            enter, none 7 start running, save | none off running conflict | 0
            enter, checking 8 application running, save | checking running conflict | 0
            enter, unreadable 7, save | unreadable conflict | 0
            enter, missing, save | callback_missing conflict | 0
            enter, +3001, = unavailable form, save, none 7, = none form, save | none off running | 1
            enter, 503, = unavailable form, save, none 7, = none form, save | none off running | 1
            enter, 403, = denied form, save, none 7, = none form, save | none off running | 1
            enter, lost, save | unavailable | 0
            enter, sign-out, save | absent | 0)");
    }
    void M7_session() { play("none 7, "); }
    void M7_otherAddress() {
        TwitchRig r;
        r.signIn();
        QCOMPARE(r.play("none 7, enter"), "none form");
        QVERIFY(r.read(edited("none 7", "timer.example", "other.example")));
        QCOMPARE(r.at(), "none on conflict");
    }
    // Destroyed while the command runs, or by a listener just before it leaves.
    void M7_destroyed() {
        for (const bool before : {false, true}) {
            TwitchRig r;
            r.model.detach();
            auto model = std::make_unique<TwitchSetupModel>(r.poll, [&r] { return r.poll.now(); });
            model->bind(r.connection, r.login, r);
            r.signIn();
            QVERIFY(r.read("none 7"));
            model->enter();
            QVERIFY(model->open());
            if (before)
                connect(model.get(), &TwitchSetupModel::changed, this, [&] { model.reset(); });
            model->save(r.id, r.secret);
            model.reset();
            QCOMPARE(r.twitch.elementPosts(), before ? 0 : 1);
            QCOMPARE(r.step("late accepted 8"), !before);
            r.poll.advance(5s);
            QCOMPARE(r.twitch.elementCalls.size(), before ? 1 : 2);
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
            for (const auto &trace :
                 {r.id, r.secret, QStringLiteral("id.twitch.tv"), QString(8, 'p')})
                traces += text.contains(trace);
            ++looks;
        });
        r.signIn();
        QCOMPARE(r.play("example waiting, none 7"), "none on");
        for (const QString &answer : {"accepted " + r.secret, QString("403 not_authorized 1"),
                                      QString("503"), QString("lost")}) {
            r.model.enter();
            r.model.save(r.id, r.secret.repeated(7));
            QVERIFY(r.model.open());
            QVERIFY(!r.play("save, > " + answer + ", none 7").startsWith("failed"));
            QCOMPARE(r.model.confirming(), answer.startsWith("403"));
            QVERIFY(!r.model.confirming() || r.play("password, none 7") == u"none form");
        }
        QVERIFY(looks > 20 && traces == 0);
        const auto body = twitchBody("7", r.id.toLatin1(), r.secret.toLatin1());
        QCOMPARE(r.twitch.elementCalls.count(body), 4);
        QCOMPARE(r.twitch.elementPosts(), 4);
    }

    // M8 (#1707): the link exactly as the last good read has it. Every combination is legal.
    void M8_combinations() {
        const std::pair<QString, QString> states[]{{"none", "twitch.unlinked"},
                                                   {"linked", "provider.linked"},
                                                   {"link_again", "twitch.link_again"},
                                                   {"unverified", "twitch.unverified"},
                                                   {"uncertain", "twitch.uncertain"}},
            reasons[]{{"-", ""},
                      {"rejected", "twitch.rejected"},
                      {"application_changed", "twitch.application_changed"},
                      {"refresh_uncertain", "twitch.refresh_uncertain"}},
            logins[]{{"-", ""}, {"example_login", "example_login"}};
        for (const auto &[state, stateId] : states)
            for (const auto &[reason, reasonId] : reasons)
                for (const auto &[login, shown] : logins) {
                    TwitchRig r;
                    r.signIn();
                    const auto spec = QStringList{"ready 7 with", state, reason, login}.join(' ');
                    QCOMPARE(r.play(spec), "ready on");
                    QCOMPARE(r.model.property("linkId").toString(), stateId);
                    QCOMPARE(r.model.property("reasonId").toString(), reasonId);
                    QCOMPARE(r.model.property("linkLogin").toString(), shown);
                    QCOMPARE(r.twitch.elementPosts(), 0);
                }
    }
    // It goes with the facts it came with. LINK is a read with all three parts, SHOWN these parts.
    void M8_lifetime_data() {
        table(R"(
            LINK, SHOWN, enter, ready 7 with linked - -, @ provider.linked, = ready form, ready 7 with unverified rejected other_login, @ twitch.unverified twitch.rejected other_login | ready form | 0
            LINK, +1000, reading, +2000, = ready on, SHOWN, +1, @ | unavailable | 0
            ready 7 start running with link_again application_changed example_login, +1000, reading, +2000, = ready off running, SHOWN, +1, @ | unavailable | 0
            LINK, send, SHOWN, +5000, = ready off running, SHOWN, > accepted 8, reading, +5000, = ready off running, SHOWN, ready 8 application done, @ twitch.unlinked | ready on checked | 1
            LINK, send, SHOWN, > 403, reading, @, = denied refused, ready 7 with linked - -, @ provider.linked | ready on refused | 1
            LINK, send, > 403 not_authorized 1, reading, = ready off running, SHOWN, ready 7 with linked - -, @ provider.linked | ready question on refused | 1
            LINK, SHOWN, missing, @ | callback_missing | 0
            LINK, SHOWN, 403, @ | denied | 0
            LINK, SHOWN, 503, @ | unavailable | 0
            LINK, SHOWN, +1000, reading, offline, @, = unavailable, online, @, late example linked, @, = unavailable, ready 7, @ twitch.unlinked | ready on | 0
            LINK, SHOWN, 401, @, = absent, ended, sign-in, @, = , ready 7, @ twitch.unlinked | ready on | 0
            LINK, SHOWN, +1000, reading, sign-out, @, = absent, sign-in, late example linked, @, = , ready 7, @ twitch.unlinked | ready on | 0
            LINK, SHOWN, +1000, reading, detach, @, = absent, bind, late example linked, @, = , ready 7, @ twitch.unlinked | ready on | 0)");
    }
    void M8_lifetime() {
        TwitchRig r;
        r.signIn();
        QCOMPARE(r.play(withLink(cell("steps"))), cell("seen"));
        QCOMPARE(r.twitch.elementPosts(), cell("sent").toInt());
    }
    void M8_invalid() {
        for (const auto &answer : editions(kInvalid)) {
            TwitchRig r;
            r.signIn();
            QCOMPARE(r.play(withLink("LINK, SHOWN")), "ready on");
            QVERIFY(r.read(answer));
            QVERIFY2(r.at() == "protocol" && r.link().isEmpty(), answer.body);
        }
    }

    // M9 (#1702): the attempt in words, and what can be done, in every state of the application.
    void M9_attempt() {
        const std::pair<QString, QString> attempts[]{{" try own", "waiting usable"},
                                                     {" try other", "other"},
                                                     {" try expired", "expired"},
                                                     {"", ""}};
        for (const QString state : {"ready 7", "ready 7 start running", "none 7", "unreadable 7",
                                    "checking 7 application running", "unknown 7"})
            for (const auto &[attempt, word] : attempts) {
                TwitchRig r;
                r.signIn();
                QVERIFY(r.read(state + attempt));
                const auto seen = word + (state.startsWith("ready") ? " linkable" : "");
                QCOMPARE(r.attempt(), seen.trimmed());
                QCOMPARE(r.play("missing, #"), "callback_missing");
                QVERIFY(r.twitch.elementPosts() == 0 && r.opened.isEmpty());
            }
    }

    // M10: only Twitch's own address counts. With any other the whole read is unusable.
    void M10_address() {
        const QString start = "https://id.twitch.tv/oauth2/authorize?", whole = start + "a=b";
        const QStringList good{kAttempt, start + "a=b%3A%2F", start + "a=\"b\""};
        QStringList bad{"x", start, start.chopped(1), "http" + whole.mid(5),
                        "HTTPS" + whole.mid(5)};
        for (const char *host : {"id.twitch.example", "id.twitch.tv.example", "id.twitch.tv:443",
                                 "user@id.twitch.tv", "twitch.tv"})
            bad << QString(whole).replace("id.twitch.tv", host);
        for (const char16_t c : {u'#', u'\\', u' ', u'\n', u'\x1f', u'\x7f', u'\u00fc'})
            bad << whole + c << start + c + "a=b";
        for (const auto &address : good + bad) {
            const bool usable = good.contains(address);
            TwitchRig r;
            r.signIn();
            QCOMPARE(r.play(atLink("OWN, USABLE")), "ready on");
            QVERIFY(r.read(attempted(address)));
            QCOMPARE(r.at(), usable ? "ready on" : "protocol");
            QCOMPARE(r.attempt(), usable ? "waiting usable linkable" : "");
            QVERIFY(r.model.attemptAddress() == (usable ? address : QString()));
            r.model.openAttempt();
            // A QUrl holds a quote only in this spelling.
            const auto shown = QString(address).replace('"', "%22");
            QVERIFY(r.opened == (usable ? QStringList{shown} : QStringList()));
        }
    }

    // M11: the address goes with the facts and before every own command.
    void M11_lifetime_data() {
        table(R"(
            OWN, USABLE, +1000, reading, +2000, USABLE, open, +1, GONE; OWN, USABLE, +3001, GONE | unavailable | 0
            OWN, USABLE, 503, GONE; OWN, USABLE, lost, GONE; OWN, USABLE, offline, GONE | unavailable | 0
            OWN, USABLE, 404, GONE | protocol | 0
            OWN, USABLE, 403, GONE | denied | 0
            OWN, USABLE, 401, GONE; OWN, USABLE, sign-out, GONE; OWN, USABLE, withdrawn, GONE; OWN, USABLE, detach, GONE | absent | 0
            OWN, open, ready 8 start done try own2, USABLE, open, open | ready on | 0
            OWN, open, ready 8 start running try own, USABLE, open | ready off running | 0
            OWN, USABLE, SEND, HELD, +5000, HELD, > accepted 8, reading, HELD, ready 8 KIND running try own, USABLE, open | ready off running | 1
            OWN, USABLE, SEND, > accepted 8, 503, GONE | unavailable | 1
            OWN, USABLE, send, HELD, +5000, HELD, > accepted 8, reading, HELD, ready 8 application done try own, USABLE, open | ready on checked | 1)");
    }
    void M11_lifetime() { playLink(); }

    // M12: a start needs only a ready application and current facts, no recent sign-in.
    void M12_start_data() {
        table(R"(
            ready 4097, start, no start, +5000, no start; ready 7, +300000, ready 7, start | ready off running | 1
            OWN, start; ready 7 try other, start; ready 7 try expired, start | ready off running | 1
            ready 7, start, > accepted 8, reading, no start, ready 8 start done try own, USABLE | ready on | 1
            none 7, no start | none on | 0
            unreadable 7, no start | unreadable | 0
            missing, no start | callback_missing | 0
            ready 7 start running, no start | ready off running | 0
            ready 7, 503, no start; ready 7, +3001, no start | unavailable | 0
            ready 7, enter, no start | ready form | 0)");
    }
    void M12_start() { playLink(); }

    // M13: the exact bodies. Only the spaces around the pasted text go.
    void M13_finish_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("sent"); // nothing: unusable
        const QString start = "https://timer.example/twitch?code=";
        const auto mixed = start + "a \"b\\c\tb\nc" + QChar(1) + u'\u00fc' + "?#d",
                   full = start + QString(2048 - start.size(), 'x'),
                   umlauts = start + QString((2048 - start.size()) / 2, u'\u00fc');
        const std::tuple<const char *, QString, QString> rows[]{
            {"example", kPasted, kPasted},
            {"surrounded", " \r\n" + kPasted + "\t\n ", kPasted},
            {"every kind", mixed, mixed},
            {"longest", full, full},
            {"longest of two bytes", umlauts, umlauts},
            {"empty", "", ""},
            {"only spaces", " \r\n ", ""},
            {"no question mark", "https://timer.example/twitch", ""},
            {"too long", full + 'x', ""},
            {"too long in bytes", umlauts + 'x', ""}};
        for (const auto &[name, typed, sent] : rows)
            QTest::newRow(name) << typed << sent;
    }
    void M13_finish() {
        const auto typed = cell("typed"), sent = cell("sent");
        TwitchRig r;
        r.signIn();
        QCOMPARE(r.play("ready 4098 try own, paste"), "ready paste on");
        r.model.finish(typed);
        QCOMPARE(r.at(), sent.isEmpty() ? "ready paste on invalid_address" : "ready off running");
        QCOMPARE(r.twitch.elementPosts(), sent.isEmpty() ? 0 : 1);
        if (sent.isEmpty())
            return;
        const auto &body = r.twitch.elementCalls.last();
        const QJsonObject wanted{{"expected_revision", "4098"}, {"address", sent}};
        QVERIFY(QJsonDocument::fromJson(body).object() == wanted);
        QVERIFY(r.twitchKinds.last() == TwitchRequest::Complete);
        QVERIFY(std::ranges::none_of(body, [](char c) { return c >= 0 && c < ' '; }));
    }
    void M13_examples() {
        TwitchRig r;
        r.signIn();
        QCOMPARE(r.play("ready 4097, start, > accepted 4098, ready 4098 start done try own, paste, "
                        "finish"),
                 "ready off running");
        const auto parsed = [](const QByteArray &body) { return QJsonDocument::fromJson(body); };
        const auto &calls = r.twitch.elementCalls;
        QVERIFY(parsed(calls[1]) == parsed(example("twitch-link-start-request.json")));
        QVERIFY(parsed(calls[3]) == parsed(example("twitch-link-complete-request.json")));
    }

    // M14: refused before the command counted, then the read after the answer.
    void M14_refused_data() {
        table(R"(
            400 invalid_encoding, reading, ready 7; 400 invalid_json, reading, ready 7 | ready on link_refused | 1
            400 invalid_primitive, reading, ready 7; 413 resource_limit, reading, ready 7 | ready on link_refused | 1
            431 resource_limit, reading, ready 7 | ready on link_refused | 1
            401 not_authorized, ended | absent | 1
            403 not_authorized, reading, GONE; 403 not_authorized 1, reading, GONE | denied link_refused | 1
            403 not_authorized, reading, ready 7; 403 not_authorized 1, reading, ready 7 | ready on link_refused | 1
            409 conflict, reading, = ready off running, ready 8 KIND done | ready on link_conflict | 1)");
    }
    void M14_refused() { playLink("OWN, SEND, > "); }

    // M15: unconfirmed. Only the reads tell more, and none of them proves the own command.
    void M15_open_data() { M6_open_data(); }
    void M15_open() {
        const auto answer = reply(cell("steps").toInt(), cell("seen").toUtf8());
        for (const bool finish : {false, true})
            for (const QString then :
                 {"ready 7, = ready on link_unsure", "ready 8 KIND done, = ready on link_open",
                  "ready 900, = ready on link_open", "missing, = callback_missing link_open",
                  "503, = unavailable unread", "403, = denied unread", "404, = protocol unread"}) {
                TwitchRig r;
                r.signIn();
                QCOMPARE(r.play(atLink("OWN, SEND", finish)), "ready off running");
                QVERIFY(r.twitch.elementAnswer(answer));
                QCOMPARE(r.play(atLink("reading, = ready off running, " + then + ", leave, " +
                                           then.section(", ", 1) +
                                           ", ready 7, = ready on link_unsure, ready 8 KIND done",
                                       finish)),
                         "ready on link_open");
                QCOMPARE(r.twitch.elementPosts(), 1);
            }
    }
    void M15_lost_data() {
        table(R"(
            > lost, = unavailable unread, dialled 2, ready 7; > 0, = unavailable unread, dialled 2, ready 7 | ready on link_unsure | 1
            loss, = unavailable unread, dialled 2, ready 7 | ready on link_unsure | 1
            offline, = unavailable unread, idle, online, ready 7 | ready on link_unsure | 1)");
    }
    void M15_lost() { playLink("OWN, SEND, "); }

    // M16: every refusal of the contract. The own one stays; the same of another is only read.
    void M16_named_data() {
        table(R"(
            denied; resource_limit; invalid_input; clock_unavailable; grant_unavailable | link_refused
            unknown_state | link_refused attempt
            attempt_expired | link_refused expired
            authorization_not_completed | link_refused unfinished
            stale_application | link_refused stale
            transport | link_refused transport
            provider_unclassified; client_mismatch; scope_mismatch | link_refused provider
            account_changed | link_refused account
            bot_is_broadcaster | link_refused bot
            callback_unconfigured | link_refused callback_missing
            application_missing | link_refused none
            credential_unreadable | link_refused unreadable
            store_failed | link_store)");
    }
    void M16_named() {
        for (const bool finish : {false, true}) {
            const auto asks = finish && cell("steps") == u"account_changed" ? "ask " : "";
            TwitchRig r;
            r.signIn();
            const auto steps =
                QString("ready 6 KIND %1, = ready on, OWN, SEND, > accepted 8, "
                        "reading, ready 8 KIND running, = ready off running, ready 8 "
                        "KIND %1, = ready %3on %2, ready 9 application done")
                    .arg(cell("steps"), cell("seen"), asks);
            QCOMPARE(r.play(atLink(steps, finish)), "ready on " + cell("seen"));
        }
    }
    void M16_result_data() {
        table(R"(
            ready 8 KIND done; 503, ready 8 KIND done; lost, ready 8 KIND done | ready on | 1
            ready 8 application done; ready 9 KIND done; ready 7; ready 9 KIND transport | ready on link_open | 1
            ready 9 KIND done, ready 8 KIND done; ready 9 KIND done, 503, ready 8 KIND done | ready on link_open | 1
            none 8 KIND application_missing | none on link_refused | 1
            unreadable 8 KIND credential_unreadable | unreadable link_refused | 1
            ready 8 KIND callback_unconfigured, missing | callback_missing link_refused | 1
            ready 8 KIND attempt_expired try expired, # expired linkable | ready on link_refused | 1
            ready 8 KIND transport, leave | ready on | 1)");
    }
    void M16_result() { playLink("OWN, SEND, > accepted 8, reading, "); }

    // M17: the form for the pasted address belongs to what it was opened for.
    void M17_paste_data() {
        table(R"(
            OWN, paste, # waiting usable, OWN, ready 7 try own2, enter, paste, no start, no replace | ready paste on | 0
            OWN, enter, paste, no finish | ready form | 0
            ready 7 try other, paste, no finish; ready 7 try expired, paste, no finish; ready 7, paste, no finish | ready on | 0
            none 7 try own, paste, no finish | none on | 0
            ready 7 start running try own, paste, no finish | ready off running | 0
            OWN, paste, ready 8 try own, no finish; OWN, paste, ready 7 try other, no finish | ready on conflict | 0
            OWN, paste, ready 7 try expired, no finish; OWN, paste, ready 7, no finish | ready on conflict | 0
            OWN, paste, none 7 try own, no finish | none on conflict | 0
            OWN, paste, missing, no finish | callback_missing conflict | 0
            OWN, paste, ready 7 start running try own, no finish | ready off running conflict | 0
            OWN, start, > 503, OWN, paste, ready 8 start done try other, no finish | ready on link_open conflict | 1
            OWN, start, > 503, OWN, paste, ready 8 start done try own2, no finish | ready on link_open conflict | 1
            OWN, start, > 503, OWN, enter, ready 8 start done try other, save | ready on link_open conflict | 1
            OWN, send, > 503, OWN, paste, ready 8 application done try other, no finish | ready on open conflict | 1
            OWN, paste, +3001, = unavailable paste off, no finish, OWN, = ready paste on, finish | ready off running | 1
            OWN, paste, 503, = unavailable paste off, no finish, OWN, = ready paste on, finish | ready off running | 1
            OWN, paste, 403, = denied paste off, no finish, OWN, = ready paste on, finish | ready off running | 1
            OWN, paste, loss, no finish | unavailable | 0
            OWN, paste, sign-out, no finish | absent | 0
            OWN, paste, leave, no finish | ready on | 0)");
    }
    void M17_paste() { playLink(); }

    // M18: another account replaces the linked one only after the question.
    void M18_question_data() {
        table(R"(
            ASK, enter, paste, no start, no finish, CHANGED, #, replace, no replace, > accepted 9, reading, ready 9 start done try own, = ready on, start | ready off running | 3
            CHANGED, no replace | ready on | 0
            OWN, paste, finish, > 503, CHANGED, no replace | ready on link_open | 1
            OWN, start, > accepted 8, ready 8 start account_changed, no replace | ready on link_refused account | 1
            OWN, paste, finish, leave, > accepted 8, leave, CHANGED | ready ask on link_refused account | 1
            ASK, leave, no replace, start | ready off running | 2
            ASK, 503, = unavailable ask off link_refused account, no replace, CHANGED, replace | ready off running | 2
            ASK, ready 9 start done with linked - example_login, no replace | ready on link_refused account | 1
            ASK, none 8 complete account_changed with linked - example_login, no replace | none on link_refused account | 1
            ASK, ready 8 complete account_changed with linked - other_login, no replace | ready on link_refused account | 1
            ASK, ready 8 complete account_changed, no replace | ready on link_refused account | 1
            ASK, missing, no replace | callback_missing link_refused account | 1
            ASK, loss, no replace | unavailable link_refused account | 1
            ASK, sign-out, no replace | absent | 1)");
    }
    void M18_question() { playLink(); }
    void M18_otherAddress() {
        for (const bool ask : {false, true}) {
            TwitchRig r;
            r.signIn();
            QCOMPARE(
                r.play(atLink(ask ? "ASK" : "OWN, paste, = ready paste on")).section(' ', 1, 1),
                ask ? "ask" : "paste");
            QVERIFY(r.read(edited(atLink(ask ? "CHANGED" : "OWN"), "timer.", "other.")));
            QCOMPARE(r.at(), ask ? "ready on link_refused account" : "ready on conflict");
        }
    }

    // M19: with the session or the server a command is forgotten, and its late answer is ignored.
    void M19_late_data() {
        table(R"(
            sign-out, = absent, sign-in, late accepted 8; detach, = absent, bind, late accepted 8 | ready on | 1
            sign-out, = absent, sign-in, late 403; detach, = absent, bind, late 403 | ready on | 1
            sign-out, = absent, sign-in, late 503; detach, = absent, bind, late 503 | ready on | 1
            sign-out, = absent, sign-in, late lost; detach, = absent, bind, late lost | ready on | 1)");
    }
    void M19_late() {
        playLink("OWN, SEND, ", ", GONE, = , reading, dialled 1, ready 8 complete account_changed");
    }
    void M19_destroyed() {
        for (const bool finish : {false, true}) {
            TwitchRig r;
            r.model.detach();
            auto model = std::make_unique<TwitchSetupModel>(r.poll, [&r] { return r.poll.now(); });
            model->bind(r.connection, r.login, r, &r);
            r.signIn();
            QVERIFY(r.read("ready 7 try own"));
            QVERIFY(model->attemptUsable());
            model->paste();
            finish ? model->finish(kPasted) : (model->dismiss(), model->start());
            QCOMPARE(r.twitch.elementPosts(), 1);
            model.reset();
            QVERIFY(r.step("late accepted 8"));
            r.poll.advance(5s);
            QVERIFY(r.twitch.elementCalls.size() == 2 && r.opened.isEmpty());
        }
    }
    // No property at any change, no message and no later request holds one of the two addresses.
    void M19_noTrace() {
        messages.clear();
        const auto previous = qInstallMessageHandler(capture);
        const auto restore = qScopeGuard([previous] { qInstallMessageHandler(previous); });
        TwitchRig r;
        int traces = 0, usable = 0;
        connect(&r.model, &TwitchSetupModel::changed, this, [&] {
            QString text = messages.join('\n');
            const auto *meta = r.model.metaObject();
            for (int i = 0; i < meta->propertyCount(); ++i)
                text += QJsonDocument::fromVariant(QVariantList{meta->property(i).read(&r.model)})
                            .toJson();
            traces += text.contains("id.twitch.tv") || text.contains("code=example");
            usable += r.model.attemptUsable();
        });
        r.signIn();
        for (const QString answer : {"accepted 8", "403 not_authorized 1", "503", "lost"})
            for (const bool finish : {false, true}) {
                QCOMPARE(r.play(atLink("ready 7, OWN, USABLE, open")).section(' ', 0, 1),
                         "ready on");
                r.model.paste();
                r.model.finish(kPasted.repeated(50));
                QCOMPARE(r.at().section(' ', -1), "invalid_address");
                r.model.dismiss();
                const auto steps = "SEND, no open, > " + answer + ", ready 8 KIND done, leave";
                QVERIFY(!r.play(atLink(steps, finish)).startsWith("failed"));
            }
        QVERIFY(usable > 20 && traces == 0);
        const auto address = kPasted.toLatin1();
        QCOMPARE(r.twitch.elementCalls.count(finishBody("7", address)), 4);
        QCOMPARE(r.twitch.elementPosts(), 8);
        QCOMPARE(r.twitch.elementCalls.join().count("id.twitch.tv"), 0);
        QCOMPARE(r.twitch.elementCalls.join().count(address), 4);
    }

    // #1723. V1 to V5 are K1 to K5 of the StreamElements token for this card, whose form opens with
    // the read after the password.
    void V1_V5_way_data() {
        table(R"(
            ASKED, save, password, = , reading, none 7, = none form, save | none off running | 1
            none 7, send, > 403 not_authorized 1, none 7, = none question on refused, save, password, = , reading, none 7, = none form, none 7, save | none off running | 2
            ASKED, password, = , reading, checking 8 application running, = checking running, ready 8 application done, = ready form, save | ready off running | 1)");
    }
    void V1_V5_way() { play(); }
    void V2_outcomes_data() {
        table(R"(
            password 403 | none question on confirm.refused | 0
            password 503 | none question on confirm.unavailable | 0
            password lost | none question on confirm.lost | 0
            password empty | none question on | 0
            password 503, = none question on confirm.unavailable, password empty | none question on confirm.unavailable | 0
            password lost, = none question on confirm.lost, password empty | none question on confirm.lost | 0
            password long, = none question on confirm.refused, password unusable | none question on confirm.lost | 0)");
    }
    void V2_outcomes() {
        play("ASKED, ", ", password, none 7, = none form, leave, enter, = none form");
    }
    void V3_closes_data() {
        table(R"(
            leave | none on | 0
            loss | unavailable | 0
            log-out; 401; detach | absent | 0
            unreadable 7 | unreadable | 0
            renew, = , reading, none 7 | none on | 0)");
    }
    void V3_closes() { play("ASKED, ", ", no password"); }
    void V4_stays_data() {
        table(R"(
            ASKED | ready question on | 1
            ASKED, +3001, = unavailable question off, no password | ready question on | 1
            ASKED, checking 8 application running, = checking question off running, no password | ready question on | 1)");
    }
    void V4_stays() {
        TwitchRig r;
        r.signIn();
        const auto between = r.play(asked(cell("steps")));
        QVERIFY2(!between.startsWith("failed"), qPrintable(between));
        QVERIFY(r.read(edited("ready 8", "timer.", "other.")));
        QCOMPARE(r.at(), cell("seen"));
        QCOMPARE(r.play("ready 9, = ready question on, password, ready 9, save"),
                 "ready off running");
        QCOMPARE(r.twitch.elementPosts(), cell("sent").toInt());
    }
    // V6: with the session its attempt has ended. V7: one editor at a time. V8: a start that is on
    // its way stays, and so does the present session after a 401 for it.
    void V6_V8_data() {
        table(R"(
            OWN, USABLE, +1000, reading, renew, GONE, = , reading, late ready 7 try own, GONE, ready 7 try other, # other linkable | ready on | 0
            OWN, paste, renew, GONE, = paste off, reading, ready 7 try other | ready on conflict | 0
            OWN, +120000, OWN, +120000, OWN, paste, enter, = ready paste on, leave, enter, = ready question on, paste, no start, no replace, no finish | ready question on | 0
            OWN, USABLE, start, HELD, renew, # other linkable, no open, = ready off running, > accepted 8, reading, ready 8 start done try other, # other linkable | ready on | 1
            ready 7, start, renew, > 401, reading, = ready off running, ready 7 | ready on link_unsure | 1)");
    }
    void V6_V8() { playLink(); }
};

QTEST_GUILESS_MAIN(DesktopTwitchSetupTests)
#include "desktop_twitch_setup_tests.moc"
