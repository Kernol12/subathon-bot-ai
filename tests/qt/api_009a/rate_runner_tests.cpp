// SPDX-License-Identifier: GPL-3.0-or-later
// #1815, the automatic exchange rates (program/rate_runner.hpp). RATES_FETCH_ROW names the one row
// of a CTest run, which ends with 0 only if all its checks hold. The program, its writer, the
// stored state and the rate service are real. The clock and the wake are controlled. The answers
// come from a TLS peer on the loopback (H rows, B18) or from the row. Every time is on 1 December
// 2026, and epoch E starts at 08:00.
#include "../twitch_001c/support.hpp"
#include "fixture.hpp"
#include "program/rate_runner.hpp"
#include "program/writer_profile.hpp"
#include <QProcess>
#include <QSemaphore>
#include <mutex>
#include <subathon/server/sqlite_rate_overrides.hpp>

namespace {
using namespace api_009a;
using namespace std::chrono_literals;
using namespace std::string_literals;
namespace rs = subathon::server::rate_sync;
namespace tls = twitch_001c;
namespace tw = subathon::server::twitch;
using Fault = subathon::server::testing::WorkControlFault;
using Kind = rs::FailureKind;
using rs::Tick;
using At = std::source_location;

constexpr rs::Ms second = 1000, minute = 60 * second, hour = 60 * minute;
constexpr rs::Ms on(rs::Ms hours, rs::Ms minutes = 0) {
    return 1'796'083'200'000 + hours * hour + minutes * minute;
}
const std::string usd = R"([{"date":"2026-12-01","base":"EUR","quote":"USD","rate":1.30}])";
const QByteArray whole_get =
    "GET /v2/rates?providers=ecb&base=EUR&quotes=AUD,BRL,CAD,CHF,CNY,CZK,DKK,GBP,HKD,HUF,IDR,ILS,"
    "INR,ISK,JPY,KRW,MXN,MYR,NOK,NZD,PHP,PLN,RON,SEK,SGD,THB,TRY,USD,ZAR HTTP/1.1\r\n"
    "Host: api.frankfurter.dev\r\nAccept: application/json\r\nAccept-Encoding: identity\r\n"
    "Connection: close\r\n\r\n";
// World::summary(): requests/uncertain/open, then the rows of the change log, the revisions with
// the root, the decisions and the occurrences, then the rates in force.
const QByteArray published = "1/0/0 1,2,1,1 EUR=1 USD=13/10";

void same(const QByteArray &actual, const QByteArray &wanted, At at = At::current()) {
    require(actual == wanted, QString("Got \"%1\", expected \"%2\"").arg(actual, wanted), at);
}
RateExchange usd_reply() { return tw::HttpResponse{200, {}, usd}; }

// The one wake of the runner.
struct Alarm final : sd::LiveScheduler {
    std::vector<qint64> delays;
    std::function<void()> wake;
    void arm(std::int64_t ms, std::function<void()> fn) override {
        delays.push_back(ms);
        wake = std::move(fn);
    }
    void cancel() override { wake = {}; }
};
// What crossed the HttpPort. The worker writes it, and the row reads it after the answer.
struct Traffic {
    std::function<RateExchange(const tw::HttpRequest &)> answer = [](auto &) {
        return usd_reply();
    };
    std::chrono::milliseconds deadline = 1h; // For B18. The adapter gets the shorter one.
    std::function<QByteArray()> document;
    std::mutex lock;
    std::vector<QByteArray> stored; // The state that another connection sees at each handoff.
    std::vector<RateExchange> results;
    std::chrono::steady_clock::duration took{};
    bool on_worker = true;
};
struct Port final : tw::HttpPort {
    std::shared_ptr<Traffic> net;
    std::unique_ptr<tw::HttpPort> adapter; // Without one the row answers.
    RateExchange exchange(const tw::HttpRequest &request) override {
        const auto stored = net->document();
        {
            const std::lock_guard lock(net->lock);
            net->stored.push_back(stored);
            net->on_worker &= QThread::currentThread() != qApp->thread();
        }
        auto shorter = request;
        shorter.deadline = std::min(shorter.deadline, net->deadline);
        const auto start = std::chrono::steady_clock::now();
        auto result = adapter ? adapter->exchange(shorter) : net->answer(request);
        const std::lock_guard lock(net->lock);
        net->took = std::chrono::steady_clock::now() - start;
        net->results.push_back(result);
        return result;
    }
};

// The operator lines of the runner.
QByteArrayList lines;
QtMessageHandler others;
void listen(QtMsgType type, const QMessageLogContext &where, const QString &text) {
    if (text.startsWith("rates."))
        lines << text.toUtf8();
    else
        others(type, where, text);
}

struct World {
    Rig r;
    Alarm alarm;
    rs::Clock now{on(8), Tick{"E", 0}};
    std::shared_ptr<Traffic> net = std::make_shared<Traffic>();
    std::uint16_t peer = 0; // The TLS peer, if the row has one.
    SqliteWriter *writer = nullptr;
    RateRunner::Drain close;
    std::unique_ptr<RateRunner> rates;
    int refs = 0; // Each change of the service takes one, and each publication two more.

