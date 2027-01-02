// SPDX-License-Identifier: GPL-3.0-or-later
// #1654: the links for OBS in the desktop program, http-api-overlay-links-v1. Rows M01-M10 are
// the examples table of the pull request. Every link is synthetic.
#include "../../desktop/src/overlay_links_json.hpp"
#include "desktop_overlay_links_fixture.hpp"

#include <QDateTime>
#include <QSignalSpy>
#include <QTest>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using namespace std::chrono_literals;

namespace {

constexpr auto Read = OverlayLinkAction::Read;
constexpr auto Issue = OverlayLinkAction::Issue;
constexpr auto Revoke = OverlayLinkAction::Revoke;

QJsonObject with(QJsonObject object, const QString &name, const QJsonValue &value) {
    object.insert(name, value);
    return object;
}

// The operation id of a command body that holds exactly these values, otherwise empty.
QString operation(const QByteArray &body, const QString &overlay, const QString &revision) {
    static const QRegularExpression hex(
        QRegularExpression::anchoredPattern("([0-9a-f]{2}){1,256}"));
    const auto object = QJsonDocument::fromJson(body).object();
    const auto id = object.value("operation_id").toString();
    const QJsonObject expected{
        {"overlay", overlay}, {"operation_id", id}, {"expected_revision", revision}};
    return body.count(':') == 3 && object == expected && hex.match(id).hasMatch() ? id : "";
}

TransportResult lostAnswer() { return TransportFailure{}; }

QStringList messages;
void capture(QtMsgType, const QMessageLogContext &, const QString &message) {
    messages.append(message);
}

} // namespace

class DesktopOverlayLinksTests : public QObject {
    Q_OBJECT

  private slots:
    void M01_states_data() {
        QTest::addColumn<QString>("timer");
        QTest::addColumn<QString>("progress");
        QTest::addColumn<QString>("seen");
        const auto last = QString::number(std::numeric_limits<qint64>::max());
        QTest::newRow("never") << "none" << "none" << "none make on, none make on";
        QTest::newRow("mixed") << "active 4" << "revoked 5"
                               << "active replace revoke on, revoked make on";
        QTest::newRow("last") << "revoked 1" << "active " + last
                              << "revoked make on, active replace revoke on";
    }
    void M01_states() {
        QFETCH(QString, timer);
        QFETCH(QString, progress);
        OverlayRig r;
        QCOMPARE(r.at(), "absent");
        r.signIn();
        QVERIFY(r.model.offered());
        QCOMPARE(r.model.statusId(), "overlay.loading");
        QCOMPARE(r.at(), "");
        QVERIFY(r.read(linkStates(timer, progress)));
        QCOMPARE(r.model.statusId(), "");
        QTEST(r.both(), "seen");
        QCOMPARE(r.row()["revision"].toString(), timer == u"none" ? "0" : timer.section(' ', 1));
    }

    // The time of the last change in local time, 24 December 2026, 19:16.
    void M01_time() {
        OverlayRig r;
        r.signIn();
        const QDateTime local(QDate(2026, 12, 24), QTime(19, 16));
        const auto at = [](const QString &ms) {
            return linkStates(QJsonArray{with(linkState("timer", "active 4"), "changed_utc_ms", ms),
                                         linkState("progress", "none")});
        };
        QVERIFY(r.read(at(QString::number(local.toMSecsSinceEpoch()))));
        const auto english = r.row()["changed"].toString();
        QVERIFY2(english.contains("12/24/") && english.contains("7:16"), qPrintable(english));
        QVERIFY(r.language.setLanguage("de"));
        const auto german = r.row()["changed"].toString();
        QVERIFY2(german.contains("24.12.") && german.contains("19:16"), qPrintable(german));
        // No calendar has this one. It stays an active link.
        QVERIFY(r.read(at(QString::number(std::numeric_limits<qint64>::min()))));
        QCOMPARE(r.at(), "active replace revoke on");
        QCOMPARE(r.row()["changed"].toString(), "");
    }

