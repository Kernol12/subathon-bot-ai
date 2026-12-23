// SPDX-License-Identifier: GPL-3.0-or-later
#include "program/twitch_observer.hpp"
#include "providers.hpp"
#include <QSemaphore>
#include <mutex>

namespace {
using Lines = QStringList;
using Now = twitch_eventsub_session::Now;
const QStringList kinds{"subscribe", "gift", "message", "cheer"};
const QStringList wireTypes{"channel.subscribe", "channel.subscription.gift",
                            "channel.subscription.message", "channel.cheer"};
const QString first = "open connection=1 path=first outcome=requested";
const QString opened = "open connection=1 path=first outcome=opened";
const QString fresh = "activation state=committed reason=none mode=new";
const QString ok = " outcome=accepted id=present keepalive=present";
const QString greet = "welcome connection=1 kind=first";
const QString checks = "202 type_check=match version=match status=match session=match";
const QString create = "subscription connection=1 type=subscribe reply=";
const QString closed =
    "close connection=1 outcome=by_us role=current code=none keepalives=0 unknown=0";
const QString moveLine = "reconnect connection=1 address=present prefix=yes move=started";
const Lines moving{moveLine, "open connection=2 path=handoff outcome=requested"};
const QString second = "open connection=2 path=handoff outcome=opened";
const QString moved = "welcome connection=2 kind=handoff" + ok;
const QString address = "wss://eventsub.wss.twitch.tv/pear";
const QByteArray welcome =
    R"({"metadata":{"message_type":"session_welcome"},"payload":{"session":{"id":"room","keepalive_timeout_seconds":10}}})";
QString state(QString link, QString gap, QString reason = "none", QString code = "none",
              QString start = "unknown", QString end = "unknown", QString interval = "none") {
    return QString("state connection=%1 enabled=%2 gap=%3 reason=%4 code=%5 start=%6 end=%7 "
                   "interval=%8 dropped=0")
        .arg(link, link == "connected" ? "yes" : "no", gap, reason, code, start, end, interval);
}
QString loss(QString reason, QString code = "none", QString link = "disconnected") {
    return state(link, "unrecoverable", reason, code, "known", "unknown", "open");
}
const QString connecting = state("connecting", "unknown");
const QString offline = state("disconnected", "none");
const QString failed = state("disconnected", "unknown");
const Lines start{"ready", first, connecting, opened};
Lines enabled(int c = 1, QString report = state("connected", "none")) {
    Lines lines;
    for (auto type : kinds)
        lines << QString("subscription connection=%1 type=%2 reply=").arg(c).arg(type) + checks;
    return lines << report;
}
const Lines connected = start + Lines{greet + ok} + enabled();
const Lines normal = Lines{"ready", fresh} + connected.mid(1);
QString result(int n, QString outcome = "committed") {
    return QString("result arrival=%1 outcome=%2 rule=unknown").arg(n).arg(outcome);
}

// Each example pairs a synthetic wire record with the codes from the format page.
enum Example { sub, bundle, resub, bits };
const Lines classes{"new_subscription", "gift_bundle", "reported_resub", "cheer"};
const Lines shapes{
    "present present - - - - - - unknown no known not_applicable unknown",
    "present - present present - - - - no unknown known usable yes",
    "present - - - - present present present unknown unknown known not_applicable unknown",
    "- - present - present - - - no unknown not_applicable usable unknown"};
QByteArray json(QJsonObject obj) { return QJsonDocument(obj).toJson(QJsonDocument::Compact); }
QByteArray frame(Example e = bits, QString id = "plum") {
    static const Lines fields{
        R"("tier":"1000","is_gift":false)", R"("tier":"2000","is_anonymous":false,"total":1)",
        R"("tier":"3000","cumulative_months":321,"streak_months":123,"duration_months":456)",
        R"("bits":250,"is_anonymous":false)"};
    return QString(
               R"({"metadata":{"message_type":"notification","message_id":"%1",)"
               R"("subscription_type":"%2","subscription_version":"1"},"payload":{"subscription":{)"
               R"("type":"%2","version":"1","condition":{"broadcaster_user_id":"1001"}},"event":{)"
               R"("broadcaster_user_id":"1001","user_id":"peach","user_name":"fig","message":"banana",%3}}})")
        .arg(id, wireTypes[e], fields[e])
        .toUtf8();
}
QString change(QString line, QString edits) {
    auto parts = line.split(' ');
    for (auto edit : edits.split(' ', Qt::SkipEmptyParts)) {
        auto key = edit.section('=', 0, 0) + "=";
        for (auto &part : parts)
            if (part.startsWith(key))
                part = edit;
    }
    return parts.join(' ');
}
Lines arrival(int n, Example e = bits, QString edits = {}, QString members = {},
              QString refusal = "none") {
    auto a = QString("arrival arrival=%1 connection=1 type=%2 version=yes envelope=yes "
                     "condition=yes broadcaster=yes message=present same=none class=%3 refusal=%4")
                 .arg(n)
                 .arg(kinds[e], refusal == "none" ? classes[e] : "unknown", refusal);
    auto keys = QString("tier is_gift is_anonymous total bits cumulative_months streak_months "
                        "duration_months anonymous gift tier_text count one")
                    .split(' ');
    auto values = QString(shapes[e]).replace("-", "not_applicable").split(' ');
    auto m =
        QString("members arrival=%1 broadcaster_user_id=present user_id=present user_name=present")
            .arg(n);
    for (int i = 0; i < keys.size(); ++i)
        m += " " + keys[i] + "=" + values.at(i);
    Lines out{change(a, edits), change(m, members)};
    if (refusal != "none")
        out << result(n, "refused");
    return out;
}

Lines messages;
std::mutex capture;
struct Trace {
    QtMessageHandler previous = qInstallMessageHandler([](auto, const auto &, const QString &line) {
        std::lock_guard guard(capture);
        messages << line;
    });
    Trace() { messages.clear(); }
    ~Trace() { qInstallMessageHandler(previous); }
    void check(Lines expected, bool threaded = false) {
        std::unique_lock guard(capture);
        auto actual = messages;
        guard.unlock();
        int seq = 0;
        for (auto &line : expected)
            line.prepend(QString("sbt-tw-observer v1 seq=%1 event=").arg(++seq));
        if (threaded)
            std::ranges::stable_sort(
                actual, {}, [](const QString &s) { return s.section(' ', 2, 2).mid(4).toInt(); });
        QCOMPARE(actual, expected);
    }
};

// Exercise the driver only on its authorization thread. Keep it alive until comparison.
struct Driver : twitch::HttpPort {
    struct Socket : ws::Port {
        void execute(const ws::Command &) override {}
    };
    Now now{0, 1000};
    bool current = true;
    int status = 202;
    QByteArray body;
    QList<QByteArray> deliveries;
    QList<quint64> pending;
    std::unique_ptr<TwitchDriver> driver;
    explicit Driver(TwitchObserver *observer) {
        ProviderIO io{[](auto) { return std::make_unique<Socket>(); }, *this,
                      [this] { return now; }, [](auto, auto) {}};
        auto acquire = [](const auto &scopes) -> twitch::Outcome<TwitchLease> {
            const std::vector<unsigned char> token(16, 'x');
            return TwitchLease{{twitch::SecretBytes::copy_of(token), 1, "1001", scopes}, "apricot"};
        };
        auto valid = [this](auto) { return current; };
        BroadcasterGrant grant{[](auto) {}, acquire,     valid,
                               [](auto) {}, [](auto) {}, [] { return ConnectorReport{}; }};
        TwitchBinding binding{{twitchScope, {1, 2, 1, "live"}, "eventsub"}, false, "R", "context"};
        TwitchObserver::Scope scope(observer);
        auto receive = [this, observer](auto, auto item, auto) {
            deliveries << item.key << item.normalized;
            if (observer)
                pending << observer->arrival();
        };
        driver = std::make_unique<TwitchDriver>(io, grant, binding, receive);
        driver->start();
        driver->on_event(ws::Opened{1});
    }
    TwitchObserver::Reply exchange(const twitch::HttpRequest &request) override {
        if (!status)
            return twitch::TransportFailure::not_sent;
        auto object =
            QJsonDocument::fromJson(QByteArray::fromStdString(request.form_body)).object();
        object["status"] = "enabled";
        auto reply = body.isEmpty() ? json({{"data", QJsonArray{object}}}) : body;
        return twitch::HttpResponse{status, {}, reply.toStdString()};
    }
    void send(QByteArray bytes, unsigned c = 1) {
        driver->on_event(ws::Text{c, bytes.toStdString()});
    }
    void move(QJsonValue url = address) {
        QJsonObject session;
        session.insert("reconnect_url", url);
        send(json({{"metadata", QJsonObject{{"message_type", "session_reconnect"}}},
                   {"payload", QJsonObject{{"session", session}}}}));
    }
};
struct Rig {
    Trace log;
    TwitchObserver observer;
    QSemaphore ready, done;
    Driver *driver{};
    std::unique_ptr<QThread> thread;
    explicit Rig(auto body, bool connect = true) {
        thread.reset(QThread::create([this, connect, body] {
            Driver d(&observer);
            driver = &d;
            if (connect)
                d.send(welcome);
            body(d);
            ready.release();
            done.acquire();
        }));
        thread->start();
        ready.acquire();
    }
    ~Rig() {
        done.release();
        thread->wait();
    }
};
void deliver(Providers &p, QByteArray bytes) {
    p.event(ws::Text{1, bytes.toStdString()});
    p.drive();
}

class TwitchObserverTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void S01() {
        Trace log;
        Providers p(true, false, Providers::BeforeStart{});
        p.attach();
        log.check({"ready"});
    }
    void S02() {
        Trace log;
        Providers p(true, false, Providers::BeforeStart{});
        p.attach();
        QVERIFY(p.drive().state == IntakeState::waiting && !p.opens);
        Lines waiting{"ready", "activation state=waiting reason=none mode=unknown"};
        log.check(waiting);
        p.c.begin();
        QVERIFY(p.activate());
        p.event(ws::Pong{1});
        log.check(waiting + Lines{fresh, first, connecting}, true);
    }
    void S03() {
        Trace log;
        Providers p(true, false);
        QVERIFY(p.welcome());
        deliver(p, frame());
        QCOMPARE(p.c.r.count("subathon_receipts"), 1);
        log.check(normal + arrival(1) + Lines{result(1)}, true);
    }
    void S04() {
        Trace log;
        Providers p(true, false);
        QVERIFY(p.welcome());
        deliver(p, frame());
        deliver(p, frame());
        deliver(p, frame(sub, "melon").replace("false", "true"));
        deliver(p, frame(bundle, "lime"));
        QCOMPARE(p.c.r.count("subathon_receipts"), 3);
        log.check(normal + arrival(1) + Lines{result(1)} + arrival(2, bits, "same=1") +
                      Lines{result(2, "repeat")} +
                      arrival(3, sub, "class=gift_recipient", "gift=yes") + Lines{result(3)} +
                      arrival(4, bundle) + Lines{result(4)},
                  true);
    }
    void S05() {
        Trace log;
        Providers p(true, false);
        QVERIFY(p.welcome());
        p.event(ws::Text{1, frame().toStdString()});
        // D01 on the real queue. Stop between receives, before either writer callback.
        auto stop = [&] {
            p.intake->stop([] {});
            p.event(ws::Pong{1});
        };
        QMetaObject::invokeMethod(qApp, stop, Qt::QueuedConnection);
        p.event(ws::Text{1, frame(bits, "lime").toStdString()});
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        p.detach();
        log.check(normal + arrival(1) + arrival(2) +
                      Lines{closed, offline, result(2, "refused"), result(1), "end arrivals=2"},
                  true);
    }
    void S06() {
        Providers p(true, false, Providers::BeforeStart{});
        p.c.begin();
        for (bool resume : {false, true}) {
            Trace log;
            p.opens = p.creates = 0;
            p.attach();
            QVERIFY(p.welcome());
            p.detach();
            auto restart = [](QString link) {
                return state(link, "unrecoverable", "restart", "none", "unknown", "known",
                             "closed");
            };
            auto expected = normal;
            if (resume) {
                expected[1] = "activation state=committed reason=none mode=resumed";
                expected.last() = restart("connected");
            }
            log.check(expected + Lines{closed, resume ? restart("disconnected") : offline,
                                       "end arrivals=0"},
                      true);
        }
    }