    // `db` is the store that another process or World has left.
    explicit World(const QString &db = {}) {
        if (!db.isEmpty())
            r.db = db;
        net->document = [this] { return document(); };
        lines.clear();
        others = qInstallMessageHandler(listen);
    }
    ~World() {
        rates.reset();
        qInstallMessageHandler(others);
    }
    std::string ref() { return "ref-" + std::to_string(++refs); }
    SqlRows sql(const QString &text) const {
        return account_sessions_fixture::Observer(r.db).rows(text);
    }
    QByteArray document() const {
        const auto rows = sql("SELECT document FROM subathon_rate_sync_state");
        return rows.isEmpty() ? QByteArray() : rows[0][0].toByteArray();
    }
    void wait(const std::function<bool()> &until, At at = At::current()) const {
        require(QTest::qWaitFor(until, 10000), "The step completes", at);
    }

    // The program up to ready, and the runner that its activation made. The runner still waits.
    void open() {
        const auto status = std::make_shared<std::optional<Status>>();
        r.program = std::make_unique<Program>(r, r, r);
        r.program->start(
            {"--configuration", r.file, "--database", r.db, "--installation", "I",
             "--runtime-directory", r.dir.path()},
            production_profile.writer,
            [this](const Program::Bound &bound, const auto &proceed) {
                writer = &bound.writer, close = bound.drain;
                rates = std::make_unique<RateRunner>(bound.installation, bound.writer, alarm,
                                                     RatePorts{[this] { return now; },
                                                               [this] { return port(); },
                                                               [this] { return ref(); }});
                proceed(true);
            },
            [status](const Startup &s) { *status = s.status; });
        wait([status] { return status->has_value(); });
        require(*status == Status::ready && r.program->unavailable() == Off::not_started,
                "Ready without a Start");
    }
    std::unique_ptr<tw::HttpPort> port() {
        auto port = std::make_unique<Port>();
        port->net = net;
        if (peer)
            port->adapter =
                tw::detail::TwitchHttpLoopback::make({{"api.frankfurter.dev", peer}}, tls::ca_pem(),
                                                     tw::detail::LoopbackHosts::frankfurter);
        return port;
    }
    // The owner's choice, saved by a service of its own on the same writer.
    void choose(std::chrono::milliseconds interval = 12h) {
        rs::Service service(
            "I", rs::Ports{[this](const auto &unit) { return writer->run_idle_owner_work(unit); },
                           [](auto &&...) { return true; }, [this] { return now; },
                           [this] { return ref(); },
                           [](auto &&) { require(false, "The choice sends nothing"); }});
        require(service.restore().outcome == rs::Outcome::unchanged, "No choice before");
        const auto reply =
            service.choose({"owner", "panel", "one", 0},
                           {"Frankfurter/ECB", "EUR", std::chrono::year{2026} / 12 / 23, interval},
                           rs::make_settings_log(on(8)));
        require(reply.outcome == rs::Outcome::accepted, "The choice is saved");
    }
    // A stored choice, whose first request may leave at once.
    void begin() {
        open();
        choose();
        rates->ready();
        armed(0);
    }
    // The order of main.cpp: the exchange, the consoles, the writer.
    void stop() {
        const auto closed = std::make_shared<bool>();
        RateRunner::drain(rates, close)([closed] { *closed = true; });
        wait([closed] { return *closed; });
    }