    // F3 (#501): the same moment in the chosen format, which wins over the language.
    void M01_format() {
        OverlayRig r;
        r.signIn();
        const QDateTime local(QDate(2026, 12, 24), QTime(19, 16));
        const auto timer = with(linkState("timer", "active 4"), "changed_utc_ms",
                                QString::number(local.toMSecsSinceEpoch()));
        QVERIFY(r.read(linkStates(QJsonArray{timer, linkState("progress", "none")})));
        const auto *meta = r.model.metaObject();
        QSignalSpy rows(&r.model, meta->property(meta->indexOfProperty("rows")).notifySignal());
        for (const auto &[format, language, date, clock] :
             {std::tuple("de_DE", "en", "24.12.", "19:16"),
              {"en_US", "en", "12/24/", "7:16"},
              {"en_US", "de", "12/24/", "7:16"},
              {"", "de", "24.12.", "19:16"}}) {
            rows.clear();
            r.language.setFormatChoice(format);
            QVERIFY(r.language.setLanguage(language));
            const auto shown = r.row()["changed"].toString();
            QVERIFY2(shown.contains(date) && shown.contains(clock), qPrintable(shown));
            QVERIFY(rows.count());
        }
        QCOMPARE(r.at() + ' ' + r.row()["revision"].toString(), "active replace revoke on 4");
        QVERIFY(r.linkValid && r.linkCalls.size() == 1);
    }

