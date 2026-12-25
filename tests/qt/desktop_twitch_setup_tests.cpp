// SPDX-License-Identifier: GPL-3.0-or-later
// #1698: the Twitch application in the desktop program, http-api-twitch-setup-v1. Cases M1-M7 are
// the examples of the pull request, told in the steps of TwitchRig; M8 is the link (#1707). Every
// ID and secret is made up and never printed.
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
                          to.trimmed());
    return all;
}

QString withLink(QString steps) {
    const QString parts = "link_again application_changed example_login";
    return steps.replace("LINK", "ready 7 with " + parts)
        .replace("SHOWN", "@ twitch." + QString(parts).replace(" app", " twitch.app"));
}

QStringList messages;
void capture(QtMsgType, const QMessageLogContext &, const QString &message) {
    messages.append(message);
}

} // namespace

class DesktopTwitchSetupTests : public QObject {
    Q_OBJECT

    // Plays this row after `before`.
    void play(const QString &before = {}) {
        TwitchRig r;
        r.signIn();
        QCOMPARE(r.play(before + cell("steps")), cell("seen"));
        QCOMPARE(r.twitch.elementPosts(), cell("sent").toInt());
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
    // From four minutes after the sign-in on no form opens. One that is open can still be sent.
    void M3_fourMinutes_data() {
        table(R"(
            none 7, +120000, none 7, +119999, none 7, enter, = none form, none 7, save | none off running | 1
            none 7, +120000, none 7, +120000, none 7, enter, save | none on again | 0
            none 7, +120000, loss, none 7, +120000, none 7, enter, save | none on again | 0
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
            403 not_authorized 1, reading, = ready off running, ready 7 | ready on refused again | 1
            409 conflict 1, reading, ready 7; 409 conflict, reading, ready 9 application done | ready on conflict | 1
            409 conflict, reading, checking 8 application running | checking running conflict | 1)");
    }
    void M5_refused() { play("ready 7, send, > "); }
    // The page is left between the answer and the read after it, or while the server checks: the
    // result waits for the next visit, and is gone after that.
    void M5_unseen_data() {
        table(R"(
            accepted 8, reading, leave, = ready off running, checking 8 application running, leave, ready 8 application done, = ready on checked, leave | ready on | 1
            403 not_authorized 1, reading, leave, = ready off running, checking 8 application running, leave, ready 9, = ready on refused again, leave | ready on | 1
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
            for (const auto &trace : {r.id, r.secret, QStringLiteral("id.twitch.tv")})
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
            LINK, send, > 403 not_authorized 1, reading, = ready off running, SHOWN, ready 7 with linked - -, @ provider.linked | ready on refused again | 1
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
};

QTEST_GUILESS_MAIN(DesktopTwitchSetupTests)
#include "desktop_twitch_setup_tests.moc"