    void in(const std::function<void(const SqliteWorkSession &)> &body) {
        const auto result = writer->run_idle_owner_work([&](SqliteWorkContext context) {
            const auto session = context.begin();
            body(session);
            session.rollback();
            return QVariant();
        });
        require(result.transaction == Tx::rolled_back, "The writer is idle");
    }
    rs::State state() {
        std::variant<rs::Missing, rs::State, rs::Refusal> found;
        const rs::Day lists[]{std::chrono::year{2026} / 12 / 23};
        in([&](const auto &s) { found = rs::read_state(s, "I", lists); });
        require(std::holds_alternative<rs::State>(found), "A sound state");
        return std::get<rs::State>(found);
    }
    QByteArray summary() {
        const auto s = state();
        auto text = QByteArray::number(s.sent + s.uncertain) + '/' +
                    QByteArray::number(s.uncertain) + '/' + QByteArray::number(s.open.size()) + ' ';
        const auto rows = sql("SELECT (SELECT count(*) FROM subathon_identity_security_audit WHERE "
                              "category='rate_configure_provider_accepted')||','||"
                              "(SELECT count(*) FROM subathon_rate_revisions)||','||"
                              "(SELECT count(*) FROM subathon_rate_decisions)||','||"
                              "(SELECT count(*) FROM subathon_rate_sync_publication_occurrences)");
        text += rows[0][0].toByteArray();
        in([&](const auto &session) {
            const auto head = SqliteRateOverrideUnit(session).head();
            for (const auto &part : std::get<core::EffectiveRateSnapshot>(head).data().components)
                for (const auto &member : part.members)
                    text += ' ' + QByteArray::fromStdString(member.currency) + '=' +
                            QByteArray::fromStdString(core::Exact(member.weight).str());
        });
        return text;
    }
    // Attempt 1 failed like this, and the rates in force are still those of the root.
    void failed(const QByteArray &counts, Kind kind, At at = At::current()) {
        same(summary(), counts + " 1,1,0,0", at);
        const auto s = state();
        require(s.last_failure && s.last_failure->attempt == 1 && s.last_failure->kind == kind &&
                    !s.success,
                "The failed fetch", at);
    }

    void armed(qint64 ms, At at = At::current()) const {
        same(alarm.wake ? "wake in " + QByteArray::number(alarm.delays.back()) : "no wake",
             "wake in " + QByteArray::number(ms), at);
    }
    std::size_t requests() const {
        const std::lock_guard lock(net->lock);
        return net->stored.size();
    }
    void sent(std::size_t wanted, At at = At::current()) const {
        same("sent " + QByteArray::number(requests()), "sent " + QByteArray::number(wanted), at);
    }
    void at(rs::Ms utc, rs::Ms tick) { now = {utc, Tick{now.tick->epoch, tick}}; }
    void fire() {
        const auto wake = std::exchange(alarm.wake, {});
        require(bool(wake), "A wake is armed");
        wake();
    }
    // The wake comes and nothing leaves.
    void nothing(At at = At::current()) {
        const auto before = state();
        fire();
        const auto s = state();
        require(s.open.empty() && s.issued == before.issued, "Nothing leaves", at);
    }
    // The wake reserves this attempt. Its answer waits for the event loop.
    void leave(rs::Number attempt, At at = At::current()) {
        fire();
        const auto s = state();
        require(s.open.size() == 1 && s.open[0].attempt == attempt, "The attempt is reserved", at);
    }
    void send(rs::Number attempt, At at = At::current()) {
        leave(attempt, at);
        const auto held = document();
        const auto arms = alarm.delays.size();
        wait([&] { return alarm.delays.size() > arms; }, at);
        const std::lock_guard lock(net->lock);
        require(net->on_worker && net->stored.back() == held &&
                    net->results.size() == net->stored.size() && state().open.empty(),
                "One answer to the request that left after its reservation was saved", at);
    }
    // Other work that the writer runs in the next turn of the loop.
    void occupy(std::function<void()> done) {
        const auto work = [](SqliteWorkContext context) -> QVariant {
            context.begin().commit();
            return 1;
        };
        require(r.program->enqueue(work, [done](const auto &) { done(); }) == StorageError::none,
                "Other work waits");
    }
    void lose(Fault fault) {
        require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *writer, fault) == StorageError::none,
                "Arm the lost acknowledgement");
    }
    void break_saves() {
        sql("CREATE TRIGGER fault BEFORE UPDATE ON subathon_rate_sync_state "
            "BEGIN SELECT RAISE(ABORT,'x'); END");
    }
    void repair() { sql("DROP TRIGGER fault"); }
    // What the runner made of the last answer.
    rs::Completion completion() const {
        const std::lock_guard lock(net->lock);
        return rate_completion(net->results.back(), now);
    }
    void unanswered(rs::Sent sent) const {
        const auto done = completion();
        const auto *failure = std::get_if<FrankfurterTransportFailure>(&done.result);
        require(done.sent == sent && failure && *failure == FrankfurterTransportFailure::transport,
                "What the transport proves");
    }
    FrankfurterHttpFrame frame(int status, std::size_t bytes, const std::string &body) const {
        const auto done = completion();
        const auto *frame = std::get_if<FrankfurterHttpFrame>(&done.result);
        require(done.sent == rs::Sent::yes && frame && frame->status == status &&
                    frame->wire_body_bytes == bytes && frame->decoded_body == body,
                "The complete reply");
        return *frame;
    }
};

