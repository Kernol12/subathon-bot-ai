// SPDX-License-Identifier: GPL-3.0-or-later
// #1653: the StreamElements token in the desktop program, http-api-streamelements-setup-v1. Rows
// M01-M14 are the examples table of the pull request. Every token is made up and never printed.
#include "desktop_elements_fixture.hpp"
#include "desktop_sign_out_fixture.hpp"

#include <QScopeGuard>
#include <QTest>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using namespace std::chrono_literals;

namespace {

const QString kToken(40, 'x');

// Rows of texts under these columns, each named after its texts.
void table(std::initializer_list<const char *> columns, const QList<QStringList> &rows) {
    for (const auto *column : columns)
        QTest::addColumn<QString>(column);
    for (const auto &row : rows) {
        auto &data = QTest::newRow(qPrintable(row.join(", ").left(60)));
        for (const auto &text : row)
            data << text;
    }
}

// The text of this row in one column.
QString cell(const char *column) {
    return *static_cast<const QString *>(QTest::qData(column, qMetaTypeId<QString>()));
}

// Without a channel only revision 1 and "unknown" are valid.
const std::pair<const char *, QByteArray> kNoChannel[]{
    {"no channel, revision 7", R"({"configured":false,"revision":"7","token":"unknown"})"},
    {"no channel, stored", R"({"configured":false,"revision":"1","token":"stored"})"},
    {"no channel, both", R"({"configured":false,"revision":"7","token":"stored"})"}};

QStringList messages;
void capture(QtMsgType, const QMessageLogContext &, const QString &message) {
    messages.append(message);
}

} // namespace

class DesktopElementsTests : public QObject {
    Q_OBJECT

  private slots:
    // A10, A11: the server's state in words, for 3,001 ms.
    void M01_states_data() {
        table({"spec", "seen"}, {{"none 1", "none on"},
                                 {"stored 9223372036854775807", "stored on"},
                                 {"unknown 7", "unknown on"},
                                 {"unreadable 7", "unreadable"},
                                 {"channel", "channel"}});
    }
    void M01_states() {
        QFETCH(QString, spec);
        QFETCH(QString, seen);
        ElementsRig r;
        QCOMPARE(r.at(), "absent");
        r.signIn();
        QCOMPARE(r.at(), "");
        QVERIFY(r.read(spec));
        r.poll.advance(999ms);
        QVERIFY(!r.elementPending);
        r.poll.advance(1ms);
        QVERIFY(r.elementOpen(false));
        r.poll.advance(2s);
        QCOMPARE(r.at(), seen);
        r.poll.advance(1ms);
        QCOMPARE(r.at(), "unavailable");
        QVERIFY(r.read(spec));
        QCOMPARE(r.at(), seen);
        QCOMPARE(r.elementCalls.size(), 2);
    }

