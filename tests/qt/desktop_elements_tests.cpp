// SPDX-License-Identifier: GPL-3.0-or-later
// #1653: the StreamElements token in the desktop program, http-api-streamelements-setup-v1. Rows
// M01-M14 are the examples table of the pull request, D01-D08 those of #1817, the check of a token
// and the save of its channel. Every token is made up and never printed.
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
// The same, each row for every `request` that ElementsRig::sent can leave on its way.
void every(std::initializer_list<const char *> columns, const QList<QStringList> &rows) {
    for (const auto *column : columns)
        QTest::addColumn<QString>(column);
    QTest::addColumn<int>("request");
    for (const auto &row : rows)
        for (int request = 1; request <= 4; ++request) {
            auto &data = QTest::addRow("%d %s", request, qPrintable(row.join(", ").left(60)));
            for (const auto &text : row)
                data << text;
            data << request;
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
                                 {"channel", "channel on"}});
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

    // The exact bodies; the bearer is checked by ElementsPeer.
    void M03_body() {
        const std::pair<QString, QByteArray> tokens[]{{"!", "!"},
                                                      {kToken, kToken.toLatin1()},
                                                      {"!\"x\\/~", "!\\\"x\\\\/~"},
                                                      {"  " + kToken + " \r\n", kToken.toLatin1()},
                                                      {QString(2048, 'x'), QByteArray(2048, 'x')}};
        for (const auto &[typed, wire] : tokens) {
            ElementsRig r;
            QVERIFY(r.first("none 4096"));
            r.type(typed);
            QCOMPARE(r.posts(wire), "token");
            QVERIFY(r.answer("pending a") && r.answer("accepted A A 4096"));
            QVERIFY(r.elementOpen(true));
            QCOMPARE(r.posts(wire), "token, check a, save A 4096");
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
        const auto save = [&r](const QString &next) {
            return r.send() && r.answer("stored " + next) && r.elementOpen(false);
        };
        QVERIFY(r.first("none 7") && save("8") && r.read("stored 8"));
        QCOMPARE(r.at(), "stored on saved id A");
        QVERIFY(r.read("stored 8"));
        QCOMPARE(r.at(), "stored on saved id A");
        QVERIFY(r.read("stored 9"));
        QCOMPARE(r.at(), "stored on");
        QVERIFY(save("10") && r.read(unavailable()));
        QCOMPARE(r.at(), "unavailable saved");
        QVERIFY(r.read("stored 10"));
        QCOMPARE(r.at(), "stored on saved id A");
        r.model.enter();
        QCOMPARE(r.at(), "stored form");
        r.model.dismiss();
        QVERIFY(save("11") && r.read("stored 11"));
        r.model.dismiss(); // leaving the page
        QCOMPARE(r.at(), "stored on");
        QCOMPARE(r.elementPosts(), 12);
    }

    // A2 to A4 and A6; `then` is the next read.
    void M06_refused_data() {
        every({"answer", "then", "seen"}, {{"400 invalid_encoding", "none 7", "none on refused"},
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
        QFETCH(int, request);
        const int status = answer.section(' ', 0, 0).toInt();
        ElementsRig r;
        QVERIFY(r.sent("none 7", request));
        QCOMPARE(r.at(), request > 2 ? "none off running id A" : "none off running");
        QVERIFY(r.answer(answer));
        QCOMPARE(r.elementOpen(false), status != 401);
        QCOMPARE(r.login.canSignIn(), status == 401);
        QVERIFY(then.isEmpty() || r.read(then));
        QTEST(r.at(), "seen");
        QCOMPARE(r.elementPosts(), request);
    }

    // The page is left between the answer and the read after it: the result waits for the next
    // visit.
    void M06_unseen_data() {
        table({"answer", "then", "seen"}, {{"again", "stored 7", "stored question on refused"},
                                           {"403 not_authorized", "stored 7", "stored on refused"},
                                           {"stored 8", "stored 8", "stored on saved id A"},
                                           {"409 conflict", "stored 9", "stored on elsewhere"}});
    }
    void M06_unseen() {
        QFETCH(QString, answer);
        QFETCH(QString, then);
        ElementsRig r;
        QVERIFY(r.sent("stored 7"));
        QVERIFY(r.answer(answer) && r.elementOpen(false));
        r.model.dismiss();
        QCOMPARE(r.at(), answer.startsWith("403") ? "denied refused"
                         : answer == u"stored 8"  ? "stored off running id A"
                                                  : "stored off running");
        QVERIFY(r.read(then));
        QTEST(r.at(), "seen");
        r.model.dismiss();
        QCOMPARE(r.at(), "stored on");
        QCOMPARE(r.elementPosts(), 4);
    }

    // A5: only a 403 with exactly one header of the value 1 asks for the password.
    void M07_tooOld_data() {
        every({"status", "values", "seen"}, {{"403", "1", "none question on refused"},
                                             {"403", "1|1", "none on refused"},
                                             {"403", "1, 1", "none on refused"},
                                             {"403", "0", "none on refused"},
                                             {"409", "1", "none on elsewhere"}});
    }
    void M07_tooOld() {
        QFETCH(QString, status);
        QFETCH(QString, values);
        QFETCH(int, request);
        QByteArrayList headers;
        for (const auto &value : values.split('|'))
            headers << "X-Subathon-Reauthenticate: " + value.toLatin1();
        ElementsRig r;
        QVERIFY(r.sent("none 7", request));
        QVERIFY(r.elementAnswer(elementsFailure(status.toInt(), "not_authorized", headers)));
        QVERIFY(r.read("none 7"));
        QTEST(r.at(), "seen");
        const bool asks = r.model.confirming();
        r.model.enter();
        QCOMPARE(r.at(), asks ? "none question on refused" : "none form");
        QVERIFY(!asks || r.password());
        QCOMPARE(r.at(), "none form");
        QCOMPARE(r.elementPosts(), request);
    }

    // A7 and A9: only the reads tell more, B1 to B4.
    void M08_open_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        const QByteArray stored = R"({"state":"stored","revision":"8"})";
        for (int status : {302, 404, 405, 406, 413, 415, 429, 431, 500, 503})
            QTest::addRow("%d", status) << status << stored;
        QTest::newRow("503 other") << 503 << example("failure-outcome-unknown.json");
        QTest::newRow("400 other") << 400 << elementsFailure(400, "conflict").body;
        QTest::newRow("same revision") << 200 << elementsStored("7").body;
        QTest::newRow("revision after") << 200 << elementsStored("9").body;
        QTest::newRow("leading zero") << 200 << elementsStored("08").body;
        QTest::newRow("number") << 200 << QByteArray(R"({"revision":8})");
        QTest::newRow("additional") << 200 << QByteArray(R"({"revision":"8","token":"stored"})");
        for (const char *body :
             {R"({"state":"stored","revision":"7"})", R"({"state":"stored","revision":"9"})",
              R"({"state":"stored","revision":"08"})", R"({"state":"stored","revision":8})",
              R"({"state":"stored","revision":"8","token":"stored"})"})
            QTest::newRow(body) << 200 << QByteArray(body);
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
            QCOMPARE(r.elementPosts(), 4);
        }
    }
    // #1817: before the save it is certain that nothing is stored, and at its token it is not.
    void M08_before_data() {
        M08_open_data();
        QTest::newRow("misplaced") << 200 << std::get<HttpReply>(elementsCheck("stored 8")).body;
    }
    void M08_before() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        for (const int request : {1, 2, 3}) {
            ElementsRig r;
            QVERIFY(r.sent("none 7", request) && r.elementAnswer(reply(status, body)));
            QVERIFY(r.elementOpen(false) && r.read("none 7"));
            QCOMPARE(r.at(), request < 3 ? "none on failed" : "none on unsure");
            QCOMPARE(r.elementPosts(), request);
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
        QVERIFY(r.send() && r.answer("stored 9") && r.read("stored 9"));
        QCOMPARE(r.at(), "stored on saved id A");
        QCOMPARE(r.elementPosts(), 8);
    }

    // A8: the connection is given up once, and the reads after it judge the command.
    void M09_lost_data() {
        every({"event"}, {{"no answer"}, {"status 0"}, {"offline"}, {"lost by another request"}});
    }
    void M09_lost() {
        QFETCH(QString, event);
        QFETCH(int, request);
        const QString said = request > 2 ? "unread unsure open" : "failed failed failed";
        ElementsRig r;
        QVERIFY(r.sent("none 7", request));
        const auto negotiated = r.server.calls.size();
        const auto offer = r.server.replies;
        if (event == u"offline")
            r.server.replies.clear();
        if (event == u"lost by another request")
            r.connection.transportLost();
        else
            QVERIFY(r.elementAnswer(event == u"status 0" ? TransportResult(HttpReply{})
                                                         : TransportFailure{}));
        QCOMPARE(r.at(), "unavailable " + said.section(' ', 0, 0));
        QCOMPARE(r.server.calls.size(), negotiated + 1);
        if (event == u"offline") {
            QVERIFY(!r.elementPending);
            r.server.replies = offer;
            r.reconnect.advance(2s);
        }
        QVERIFY(r.read("none 7"));
        QCOMPARE(r.at(), "none on " + said.section(' ', 1, 1));
        QVERIFY(r.read("stored 8"));
        QCOMPARE(r.at(), "stored on " + said.section(' ', 2));
        QCOMPARE(r.elementPosts(), request);
    }

    // B9: while one command runs, and until the read after it, a second press does nothing.
    void M10_secondPress_data() { every({}, {{}}); }
    void M10_secondPress() {
        QFETCH(int, request);
        ElementsRig r;
        QVERIFY(r.sent("none 7", request));
        for (const bool command : {true, false}) {
            r.model.save(kToken);
            r.model.useChannel();
            r.type();
            r.poll.advance(5s);
            QCOMPARE(r.at(), request > 2 && command ? "none off running id A" : "none off running");
            QVERIFY(r.elementOpen(command) && r.elementAnswer(unavailable()));
        }
        QCOMPARE(r.at(), request > 2 ? "unavailable unread" : "unavailable failed");
        QCOMPARE(r.elementPosts(), request);
    }

    // B7, B8: with the session the command is forgotten, and its late answer changes nothing.
    void M11_lateAnswer_data() {
        QTest::addColumn<bool>("session");
        QTest::addColumn<int>("status"); // 0: no answer
        for (const bool session : {true, false})
            for (int status : {200, 403, 503, 0})
                QTest::addRow("%s %d", session ? "session" : "server", status) << session << status;
        QTest::newRow("session accepted") << true << 1; // the answer to the check
        QTest::newRow("server accepted") << false << 1;
    }
    void M11_lateAnswer() {
        QFETCH(bool, session);
        QFETCH(int, status);
        const int request = status == 1 ? 2 : 4;
        const auto stored = std::get<HttpReply>(elementsCheck("stored 8"));
        ElementsRig r;
        QVERIFY(r.sent("none 7", request));
        session ? r.login.invalidateSession() : r.model.detach();
        QCOMPARE(r.at(), "absent");
        session ? r.signIn() : r.model.bind(r.connection, r.login, r);
        const auto negotiated = r.server.calls.size();
        QVERIFY(r.elementLate);
        r.elementLate(!status       ? TransportResult(TransportFailure{})
                      : status == 1 ? elementsCheck("accepted A A 7")
                                    : reply(status, stored.body));
        QCOMPARE(r.at(), "");
        QVERIFY(r.elementOpen(false) && r.server.calls.size() == negotiated);
        QVERIFY(r.read("stored 8"));
        QCOMPARE(r.at(), "stored on");
        QCOMPARE(r.elementPosts(), request);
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
        // At every request, and only at the second one another channel or the token in its place.
        const QStringList answers{
            "stored 8", "stored " + kToken, "again",          "503",
            "silence",  "503 unavailable",  "accepted B A 7", "accepted " + kToken + " A 7"};
        int sent = 0;
        for (const auto &answer : answers)
            for (int request = 1; request <= 4; ++request) {
                if (answer.startsWith("accepted") && request != 2)
                    continue;
                r.model.enter();
                r.model.save(kToken + ' ' + kToken);
                QVERIFY(r.model.open());
                QVERIFY(r.send(request) && r.answer(answer) && r.read("none 7"));
                QCOMPARE(r.model.confirming(), answer == u"again");
                QVERIFY(!r.model.confirming() || r.password());
                if (!r.model.open())
                    r.model.dismiss();
                sent += request;
            }
        QVERIFY(looks > 100 && traces == 0);
        for (const auto &body : r.elementCalls)
            QCOMPARE(body.count(kToken.toLatin1()), body.contains("\"token\"") ? 1 : 0);
        QCOMPARE(r.elementPosts(), sent);
    }

    // The form belongs to the state it was opened for.
    void M14_moved_data() {
        table({"then", "seen"}, {{"none 7", "none form"},
                                 {"stored 8", "stored on elsewhere"},
                                 {"unreadable 8", "unreadable"},
                                 {"unreadable 7", "unreadable"},
                                 {"channel", "channel on elsewhere"},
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

    // #1817. D01: the first channel needs no question, also when another session has saved this one
    // meanwhile. Each phase asks a second after the last answer, and no state is read meanwhile.
    // Without a channel in force one read between them says whether that is still so.
    void D01_first_data() {
        table({"result", "save", "next", "reads"},
              {{"accepted B - 4096", "save B 4096", "4097", "3"},
               {"accepted B B 7", "save B 7", "8", "2"}});
    }
    void D01_first() {
        ElementsRig r;
        QVERIFY(r.first("channel"));
        r.type();
        QCOMPARE(r.posts(), "token");
        QVERIFY(r.answer("pending a"));
        r.poll.advance(999ms);
        QCOMPARE(r.posts(), "token");
        r.poll.advance(1ms);
        QCOMPARE(r.posts(), "token, check a");
        QVERIFY(r.answer("pending a") && r.answer(cell("result")));
        if (cell("reads") == u"3") {
            QCOMPARE(r.posts(), "token, check a, check a");
            QVERIFY(r.read("channel"));
        }
        const auto posts = "token, check a, check a, " + cell("save");
        QCOMPARE(r.posts(), posts);
        QCOMPARE(r.at(), "channel off running id B");
        QVERIFY(r.answer("pending b") && r.answer("stored " + cell("next")));
        QCOMPARE(r.elementCalls.count(QByteArray()), cell("reads").toInt());
        QVERIFY(r.read("stored " + cell("next")));
        QCOMPARE(r.at(), "stored on saved id B");
        QCOMPARE(r.posts(), posts + ", check b");
        QVERIFY(r.read(unavailable()));
        QCOMPARE(r.at(), "unavailable saved");
        QVERIFY(r.read("stored " + cell("next")));
        r.model.dismiss();
        QCOMPARE(r.at(), "stored on");
    }

    // D02: another channel, or one that the server cannot show, is saved only after one yes.
    // `now` is the state read meanwhile, also after a save by another session.
    void D02_asks_data() {
        const QString longest(256, 'b'), other(256, 'c');
        table({"state", "result", "now", "seen"},
              {{"stored 4096", "accepted B - 4096", "stored 4096", "stored asks - B"},
               {"none 7", "accepted B A 7", "none 7", "none asks A B"},
               {"stored 7", "accepted a A 7", "stored 7", "stored asks A a"},
               {"channel", "accepted B A 7", "stored 7", "stored asks A B"},
               {"none 9007199254740993", "accepted " + longest + ' ' + other + " 9007199254740993",
                "none 9007199254740993", "none asks " + other + ' ' + longest}});
    }
    void D02_asks() {
        const auto result = cell("result").split(' '), state = cell("now").split(' ');
        for (const bool yes : {false, true}) {
            ElementsRig r;
            QVERIFY(r.first(cell("state")));
            r.type();
            QCOMPARE(r.posts(), "token");
            QVERIFY(r.answer("pending a") && r.answer(cell("result")) && r.read(cell("now")));
            QCOMPARE(r.at(), cell("seen"));
            r.type();
            QVERIFY(r.read(cell("now")) && r.read(cell("now")));
            QCOMPARE(r.at(), cell("seen"));
            QCOMPARE(r.posts(), "token, check a");
            if (yes) {
                r.model.useChannel();
                r.model.useChannel();
                const auto posts = "token, check a, save " + result[1] + ' ' + result[3];
                QCOMPARE(r.posts(), posts);
                const auto next = QString::number(result[3].toLongLong() + 1);
                QVERIFY(r.answer("pending b") && r.answer("stored " + next));
                QVERIFY(r.read("stored " + next));
                QCOMPARE(r.at(), "stored on saved id " + result[1]);
                QCOMPARE(r.posts(), posts + ", check b");
            } else {
                r.model.dismiss();
                QCOMPARE(r.at(), state[0] + " on cancelled");
                r.model.useChannel();
                QVERIFY(r.read(cell("now")) && r.read(cell("now")));
                QCOMPARE(r.posts(), "token, check a");
                r.model.dismiss(); // leaving the page
                QCOMPARE(r.at(), state[0] + " on");
            }
        }
    }

    // D03: the save names yet another channel, or the one in force: a new question each time.
    void D03_changed() {
        ElementsRig r;
        QVERIFY(r.sent() && r.answer("accepted C A 9") && r.read("none 9"));
        QCOMPARE(r.at(), "none asks A C");
        QVERIFY(r.read("none 9"));
        QCOMPARE(r.elementPosts(), 4);
        r.model.useChannel();
        QVERIFY(r.answer("pending c") && r.answer("accepted A A 11") && r.read("none 11"));
        QCOMPARE(r.at(), "none asks A A");
        r.model.useChannel();
        QVERIFY(r.answer("pending d") && r.answer("stored 12") && r.read("stored 12"));
        QCOMPARE(r.at(), "stored on saved id A");
        QCOMPARE(r.posts(),
                 "token, check a, save A 7, check b, save C 9, check c, save A 11, check d");
    }

    // D04: every other result ends the attempt at once, whichever request it answers.
    void D04_ends_data() {
        every({"result", "seen"}, {{"refused", "rejected"},
                                   {"timeout", "timeout"},
                                   {"lost", "lost"},
                                   {"invalid_reply", "invalid_reply"},
                                   {"missing_channel", "missing_channel"},
                                   {"first_after_start", "first_after_start"},
                                   {"different_after_start", "different_after_start"},
                                   {"cancelled", "cancelled"}});
    }
    void D04_ends() {
        QFETCH(int, request);
        ElementsRig r;
        QVERIFY(r.sent("stored 7", request) && r.answer(cell("result")));
        QVERIFY(r.elementOpen(false) && r.read("stored 7"));
        QCOMPARE(r.at(), "stored on " + cell("seen"));
        r.model.useChannel();
        QVERIFY(r.read("stored 7") && r.read("stored 7"));
        QCOMPARE(r.elementPosts(), request);
    }

    // D05: a result that is not exactly one of the contract's proves nothing and goes no further.
    void D05_invalid_data() {
        QTest::addColumn<QByteArray>("body"); // written with ' for each "
        const QByteArray token = kToken.toLatin1(), handle(32, 'a'), longer(257, 'b');
        const auto accepted = [](const QByteArray &channel, const QByteArray &current,
                                 const QByteArray &revision = "'7'") {
            return "{'state':'accepted','channel_id':" + channel +
                   ",'current_channel_id':" + current + ",'revision':" + revision + "}";
        };
        const auto pending = [](const QByteArray &id) {
            return "{'state':'pending','check_id':'" + id + "'}";
        };
        const std::pair<const char *, QByteArray> bodies[]{
            {"no text", accepted("7", "null")},
            {"empty", accepted("''", "null")},
            {"too long", accepted("'" + longer + "'", "null")},
            {"space", accepted("'B C'", "null")},
            {"line break", accepted("'B\\n'", "null")},
            {"token", accepted("'B" + token + "'", "null")},
            {"escaped token", accepted("'\\u0078" + token.chopped(1) + "'", "null")},
            {"current empty", accepted("'A'", "''")},
            {"current too long", accepted("'A'", "'" + longer + "'")},
            {"current no text", accepted("'A'", "false")},
            {"current unsafe", accepted("'A'", "'A/'")},
            {"current token", accepted("'A'", "'" + token + "B'")},
            {"no current", "{'state':'accepted','channel_id':'A','revision':'7'}"},
            {"number", accepted("'A'", "'A'", "7")},
            {"zero", accepted("'A'", "'A'", "'0'")},
            {"padded", accepted("'A'", "'A'", "'07'")},
            {"too large", accepted("'A'", "'A'", "'9223372036854775808'")},
            {"twice", accepted("'A'", "'A'", "'7','revision':'7'")},
            {"handle", accepted("'A'", "'A'", "'7','check_id':'" + handle + "'")},
            {"text/plain", accepted("'A'", "'A'")},
            {"unknown", "{'state':'saved'}"},
            {"revision", "{'state':'refused','revision':'7'}"},
            {"no handle", "{'state':'pending'}"},
            {"another handle", pending(QByteArray(32, 'c'))},
            {"capital", pending(handle.toUpper())},
            {"short", pending(handle.chopped(1))},
            {"long", pending(handle + "a")},
            {"handle and line break", pending(handle + "\\n")}};
        for (const auto &[name, body] : bodies)
            QTest::newRow(name) << QByteArray(body).replace('\'', '"');
    }
    void D05_invalid() {
        QFETCH(QByteArray, body);
        for (const int request : {2, 4}) {
            ElementsRig r;
            const QByteArray tag = QTest::currentDataTag();
            const auto type = tag.contains('/') ? tag : QByteArray("application/json");
            QVERIFY(r.sent("none 7", request) && r.elementAnswer(reply(200, body, type)));
            QVERIFY(r.elementOpen(false) && r.read("none 7"));
            QCOMPARE(r.at(), request == 2 ? "none on failed" : "none on unsure");
            QCOMPARE(r.elementPosts(), request);
        }
    }
    // D06: the question goes with everything that it was asked for.
    void D06_question_data() {
        table({"event", "seen"}, {{"stored 8", "stored on elsewhere"},
                                  {"unreadable 7", "unreadable"},
                                  {"channel", "channel on elsewhere"},
                                  {"renewal", "stored on cancelled"},
                                  {"loss", "unavailable cancelled"},
                                  {"session", "absent"},
                                  {"detach", "absent"}});
    }
    void D06_question() {
        const auto event = cell("event");
        ElementsRig r;
        QVERIFY(r.sent("stored 7", 2) && r.answer("accepted B A 7") && r.read("stored 7"));
        QVERIFY(r.read(unavailable())); // It waits for the next state.
        QCOMPARE(r.at(), "unavailable asks A B");
        r.model.useChannel();
        QVERIFY(r.read("stored 7"));
        QCOMPARE(r.at(), "stored asks A B");
        if (event == u"renewal")
            QVERIFY(r.renew());
        else if (event == u"loss")
            r.connection.transportLost();
        else if (event == u"session")
            r.login.invalidateSession();
        else if (event == u"detach")
            r.model.detach();
        else
            QVERIFY(r.read(event));
        QCOMPARE(r.at(), cell("seen"));
        r.model.useChannel();
        r.poll.advance(1s);
        QCOMPARE(r.elementPosts(), 2);
    }

    // D07: each phase has 60 seconds from its token on. Then the check is ended once.
    void D07_minute_data() { table({"request", "handle"}, {{"1", "a"}, {"3", "b"}}); }
    void D07_minute() {
        const auto pending = "pending " + cell("handle");
        ElementsRig r;
        QVERIFY(r.sent("none 7", cell("request").toInt()));
        for (int i = 0; i < 60; ++i) // the last answer at 59 seconds
            QVERIFY(r.answer(pending));
        const auto posts = r.posts();
        r.poll.advance(999ms);
        QCOMPARE(r.posts(), posts);
        QVERIFY(r.at().startsWith("none off running"));
        r.poll.advance(1ms);
        QCOMPARE(r.posts(), posts + ", cancel " + cell("handle"));
        QVERIFY(r.answer("cancelled") && r.read("none 7") && r.read("none 7"));
        QCOMPARE(r.at(), "none on cancelled");
        QCOMPARE(r.posts(), posts + ", cancel " + cell("handle"));
    }
    // The question has 120 seconds from the moment it is shown.
    void D07_question() {
        for (const auto rest : {999ms, 1000ms}) {
            ElementsRig r;
            QVERIFY(r.sent("none 7", 2) && r.answer("accepted B A 7") && r.read("none 7"));
            for (int i = 0; i < 119; ++i)
                QVERIFY(r.read("none 7"));
            r.poll.advance(rest);
            QCOMPARE(r.at(), rest < 1s ? "none asks A B" : "none on cancelled");
            r.model.useChannel();
            QCOMPARE(r.posts(), rest < 1s ? "token, check a, save B 7" : "token, check a");
        }
    }

    // D08: after leaving the page, a new password or 60 seconds the answer that is out still
    // counts, and nothing follows it but the end of the check, in the same session. `before` is
    // answered first. Whatever answers that end, nothing was stored and no password is asked for.
    void D08_stopped_data() {
        const QString saving = "token, check a, save A 7";
        table(
            {"out", "before", "event", "then", "posts", "end", "seen"},
            {{"1", "", "leaving", "pending a", "token, cancel a", "timeout", "none on timeout"},
             {"1", "", "password", "pending a", "token", "", "none on cancelled"},
             {"1", "", "minute", "pending a", "token, cancel a", "accepted B A 7",
              "none on cancelled"},
             {"1", "pending a", "leaving", "", "token, cancel a", "409 conflict",
              "none on cancelled"},
             {"1", "pending a", "password", "", "token", "", "none on cancelled"},
             {"2", "", "leaving", "accepted A A 7", "token, check a", "", "none on cancelled"},
             {"2", "", "minute", "accepted A A 7", "token, check a", "", "none on cancelled"},
             {"2", "", "password", "accepted B A 7", "token, check a", "", "none on cancelled"},
             {"2", "", "leaving", "refused", "token, check a", "", "none on rejected"},
             {"3", "", "leaving", "pending b", saving + ", cancel b", "503 unavailable",
              "none on cancelled"},
             {"3", "pending b", "leaving", "", saving + ", cancel b", "again", "none on cancelled"},
             {"3", "pending b", "password", "", saving, "", "none on cancelled"},
             {"4", "", "leaving", "pending b", saving + ", check b, cancel b", "silence",
              "none on cancelled"},
             {"4", "", "password", "pending b", saving + ", check b", "", "none on cancelled"},
             {"4", "", "leaving", "stored 8", saving + ", check b", "", "stored on saved id A"},
             {"4", "", "minute", "stored 8", saving + ", check b", "", "stored on saved id A"},
             {"4", "", "password", "stored 8", saving + ", check b", "", "stored on saved id A"},
             {"4", "", "leaving", "accepted B A 7", saving + ", check b", "", "none on cancelled"},
             {"4", "", "leaving", "silence", saving + ", check b", "", "none on unsure"},
             {"4", "", "minute", "503", saving + ", check b", "", "none on unsure"}});
    }
    void D08_stopped() {
        const auto event = cell("event"), then = cell("then");
        ElementsRig r;
        QVERIFY(r.sent("none 7", cell("out").toInt()));
        QVERIFY(cell("before").isEmpty() || r.answer(cell("before")));
        if (event == u"leaving")
            r.model.dismiss();
        if (event == u"password")
            QVERIFY(r.renew());
        if (event == u"minute")
            r.poll.advance(60s);
        QVERIFY(then.isEmpty() || r.answer(then));
        QCOMPARE(r.posts(), cell("posts"));
        QVERIFY(!r.posts().contains("cancel") || r.answer(cell("end")));
        QVERIFY(r.read(then == u"stored 8" ? "stored 8" : "none 7"));
        QCOMPARE(r.at(), cell("seen"));
        QVERIFY(r.read(then == u"stored 8" ? "stored 8" : "none 7"));
        QCOMPARE(r.posts(), cell("posts"));
    }
    // A listener ends the attempt while it is told of the next step, before the request leaves.
    void D08_listener() {
        for (const bool detaches : {false, true}) {
            ElementsRig r;
            QVERIFY(r.sent("none 7", 2));
            connect(&r.model, &ElementsSetupModel::changed, this, [&] {
                if (r.model.channelId() == u"A")
                    detaches ? r.model.detach() : r.model.dismiss();
            });
            QVERIFY(r.answer("accepted A A 7"));
            QCOMPARE(r.posts(), "token, check a");
            QCOMPARE(r.elementOpen(false), !detaches);
        }
    }

    // D09: no channel is in force for the check, and none was saved at the last read. The next read
    // decides, since another session can have saved one that the server cannot name.
    void D09_firstRead_data() {
        table({"now", "seen"}, {{"channel", "channel off running id B"},
                                {"none 4096", "none asks - B"},
                                {"stored 4096", "stored asks - B"},
                                {"stored 4097", "stored on elsewhere"},
                                {"unreadable 4096", "unreadable"},
                                {"503", "unavailable failed"},
                                {"403", "denied failed"},
                                {"leaving", "channel on cancelled"},
                                {"minute", "channel on cancelled"}});
    }
    void D09_firstRead() {
        const auto now = cell("now");
        ElementsRig r;
        QVERIFY(r.first("channel"));
        r.type();
        QVERIFY(r.answer("pending a") && r.answer("accepted B - 4096"));
        QCOMPARE(r.posts(), "token, check a");
        if (now == u"leaving")
            r.model.dismiss();
        if (now == u"channel" || now == u"minute") // One of the 60 seconds is over.
            r.poll.advance(now == u"minute" ? 59000ms : 58999ms);
        const bool state = now.contains(' ');
        QVERIFY(now.toInt() ? r.read(reply(now.toInt(), {})) : r.read(state ? now : "channel"));
        QCOMPARE(r.at(), cell("seen"));
        if (now != u"channel")
            QVERIFY(r.read(state ? now : "channel") && r.read(state ? now : "channel"));
        QCOMPARE(r.posts(), now == u"channel" ? "token, check a, save B 4096" : "token, check a");
    }

    // D10: its save names yet another channel. Nothing is saved, and still that needs a yes.
    void D10_firstChanged() {
        ElementsRig r;
        QVERIFY(r.first("channel"));
        r.type();
        QVERIFY(r.answer("pending a") && r.answer("accepted B - 4096"));
        QVERIFY(r.elementOpen(true) || r.read("channel")); // D09 has this read
        QVERIFY(r.answer("pending b") && r.answer("accepted C - 4096") && r.read("channel"));
        QCOMPARE(r.at(), "channel asks - C");
        QVERIFY(r.read("channel") && r.read("channel"));
        const QString posts = "token, check a, save B 4096, check b";
        QCOMPARE(r.posts(), posts);
        r.model.useChannel();
        QVERIFY(r.answer("pending c") && r.answer("stored 4097") && r.read("stored 4097"));
        QCOMPARE(r.at(), "stored on saved id C");
        QCOMPARE(r.posts(), posts + ", save C 4096, check c");
    }

    // D11: a first handle that is the entry itself proves nothing, and neither a read nor an end
    // sends it. Another one of the same form is as good as ever.
    void D11_reflected_data() {
        table({"step", "event", "seen"}, {{"check", "", "none on failed"},
                                          {"check", "leaving", "none on cancelled"},
                                          {"save", "", "none on unsure"},
                                          {"save", "leaving", "none on unsure"},
                                          {"none", "", "stored on saved id A"}});
    }
    void D11_reflected() {
        const QString entry(32, 'f');
        const auto step = cell("step");
        ElementsRig r;
        QVERIFY(r.first("none 7"));
        r.type(entry);
        QString posts = "token";
        if (step != u"check") {
            QVERIFY(r.answer("pending a") && r.answer("accepted A A 7"));
            posts += ", check a, save A 7";
        }
        if (step == u"none") {
            QVERIFY(r.answer("pending b") && r.answer("stored 8") && r.read("stored 8"));
            posts += ", check b";
        } else {
            if (cell("event") == u"leaving")
                r.model.dismiss();
            QVERIFY(r.answer("pending f"));
            r.poll.advance(1s);
            QCOMPARE(r.posts(entry.toLatin1()), posts);
            QVERIFY(r.read("none 7") && r.read("none 7"));
        }
        QCOMPARE(r.at(), cell("seen"));
        QCOMPARE(r.posts(entry.toLatin1()), posts);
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
        QVERIFY(r.elementOpen(true));
        QCOMPARE(r.posts(), "token");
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
        QVERIFY(r.answer("pending a") && r.answer("accepted A A 8"));
        QCOMPARE(r.posts(), "token, check a, save A 8");
    }

    // K5: the same question after a refused save. The program never repeats the save.
    void K5_refusedSave_data() { every({}, {{}}); }
    void K5_refusedSave() {
        QFETCH(int, request);
        ElementsRig r;
        QVERIFY(r.sent("none 7", request) && r.elementAnswer(elementsTooOld()) && r.read("none 7"));
        QCOMPARE(r.at(), "none question on refused");
        QVERIFY(r.password());
        QCOMPARE(r.at(), "none form");
        QVERIFY(r.read("none 7"));
        QCOMPARE(r.elementPosts(), request);
        r.model.save(kToken);
        QVERIFY(r.elementOpen(true) && r.posts().endsWith(", token"));
        QCOMPARE(r.elementPosts(), request + 1);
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
    void K7_lateRefusal_data() { every({}, {{}}); }
    void K7_lateRefusal() {
        QFETCH(int, request);
        ElementsRig r;
        QVERIFY(r.sent("none 7", request));
        QVERIFY2(r.renew(), "No second sign-in");
        QVERIFY(r.elementAnswer(elementsTooOld()) && r.read("none 7"));
        QCOMPARE(r.at(), "none question on refused");
        QVERIFY(r.password());
        QCOMPARE(r.at(), "none form");
        QCOMPARE(r.elementPosts(), request);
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