// The first part of B07, B15, B16a and B16b in a process of its own, which then ends at once. It
// tells the requests, the operator lines and whether a wake is still armed.
QByteArray before_the_end(const QByteArray &name, World &w) {
    static QSemaphore never;
    const auto told = [&w] {
        return QByteArray::number(w.requests()) + ' ' + lines.join(',') +
               (w.alarm.wake ? " armed" : " off");
    };
    if (name == "B07")
        w.net->answer = [](const auto &) { return never.acquire(), usd_reply(); };
    w.begin();
    const auto wake = w.alarm.wake;
    if (name == "B15")
        w.lose(Fault::lose_next_commit_ack);
    w.fire();
    if (name == "B07") {
        w.wait([&] { return w.requests() == 1; });
        require(w.state().open.size() == 1, "The request is open");
        return told();
    }
    if (name == "B16b")
        w.break_saves();
    if (name != "B15") {
        w.lose(name == "B16a" ? Fault::lose_next_commit_ack : Fault::lose_next_rollback_ack);
        w.wait([] { return !lines.isEmpty(); });
    }
    wake(); // A further one changes nothing.
    bool ended = false;
    RateRunner::drain(w.rates, [](const auto &done) { done(); })([&ended] { ended = true; });
    w.wait([&ended] { return ended; }); // A request that left after all would count now.
    return told();
}
void lost(const char *name, const QString &db, const QByteArray &wanted) {
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("RATES_FETCH_ROW", name);
    environment.insert("RATES_FETCH_DB", db);
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), QStringList());
    require(process.waitForFinished(30000), "The other process ends");
    same(process.readAllStandardOutput(), wanted);
}
// A new process at N/0 closes attempt 1 as interrupted. After one whole minute attempt 2 leaves.
void interrupted(const QString &db) {
    World w(db);
    w.now.tick = Tick{"N", 0};
    w.open();
    w.rates->ready();
    w.failed("1/1/0", Kind::interrupted);
    w.armed(minute);
    w.at(on(8) + minute - 1, minute - 1);
    w.nothing();
    w.sent(0);
    w.armed(1);
    w.at(on(8, 1), minute);
    w.send(2);
    w.sent(1);
    same(w.summary(), "2/1/0 1,2,1,1 EUR=1 USD=13/10");
}

QByteArray reply(const QByteArray &head, const QByteArray &body) {
    return "HTTP/1.1 " + head + "\r\nContent-Length: " + QByteArray::number(body.size()) +
           "\r\n\r\n" + body;
}
// Attempt 1 of a fresh program to this peer: one connection with these bytes.
struct Fetched {
    tls::Peer peer;
    World w;
    explicit Fetched(const char *name, const QByteArray &bytes,
                     tls::After after = tls::After::stay_open, const QByteArray &wanted = whole_get)
        : peer(tls::answering(name, bytes, after)) {
        w.peer = peer.port();
        w.begin();
        w.send(1);
        const auto seen = peer.observed();
        require(seen.accepted == 1, "One connection");
        same(QByteArrayList(seen.received.begin(), seen.received.end()).join(), wanted);
    }
};