    // A3 and A12 to A14: no state is shown until the next good read.
    void M02_badReads_data() {
        QTest::addColumn<int>("status"); // -1: no answer
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("seen");
        const auto good = elementsState("none 7").body;
        QTest::newRow("401") << 401 << QByteArray() << "absent";
        QTest::newRow("403") << 403 << QByteArray() << "denied";
        QTest::newRow("503") << 503 << example("failure-unavailable.json") << "unavailable";
        for (int status : {-1, 0, 302, 400, 404, 409, 429, 500})
            QTest::addRow("%d", status)
                << status << good << (status < 1 ? "unavailable" : "protocol");
        const std::pair<const char *, QByteArray> bodies[]{
            {"missing", R"({"configured":true,"revision":"7"})"},
            {"additional", R"({"configured":true,"revision":"7","token":"none","note":""})"},
            {"twice", R"({"configured":true,"revision":"7","revision":"7","token":"none"})"},
            {"revision 0", elementsState("none 0").body},
            {"revision 01", elementsState("none 01").body},
            {"too large", elementsState("none 9223372036854775808").body},
            {"number", R"({"configured":true,"revision":7,"token":"none"})"},
            {"unknown word", elementsState("linked 7").body},
            {"other type", R"({"configured":"true","revision":"7","token":"none"})"}};
        for (const auto &[name, body] : bodies)
            QTest::newRow(name) << 200 << body << "protocol";
        for (const auto &[name, body] : kNoChannel)
            QTest::newRow(name) << 200 << body << "protocol";
    }
    void M02_badReads() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QString, seen);
        ElementsRig r;
        QVERIFY(r.first("stored 7"));
        const auto negotiated = r.server.calls.size();
        QVERIFY(r.read(status < 0 ? TransportResult(TransportFailure{}) : reply(status, body)));
        QCOMPARE(r.at(), seen);
        QCOMPARE(r.server.calls.size(), negotiated + (status < 1 ? 1 : 0));
        QCOMPARE(r.login.canSignIn(), status == 401);
        if (status == 401)
            return;
        QVERIFY(r.read("stored 7"));
        QCOMPARE(r.at(), "stored on");
    }

    // The exact body; the bearer is checked by ElementsPeer.
    void M03_body() {
        const std::pair<QString, QByteArray> tokens[]{{kToken, kToken.toLatin1()},
                                                      {"!\"x\\/~", "!\\\"x\\\\/~"},
                                                      {"  " + kToken + " \r\n", kToken.toLatin1()},
                                                      {QString(2048, 'x'), QByteArray(2048, 'x')}};
        for (const auto &[typed, wire] : tokens) {
            ElementsRig r;
            QVERIFY(r.sent("none 4096", typed));
            QVERIFY(r.elementCalls.last() == elementsBody("4096", wire));
        }
    }

    void M04_unusable_data() {
        QTest::addColumn<QString>("typed");
        QTest::newRow("empty") << "";
        QTest::newRow("space") << "xx xx";
        QTest::newRow("umlaut") << QStringLiteral("xx\u00fcxx");
        QTest::newRow("control character") << "xx\x7Fxx";
        QTest::newRow("too long") << QString(2049, 'x');
    }
    void M04_unusable() {
        QFETCH(QString, typed);
        ElementsRig r;
        QVERIFY(r.first("none 7"));
        r.model.enter();
        QCOMPARE(r.at(), "none form");
        r.model.save(typed);
        QCOMPARE(r.at(), "none form invalid");
        r.model.dismiss();
        QCOMPARE(r.at(), "none on");
        QCOMPARE(r.elementPosts(), 0);
    }

    // A1: stored, and the state is read at once. How long the message stays.
    void M05_saved() {
        ElementsRig r;
        const auto save = [&r](const QByteArray &next) {
            return r.send() && r.elementAnswer(elementsStored(next)) && r.elementOpen(false);
        };
        QVERIFY(r.first("none 7") && save("8") && r.read("stored 8"));
        QCOMPARE(r.at(), "stored on saved");
        QVERIFY(r.read("stored 8"));
        QCOMPARE(r.at(), "stored on saved");
        QVERIFY(r.read("stored 9"));
        QCOMPARE(r.at(), "stored on");
        QVERIFY(save("10") && r.read(unavailable()));
        QCOMPARE(r.at(), "unavailable saved");
        QVERIFY(r.read("stored 10"));
        QCOMPARE(r.at(), "stored on saved");
        r.model.enter();
        QCOMPARE(r.at(), "stored form");
        r.model.dismiss();
        QVERIFY(save("11") && r.read("stored 11"));
        r.model.dismiss(); // leaving the page
        QCOMPARE(r.at(), "stored on");
        QCOMPARE(r.elementPosts(), 3);
    }

    // A2 to A4 and A6; `then` is the next read.
    void M06_refused_data() {
        table({"answer", "then", "seen"}, {{"400 invalid_encoding", "none 7", "none on refused"},
                                           {"400 invalid_json", "none 7", "none on refused"},
                                           {"400 invalid_primitive", "none 7", "none on refused"},
                                           {"413 resource_limit", "none 7", "none on refused"},
                                           {"431 resource_limit", "none 7", "none on refused"},
                                           {"401 not_authorized", "", "absent"},
                                           {"403 not_authorized", "", "denied refused"},
                                           {"403 not_authorized", "none 7", "none on refused"},
                                           {"403 not_authorized", "stored 7", "stored on refused"},
                                           {"409 conflict", "stored 9", "stored on elsewhere"},
                                           {"409 conflict", "unreadable 7", "unreadable"}});
    }
    void M06_refused() {
        QFETCH(QString, answer);
        QFETCH(QString, then);
        const int status = answer.section(' ', 0, 0).toInt();
        ElementsRig r;
        QVERIFY(r.sent());
        QCOMPARE(r.at(), "none off running");
        QVERIFY(r.elementAnswer(elementsFailure(status, answer.section(' ', 1).toLatin1())));
        QCOMPARE(r.elementOpen(false), status != 401);
        QCOMPARE(r.login.canSignIn(), status == 401);
        QVERIFY(then.isEmpty() || r.read(then));
        QTEST(r.at(), "seen");
        QCOMPARE(r.elementPosts(), 1);
    }

    // The page is left between the answer and the read after it: the result waits for the next
    // visit.
    void M06_unseen_data() {
        table({"answer", "then", "seen"}, {{"too old", "stored 7", "stored question on refused"},
                                           {"denied", "stored 7", "stored on refused"},
                                           {"stored", "stored 8", "stored on saved"},
                                           {"conflict", "stored 9", "stored on elsewhere"}});
    }
    void M06_unseen() {
        QFETCH(QString, answer);
        QFETCH(QString, then);
        ElementsRig r;
        QVERIFY(r.sent("stored 7"));
        QVERIFY(r.elementAnswer(answer == u"too old"  ? elementsTooOld()
                                : answer == u"denied" ? elementsFailure(403, "not_authorized")
                                : answer == u"stored" ? elementsStored("8")
                                                      : elementsFailure(409, "conflict")));
        QVERIFY(r.elementOpen(false));
        r.model.dismiss();
        QCOMPARE(r.at(), answer == u"denied" ? "denied refused" : "stored off running");
        QVERIFY(r.read(then));
        QTEST(r.at(), "seen");
        r.model.dismiss();
        QCOMPARE(r.at(), "stored on");
        QCOMPARE(r.elementPosts(), 1);
    }

    // A5: only a 403 with exactly one header of the value 1 asks for the password.
    void M07_tooOld_data() {
        table({"status", "values", "seen"}, {{"403", "1", "none question on refused"},
                                             {"403", "1|1", "none on refused"},
                                             {"403", "1, 1", "none on refused"},
                                             {"403", "0", "none on refused"},
                                             {"409", "1", "none on elsewhere"}});
    }
    void M07_tooOld() {
        QFETCH(QString, status);
        QFETCH(QString, values);
        QByteArrayList headers;
        for (const auto &value : values.split('|'))
            headers << "X-Subathon-Reauthenticate: " + value.toLatin1();
        ElementsRig r;
        QVERIFY(r.sent());
        QVERIFY(r.elementAnswer(elementsFailure(status.toInt(), "not_authorized", headers)));
        QVERIFY(r.read("none 7"));
        QTEST(r.at(), "seen");
        const bool asks = r.model.confirming();
        r.model.enter();
        QCOMPARE(r.at(), asks ? "none question on refused" : "none form");
        QVERIFY(!asks || r.password());
        QCOMPARE(r.at(), "none form");
        QCOMPARE(r.elementPosts(), 1);
    }

    // A7 and A9: only the reads tell more, B1 to B4.
    void M08_open_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        const auto stored = elementsStored("8").body;
        for (int status : {302, 404, 405, 415, 429, 500, 503})
            QTest::addRow("%d", status) << status << stored;
        QTest::newRow("503 other") << 503 << example("failure-outcome-unknown.json");
        QTest::newRow("400 other") << 400 << elementsFailure(400, "conflict").body;
        QTest::newRow("same revision") << 200 << elementsStored("7").body;
        QTest::newRow("revision after") << 200 << elementsStored("9").body;
        QTest::newRow("leading zero") << 200 << elementsStored("08").body;
        QTest::newRow("number") << 200 << QByteArray(R"({"revision":8})");
        QTest::newRow("additional") << 200 << QByteArray(R"({"revision":"8","token":"stored"})");
    }
    void M08_open() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        const std::pair<TransportResult, const char *> reads[]{
            {elementsState("none 7"), "none on unsure"},
            {elementsState("stored 8"), "stored on open"},
            {elementsState("none 8"), "none on open"},
            {elementsState("none 900"), "none on open"},
            {unavailable(), "unavailable unread"},
            {reply(403, {}), "denied unread"},
            {reply(200, "{}"), "protocol unread"},
            {TransportFailure{}, "unavailable unread"}};
        for (const auto &[then, seen] : reads) {
            ElementsRig r;
            QVERIFY(r.sent() && r.elementAnswer(reply(status, body)));
            QCOMPARE(r.at(), "none off running");
            QVERIFY(r.elementOpen(false) && r.read(then));
            QCOMPARE(r.at(), seen);
            r.model.dismiss(); // leaving the page settles nothing
            QCOMPARE(r.at(), seen);
            QVERIFY(r.read("none 7"));
            QCOMPARE(r.at(), "none on unsure");
            QVERIFY(r.read("stored 8")); // the write came late
            QCOMPARE(r.at(), "stored on open");
            QCOMPARE(r.elementPosts(), 1);
        }
    }
    // B10: a new command has the revision then shown. Until it is sent the old doubt stays, also
    // when the open form closes because the old write came late: nobody else is blamed for it.
    void M08_again() {
        ElementsRig r;
        QVERIFY(r.sent() && r.elementAnswer(unavailable()) && r.read("none 7"));
        r.model.enter();
        QCOMPARE(r.at(), "none form unsure");
        QVERIFY(r.read("stored 8"));
        QCOMPARE(r.at(), "stored on open");
        QVERIFY(r.send() && r.elementCalls.last() == elementsBody("8", kToken.toLatin1()));
        QVERIFY(r.elementAnswer(elementsStored("9")) && r.read("stored 9"));
        QCOMPARE(r.at(), "stored on saved");
        QCOMPARE(r.elementPosts(), 2);
    }

    // A8: the connection is given up once, and the reads after it judge the command.
    void M09_lost_data() {
        table({"event"}, {{"no answer"}, {"status 0"}, {"offline"}, {"lost by another request"}});
    }
    void M09_lost() {
        QFETCH(QString, event);
        ElementsRig r;
        QVERIFY(r.sent());
        const auto negotiated = r.server.calls.size();
        const auto offer = r.server.replies;
        if (event == u"offline")
            r.server.replies.clear();
        if (event == u"lost by another request")
            r.connection.transportLost();
        else
            QVERIFY(r.elementAnswer(event == u"status 0" ? TransportResult(HttpReply{})
                                                         : TransportFailure{}));
        QCOMPARE(r.at(), "unavailable unread");
        QCOMPARE(r.server.calls.size(), negotiated + 1);
        if (event == u"offline") {
            QVERIFY(!r.elementPending);
            r.server.replies = offer;
            r.reconnect.advance(2s);
        }
        QVERIFY(r.read("none 7"));
        QCOMPARE(r.at(), "none on unsure");
        QVERIFY(r.read("stored 8"));
        QCOMPARE(r.at(), "stored on open");
        QCOMPARE(r.elementPosts(), 1);
    }

    // B9: while one command runs, and until the read after it, a second press does nothing.
    void M10_secondPress() {
        ElementsRig r;
        QVERIFY(r.sent());
        for (const bool command : {true, false}) {
            r.model.save(kToken);
            r.model.enter();
            r.model.save(kToken);
            r.poll.advance(5s);
            QCOMPARE(r.at(), "none off running");
            QVERIFY(r.elementOpen(command) && r.elementAnswer(unavailable()));
        }
        QCOMPARE(r.at(), "unavailable unread");
        QCOMPARE(r.elementPosts(), 1);
    }

    // B7, B8: with the session the command is forgotten, and its late answer changes nothing.
    void M11_lateAnswer_data() {
        QTest::addColumn<bool>("session");
        QTest::addColumn<int>("status"); // 0: no answer
        for (const bool session : {true, false})
            for (int status : {200, 403, 503, 0})
                QTest::addRow("%s %d", session ? "session" : "server", status) << session << status;
    }
    void M11_lateAnswer() {
        QFETCH(bool, session);
        QFETCH(int, status);
        ElementsRig r;
        QVERIFY(r.sent());
        session ? r.login.invalidateSession() : r.model.detach();
        QCOMPARE(r.at(), "absent");
        session ? r.signIn() : r.model.bind(r.connection, r.login, r);
        const auto negotiated = r.server.calls.size();
        QVERIFY(r.elementLate);
        r.elementLate(!status ? TransportResult(TransportFailure{})
                              : reply(status, elementsStored("8").body));
        QCOMPARE(r.at(), "");
        QVERIFY(r.elementOpen(false) && r.server.calls.size() == negotiated);
        QVERIFY(r.read("stored 8"));
        QCOMPARE(r.at(), "stored on");
        QCOMPARE(r.elementPosts(), 1);
    }
    // Destroyed while the command runs, or by a listener just before it leaves.
    void M11_destroyed() {
        for (const bool before : {false, true}) {
            ElementsRig r;
            r.model.detach();
            auto model =
                std::make_unique<ElementsSetupModel>(r.poll, [&r] { return r.poll.now(); });
            model->bind(r.connection, r.login, r);
            QVERIFY(r.first("none 7"));
            model->enter();
            QVERIFY(model->open());
            if (before)
                connect(model.get(), &ElementsSetupModel::changed, this, [&] { model.reset(); });
            model->save(kToken);
            model.reset();
            QCOMPARE(r.elementPosts(), before ? 0 : 1);
            QCOMPARE(bool(r.elementLate), !before);
            if (r.elementLate)
                r.elementLate(elementsStored("8"));
            r.poll.advance(5s);
            QCOMPARE(r.elementCalls.size(), before ? 1 : 2);
        }
    }

    // From four minutes after the sign-in on the button asks for the password first.
    void M12_fourMinutes_data() {
        table({"age", "between", "seen"}, {{"239999", "", "none form"},
                                           {"240000", "", "none question on"},
                                           {"240000", "loss", "none question on"},
                                           {"240000", "sign-in", "none form"}});
    }
    void M12_fourMinutes() {
        QFETCH(QString, age);
        QFETCH(QString, between);
        QFETCH(QString, seen);
        ElementsRig r;
        QVERIFY(r.first("none 7"));
        r.poll.advance(2min);
        if (between == u"loss")
            r.connection.transportLost();
        if (between == u"sign-in") {
            r.login.invalidateSession();
            r.signIn();
        }
        QVERIFY(r.read("none 7"));
        r.poll.advance(std::chrono::milliseconds(age.toInt()) - 2min);
        QVERIFY(r.read("none 7"));
        r.model.enter();
        QCOMPARE(r.at(), seen);
        r.model.save(kToken);
        QCOMPARE(r.elementPosts(), seen == u"none form" ? 1 : 0);
    }

    // K2, K3: no property at any change, no message and no later request holds the token.
    void M13_noTrace() {
        messages.clear();
        const auto previous = qInstallMessageHandler(capture);
        const auto restore = qScopeGuard([previous] { qInstallMessageHandler(previous); });
        ElementsRig r;
        int traces = 0, looks = 0;
        connect(&r.model, &ElementsSetupModel::changed, this, [&] {
            QString text = messages.join('\n');
            const auto *meta = r.model.metaObject();
            for (int i = 0; i < meta->propertyCount(); ++i)
                text += QJsonDocument::fromVariant(QVariantList{meta->property(i).read(&r.model)})
                            .toJson();
            traces += text.contains(kToken);
            ++looks;
        });
        QVERIFY(r.first("none 7"));
        const auto token = kToken.toLatin1();
        const TransportResult answers[]{elementsStored(token), elementsTooOld(), unavailable(),
                                        TransportFailure{}};
        for (const auto &answer : answers) {
            r.model.enter();
            r.model.save(kToken + ' ' + kToken);
            QVERIFY(r.model.open());
            r.model.save(kToken);
            QVERIFY(r.elementOpen(true) && r.elementCalls.last() == elementsBody("7", token));
            QVERIFY(r.elementAnswer(answer) && r.read("none 7"));
            QCOMPARE(r.model.confirming(), &answer == &answers[1]);
            QVERIFY(!r.model.confirming() || r.password());
        }
        QVERIFY(looks > 20 && traces == 0);
        QCOMPARE(r.elementCalls.count(elementsBody("7", token)), 4);
        QCOMPARE(r.elementPosts(), 4);
    }

    // The form belongs to the state it was opened for.
    void M14_moved_data() {
        table({"then", "seen"}, {{"none 7", "none form"},
                                 {"stored 8", "stored on elsewhere"},
                                 {"unreadable 8", "unreadable"},
                                 {"unreadable 7", "unreadable"},
                                 {"channel", "channel elsewhere"},
                                 {"503", "unavailable form"},
                                 {"loss", "unavailable"},
                                 {"session", "absent"}});
    }
    void M14_moved() {
        QFETCH(QString, then);
        ElementsRig r;
        QVERIFY(r.first("none 7"));
        r.model.enter();
        if (then == u"loss")
            r.connection.transportLost();
        else if (then == u"session")
            r.login.invalidateSession();
        else
            QVERIFY(then == u"503" ? r.read(unavailable()) : r.read(then));
        QTEST(r.at(), "seen");
        r.model.save(kToken);
        QCOMPARE(r.elementPosts(), then == u"none 7" ? 1 : 0);
    }
    // An invalid state says nothing about the one that the form was opened for.
    void M14_noChannel_data() {
        QTest::addColumn<QByteArray>("body");
        for (const auto &[name, body] : kNoChannel)
            QTest::newRow(name) << body;
    }
    void M14_noChannel() {
        QFETCH(QByteArray, body);
        ElementsRig r;
        QVERIFY(r.first("none 7"));
        r.model.enter();
        QVERIFY(r.read(reply(200, body)));
        QCOMPARE(r.at(), "protocol form");
        r.model.save(kToken);
        QCOMPARE(r.elementPosts(), 0);
        QVERIFY(r.read("none 7"));
        QCOMPARE(r.at(), "none form");
    }

    // #1723. K1: the button asks for the password in place of the form, which then opens empty.
    void K1_button() {
        ElementsRig r;
        QCOMPARE(r.ask(), "none question on");
        r.model.save(kToken);
        QCOMPARE(r.elementPosts(), 0);
        QVERIFY(r.password());
        QCOMPARE(r.at(), "none form");
        r.model.save(kToken);
        QCOMPARE(r.elementPosts(), 1);
        QVERIFY(r.elementOpen(true) &&
                r.elementCalls.last() == elementsBody("7", kToken.toLatin1()));
    }

    // K2: the question stays with a message, except after an empty password alone. "empty" and
    // "long" are never sent, and "empty" changes nothing.
    void K2_outcomes_data() {
        table({"answer", "seen"}, {{"403", "refused"},
                                   {"503", "unavailable"},
                                   {"lost", "lost"},
                                   {"empty", ""},
                                   {"503, empty", "unavailable, unavailable"},
                                   {"lost, empty", "lost, lost"},
                                   {"long, unusable", "refused, lost"}});
    }
    void K2_outcomes() {
        const auto answers = cell("answer").split(", "), seen = cell("seen").split(", ");
        ElementsRig r;
        QCOMPARE(r.ask(), "none question on");
        for (int i = 0; i < answers.size(); ++i) {
            const int size = answers[i] == u"empty" ? 0 : answers[i] == u"long" ? 1025 : 8;
            QCOMPARE(r.password(size == 8 ? answers[i] : "400", QString(size, 'p')), size == 8);
            QCOMPARE(r.at(), "none question on" + (seen[i].isEmpty() ? "" : " confirm." + seen[i]));
        }
        QCOMPARE(r.login.authorizationValue(), timerAuthorization());
        QVERIFY(r.password());
        QCOMPARE(r.at(), "none form");
        QCOMPARE(r.elementPosts(), 0);
    }

    // K3: closed without a message of its own and without a request.
    void K3_closes_data() {
        table({"event", "seen"}, {{"cancel", "none on"},
                                  {"loss", "unavailable"},
                                  {"sign-out", "absent"},
                                  {"401", "absent"},
                                  {"detach", "absent"},
                                  {"unreadable", "unreadable"},
                                  {"other card", "none on"}});
    }
    void K3_closes() {
        const auto event = cell("event");
        SignOutPeer peer;
        ElementsRig r;
        QCOMPARE(r.ask(), "none question on");
        if (event == u"cancel")
            r.model.dismiss();
        if (event == u"loss")
            r.connection.transportLost();
        if (event == u"sign-out") {
            r.login.bindSignOut(peer);
            r.login.signOut();
            QVERIFY(peer.answerSignOut(peer.signOutReply(200)));
        }
        if (event == u"401")
            QVERIFY(r.read(reply(401, {})));
        if (event == u"detach")
            r.model.detach();
        if (event == u"unreadable")
            QVERIFY(r.read("unreadable 7"));
        if (event == u"other card")
            QVERIFY(r.renew());
        QCOMPARE(r.at(), cell("seen"));
        QVERIFY(!r.password());
        QCOMPARE(r.at(), cell("seen"));
        r.model.enter();
        QCOMPARE(r.model.open(), event == u"other card");
    }

    // K4: it is not bound to a state. The form takes the present one.
    void K4_stays_data() { table({"between"}, {{"another revision"}, {"no read for 3,001 ms"}}); }
    void K4_stays() {
        ElementsRig r;
        QCOMPARE(r.ask(), "none question on");
        if (cell("between").startsWith("no")) {
            r.poll.advance(3001ms);
            QCOMPARE(r.at(), "unavailable question off");
            QVERIFY(!r.password("403"));
            QCOMPARE(r.at(), "unavailable question off");
        }
        QVERIFY(r.read("stored 8"));
        QCOMPARE(r.at(), "stored question on");
        QVERIFY(r.password());
        QCOMPARE(r.at(), "stored form");
        r.model.save(kToken);
        QVERIFY(r.elementCalls.last() == elementsBody("8", kToken.toLatin1()));
    }

    // K5: the same question after a refused save. The program never repeats the save.
    void K5_refusedSave() {
        ElementsRig r;
        QVERIFY(r.sent() && r.elementAnswer(elementsTooOld()) && r.read("none 7"));
        QCOMPARE(r.at(), "none question on refused");
        QVERIFY(r.password());
        QCOMPARE(r.at(), "none form");
        QVERIFY(r.read("none 7"));
        QCOMPARE(r.elementPosts(), 1);
        r.model.save(kToken);
        QVERIFY(r.elementOpen(true) && r.elementPosts() == 2);
    }

    void K6_signingOut() {
        SignOutPeer peer;
        ElementsRig r;
        QCOMPARE(r.ask(), "none question on");
        r.login.bindSignOut(peer);
        r.login.signOut();
        QVERIFY(!r.password("403"));
        QCOMPARE(r.at(), "none question on confirm.unavailable");
        QVERIFY(peer.answerSignOut(peer.signOutReply(200)));
    }

    // K7: the refusal of a save that was sent before the password asks once more.
    void K7_lateRefusal() {
        ElementsRig r;
        QVERIFY(r.sent());
        QVERIFY2(r.renew(), "No second sign-in");
        QVERIFY(r.elementAnswer(elementsTooOld()) && r.read("none 7"));
        QCOMPARE(r.at(), "none question on refused");
        QVERIFY(r.password());
        QCOMPARE(r.at(), "none form");
        QCOMPARE(r.elementPosts(), 1);
    }

    // K8: a 401 for a read of the earlier session does not end the present one.
    void K8_lateDenial() {
        SignOutPeer peer;
        ElementsRig r;
        r.login.bindSignOut(peer);
        QVERIFY(r.first("none 7"));
        r.poll.advance(1s);
        QVERIFY(r.elementOpen(false));
        QVERIFY2(r.renew(), "No second sign-in");
        QVERIFY(r.elementAnswer(reply(401, {})));
        QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
        QVERIFY(r.login.authorizationValue() == bearerAgain());
        QCOMPARE(r.at(), "none on");
        QCOMPARE(peer.signOuts, 0);
        QVERIFY(r.read("none 7")); // with the second token
        QCOMPARE(r.at(), "none on");
        QVERIFY(r.read(reply(401, {})));
        QCOMPARE(r.login.state(), LoginModel::State::SignedOut);
    }
};

QTEST_GUILESS_MAIN(DesktopElementsTests)
#include "desktop_elements_tests.moc"