    void B_members_X01() {
        auto check = [](QByteArray bytes, Example e, QString edits = {}, QString members = {},
                        QString refusal = "none") {
            Rig h([&](Driver &d) { d.send(bytes); });
            h.log.check(connected + arrival(1, e, edits, members, refusal));
        };
        for (auto e : {sub, bundle, resub, bits}) {
            check(frame(e), e);
            auto root = QJsonDocument::fromJson(frame(e)).object();
            auto payload = root["payload"].toObject();
            auto event = payload["event"].toObject();
            event.remove("message");
            for (auto key : event.keys()) {
                for (QString shape : {"null", "missing", "wrong_type"}) {
                    auto changed = event;
                    auto value = shape == "missing" ? QJsonValue::Undefined
                                 : shape == "null"  ? QJsonValue::Null
                                                    : QJsonValue::Array;
                    changed.insert(key, QJsonValue(value));
                    payload["event"] = changed;
                    root["payload"] = payload;
                    auto fields = key + "=" + shape;
                    QString refusal = key.endsWith("_months") ? "none" : "missing_field";
                    if (key == "tier")
                        fields += " tier_text=not_applicable";
                    if (key == "is_anonymous")
                        fields += " anonymous=unknown";
                    if (key == "is_gift")
                        fields += " gift=unknown";
                    if (key == "total" || key == "bits") {
                        fields += " count=" + shape + " one=unknown";
                        if (shape == "wrong_type")
                            refusal = "invalid_count";
                    }
                    check(json(root), e, key == "broadcaster_user_id" ? "broadcaster=unknown" : "",
                          fields, refusal);
                }
            }
        }
        for (auto e : {bits, bundle}) {
            auto anon = frame(e).replace("false", "true");
            check(anon.replace("\"fig\"", "null").replace("\"peach\"", "null"), e, {},
                  "anonymous=yes user_id=null user_name=null");
            auto count = [&](QByteArray value, QString code) {
                QByteArray field = e == bits ? "\"bits\":" : "\"total\":";
                check(frame(e).replace(field + (e == bits ? "250" : "1"), field + value), e, {},
                      code + " one=unknown", "invalid_count");
            };
            count("0", "count=nonpositive");
            count("-7", "count=nonpositive");
            count("1.5", "count=noninteger");
            count("\"four\"",
                  QString(e == bits ? "bits" : "total") + "=wrong_type count=wrong_type");
            count(QByteArray(30, '9'), "count=too_large");
        }
        check(frame(bundle).replace("\"total\":1", "\"total\":2"), bundle, {}, "one=no");
        check(frame(sub).replace("1000", "kiwi"), sub, {}, "tier_text=other");
        auto bad = [&](QByteArray from, QByteArray to, QString edits, QString reason) {
            check(frame().replace(from, to), bits, edits, {}, reason);
        };
        bad("message_id", "unused", "message=missing same=unknown", "missing_identity");
        bad("\"plum\"", "false", "message=wrong_type same=unknown", "malformed");
        bad("subscription_type", "unused", "envelope=unknown", "malformed");
        bad("subscription_version\":\"1", "subscription_version\":\"2", "envelope=no",
            "envelope_mismatch");
        bad("\"1\"", "\"2\"", "version=no", "unsupported_version");
        bad("1001", "melon", "condition=no broadcaster=no", "source_binding_failure");
        check(frame().replace("channel.cheer", "unknown"), bits, "type=unknown",
              "bits=not_applicable is_anonymous=not_applicable anonymous=unknown "
              "count=not_applicable",
              "unsupported_type");
    }
    void B_replies_X01() {
        auto check = [](int status, QByteArray bytes, QString detail) {
            auto configure = [&](Driver &d) {
                d.status = status;
                d.current = status != -1;
                d.body = bytes;
                d.send(welcome);
            };
            Rig h(configure, false);
            h.log.check(start + Lines{greet + ok, create + detail, closed, failed});
        };
        QString na = " type_check=not_applicable version=not_applicable status=not_applicable "
                     "session=not_applicable";
        check(401, "papaya", "401" + na);
        check(500, "guava", "other" + na);
        check(0, {}, "no_reply" + na);
        check(-1, {}, "not_sent" + na);
        for (auto body : {"papaya", R"({"data":[{},{}]})"})
            check(202, body,
                  "202 type_check=unreadable version=unreadable status=unreadable "
                  "session=unreadable");
        QByteArray reply =
            R"({"data":[{"type":"channel.subscribe","version":"1","status":"enabled","transport":{"session_id":"room"}}]})";
        for (auto key : QList<QByteArray>{"type", "version", "status", "session_id"}) {
            QString name = key == "type"         ? "type_check"
                           : key == "session_id" ? "session"
                                                 : key.constData();
            check(202, QByteArray(reply).replace("\"" + key + "\"", "\"unused\""),
                  change(checks, name + "=missing"));
            check(202, QByteArray(reply).replace("\"" + key + "\":\"", "\"" + key + "\":\"pear"),
                  change(checks, name + "=other"));
        }
    }
    void B_welcome() {
        auto check = [](QByteArray from, QByteArray to, QString edits) {
            Rig h([&](Driver &d) { d.send(QByteArray(welcome).replace(from, to)); }, false);
            h.log.check(edits.isEmpty()
                            ? connected
                            : start + Lines{change(greet + ok, "outcome=refused " + edits), closed,
                                            failed});
        };
        check("id", "unused", "id=missing");
        check("room", "", "id=empty");
        check("\"room\"", "0", "id=wrong_type");
        check("keepalive_timeout_seconds", "unused", "keepalive=missing");
        check("10", "true", "keepalive=wrong_type");
        check("10", "9", "keepalive=outside");
        check("10", "10", {});
        check("10", "600", {});
        check("10", "601", "keepalive=outside");
    }
    void D01() {
        Rig h([](Driver &d) {
            for (auto id : {"plum", "lime", "pear"})
                d.send(frame(bits, id));
        });
        auto calls = h.driver->pending;
        QCOMPARE(calls.size(), 3);
        h.observer.complete(calls[1], {StorageError::invalid_work}, false);
        h.observer.complete(calls[0], {}, false);
        h.log.check(connected + arrival(1) + arrival(2) + arrival(3) +
                        Lines{result(2, "refused"), result(1, "unknown")},
                    true);
    }
    void D02() {
        Rig h([](Driver &d) {
            d.now.utc_ms.reset();
            d.send(frame());
            d.now.utc_ms = 1000;
            d.current = false;
            d.send(frame());
        });
        const QString drop = "class=not_observable refusal=not_observable";
        h.log.check(connected + arrival(1, bits, drop) + Lines{result(1, "no_time")} +
                    arrival(2, bits, drop + " same=1") + Lines{result(2, "no_grant")});
    }
    void D03() {
        Rig h([](Driver &d) {
            for (auto type : {"session_keepalive", "other", "session_keepalive"})
                d.send(json({{"metadata", QJsonObject{{"message_type", type}}}}));
            d.driver->on_event(ws::Closed{1, {1001, {}, "papaya"}});
            d.now = {1000, 2000};
            d.driver->tick();
            d.driver->on_event(ws::Opened{2});
            d.send(welcome, 2);
        });
        h.log.check(
            connected +
            Lines{"close connection=1 outcome=closed role=current code=1001 keepalives=2 unknown=1",
                  loss("closed", "1001"), "open connection=2 path=retry outcome=requested",
                  loss("closed", "1001", "connecting"),
                  "open connection=2 path=retry outcome=opened",
                  "welcome connection=2 kind=first" + ok} +
            enabled(2, state("connected", "unrecoverable", "closed", "1001", "known", "known",
                             "closed")));
    }
    void D04() {
        Rig h([](Driver &d) {
            d.move();
            d.send(frame());
            d.driver->on_event(ws::Opened{2});
            d.send(welcome, 2);
            for (auto e : {sub, bundle, resub, bits})
                d.send(frame(e), 2);
        });
        Lines expected = connected + moving + arrival(1) + Lines{second, moved, closed};
        for (auto e : {sub, bundle, resub, bits})
            expected += arrival(e + 2, e, "connection=2 same=1");
        h.log.check(expected);
    }
    void D05() {
        for (bool early : {false, true}) {
            Rig h([&](Driver &d) {
                d.move();
                d.driver->on_event(ws::Opened{2});
                if (!early)
                    d.send(welcome, 2);
                d.driver->on_event(ws::Closed{1, {}});
            });
            auto peer = change(closed, "outcome=closed");
            h.log.check(
                connected + moving + Lines{second} +
                (early ? Lines{peer, change(closed, "connection=2 role=handoff"), loss("closed")}
                       : Lines{moved, closed, change(peer, "role=retired")}));
        }
    }
    void D06_X01() {
        auto check = [](QJsonValue url, QString edits) {
            Rig h([&](Driver &d) { d.move(url); });
            h.log.check(connected + Lines{change(moveLine, "move=not_started " + edits), closed,
                                          loss("protocol_error")});
        };
        check(QJsonValue::Undefined, "address=missing prefix=unknown");
        check(true, "address=wrong_type prefix=unknown");
        check("pear", "prefix=no");
        Rig h([](Driver &d) {
            d.move();
            d.driver->on_event(ws::Failed{2, {{}, {}, "lime"}});
            d.send(frame());
        });
        h.log.check(connected + moving +
                    Lines{change(second, "outcome=failed"),
                          change(closed, "connection=2 outcome=failed role=handoff")} +
                    arrival(1));
    }
    void D07() {
        for (QString reason : {"revoked", "keepalive_expired", "closed"}) {
            Rig h([&](Driver &d) {
                d.now.elapsed_ms = 10000;
                if (reason == "revoked")
                    d.send(R"({"metadata":{"message_type":"revocation"}})");
                else if (reason == "closed")
                    d.driver->on_event(ws::Closed{1, {4567, {}, {}}});
                else
                    d.driver->tick();
            });
            bool peer = reason == "closed";
            h.log.check(connected +
                        Lines{peer ? change(closed, "outcome=closed code=other") : closed,
                              loss(reason, peer ? "other" : "none")});
        }
    }
    void D08() {
        QList<QByteArray> plain;
        Rig h([&](Driver &d) {
            Driver other(nullptr);
            other.send(welcome);
            for (int i = 1; i <= 258; ++i) {
                auto bytes = frame(bits, QString::number(i == 258 ? 1 : i));
                d.send(bytes);
                other.send(bytes);
            }
            plain = other.deliveries;
        });
        QCOMPARE(plain.size(), 516);
        QCOMPARE(h.driver->deliveries, plain);
        Lines expected = connected;
        for (int i = 1; i <= 258; ++i)
            expected += arrival(i, bits, i <= 256 ? "" : "same=unknown");
        h.log.check(expected);
    }
};
} // namespace
QTEST_GUILESS_MAIN(TwitchObserverTests)
#include "twitch_observer_tests.moc"