void H01() {
    Fetched f("rates",
              reply("200 OK\r\nX-Part: one\r\nX-Part: two", QByteArray::fromStdString(usd)));
    const auto fields = f.w.frame(200, usd.size(), usd).headers;
    require(fields.size() == 3 && fields[0] == std::pair("X-Part"s, "one"s) &&
                fields[1] == std::pair("X-Part"s, "two"s),
            "Both fields in order");
    same(f.w.summary(), published);
}
void H02() {
    Fetched f("wrong", reply("200 OK", "[]"), tls::After::stay_open, {});
    f.w.unanswered(rs::Sent::no);
    f.w.failed("0/0/0", Kind::transport);
}
void H03() {
    Fetched f("rates", {}, tls::After::close);
    f.w.unanswered(rs::Sent::possibly);
    f.w.failed("1/1/0", Kind::transport);
}
void H04() {
    Fetched moved("rates",
                  reply("302 Found\r\nLocation: https://api.frankfurter.dev/v2/other", {}));
    (void)moved.w.frame(302, 0, {});
    moved.w.failed("1/0/0", Kind::http_failure);
    require(moved.w.state().status_reason == rs::Reason::transient, "No reply to read");
    Fetched packed("rates", reply("200 OK\r\nContent-Encoding: gzip", "[]"));
    (void)packed.w.frame(200, 2, {});
    packed.w.failed("1/0/0", Kind::invalid_document);
    require(packed.w.state().status_reason == rs::Reason::invalid_reply, "Status 200");
}
void H05() {
    Fetched f("rates",
              reply("503 Unavailable\r\nRetry-After: 120\r\nContent-Encoding: gzip", "[]"));
    auto &w = f.w;
    (void)w.frame(503, 2, {});
    w.failed("1/0/0", Kind::unavailable);
    const auto s = w.state();
    require(s.status_reason == rs::Reason::provider_wait && s.waits.relative &&
                s.waits.relative->value.ms == 120'000 && s.waits.relative->value.start->ms == 0,
            "The provider's wait");
    w.at(on(8, 1), minute); // The repeat after a failure alone could leave now.
    w.nothing();
    w.at(on(8, 2), 2 * minute);
    w.send(2);
    require(f.peer.observed().received.size() == 2, "One fresh request");
}
void H06() {
    using enum tw::detail::LoopbackHosts;
    const auto ok = [](const char *name) { return tls::answering(name, reply("200 OK", "ok")); };
    tls::Peer id(ok("id")), api(ok("api")), rates(ok("rates"));
    const auto ask = [&](tw::detail::LoopbackHosts hosts, const std::string &host) {
        const auto adapter =
            tw::detail::TwitchHttpLoopback::make({{"id.twitch.tv", id.port()},
                                                  {"api.twitch.tv", api.port()},
                                                  {"api.frankfurter.dev", rates.port()}},
                                                 tls::ca_pem(), hosts);
        return QByteArray::fromStdString(
            tls::describe(adapter->exchange({"GET", "https://" + host + "/", {}, {}})));
    };
    same(ask(twitch, "api.frankfurter.dev"), "not_sent");
    same(ask(frankfurter, "id.twitch.tv"), "not_sent");
    same(ask(frankfurter, "api.twitch.tv"), "not_sent");
    for (auto *peer : {&id, &api, &rates})
        require(peer->observed().accepted == 0, "No connection");
    const QByteArray reached = R"({200, [("Content-Length","2")], 2 body bytes})";
    same(ask(twitch, "id.twitch.tv"), reached);
    same(ask(twitch, "api.twitch.tv"), reached);
    same(ask(frankfurter, "api.frankfurter.dev"), reached);
}