    void M01_badReads_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("text");
        const auto defect = [](const char *name, const QJsonObject &timer) {
            const QJsonArray list{timer, linkState("progress", "active 7")};
            QTest::newRow(name) << 200 << linkStates(list).body << "overlay.protocol";
        };
        const auto good = linkState("timer", "active 4");
        auto partial = good;
        partial.remove("changed_utc_ms");
        defect("extra member", with(good, "link", ""));
        defect("missing member", partial);
        defect("none with 1", with(linkState("timer", "none"), "generation", "1"));
        defect("active with 0", with(good, "generation", "0"));
        defect("active without a time", with(good, "changed_utc_ms", QJsonValue()));
        defect("number for the generation", with(good, "generation", 4));
        defect("number for the time", with(good, "changed_utc_ms", 1000));
        const QJsonArray swapped{linkState("progress", "active 7"), good};
        QTest::newRow("swapped") << 200 << linkStates(swapped).body << "overlay.protocol";
        for (int status : {0, 302, 404, 429})
            QTest::addRow("%d", status) << status << QByteArray() << "overlay.protocol";
        QTest::newRow("503") << 503 << example("failure-outcome-unknown.json")
                             << "overlay.unavailable";
        QTest::newRow("403") << 403 << QByteArray() << "overlay.denied";
    }
    void M01_badReads() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        OverlayRig r;
        QVERIFY(r.first("active 4"));
        QVERIFY(r.read(reply(status, body)));
        QTEST(r.model.statusId(), "text");
        QCOMPARE(r.at() + r.at("progress"), "");
        QVERIFY(!r.model.ready());
        QVERIFY(r.read(linkStates("active 4")));
        QCOMPARE(r.at(), "active replace revoke on");
        QCOMPARE(r.model.statusId(), "");
    }

    // Not fresh after 3,001 ms, or without the connection.
    void M01_stale() {
        OverlayRig r;
        QVERIFY(r.first("active 4"));
        r.poll.advance(1s);
        r.poll.advance(2s);
        QCOMPARE(r.at(), "active replace revoke on");
        r.poll.advance(1ms);
        QCOMPARE(r.model.statusId(), "overlay.unavailable");
        QCOMPARE(r.at(), "");
        QVERIFY(r.read(linkStates("active 4")));
        r.server.replies.clear();
        r.connection.transportLost();
        QVERIFY(r.model.offered());
        QCOMPARE(r.model.statusId(), "overlay.unavailable");
        QCOMPARE(r.at(), "");
    }

    void M02_makeReplaceRevoke() {
        OverlayRig r;
        QSet<QString> ids;
        const auto run = [&](OverlayLinkAction action, const QString &overlay, const QString &seen,
                             const QJsonObject &body) {
            r.poll.advance(1s);
            const auto before = r.linkPosts();
            for (const auto *old : {"3", "9"}) { // not what the owner sees now
                r.model.issue(overlay, old);
                r.model.revoke(overlay, old);
            }
            QVERIFY(r.linkOpen(Read) && r.linkPosts() == before);
            // The command overtakes the read that is out; its answer says nothing any more.
            QVERIFY(r.press(action, overlay) && r.linkLate);
            std::exchange(r.linkLate, {})(linkStates("revoked 9", "revoked 9"));
            QVERIFY(r.at(overlay).contains("wait running"));
            const auto id = operation(r.linkCalls.last().second, overlay, seen);
            QVERIFY(!id.isEmpty() && !ids.contains(id));
            ids.insert(id);
            QVERIFY(r.linkAnswer(linkReplyOf(body)));
            QVERIFY(r.linkOpen(Read));
        };
        QVERIFY(r.first("none"));
        run(Issue, "timer", "0", issuedBody("timer", "1"));
        QVERIFY(r.read(linkStates("active 1")));
        QCOMPARE(r.at(), "active replace revoke on link");
        QCOMPARE(r.at("progress"), "active replace revoke on");
        QVERIFY(r.read(linkStates("active 4")));
        run(Issue, "timer", "4", issuedBody("timer", "5", '2'));
        QVERIFY2(r.model.link("timer") == madeLink("timer", '2'), "M02: the replaced timer link");
        QVERIFY(r.read(linkStates("active 5")));
        run(Issue, "progress", "7", issuedBody("progress", "8", '3'));
        QVERIFY(r.read(linkStates("active 5", "active 8")));
        QCOMPARE(r.both(), "active replace revoke on link, active replace revoke on link");
        run(Revoke, "timer", "5", revokedBody("6"));
        QVERIFY(r.read(linkStates("revoked 6", "active 8")));
        QVERIFY2(r.model.link("timer").isEmpty(), "M02: no link after the revoke");
        QCOMPARE(r.at(), "revoked make on");
        QVERIFY2(r.model.link("progress") == madeLink("progress", '3'), "M02: the progress link");
        run(Issue, "timer", "6", issuedBody("timer", "7"));
        QCOMPARE(r.linkPosts(), 5);
    }

    void M03_linkBytes() {
        auto answer = linkReplyOf(issuedBody("timer", "5"));
        auto blank = answer.body;
        const auto link = overlay_links::issuedLink(answer, "timer", 4);
        QVERIFY(link && QString::fromLatin1(*link) == madeLink("timer"));
        QVERIFY2(answer.body == blank.replace(QByteArray(64, '1'), QByteArray(64, '0')),
                 "M03: only the secret is masked");
        OverlayRig r;
        QVERIFY(r.hold());
        QVERIFY2(r.model.link("timer") == madeLink("timer"), "M03: the held timer link");
        QVERIFY2(r.model.link("progress").isEmpty(), "M03: no progress link");
    }

    void M03_badLinks_data() {
        QTest::addColumn<QJsonObject>("body");
        const auto good = issuedBody("timer", "5");
        const auto link = [&](const char *name, QString text) {
            QTest::newRow(name) << with(good, "link", text);
        };
        const auto made = madeLink("timer");
        QTest::newRow("other overlay") << with(good, "overlay", "progress");
        QTest::newRow("generation N") << with(good, "generation", "4");
        QTest::newRow("generation N+2") << with(good, "generation", "6");
        QTest::newRow("extra member") << with(good, "note", "");
        link("other path", madeLink("progress"));
        link("http", QString(made).replace("https", "http"));
        link("63", made.chopped(1));
        link("65", made + "1");
        link("upper case", QString(made).replace('1', 'A').replace("ovA", "ov1"));
        link("twice", made + "#credential=ov1.");
        link("bad port", QString(made).replace("example", "example:bad"));
        link("no host", QString(made).replace("timer.example", ":443"));
    }
    void M03_badLinks() {
        QFETCH(QJsonObject, body);
        OverlayRig r;
        QVERIFY(r.first("active 4") && r.press(Issue));
        const auto calls = r.linkCalls.size();
        QVERIFY(r.linkAnswer(linkReplyOf(body)));
        QVERIFY2(r.model.link("timer").isEmpty() && r.model.link("progress").isEmpty(),
                 "M03: a bad link is not held");
        QVERIFY(r.linkOpen(Read) && r.linkCalls.size() == calls + 1);
        QVERIFY(r.read(linkStates("active 5")));
        QCOMPARE(r.at(), "active replace revoke on lost");
        QCOMPARE(r.linkPosts(), 1);
    }

    void M03_port() {
        const auto link = madeLink("timer").replace("example", "example:8443");
        OverlayRig r;
        QVERIFY(r.first("active 4") && r.press(Issue));
        QVERIFY(r.linkAnswer(linkReplyOf(with(issuedBody("timer", "5"), "link", link))));
        QVERIFY(r.model.link("timer") == link);
    }

    void M04_everyAnswer_data() {
        QTest::addColumn<bool>("issue");
        QTest::addColumn<int>("status"); // -1: no answer
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("message");
        for (const bool issue : {true, false}) {
            const auto row = [issue](int status, const QString &message, const QByteArray &body) {
                QTest::addRow("%s %d %s", issue ? "issue" : "revoke", status,
                              body.simplified().constData())
                    << issue << status << body << message;
            };
            row(400, " failed", example("failure-invalid-json.json"));
            row(401, {}, {});
            row(403, {}, {});
            row(409, " elsewhere", {});
            row(413, " failed", {});
            row(503, " unsure", example("failure-unavailable.json"));
            row(503, " unsure", example("failure-outcome-unknown.json"));
            for (int status : {-1, 0, 200, 302, 404, 405, 406, 415, 429, 431})
                row(status, " unsure", {});
            if (!issue) {
                row(200, {}, linkReplyOf(revokedBody("4", "unchanged")).body);
                row(200, " unsure", linkReplyOf(revokedBody("5", "unchanged")).body);
                row(200, " unsure", linkReplyOf(revokedBody("4")).body);
            }
        }
    }
    void M04_everyAnswer() {
        QFETCH(bool, issue);
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QString, message);
        const auto action = issue ? Issue : Revoke;
        const QString known = "active replace revoke", waiting = known + " wait running";
        OverlayRig r;
        QVERIFY(r.first("active 4") && r.press(action));
        const auto calls = r.linkCalls.size();
        r.poll.advance(5s);
        QCOMPARE(r.both(), waiting + ", " + known + " wait");
        QVERIFY(r.linkAnswer(status < 0 ? lostAnswer() : reply(status, body)));
        if (status == 401) {
            QVERIFY(!r.model.offered() && r.login.canSignIn());
            r.poll.advance(5s);
            QCOMPARE(r.linkCalls.size(), calls);
            return;
        }
        if (status == 403) {
            QCOMPARE(r.model.statusId(), "overlay.denied");
        } else {
            QVERIFY(r.linkOpen(Read) && r.linkCalls.size() == calls + 1);
            if (status < 0)
                QCOMPARE(r.model.statusId(), "overlay.unavailable");
            r.model.issue("timer", "4");
            r.model.revoke("progress", "7");
        }
        QCOMPARE(r.at(), status == 403 || status < 0 ? "" : waiting);
        QVERIFY(!r.model.ready());
        for (int i = 0; i < 11; ++i)
            QVERIFY(r.read(linkStates("active 4")));
        QCOMPARE(r.at(), known + " on" + message);
        r.connection.transportLost();
        QVERIFY(r.read(linkStates("active 4")));
        QCOMPARE(r.at(), known + " on" + message);
        QCOMPARE(r.linkPosts(), 1);
        QVERIFY(r.press(action));
        QVERIFY(!operation(r.linkCalls.last().second, "timer", "4").isEmpty());
        QCOMPARE(r.at(), waiting);
    }

    void M05_withoutUsableAnswer_data() {
        QTest::addColumn<bool>("issue");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<QString>("seen");
        const QString active = "active replace revoke on", revoked = "revoked make on";
        const auto row = [](bool issue, const QString &before, const QString &after,
                            const QString &seen) {
            QTest::addRow("%s %s, then %s", issue ? "issue" : "revoke", qPrintable(before),
                          qPrintable(after))
                << issue << before << after << seen;
        };
        row(true, "none", "none", "none make on unsure");
        row(true, "none", "active 1", active + " lost");
        row(true, "active 4", "active 4", active + " unsure");
        row(true, "active 4", "active 5", active + " lost");
        row(true, "active 4", "revoked 5", revoked + " elsewhere");
        row(true, "active 4", "active 6", active + " elsewhere");
        row(false, "active 4", "active 4", active + " unsure");
        row(false, "active 4", "revoked 5", revoked);
        row(false, "active 4", "active 5", active + " elsewhere");
        row(false, "active 4", "revoked 6", revoked + " elsewhere");
    }
    void M05_withoutUsableAnswer() {
        QFETCH(bool, issue);
        QFETCH(QString, before);
        QFETCH(QString, after);
        for (const auto &answer :
             {TransportResult(unavailable()), lostAnswer(), TransportResult(reply(200, "{}"))}) {
            OverlayRig r;
            QVERIFY(r.first(before) && r.press(issue ? Issue : Revoke));
            QVERIFY(r.linkAnswer(answer));
            QVERIFY(r.read(linkStates(after)));
            QTEST(r.at(), "seen");
            QCOMPARE(r.at("progress"), "active replace revoke on");
        }
    }

    // A commit can still land after the first read. The next read corrects the text.
    void M05_lateCommit() {
        OverlayRig r;
        QVERIFY(r.first("active 4") && r.press(Issue) && r.linkAnswer(unavailable()));
        QVERIFY(r.read(linkStates("active 4")));
        QCOMPARE(r.at(), "active replace revoke on unsure");
        QVERIFY(r.read(unavailable()));
        QCOMPARE(r.at(), "");
        QVERIFY(r.read(linkStates("active 5")));
        QCOMPARE(r.at(), "active replace revoke on lost");
    }

    void M06_linkGoesAway_data() {
        QTest::addColumn<QString>("event");
        QTest::addColumn<QString>("seen");
        const QString active = "active replace revoke on";
        QTest::newRow("close") << "close" << active;
        QTest::newRow("401") << "401" << "absent";
        QTest::newRow("403") << "403" << "";
        QTest::newRow("connection") << "connection" << active + " lost";
        QTest::newRow("close, connection") << "close connection" << active;
        QTest::newRow("detach") << "detach" << "absent";
        QTest::newRow("N+2") << "active 6" << active + " elsewhere";
        QTest::newRow("revoked") << "revoked 6" << "revoked make on elsewhere";
        QTest::newRow("same generation") << "active 5" << active + " link";
        QTest::newRow("503") << "503" << "link";
        QTest::newRow("invalid") << "404" << "link";
    }
    void M06_linkGoesAway() {
        QFETCH(QString, event);
        QFETCH(QString, seen);
        OverlayRig r;
        QVERIFY(r.hold());
        QVERIFY2(r.model.link("timer") == madeLink("timer"), "M06: held before the event");
        if (event.startsWith("close"))
            r.model.closeLink("timer");
        if (event == u"detach")
            r.model.detach();
        if (event.endsWith("connection")) {
            r.connection.transportLost();
            QVERIFY2(r.model.link("timer").isEmpty(), "M06: gone with the connection");
            QVERIFY(r.read(linkStates("active 5")));
        } else if (event.toInt() != 0) {
            QVERIFY(r.read(reply(event.toInt(), {})));
        } else if (event.contains(' ')) {
            QVERIFY(r.read(linkStates(event)));
        }
        QVERIFY2(r.model.link("timer") == (seen.endsWith("link") ? madeLink("timer") : QString()),
                 "M06: held or gone after the event");
        QCOMPARE(r.at(), seen);
        QCOMPARE(r.linkPosts(), 1);
    }

    void M07_lateAnswers() {
        const auto answer = linkReplyOf(issuedBody("timer", "5"));
        for (const bool session : {true, false}) {
            OverlayRig r;
            QVERIFY(r.first("active 4") && r.press(Issue));
            if (session) {
                r.login.invalidateSession();
            } else {
                r.model.detach();
                r.model.bind(r.connection, r.login, r);
            }
            const auto calls = r.linkCalls.size();
            QVERIFY(r.linkLate);
            std::exchange(r.linkLate, {})(answer);
            QVERIFY2(r.model.link("timer").isEmpty(), "M07: a late answer gives no link");
            QCOMPARE(r.linkCalls.size(), calls);
            QCOMPARE(r.at(), session ? "absent" : "");
        }
        OverlayRig inTime;
        QVERIFY(inTime.first("active 4") && inTime.press(Issue) && inTime.linkAnswer(answer));
        QVERIFY2(inTime.model.link("timer") == madeLink("timer"), "M07: the link in time");
    }

    void M08_noLeak() {
        messages.clear();
        const auto previous = qInstallMessageHandler(capture);
        const auto restore = qScopeGuard([previous] { qInstallMessageHandler(previous); });
        OverlayRig r;
        const auto clean = [&r] {
            QString text = messages.join('\n');
            const auto *meta = r.model.metaObject();
            for (int i = 0; i < meta->propertyCount(); ++i)
                text += QJsonDocument::fromVariant(QVariantList{meta->property(i).read(&r.model)})
                            .toJson();
            return !text.contains(QString(64, '1')) && !text.contains("credential");
        };
        QVERIFY(r.hold());
        QVERIFY2(r.model.link("timer") == madeLink("timer"), "M08: held at first");
        QVERIFY(clean());
        const auto body = with(issuedBody("timer", "6"), "note", "");
        for (const auto &answer : {linkReplyOf(body), reply(503, linkReplyOf(body).body),
                                   reply(409, linkReplyOf(body).body)}) {
            QVERIFY(r.press(Issue) && clean());
            QVERIFY(r.linkAnswer(answer) && clean());
            QVERIFY(r.read(answer) && clean());
            QVERIFY(r.read(linkStates("active 5")) && clean());
            QVERIFY2(r.model.link("timer") == madeLink("timer"),
                     "M08: still held after bad answers");
        }
        r.connection.transportLost();
        QVERIFY(r.read(linkStates("active 5")) && clean());
        QCOMPARE(r.at(), "active replace revoke on lost");
    }

    void M09_capability() {
        for (const auto *id : {"api.timer-editorial.v1", "api.overlay-links.v10"}) {
            OverlayRig r(id);
            r.signIn();
            r.poll.advance(5s);
            QVERIFY(!r.model.offered() && r.linkCalls.isEmpty());
        }
        OverlayRig r("api.overlay-links.v1");
        QVERIFY(!r.model.offered() && r.linkCalls.isEmpty());
        r.signIn();
        r.poll.advance(5s);
        QVERIFY(r.model.offered() && r.linkCalls.size() == 1 && r.linkOpen(Read));
    }

    // #1675: an answer to a read or a revoke never carries a link. One that does is refused.
    void M10_markedAnswer_data() {
        QTest::addColumn<bool>("revoke");
        QTest::newRow("read") << false;
        QTest::newRow("revoke") << true;
    }
    void M10_markedAnswer() {
        QFETCH(bool, revoke);
        const auto strange = madeLink("timer", '2');
        const QString active = "active replace revoke";
        OverlayRig r;
        const auto held = [&r] {
            return r.model.link("timer") == madeLink("timer") && r.model.link("progress").isEmpty();
        };
        QVERIFY(r.hold());
        QVERIFY(r.row()["revision"] == "5" && r.row("progress")["revision"] == "7");
        if (revoke) {
            QVERIFY(r.press(Revoke));
            const auto calls = r.linkCalls.size();
            QVERIFY(r.linkAnswer(linkReplyOf(with(revokedBody("6"), "link", strange))));
            QVERIFY(r.linkOpen(Read) && r.linkCalls.size() == calls + 1 && r.model.busy());
            QCOMPARE(r.at(), active + " wait running link");
        } else {
            QVERIFY(
                r.read(linkStates(QJsonArray{with(linkState("timer", "active 5"), "link", strange),
                                             linkState("progress", "active 7")})));
            QCOMPARE(r.model.statusId(), "overlay.protocol");
            QCOMPARE(r.both(), "link, "); // no state and no action on either row
        }
        QVERIFY(!r.model.ready());
        QVERIFY2(held(), "M10: the same link after the refused answer");
        QVERIFY(r.read(linkStates("active 5")));
        QCOMPARE(r.both(), active + (revoke ? " on unsure link, " : " on link, ") + active + " on");
        QVERIFY(r.model.ready() && r.model.statusId().isEmpty());
        QVERIFY2(held(), "M10: the same link after the recovery");
        QCOMPARE(r.linkPosts(), revoke ? 2 : 1);
    }
};

QTEST_GUILESS_MAIN(DesktopOverlayLinksTests)
#include "desktop_overlay_links_tests.moc"
