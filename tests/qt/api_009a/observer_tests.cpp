// SPDX-License-Identifier: GPL-3.0-or-later
#include "program/streamelements_observer.hpp"
#include "providers.hpp"

namespace {
using Lines = QStringList;
const QByteArray frame = R"({"type":"message","topic":"channel.tips","room":"room-1","data":{)"
                         R"("channel":"room-1","_id":"peach","transactionId":"plum",)"
                         R"("createdAt":"1970-01-01T00:00:04Z","status":"success",)"
                         R"("approved":"allowed","donation":{"amount":723.45,"currency":"EUR",)"
                         R"("user":{"username":"pear"},"message":"banana"}}})";
const QString fields =
    "shape=message topic=match channel=match tip=present payment=present same_tip=none "
    "same_payment=none amount=usable currency=same status=success moderation=allowed "
    "created=present";
const QString repeat = QString(fields).replace("=none", "=1");
const QString sharedPayment = QString(fields).replace("same_payment=none", "same_payment=1");
const QString unseen = "not_observed start=unknown ack=unknown gap=unknown";
const QString readTime = "read start=after ack=after gap=unknown";
const QString waiting = "activation state=waiting reason=none mode=unknown";
const QString first = "open connection=1 path=first outcome=requested";
const QString connecting =
    "state setup=unknown connection=connecting gap=unknown interval=none reason=none";
const QString live =
    "state setup=validated connection=connected gap=none interval=none reason=none";
const QString lost =
    "state setup=validated connection=disconnected gap=unrecoverable interval=open reason=";
const Lines retry{
    "close connection=1 outcome=closed code=1001", lost + "closed",
    "open connection=2 path=retry outcome=requested",
    "state setup=validated connection=connecting gap=unrecoverable interval=open reason=closed"};
Lines welcome(int c = 1, QString credential = "available") {
    return {
        QString("open connection=%1 path=%2 outcome=opened").arg(c).arg(c == 1 ? "first" : "retry"),
        QString("welcome connection=%1 kind=first").arg(c),
        QString(
            "subscribe connection=%1 credential=%2 channel=match nonce=new topic=not_observable")
            .arg(c)
            .arg(credential)};
}
Lines ack(int c = 1, QString state = live) {
    return welcome(c) +
           Lines{QString("ack connection=%1 outcome=matched channel=match").arg(c), state};
}
const Lines reconnected = retry + ack(2, "state setup=validated connection=connected "
                                         "gap=unrecoverable interval=closed reason=closed");
const Lines connected = Lines{"ready", first, connecting} + ack();
const Lines activated{"ready", "activation state=committed reason=none mode=new", first,
                      connecting};
const Lines normal = activated + ack();
const QString restart =
    "state setup=validated connection=connected gap=unrecoverable interval=closed reason=restart";
const Lines moveStart{"directive connection=1 move=started",
                      "open connection=2 path=handoff outcome=requested"};
const QString closeOne = "close connection=1 outcome=by_us code=none";
const QString offline =
    "state setup=validated connection=disconnected gap=none interval=none reason=none";
QString arrival(int n, QString detail = fields, int c = 1, QString phase = "after_ack") {
    return QString("arrival arrival=%1 connection=%2 phase=%3 ").arg(n).arg(c).arg(phase) + detail;
}
QString result(int n, QString verdict = "admitted", QString time = readTime,
               QString outcome = "committed") {
    return QString("result arrival=%1 outcome=%2 verdict=%3 hold=none contribution=none time=%4")
        .arg(n)
        .arg(outcome, verdict, time);
}
QString refusal(int n) { return result(n, "unknown", unseen, "refused"); }

// Compare every Qt message, including any accidental output outside the prefix.
Lines messages;
struct Trace {
    QtMessageHandler previous =
        qInstallMessageHandler([](auto, const auto &, const QString &s) { messages << s; });
    Trace() { messages.clear(); }
    ~Trace() { qInstallMessageHandler(previous); }
    void check(Lines expected) {
        int seq = 0;
        for (auto &line : expected) {
            if (line == "ready")
                seq = 0;
            line.prepend(QString("sbt-se-observer v1 seq=%1 event=").arg(++seq));
        }
        QCOMPARE(messages, expected);
    }
};

struct Harness {
    Trace log;
    struct Socket : ws::Port {
        QList<int> &actions;
        int &sends;
        Socket(QList<int> &a, int &s) : actions(a), sends(s) {}
        void execute(const ws::Command &cmd) override {
            if (auto o = std::get_if<ws::Open>(&cmd))
                actions << int(o->id);
            if (auto c = std::get_if<ws::Close>(&cmd))
                actions << -int(c->id);
            sends += std::holds_alternative<ws::Send>(cmd);
        }
    };
    Recovery http;
    twitch_eventsub_session::Now now{0, 1000};
    QList<int> actions;
    int sends{};
    std::vector<se::DeliveryCompletion> pending;
    bool refuse{};
    std::optional<StreamElementsObserver> observer;
    std::unique_ptr<AstroDriver> driver;
    explicit Harness(bool observe = true, bool connect = true) {
        if (observe)
            observer.emplace("EUR");
        StreamElementsObserver::Scope scope(observe ? &*observer : nullptr);
        ProviderIO io{[this](auto) { return std::make_unique<Socket>(actions, sends); }, http,
                      [this] { return now; }, [](auto, auto) {}};
        se::DeliveryContext context{};
        context.source.scope = astroScope;
        driver = std::make_unique<AstroDriver>(
            io, context, false, [](auto use) { use(std::vector<unsigned char>(13, 'x')); },
            [this](auto, auto, auto, auto &, auto &, auto done) -> se::DeliveryAdmission {
                if (refuse)
                    return StorageError::invalid_work;
                pending.push_back(std::move(done));
                return StorageError::none;
            });
        driver->start();
        if (connect)
            connectTo();
    }
    void send(QByteArray bytes = frame, unsigned c = 1) {
        driver->on_event(ws::Text{c, bytes.toStdString()});
    }
    void greet(unsigned c = 1) {
        driver->on_event(ws::Opened{c});
        send(R"({"type":"welcome"})", c);
    }
    void answer(int n = 1) {
        send(R"({"type":"response","nonce":")" + QByteArray::number(n) +
                 R"(","data":{"topic":"channel.tips","room":"room-1"}})",
             n);
    }
    void connectTo(unsigned c = 1) {
        greet(c);
        answer(c);
    }
    void move() {
        send(R"({"type":"reconnect","data":{"reconnect_token":")" + QByteArray(15, 'y') + R"("}})");
    }
    // An error response that also holds synthetic provider text and the harness JWT.
    void fail(QByteArray members = R"("nonce":"1","error":"err_internal_error")") {
        send(R"({"id":"quince","type":"response",)" + members +
             R"(,"data":{"message":"medlar","token":")" + QByteArray(13, 'x') + R"("}})");
    }
};
const QString unmatched = "ack connection=1 outcome=unmatched channel=missing";
const QString late = "ack connection=1 outcome=late channel=missing";
} // namespace

class ObserverTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void S01() {
        Trace log;
        Providers p(false, true, Providers::BeforeStart{});
        p.attach();
        log.check({"ready"});
    }
    void S02() {
        Trace log;
        Providers p(false, true, Providers::BeforeStart{});
        p.attach();
        QVERIFY(p.drive().state == IntakeState::waiting && !p.opens);
        log.check({"ready", waiting});
        p.c.begin();
        QVERIFY(p.activate());
        log.check(Lines{"ready", waiting} + activated.mid(1));
    }
    void S03() {
        Trace log;
        Providers p(false, true, Providers::BeforeStart{});
        p.c.begin();
        p.policy.with_jwt = [](auto) {};
        p.attach();
        QVERIFY(p.activate() && !p.ack());
        log.check(activated + welcome(1, "missing"));
    }
    void S04() {
        Trace log;
        Providers p;
        QVERIFY(p.activate() && p.ack() && p.final(frame.toStdString(), 1, Verdict::admitted));
        log.check(normal + Lines{arrival(1), result(1)});
    }
    void S05() {
        Trace log;
        Providers p;
        QVERIFY(p.activate() && p.ack());
        QVERIFY(p.final(frame.toStdString(), 1, Verdict::admitted));
        QVERIFY(p.final(frame.toStdString(), 2, Verdict::retry));
        QVERIFY(
            p.final(QByteArray(frame).replace("723.45", "3").toStdString(), 3, Verdict::conflict));
        QVERIFY(p.final(QByteArray(frame).replace("peach", "lime").toStdString(), 4, Verdict::held,
                        ci::HoldReason::repeated_payment_reference));
        log.check(normal +
                  Lines{arrival(1), result(1), arrival(2, repeat), result(2, "retry", unseen),
                        arrival(3, repeat), result(3, "conflict", unseen),
                        arrival(4, sharedPayment),
                        result(4, "held").replace("hold=none", "hold=repeated_payment_reference"),
                        "activation state=held reason=none mode=new"});
    }
    void S06() {
        Trace log;
        Providers p;
        QVERIFY(p.activate());
        p.now = 2000;
        QVERIFY(p.ack());
        Lines expected = normal;
        int n = 0;
        auto tip = [&](QByteArray stamp, QString time, QString created = "present") {
            auto bytes = QByteArray(frame).replace("peach", QByteArray::number(++n));
            bytes.replace("plum", QByteArray::number(n));
            bytes.replace(R"("createdAt":"1970-01-01T00:00:04Z",)", stamp);
            QVERIFY(p.final(bytes.toStdString(), n, Verdict::admitted));
            expected << arrival(n, QString(fields).replace("created=present", "created=" + created),
                                n <= 3 ? 1 : 2)
                     << result(n, "admitted", time);
        };
        tip(R"("createdAt":"1970-01-01T00:00:00Z",)", "read start=before ack=before gap=unknown");
        tip(R"("createdAt":"1970-01-01T00:00:02Z",)", "read start=after ack=before gap=unknown");
        p.now = 4000;
        tip(R"("createdAt":"1970-01-01T00:00:04Z",)", readTime);
        p.astroSink(ws::Closed{1, {1001, {}, {}}});
        p.now = 6000;
        QVERIFY(p.retry);
        std::exchange(p.retry, {})();
        QVERIFY(p.connection == 2 && p.ack());
        expected += reconnected;
        tip(R"("createdAt":"1970-01-01T00:00:06Z",)", "read start=after ack=before gap=inside");
        const QString absent = "not_read start=unknown ack=unknown gap=unknown";
        tip({}, absent, "missing");
        tip(R"("createdAt":false,)", absent, "wrong_type");
        tip(R"("createdAt":"bad",)", absent);
        log.check(expected);
    }
    void S07() {
        Trace log;
        Providers p;
        QVERIFY(p.activate() && p.ack());
        p.astroSink(ws::Text{1, frame.toStdString()});
        QCOMPARE(p.intake->status().astro->completions, 0u);
        p.detach();
        log.check(normal + Lines{arrival(1), closeOne, offline, result(1), "end arrivals=1"});
    }
    void S08() {
        Trace log;
        Providers p;
        QVERIFY(p.activate() && p.ack());
        p.detach();
        p.opens = 0;
        p.attach();
        QVERIFY(p.activate() && p.ack());
        p.detach();
        log.check(normal +
                  Lines{closeOne, offline, "end arrivals=0", "ready",
                        "activation state=committed reason=none mode=resumed", first, connecting} +
                  ack(1, restart) +
                  Lines{closeOne, QString(restart).replace("connected", "disconnected"),
                        "end arrivals=0"});
    }
    void B_fields() {
        auto check = [](QByteArray from, QByteArray to, QString key, QString code) {
            Harness h;
            QVERIFY(frame.contains(from));
            h.send(QByteArray(frame).replace(from, to));
            auto detail = fields.split(' ');
            for (auto &part : detail) {
                if (part.startsWith(key + '='))
                    part = key + '=' + code;
                if (part == "same_" + key + "=none")
                    part = "same_" + key + "=unknown";
            }
            h.log.check(connected + Lines{arrival(1, detail.join(' '))});
        };
        check("peach", "melon", "shape", "message");
        check("message\"", "other\"", "shape", "other");
        check("channel.tips", "else", "topic", "other");
        check("room-1", "foreign", "channel", "other");
        check("_id", "unused", "tip", "missing");
        check("transactionId", "unused", "payment", "missing");
        check("amount", "unused", "amount", "missing");
        check("currency", "unused", "currency", "missing");
        check("status", "unused", "status", "missing");
        check("approved", "unused", "moderation", "missing");
        check("\"peach\"", "0", "tip", "wrong_type");
        check("\"plum\"", "0", "payment", "wrong_type");
        check("723.45", "false", "amount", "wrong_type");
        check("723.45", "0", "amount", "nonpositive");
        check("723.45", "-1", "amount", "nonpositive");
        check("723.45", QByteArray(600, '1'), "amount", "too_large");
        check("EUR", "USD", "currency", "other");
        check("\"EUR\"", "0", "currency", "wrong_type");
        check("EUR", "usd", "currency", "bad_form");
        check("success", "else", "status", "other");
        check("\"success\"", "0", "status", "wrong_type");
        check("allowed", "pending", "moderation", "pending");
        check("allowed", "rejected", "moderation", "rejected");
        check("allowed", "else", "moderation", "unknown");
        Harness h;
        h.send(QByteArray(frame).replace("\"peach\"", "\"peach\",\"_id\":1"));
        h.log.check(connected +
                    Lines{arrival(
                        1, "shape=unreadable topic=unknown channel=unknown tip=unknown "
                           "payment=unknown same_tip=unknown same_payment=unknown amount=unknown "
                           "currency=unknown status=unknown moderation=unknown created=unknown")});
    }
    void D01() {
        Harness h;
        for (int i = 0; i < 3; ++i)
            h.send();
        h.refuse = true;
        h.send();
        QCOMPARE(h.pending.size(), 3u);
        h.pending[1]({{StorageError::none, {}, ci::IntakeResult{}}, Verdict::retry});
        h.pending[0]({{StorageError::none, {}, ci::IntakeResult{}}, Verdict::recorded});
        h.log.check(connected + Lines{arrival(1), arrival(2, repeat), arrival(3, repeat),
                                      arrival(4, repeat), refusal(4), result(2, "retry", unseen),
                                      result(1, "recorded", unseen)});
    }
    void D02() {
        Harness h;
        h.now.utc_ms.reset();
        h.send();
        QVERIFY(h.pending.empty());
        h.log.check(connected + Lines{arrival(1), refusal(1)});
    }
    void D03() {
        Harness h;
        h.send();
        h.driver->on_event(ws::Closed{1, {1001, {}, {}}});
        h.now.elapsed_ms = 1000;
        h.driver->tick();
        h.connectTo(2);
        h.send(frame, 2);
        h.send(QByteArray(frame).replace("peach", "lime").replace("plum", "apple"), 2);
        h.log.check(connected + Lines{arrival(1)} + reconnected +
                    Lines{arrival(2, repeat, 2), arrival(3, fields, 2)});
    }
    void D04_X01() {
        Harness h;
        h.send();
        h.move();
        h.move();
        h.greet(2);
        h.send(frame, 2);
        h.send();
        QCOMPARE(h.actions, QList<int>({1, 2, -1}));
        h.log.check(connected + Lines{arrival(1)} + moveStart +
                    Lines{"directive connection=1 move=not_started",
                          "open connection=2 path=handoff outcome=opened",
                          "welcome connection=2 kind=handoff", closeOne, arrival(2, repeat, 2),
                          arrival(3, repeat, 1, "retired"), refusal(3),
                          "state setup=validated connection=connected gap=unrecoverable "
                          "interval=none reason=none"});
    }
    void D05_X01() {
        for (bool old : {false, true}) {
            Harness h;
            h.move();
            if (old)
                h.driver->on_event(ws::Closed{1, {}});
            else
                h.driver->on_event(ws::Failed{2, {}});
            h.log.check(
                connected + moveStart +
                (old ? Lines{"close connection=1 outcome=closed code=none",
                             "close connection=2 outcome=by_us code=none", lost + "handoff_lost"}
                     : Lines{"open connection=2 path=handoff outcome=failed",
                             "close connection=2 outcome=failed code=none", closeOne,
                             lost + "reconnect_rejected"}));
        }
    }
    void D06() {
        Harness h(true, false);
        h.greet();
        h.send(R"({"type":"welcome"})");
        h.send(R"({"type":"response"})");
        h.send();
        h.answer();
        h.answer();
        h.driver->on_event(ws::Closed{1, {4567, {}, {}}});
        h.answer();
        h.log.check(Lines{"ready", first, connecting} + welcome() +
                    Lines{"welcome connection=1 kind=repeat",
                          "ack connection=1 outcome=unmatched channel=missing",
                          arrival(1, fields, 1, "before_ack"), refusal(1),
                          "ack connection=1 outcome=matched channel=match", live,
                          "ack connection=1 outcome=late channel=match",
                          "close connection=1 outcome=closed code=other", lost + "closed",
                          "ack connection=1 outcome=late channel=match"});
    }
    void D07() {
        Harness plain(false), h;
        Lines expected = connected;
        for (auto run : {&plain, &h}) {
            for (int i = 1; i <= 257; ++i)
                run->send(QByteArray(frame).replace("peach", QByteArray::number(i)));
            run->send(QByteArray(frame).replace("peach", "1"));
            QCOMPARE(run->pending.size(), 258u);
        }
        QCOMPARE(h.actions, plain.actions);
        for (int i = 1; i <= 258; ++i)
            expected << arrival(i, i == 1     ? fields
                                   : i <= 256 ? sharedPayment
                                              : QString(fields).replace("=none", "=unknown"));
        h.log.check(expected);
    }
    void D08_data() {
        QTest::addColumn<QByteArray>("members");
        QTest::addColumn<QString>("word");
        auto row = [](auto name, auto members, auto word) {
            QTest::newRow(name) << QByteArray(members) << QString(word);
        };
        row("unauthorized", R"("nonce":"1","error":"err_unauthorized")", "unauthorized");
        row("bad request", R"("nonce":"1","error":"err_bad_request")", "bad_request");
        row("message type", R"("nonce":"1","error":"invalid_message_type")", "message_type");
        row("internal", R"("nonce":"1","error":"err_internal_error")", "internal");
        row("deadline", R"("nonce":"1","error":"err_deadline_exceeded")", "deadline");
        row("rate limit", R"("nonce":"1","error":"rate_limit_exceeded")", "rate_limit");
        row("rate limit without nonce", R"("error":"rate_limit_exceeded")", "rate_limit");
        row("unknown", R"("nonce":"1","error":"apricot")", "other");
        row("empty", R"("nonce":"1","error":"")", "other");
        row("number", R"("nonce":"1","error":5)", "other");
    }
    void D08() {
        QFETCH(QByteArray, members);
        QFETCH(QString, word);
        Harness h(true, false);
        h.greet();
        h.fail(members);
        h.fail(members);
        // First, because a failed comparison prints the lines.
        for (auto marker : {"apricot", "quince", "medlar", "xxxxxxxxxxxxx"})
            QVERIFY2(messages.filter(marker).isEmpty(), "provider text or JWT in the output");
        auto refused = QString(connecting).replace("=connecting", "=disconnected");
        h.log.check(Lines{"ready", first, connecting} + welcome() +
                    Lines{unmatched + " refusal=" + word, closeOne, refused, late});
    }
    void D09() {
        Harness h(true, false);
        h.greet();
        h.fail(R"("nonce":"x","error":"err_internal_error")");
        h.answer();
        h.fail();
        QCOMPARE(h.actions, QList<int>({1}));
        h.log.check(Lines{"ready", first, connecting} + welcome() +
                    Lines{unmatched, "ack connection=1 outcome=matched channel=match", live, late});
    }
    void D10_data() {
        QTest::addColumn<bool>("observe");
        QTest::newRow("unobserved") << false;
        QTest::newRow("observed") << true;
    }
    void D10() {
        QFETCH(bool, observe);
        Harness h(observe, false);
        h.greet();
        h.fail();
        h.now.elapsed_ms = 999;
        h.driver->tick();
        QCOMPARE(h.actions, QList<int>({1, -1}));
        h.now.elapsed_ms = 1000;
        h.driver->tick();
        QCOMPARE(h.actions, QList<int>({1, -1, 2}));
        if (!observe)
            h.log.check({});
    }
    void D11_data() { D10_data(); }
    // #1813: another channel ID in the answer appears in no message and no report.
    void D11() {
        QFETCH(bool, observe);
        Harness h(observe, false);
        h.greet();
        const auto name = [&] {
            h.send(R"({"type":"response","nonce":"1","message":"medlar",)"
                   R"("data":{"topic":"channel.tips","room":"other-room"}})");
        };
        name();
        QCOMPARE(h.actions, QList<int>({1, -1}));
        name();
        h.send();
        for (auto marker : {"other-room", "medlar", "xxxxxxxxxxxxx"})
            QVERIFY2(messages.filter(marker).isEmpty(), "channel, provider text or JWT");
        QCOMPARE(h.actions, QList<int>({1, -1}));
        QCOMPARE(h.sends, 1);
        const auto report = std::get<AstroReport>(h.driver->report());
        QCOMPARE(report.connector.connection, ConnectorConnection::disconnected);
        QVERIFY(report.refusal);
        QCOMPARE(streamelements_astro_session::refusal_words.at(size_t(*report.refusal)),
                 "channel_mismatch");
        QVERIFY(report.gaps.empty() && !report.item_gaps && !report.completions);
        QVERIFY(!report.admission && !report.terminal && h.pending.empty());
        if (!observe)
            return h.log.check({});
        h.log.check(Lines{"ready", first, connecting} + welcome() +
                    Lines{"ack connection=1 outcome=unmatched channel=other "
                          "refusal=channel_mismatch",
                          closeOne, QString(connecting).replace("=connecting", "=disconnected"),
                          "ack connection=1 outcome=late channel=other",
                          arrival(1, fields, 1, "retired"), refusal(1)});
    }
};
QTEST_GUILESS_MAIN(ObserverTests)
#include "observer_tests.moc"