void B01() {
    World w;
    w.open();
    w.rates->ready();
    for (const auto &clock : {rs::Clock{on(20), Tick{"E", 0}}, rs::Clock{}}) {
        w.now = clock;
        if (w.alarm.wake) { // At most the look at the clocks.
            w.armed(RateRunner::observe_ms);
            w.fire();
        }
    }
    require(w.document().isNull() && lines.isEmpty(), "No row and no report");
    int drains = 0;
    w.close = [&drains, close = w.close](auto drained) { ++drains, close(std::move(drained)); };
    w.stop();
    w.sent(0);
    require(drains == 1 && !w.alarm.wake, "One drain and no wake after it");
}
void B02() {
    World w;
    w.open();
    w.choose();
    w.sql("UPDATE subathon_rate_sync_state SET document=X'52465332'");
    w.rates->ready();
    same(lines.join(','), "rates.refused (unsupported)");
    same(w.document(), "RFS2");
    require(!w.alarm.wake, "No wake");
    w.stop();
    w.sent(0);
}
void B03() {
    World w;
    w.open();
    w.choose();
    w.stop();
    w.open();
    const auto *file = w.r.program->configuration();
    require(!file->twitch_installation_callback_url && !file->streamelements_channel_id,
            "No other provider");
    w.sent(0);
    w.rates->ready();
    w.armed(0);
    w.send(1);
    w.sent(1);
    same(w.summary(), published);
    const auto s = w.state();
    require(s.success->attempt == 1 && s.success->at.utc == on(8) && s.next == on(20),
            "One success at 08:00");
    const auto named = [](const auto &value) {
        return value.toByteArray().contains("rate-request/1/1/latest/1");
    };
    const auto rows = w.sql("SELECT * FROM subathon_rate_observations");
    require(rows.size() == 1 && std::ranges::any_of(rows[0], named), "Request 1 of this choice");
}
void B07() {
    Rig r;
    lost("B07", r.db, "1  armed");
    interrupted(r.db);
}
void B08() {
    World w;
    w.begin();
    w.send(1);
    require(w.state().next == on(20), "The grid");
    w.at(on(19, 59), 12 * hour); // The wall went back one minute.
    const auto old = w.alarm.wake;
    const auto refs = w.refs;
    w.nothing();
    require(w.refs == refs + 1, "One wake of the service");
    w.armed(minute); // The kept target.
    w.at(on(20), 12 * hour + minute);
    w.net->answer = [](const auto &) {
        return tw::HttpResponse{503, {{"Retry-After", "Tue, 01 Dec 2026 20:02:00 GMT"}}, {}};
    };
    w.send(2);
    const auto s = w.state();
    require(s.waits.absolute_utc && s.waits.absolute_utc->value == on(20, 2) && s.retry &&
                s.retry->ms == minute && s.retry->start->ms == 12 * hour + minute,
            "Both waits");
    w.armed(minute);
    w.at(on(20, 1), 12 * hour + 2 * minute);
    w.nothing();
    w.armed(minute); // The UTC target alone.
    w.at(on(20, 2), 12 * hour + 3 * minute);
    w.net->answer = [](const auto &) { return usd_reply(); };
    w.send(3);
    w.at(on(19, 59), 12 * hour + 4 * minute);
    w.nothing();
    old();
    require(w.state().open.empty() && w.state().next == on(32), "No slot comes again");
    w.sent(3);
}
void B09() {
    World w;
    w.now = {};
    w.begin();
    w.send(1);
    auto s = w.state();
    require(s.success && !s.success->at.utc && !s.next && s.unanchored &&
                s.unanchored->ms == 12 * hour && !s.unanchored->start,
            "A success without a time");
    w.armed(minute); // Only the look at the clocks.
    const auto old = w.alarm.wake;
    w.now.tick = Tick{"N", 0};
    w.nothing();
    s = w.state();
    require(s.unanchored->start && s.unanchored->start->epoch == "N", "The interval runs");
    w.armed(minute);
    w.now.tick->ms = 12 * hour - 1;
    w.nothing();
    w.armed(1);
    w.now.tick->ms = 12 * hour;
    old();
    require(w.state().open.empty(), "An old callback does nothing");
    w.send(2);
    w.sent(2);
}
void B13() {
    World w;
    w.begin();
    bool done = false;
    w.occupy([&done] { done = true; });
    const auto refs = w.refs;
    w.fire();
    w.armed(second);
    w.wait([&done] { return done; });
    require(w.refs == refs + 1 && w.state().issued == 0, "One try and no reservation");
    w.sent(0);
    w.at(on(8) + second, second);
    w.send(1);
    w.sent(1);
    same(w.summary(), published);
}
void B14() {
    World w;
    w.begin();
    w.leave(1);
    const auto before = w.summary(), stored = w.document();
    const auto arms = w.alarm.delays.size();
    // Other work holds the writer in every turn of the loop until the answer has come.
    bool busy = true, idle = false;
    const std::function<void()> hold = [&] { busy ? w.occupy(hold) : void(idle = true); };
    hold();
    w.wait([&] { return w.alarm.delays.size() > arms; });
    busy = false;
    w.wait([&idle] { return idle; });
    w.break_saves();
    rs::Ms tick = 0;
    for (int i = 0; i < 7; ++i) {
        tick += w.alarm.delays.back();
        w.at(on(8) + tick, tick);
        w.fire();
        same(w.document(), stored);
        same(w.summary(), before);
    }
    const std::vector<qint64> pauses{1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000};
    require(std::vector(w.alarm.delays.begin() + qsizetype(arms), w.alarm.delays.end()) == pauses,
            "The growing pauses");
    w.repair();
    w.at(on(10), tick + minute);
    const auto fresh = "ref-" + std::to_string(w.refs + 1);
    w.fire();
    same(w.summary(), published);
    const auto s = w.state();
    require(s.success->work == fresh && s.success->at.utc == on(8) && s.success->at.tick->ms == 0 &&
                s.next == on(20),
            "The first receipt under a new name");
    w.sent(1);
}
void B15() {
    Rig r;
    lost("B15", r.db, "0 rates.restart_required off");
    interrupted(r.db);
}
void B16a() {
    Rig r;
    lost("B16a", r.db, "1 rates.restart_required off");
    World w(r.db);
    w.now = {on(11), Tick{"N", 0}};
    w.open();
    w.rates->ready();
    same(w.summary(), published);
    require(w.state().success->at.utc == on(8) && !w.state().last_failure, "The one success");
    w.armed(minute);
    w.at(on(20) - 1, 9 * hour - 1);
    w.nothing();
    w.sent(0);
    w.at(on(20), 9 * hour);
    w.send(2);
}
void B16b() {
    World w; // Only its store.
    lost("B16b", w.r.db, "1 rates.restart_required off");
    w.repair();
    interrupted(w.r.db);
}
void B17() {
    QSemaphore gate;
    World w;
    w.net->answer = [&gate](const auto &) { return (void)gate.tryAcquire(1, 10000), usd_reply(); };
    w.begin();
    const auto first = w.alarm.wake;
    w.leave(1);
    const auto old = w.alarm.wake;
    QByteArrayList events;
    RateRunner::drain(w.rates, [&](auto drained) { // The consoles come next.
        events << w.summary();
        w.close(std::move(drained));
    })([&] { events << "drained"; });
    require(events.isEmpty() && !w.alarm.wake, "The open exchange goes on alone");
    gate.release();
    w.wait([&] { return events.contains("drained"); });
    first();
    old();
    same(events.join(" then "), published + " then drained");
    require(!w.alarm.wake && lines.isEmpty(), "Nothing follows");
    w.sent(1);
}
void B18() {
    World w;
    bool closed = false;
    auto config = tls::answering("rates", {});
    config.answer = [&](const QByteArray &) { // The stop comes, and never an answer.
        const auto stop = [&] { RateRunner::drain(w.rates, w.close)([&] { closed = true; }); };
        QMetaObject::invokeMethod(qApp, stop, Qt::QueuedConnection);
        return tls::Answer{};
    };
    tls::Peer peer(std::move(config));
    w.peer = peer.port(), w.net->deadline = 1000ms;
    w.begin();
    w.leave(1);
    const auto stored = w.document();
    w.break_saves();
    const auto refs = w.refs;
    w.wait([&closed] { return closed; });
    w.unanswered(rs::Sent::possibly);
    require(w.net->took <= 2000ms, "The deadline of the request ends the exchange");
    require(w.refs == refs + 1 && !w.alarm.wake && w.document() == stored,
            "One try to save it, and it stays open");
    w.sent(1);
    w.repair();
    interrupted(w.r.db);
}

// Clocks that are gone when an answer comes and until it is saved, and back before the next look.
void B19() {
    const auto gone = [](World &w, const rs::Clock &clock) {
        w.begin();
        w.leave(1);
        const auto arms = w.alarm.delays.size();
        w.now = clock;
        w.wait([&] { return w.alarm.delays.size() > arms; });
        w.armed(minute); // Only the look at the clocks.
    };
    const auto back = [](World &w, At at = At::current()) {
        w.now = {on(8, 1), Tick{"E", minute}};
        const auto refs = w.refs;
        w.nothing(at);
        require(w.refs == refs + 1, "The service is asked again", at);
        w.armed(minute, at);
    };
    { // A date with a two-digit year, which has no meaning without UTC.
        World w;
        const auto date = "Tuesday, 01-Dec-26 08:02:00 GMT"s;
        w.net->answer = [&date](const auto &) {
            return tw::HttpResponse{503, {{"Retry-After", date}}, {}};
        };
        gone(w, {{}, Tick{"E", 0}});
        auto s = w.state();
        require(s.waits.unresolved_date && s.waits.unresolved_date->value == date && s.retry &&
                    s.retry->ms == minute && s.retry->start->ms == 0,
                "The date waits for UTC");
        back(w);
        s = w.state();
        require(!s.waits.unresolved_date && s.waits.absolute_utc &&
                    s.waits.absolute_utc->value == on(8, 2),
                "The date is read");
        w.at(on(8, 2) - 1, 2 * minute - 1);
        w.nothing();
        w.armed(1);
        w.sent(1);
        w.net->answer = [](const auto &) { return usd_reply(); };
        w.at(on(8, 2), 2 * minute);
        w.send(2);
        w.sent(2);
        same(w.summary(), "2/0/0 1,2,1,1 EUR=1 USD=13/10");
    }
    World w; // A success without a time.
    gone(w, {});
    require(w.state().success && w.state().unanchored && !w.state().unanchored->start,
            "The interval has no start");
    back(w);
    const auto start = w.state().unanchored->start;
    require(start && start->epoch == "E" && start->ms == minute, "The interval runs");
    w.sent(1);
}

// #1577: the success of 08:00 has the rates of 1 December, and the next request is far away. At
// `utc`, and again one minute later, the wake warns so often that the last fetch and the rates are
// old.
void old_rates(rs::Ms utc, int fetch, int basis, bool again = false) {
    World w;
    w.open();
    w.choose(120h);
    w.rates->ready();
    w.send(1);
    require(lines.isEmpty(), "The rates are fresh");
    for (int look = 0; look <= int(again); ++look, utc += minute) {
        w.at(utc, utc - on(8));
        w.nothing();
    }
    same("fetch " + QByteArray::number(lines.count("rates.fetch_old")) + ", rates " +
             QByteArray::number(lines.count("rates.basis_old")) + " of " +
             QByteArray::number(lines.size()),
         "fetch " + QByteArray::number(fetch) + ", rates " + QByteArray::number(basis) + " of " +
             QByteArray::number(fetch + basis));
}
void B20() { old_rates(on(32) - 1, 0, 0); }
void B21() { old_rates(on(32), 1, 0); }
void B22() { old_rates(on(32), 1, 0, true); }
void B23() { old_rates(on(96), 1, 0); }
void B24() { old_rates(on(96) + 1, 1, 1); }
void B25() { old_rates(on(96) + 1, 1, 1, true); }

const std::map<QByteArray, void (*)()> rows{
    {"H01", H01}, {"H02", H02}, {"H03", H03}, {"H04", H04},   {"H05", H05},   {"H06", H06},
    {"B01", B01}, {"B02", B02}, {"B03", B03}, {"B07", B07},   {"B08", B08},   {"B09", B09},
    {"B13", B13}, {"B14", B14}, {"B15", B15}, {"B16a", B16a}, {"B16b", B16b}, {"B17", B17},
    {"B18", B18}, {"B19", B19}, {"B20", B20}, {"B21", B21},   {"B22", B22},   {"B23", B23},
    {"B24", B24}, {"B25", B25}};
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto name = qgetenv("RATES_FETCH_ROW");
    try {
        if (const auto db = qgetenv("RATES_FETCH_DB"); !db.isEmpty()) {
            World w(QFile::decodeName(db));
            std::fputs(before_the_end(name, w).constData(), stdout);
            std::fflush(stdout);
            std::_Exit(0); // The process is lost, whatever is still open.
        }
        rows.at(name)();
        require(tls::failures == 0, "The peers");
    } catch (const std::exception &error) { // On stdout, for the process that waits for this one.
        std::printf("FAIL %s: %s\n", name.constData(), error.what());
        return 1;
    }
    std::printf("PASS %s\n", name.constData());
    return 0;
}
