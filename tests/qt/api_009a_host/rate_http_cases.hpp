// SPDX-License-Identifier: GPL-3.0-or-later
// #1927, http-api-rates-v1: rows R01 to R10 of setup_time_tests.cpp. The program, its store, the
// rate service and the loopback are real. The clock, the wake and the one HttpPort are scripted, so
// no row can reach a provider. Every reply is written here from the contract.
#pragma once
#include "assembly_fixture.hpp"
#include "program/rate_runner.hpp"
#include <QSemaphore>
#include <sstream>
#include <subathon/server/sqlite_rate_overrides.hpp>

namespace assembly::rates {
namespace rs = subathon::server::rate_sync;
namespace tw = subathon::server::twitch;
constexpr auto status_path = "/api/v1/rates/status"sv, choose_path = "/api/v1/rates/choose"sv,
               refresh_path = "/api/v1/rates/refresh"sv;
constexpr rs::Ms minute = 60'000, hour = 60 * minute;
// This time from 1 December 2026, 00:00 UTC. The rows start at 08:00.
constexpr rs::Ms on(rs::Ms hours, rs::Ms ms = 0) { return 1'796'083'200'000 + hours * hour + ms; }
const auto conflict = failure("HTTP/1.1 409 Conflict", "conflict"),
           invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");

inline std::string quoted(const std::string &text) { return '"' + text + '"'; }
inline std::string quoted(rs::Ms n) { return quoted(std::to_string(n)); }
// Both members, and the source of a choice. All are JSON texts.
inline std::string body(const std::string &id, const std::string &seen,
                        const std::string &of = {}) {
    return R"({"operation_id":)" + id + R"(,"expected_revision":)" + seen +
           (of.empty() ? "}" : R"(,"source":)" + of + '}');
}
const std::string source = R"("frankfurter_ecb")";
// This reply with other values, as `name:JSON` with spaces between.
inline std::string edited(std::string text, const std::string &changes) {
    std::istringstream all(changes);
    for (std::string one; all >> one;) {
        const auto name = one.find(':');
        const auto at = text.find('"' + one.substr(0, name) + "\":") + name + 3;
        const auto end = text[at] == '[' ? text.find(']', at) + 1 : text.find_first_of(",}", at);
        text.replace(at, end - at, one.substr(name + 1));
    }
    return ok_reply(text);
}
// The reply to a command. Without changes it is accepted for the first time, and nothing leaves.
inline std::string receipt(const std::string &id, const std::string &changes = {}) {
    return edited(R"({"operation_id":")" + id +
                      R"(","outcome":"accepted","cause":null,)"
                      R"("attempt":null,"eligible_utc_ms":null,"replayed":false})",
                  changes);
}
const auto unselected =
    ok_reply(R"({"available":["frankfurter_ecb"],"revision":"0","state":null})");
// The status. Without changes it is the one right after the choice.
inline std::string shown(const std::string &changes = {}) {
    return edited(
        R"({"available":["frankfurter_ecb"],"revision":"1","state":{"source":"frankfurter_ecb",)"
        R"("interval_ms":"43200000","fetch_threshold_ms":"86400000",)"
        R"("publication_threshold_ms":"259200000","newest":null,"press":null,)"
        R"("next_slot_utc_ms":null,"permitted_utc_ms":"1796112000000",)"
        R"("history":"never_succeeded","success_utc_ms":null,"fetch_age_ms":null,)"
        R"("fetch_warning":"no_fetch","result":null,"last_failure":null,"basis":[],)"
        R"("requests":"0","uncertain":"0","waits":[]}})",
        changes);
}
inline std::string basis(rs::Ms fetched, const std::string &warning = "clear") {
    return R"( basis:[{"rate_date":"2026-12-01","date_warning":")" + warning +
           R"(","fetched_utc_ms":)" + quoted(fetched) + "}] ";
}
// The changes of one success with the rates of 1 December. The first slot stays 20:00.
inline std::string fetched(const std::string &revision, rs::Ms at, const std::string &requests) {
    return "revision:" + quoted(revision) + " requests:" + quoted(requests) + basis(at) +
           "permitted_utc_ms:" + quoted(at) + " success_utc_ms:" + quoted(at) +
           R"( next_slot_utc_ms:"1796155200000" history:"succeeded" fetch_age_ms:"0")"
           R"( fetch_warning:"clear" )";
}
inline pg::RateExchange usd(const std::string &rate) {
    return tw::HttpResponse{
        200, {}, R"([{"date":"2026-12-01","base":"EUR","quote":"USD","rate":)" + rate + "}]"};
}

// A server without the routes has no member for the runner and gets the same requests.
void lend(auto &deployment, const std::function<pg::RateRunner *()> &runner) {
    if constexpr (requires { deployment.rates = runner; })
        deployment.rates = runner;
}
// The rate service of one rig. It ends before the rig closes the writer.
struct Rates final : sd::LiveScheduler {
    // An exchange waits on the worker until the row gives its answer.
    struct Port final : tw::HttpPort {
        Rates &x;
        explicit Port(Rates &of) : x(of) {}
        pg::RateExchange exchange(const tw::HttpRequest &) override {
            ++x.sent;
            return x.answers.tryAcquire(1, 20000) ? x.answer : tw::TransportFailure::not_sent;
        }
    };
    AssemblyRig &r;
    rs::Clock now{on(8), rs::Tick{"E", 0}};
    std::vector<qint64> delays; // of each armed wake
    std::function<void()> wake;
    std::atomic<int> sent = 0;
    QSemaphore answers;
    pg::RateExchange answer = tw::TransportFailure::not_sent;
    std::string replies;
    std::function<void()> timed;  // The service asks for the time.
    std::function<void()> looked; // The server looks for the runner, after a first right.
    std::unique_ptr<pg::RateRunner> runner;

    void arm(std::int64_t ms, std::function<void()> fn) override {
        delays.push_back(ms);
        wake = std::move(fn);
    }
    void cancel() override { wake = {}; }
    // The program and a runner on its lent writer, which is not ready yet.
    explicit Rates(AssemblyRig &rig) : r(rig) {
        auto d = r.deployment(true);
        lend(d, [this] {
            if (looked)
                looked();
            return runner.get();
        });
        r.launch_scripted(std::move(d));
        require(r.ready(), "a started program");
        runner = std::make_unique<pg::RateRunner>(
            "I", *r.writer, *this,
            pg::RatePorts{[this] {
                              if (timed)
                                  timed();
                              return now;
                          },
                          [this] { return std::make_unique<Port>(*this); },
                          [] { return QUuid::createUuid().toString().toStdString(); }});
    }
    ~Rates() override {
        const auto ended = std::make_shared<bool>(false);
        answers.release(8);
        pg::RateRunner::drain(runner, [](auto done) { done(); })([ended] { *ended = true; });
        if (!QTest::qWaitFor([ended] { return *ended; }, 30000))
            std::_Exit(90); // no fabricated end of the worker
    }
    void open() {
        require(r.owner(), "signed-in owner");
        runner->ready();
    }
    std::string ask(std::string_view path, const std::string &text, std::string_view lines) {
        const auto reply = r.wire(AssemblyRig::post_json(path, text, lines)).bytes;
        replies += reply;
        return reply;
    }
    // The requests of these credentials, else of the owner.
    using Lines = std::optional<std::string>;
    std::string status(const Lines &lines = {}) {
        return ask(status_path, "{}", lines.value_or(r.auth()));
    }
    std::string choose(const std::string &id, const std::string &seen, const Lines &lines = {}) {
        return ask(choose_path, body(quoted(id), quoted(seen), source), lines.value_or(r.auth()));
    }
    std::string refresh(const std::string &id, const std::string &seen, const Lines &lines = {}) {
        return ask(refresh_path, body(quoted(id), quoted(seen)), lines.value_or(r.auth()));
    }
    std::string all(const std::string &lines) {
        return status(lines) + choose("01", "0", lines) + refresh("02", "1", lines);
    }

    void at(rs::Ms utc) { now = {utc, rs::Tick{now.tick->epoch, utc - on(8)}}; }
    bool leaves(int count) {
        return QTest::qWaitFor([&] { return sent == count; }, 10000);
    }
    // The armed wake sends this request, which then waits for its answer.
    bool fire(int count) {
        const auto armed = std::exchange(wake, {});
        return armed && (armed(), leaves(count));
    }
    // The open request gets this answer, and the runner has saved it.
    bool settle(pg::RateExchange with) {
        const auto arms = delays.size();
        answer = std::move(with);
        answers.release();
        return QTest::qWaitFor([&] { return delays.size() > arms; }, 10000);
    }
    // The requests that left. The revision and requests/uncertain/open of the state. The choices in
    // the change log, and how many are the one of the owner at 08:00. The rate revisions, the
    // decisions, the publications and the rates in force.
    std::string stored() {
        std::string text;
        const auto read = [&text](const SqliteWorkContext &context) {
            const auto session = context.begin();
            const rs::Day lists[]{std::chrono::year{2026} / 12 / 23};
            const auto found = rs::read_state(session, "I", lists);
            text = std::holds_alternative<rs::Missing>(found) ? "none" : "";
            if (const auto *s = std::get_if<rs::State>(&found))
                text = std::to_string(s->revision) + ' ' + std::to_string(s->sent + s->uncertain) +
                       '/' + std::to_string(s->uncertain) + '/' + std::to_string(s->open.size());
            const auto rows = session.execute(
                {"SELECT ' '||count(*)||','||total(target_ref=CAST('Frankfurter/ECB EUR' AS BLOB) "
                 "AND subject_ref=X'31' AND utc_ms=1796112000000 AND actor_ref=(SELECT account_ref "
                 "FROM subathon_accounts WHERE account_ref<>X'42'))||' '||"
                 "(SELECT count(*) FROM subathon_rate_revisions)||','||"
                 "(SELECT count(*) FROM subathon_rate_decisions)||','||"
                 "(SELECT count(*) FROM subathon_rate_sync_publication_occurrences) FROM "
                 "subathon_identity_security_audit WHERE "
                 "category='rate_configure_provider_accepted'",
                 {}});
            text += rows[0][0].toString().toStdString();
            const auto head = SqliteRateOverrideUnit(session).head();
            for (const auto &part :
                 std::get<subathon::core::EffectiveRateSnapshot>(head).data().components)
                for (const auto &member : part.members)
                    text +=
                        ' ' + member.currency + '=' + subathon::core::Exact(member.weight).str();
            session.rollback();
            return QVariant();
        };
        const auto idle = [&] {
            return r.writer->run_idle_owner_work(read).transaction ==
                   TransactionOutcome::rolled_back;
        };
        return QTest::qWaitFor(idle, 10000) ? std::to_string(sent) + " sent, " + text : "busy";
    }
};

inline std::string first_line(const std::string &reply) {
    return reply.substr(0, reply.find('\r'));
}
// Whole replies byte for byte. A failure names the case and shows only the two status lines.
#define SAME_IN(name, actual, expected)                                                            \
    do {                                                                                           \
        const std::string got = (actual), wanted = (expected);                                     \
        QVERIFY2(got == wanted,                                                                    \
                 (name + ": " + rates::first_line(got) + ", not " + rates::first_line(wanted))     \
                     .c_str());                                                                    \
    } while (false)
#define SAME(actual, expected) SAME_IN(std::string("the reply of this line"), actual, expected)

// The stored state gets each of these bytes (hex, rate_sync's RFS1) in the place of the `right`
// ones. The store still accepts it, but no reply of the schema fits, so this request gets 503
// without details. With the right bytes its reply is this one again.
inline void refused(Rates &x, const char *right, std::initializer_list<const char *> wrong,
                    const auto &ask, const std::string &reply) {
    const auto put = [&x](const QByteArray &to) {
        x.r.exec("UPDATE subathon_rate_sync_state SET document=X'" + to.toHex() + "'");
    };
    const auto kept = x.r.value("SELECT document FROM subathon_rate_sync_state").toByteArray();
    const auto from = QByteArray::fromHex(right);
    const auto at = kept.lastIndexOf(from);
    QVERIFY(at > 0);
    const auto stored = x.stored();
    std::string others; // One run names every case with another reply.
    for (const std::string bytes : wrong) {
        put(QByteArray(kept).replace(at, from.size(), QByteArray::fromHex(bytes.c_str())));
        const auto read = x.stored(), got = ask();
        put(kept);
        QCOMPARE(read, stored);
        SAME_IN(bytes, ask(), reply);
        if (got != failure("HTTP/1.1 503 Service Unavailable", "unavailable"))
            others += bytes + ": " + first_line(got) + ". ";
    }
    QCOMPARE(others, "");
}

inline void r01(AssemblyRig &&r) {
    Rates x(r);
    x.open();
    SAME(x.status(), unselected);
    SAME(x.refresh("01", "0"), conflict);
    const std::string one = R"("01")", zero = R"("0")";
    const auto both = [&](const std::string &id, const std::string &seen) {
        return std::array{std::pair{choose_path, body(id, seen, source)},
                          std::pair{refresh_path, body(id, seen)}};
    };
    std::vector<std::pair<std::string_view, std::string>> wrong{
        {status_path, "[]"},
        {status_path, R"({"source":null})"},
        {choose_path, body(one, zero)},
        {choose_path, body(one, zero, source + R"(,"interval_ms":"1")")},
        {choose_path, R"({"operation_id":"01","source":"frankfurter_ecb"})"},
        {refresh_path, body(one, zero, source)},
        {refresh_path, R"({"expected_revision":"0"})"}};
    for (const auto *of : {R"("open_exchange_rates")", R"("Frankfurter/ECB")", "null", "1"})
        wrong.emplace_back(choose_path, body(one, zero, of));
    for (const auto *seen :
         {"0", "null", R"("")", R"("00")", R"("-1")", R"("1e0")", R"("18446744073709551616")"})
        std::ranges::copy(both(one, seen), std::back_inserter(wrong));
    for (const auto *id : {"10", "null", R"("")", R"("012")", R"("0A")", R"("0g")"})
        std::ranges::copy(both(id, zero), std::back_inserter(wrong));
    int number = 0;
    for (const auto &lines : {r.auth(), std::string()}) { // before the credentials
        for (const auto &[path, text] : wrong)
            SAME_IN("case " + std::to_string(++number), x.ask(path, text, lines), invalid);
        for (const auto &[path, text] : both(quoted(std::string(513, 'f')), zero))
            SAME(x.ask(path, text, lines),
                 failure("HTTP/1.1 413 Payload Too Large", "resource_limit"));
        for (const auto &[path, text] : both(R"("01","operation_\u0069d":"01")", zero))
            SAME(x.ask(path, text, lines), failure("HTTP/1.1 400 Bad Request", "invalid_json"));
    }
    const std::string longest(512, 'f'), most = "18446744073709551615";
    SAME(x.refresh(longest, most) + x.choose(longest, most), conflict + conflict);
    QCOMPARE(x.stored(), "0 sent, none 0,0.0 1,0,0");
    QVERIFY(x.delays == std::vector<qint64>{minute});
}

inline void r02(AssemblyRig &&r) {
    Rates x(r);
    x.open();
    const auto login = payload(r.login()); // {"session_token":"<64 characters>"}
    QCOMPARE(login.size(), std::size_t(84));
    const auto second = bearer(login.substr(18, 64));
    SAME(x.status(), unselected);
    SAME(x.status(second), unselected);
    SAME(x.choose("01", "0"), receipt("01"));
    SAME(x.choose("01", "0"), receipt("01", "replayed:true"));
    SAME(x.refresh("01", "0"), conflict);
    SAME(x.choose("02", "0", second), conflict);
    SAME(x.choose("02", "1", second), receipt("02", R"(outcome:"unchanged")"));
    SAME(x.status(), shown());
    QCOMPARE(x.stored(), "0 sent, 1 0/0/0 1,1.0 1,0,0");
    QVERIFY(x.delays == (std::vector<qint64>{minute, 0}));
    // The saved decision: pending without a reason and with one of a fetch, then accepted with a
    // reason and with a time.
    refused(
        x, "0000000000", {"0003000000", "00030f0000", "00000b0000", "00000000010000000000000001"},
        [&x] { return x.choose("01", "0"); }, receipt("01", "replayed:true"));
}

inline void r03(AssemblyRig &&r) {
    Rates x(r);
    x.open();
    SAME(x.choose("01", "0"), receipt("01"));
    QVERIFY(x.fire(1));
    SAME(x.refresh("02", "2"), receipt("02", R"(outcome:"joined" attempt:"1")"));
    SAME(x.status(), shown(R"(revision:"2" newest:"1" requests:"1" uncertain:"1")"));
    QCOMPARE(x.stored(), "1 sent, 2 1/1/1 1,1.0 1,0,0");
    QVERIFY(x.settle(usd("1.30")));
    SAME(x.status(), shown(fetched("3", on(8), "1")));
    QCOMPARE(x.stored(), "1 sent, 3 1/0/0 1,1.0 2,1,1 EUR=1 USD=13/10");
    x.at(on(10));
    SAME(x.refresh("03", "3"), receipt("03", R"(attempt:"2")"));
    QVERIFY(x.leaves(2));
    SAME(x.refresh("04", "3"), conflict);
    QVERIFY(x.settle(usd("1.40")));
    SAME(x.refresh("03", "3"), receipt("03", R"(attempt:"2" replayed:true)"));
    SAME(x.status(), shown(fetched("5", on(10), "2")));
    SAME(x.choose("01", "0"), conflict);
    QCOMPARE(x.stored(), "2 sent, 5 2/0/0 1,1.0 3,2,2 EUR=1 USD=7/5");
}

inline void r04(AssemblyRig &&r) {
    const std::string secret = "PrivateProviderText";
    const auto hidden = [&secret](const std::string &s) {
        return s.find(secret) == std::string::npos;
    };
    Rates x(r);
    x.open();
    SAME(x.choose("01", "0"), receipt("01"));
    QVERIFY(x.fire(1) && x.settle(usd("1.30")));
    x.at(on(10));
    SAME(x.refresh("02", "3"), receipt("02", R"(attempt:"2")"));
    QVERIFY(x.leaves(2));
    QVERIFY(x.settle(tw::HttpResponse{503, {{"Retry-After", "120"}, {"X-Note", secret}}, secret}));
    const auto failed = R"(last_failure:{"attempt":"2","utc_ms":"1796119200000"} )"s;
    const auto wait =
        shown(fetched("5", on(8), "2") + failed +
              R"(permitted_utc_ms:"1796119320000" fetch_age_ms:"7200000" result:"provider_wait" )"
              R"(waits:["retry","provider_wait"])");
    SAME(x.status(), wait);
    SAME(x.refresh("03", "5"), receipt("03", R"(outcome:"held" cause:"provider_wait")"));
    SAME(x.status(), wait);
    QCOMPARE(x.stored(), "2 sent, 5 2/0/0 1,1.0 2,1,1 EUR=1 USD=13/10");
    x.at(on(10, 2 * minute));
    QVERIFY(x.fire(3) && x.settle(usd("1.40")));
    SAME(x.status(), shown(fetched("7", on(10, 2 * minute), "3") + failed));
    QCOMPARE(x.stored(), "3 sent, 7 3/0/0 1,1.0 3,2,2 EUR=1 USD=7/5");
    QVERIFY(hidden(x.replies) && std::ranges::all_of(messages(), hidden));
    x.at(on(12));
    SAME(x.refresh("04", "7"), receipt("04", R"(attempt:"4")"));
    QVERIFY(x.leaves(4) && x.settle(tw::HttpResponse{500, {}, {}}));
    const auto transient =
        shown(fetched("9", on(10, 2 * minute), "4") +
              R"(last_failure:{"attempt":"4","utc_ms":"1796126400000"} fetch_age_ms:"7080000" )"
              R"(permitted_utc_ms:"1796126460000" result:"transient" waits:["retry"])");
    SAME(x.status(), transient);
    // Failed because of `busy`, then for a reason without a name, which must not read as null.
    refused(x, "0a030f01", {"0a030b01", "0a030301"}, [&x] { return x.status(); }, transient);
}

// `r` is the rig that can add a second account.
void r05(auto &&r) {
    Rates x(r);
    x.open();
    const std::string other(64, 'b');
    r.other(other);
    const auto three = [](const std::string &reply) { return reply + reply + reply; };
    const auto strangers = [&] {
        return x.all(bearer(other)) + x.all("") + x.all(r.auth() + origin_line) +
               x.all(account_cookie(r.token) + std::string(marker) + origin_line);
    };
    const auto refused =
        three(forbidden) + three(unauthorized) + three(forbidden) + three(unavailable);
    SAME(strangers(), refused);
    QCOMPARE(x.stored(), "0 sent, none 0,0.0 1,0,0");
    SAME(x.choose("01", "0"), receipt("01"));
    SAME(strangers(), refused); // also of the saved choice
    const auto expiry = r.value("SELECT max(expires_utc_ms) FROM subathon_account_sessions");
    r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
           "authenticated_utc_ms=1,expires_utc_ms=2");
    SAME(x.all(r.auth()), three(unauthorized));
    r.exec("UPDATE subathon_account_sessions SET expires_utc_ms=" + expiry.toString());
    SAME(x.status(), shown());
    SAME(r.logout(r.auth()), ok_reply("{}"));
    SAME(x.all(r.auth()), three(unauthorized));
    QCOMPARE(x.stored(), "0 sent, 1 0/0/0 1,1.0 1,0,0");
    QVERIFY(x.delays == (std::vector<qint64>{minute, 0}));
}

// One process has one native listener, so the lost choice runs in a child on the store of the
// parent, which opens it again.
inline void r06_child(AssemblyRig &r) {
    Rates x(r);
    QVERIFY(r.libraryOwner() && r.signIn());
    x.runner->ready();
    const auto old = x.wake;
    r.lose_next_commit();
    SAME(x.choose("01", "0"), failure("HTTP/1.1 503 Service Unavailable", "outcome_unknown"));
    const auto saved = r.image("subathon_rate_sync_state");
    QVERIFY(saved.size() == 1 && !x.wake && logged("rates.restart_required"));
    SAME(x.choose("01", "0"), unavailable);
    old();
    QVERIFY(x.sent == 0 && !x.wake && r.image("subathon_rate_sync_state") == saved);
}
inline void r06(AssemblyRig &&r) {
    if (const auto db = qEnvironmentVariable("RATES_HTTP_DB"); !db.isEmpty()) {
        r.db = db;
        return r06_child(r);
    }
    Child child;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("RATES_HTTP_DB", r.db);
    child.process.setProcessEnvironment(environment);
    child.process.start(QCoreApplication::applicationFilePath(), {"R06"});
    const bool ended = child.exited(90000) && child.process.exitCode() == 0;
    const auto said = child.process.readAllStandardOutput();
    QVERIFY2(ended && said.contains("PASS   : SetupTimeTests::R06()"),
             said.sliced(std::max<qsizetype>(0, said.indexOf("FAIL!"))).constData());
    Rates x(r);
    x.now = {on(9), rs::Tick{"N", 0}};
    // Behind the work of the sign-in, because a busy writer puts off the start of the runner.
    QVERIFY(r.signIn() && r.through_writer("SELECT 1"));
    x.runner->ready();
    SAME(x.choose("01", "0"), receipt("01", "replayed:true"));
    QCOMPARE(x.stored(), "0 sent, 1 0/0/0 1,1.0 1,0,0");
    QVERIFY(x.delays == std::vector<qint64>{0});
    QVERIFY(x.fire(1) && x.settle(usd("1.30")));
    QCOMPARE(x.stored(), "1 sent, 3 1/0/0 1,1.0 2,1,1 EUR=1 USD=13/10");
}

inline void r07(AssemblyRig &&r) {
    Rates x(r);
    QVERIFY(r.owner());
    SAME(x.all(r.auth()), unavailable + unavailable + unavailable);
    QVERIFY(x.delays.empty());
    x.runner->ready();
    Filler queue(*r.program);
    QVERIFY(queue.fill() > 0);
    for (const auto &[path, text] : {std::pair{status_path, std::string("{}")},
                                     {choose_path, body(R"("01")", R"("0")", source)},
                                     {refresh_path, body(R"("02")", R"("0")")}})
        QCOMPARE(r.ending(AssemblyRig::post_json(path, text, r.auth())), refused_at_once);
    QVERIFY(queue.drain());
    QCOMPARE(x.stored(), "0 sent, none 0,0.0 1,0,0");
    QVERIFY(x.delays == std::vector<qint64>{minute});
    SAME(x.choose("01", "0"), receipt("01"));
    QVERIFY(x.fire(1) && x.settle(usd("1.30")));
    const auto arms = x.delays.size();
    for (const auto &[time, date] :
         {std::pair{on(32), "clear"}, {on(96), "clear"}, {on(96, 1), "due"}}) {
        x.at(time);
        SAME(x.status(), shown(fetched("3", on(8), "1") + basis(on(8), date) + "permitted_utc_ms:" +
                               quoted(time) + " fetch_age_ms:" + quoted(time - on(8)) +
                               R"( fetch_warning:"due")"));
    }
    QCOMPARE(x.stored(), "1 sent, 3 1/0/0 1,1.0 2,1,1 EUR=1 USD=13/10");
    QVERIFY(x.delays.size() == arms && x.wake);
}

// The session ends inside a refresh: before its save, then together with it, before it leaves.
inline void r08(AssemblyRig &&r) {
    Rates x(r);
    x.open();
    SAME(x.choose("01", "0"), receipt("01"));
    QVERIFY(x.fire(1) && x.settle(usd("1.30")));
    x.at(on(10));
    const auto expiry =
        r.value("SELECT max(expires_utc_ms) FROM subathon_account_sessions").toString();
    const QString end = "UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
                        "authenticated_utc_ms=1,expires_utc_ms=";
    x.looked = [&] { r.exec(end + '2'); };
    SAME(x.refresh("02", "3"), unauthorized);
    QCOMPARE(x.stored(), "1 sent, 3 1/0/0 1,1.0 2,1,1 EUR=1 USD=13/10");
    x.looked = {};
    r.exec(end + expiry);
    r.exec("CREATE TRIGGER ended AFTER UPDATE ON subathon_rate_sync_state BEGIN " + end + "2; END");
    SAME(x.refresh("03", "3"), unauthorized);
    // The save and the way back are two changes. The reservation is neither open nor counted.
    QCOMPARE(x.stored(), "1 sent, 5 1/0/0 1,1.0 2,1,1 EUR=1 USD=13/10");
    r.exec("DROP TRIGGER ended");
    r.exec(end + expiry);
    const auto queued = shown(fetched("5", on(8), "1") + "permitted_utc_ms:" + quoted(on(10)) +
                              R"( fetch_age_ms:"7200000" press:"denied")");
    SAME(x.status(), queued);
    // The refresh waits because of a failed fetch, then for a reason without a name.
    refused(
        x, "0001000000000005", {"000f000000000005", "0003000000000005"},
        [&x] { return x.status(); }, queued);
}

// A refresh at 10:00 after the first rates, whose own save ends the session.
inline const auto ended = "EXISTS(SELECT 1 FROM subathon_account_sessions WHERE expires_utc_ms=2)";
inline bool ending_with_the_save(Rates &x) {
    x.open();
    const bool first = x.choose("01", "0") == receipt("01") && x.fire(1) && x.settle(usd("1.30"));
    x.at(on(10));
    x.r.exec("CREATE TRIGGER ending AFTER UPDATE ON subathon_rate_sync_state BEGIN UPDATE "
             "subathon_account_sessions SET lifetime_started_utc_ms=1,authenticated_utc_ms=1,"
             "expires_utc_ms=2; END");
    return first;
}
// The way back of the reservation is saved, and the server does not learn it.
inline void r09(AssemblyRig &&r) {
    Rates x(r);
    QVERIFY(ending_with_the_save(x));
    const auto old = x.wake;
    bool armed = false;
    x.timed = [&] { // First before the save, then between it and the way back.
        if (!armed && r.value(QString("SELECT ") + ended).toBool()) {
            armed = true;
            r.lose_next_commit();
        }
    };
    SAME(x.refresh("02", "3"), failure("HTTP/1.1 503 Service Unavailable", "outcome_unknown"));
    QVERIFY(armed && !x.wake && logged("rates.restart_required"));
    old();
    QVERIFY(x.sent == 1 && !x.wake);
}
// The store refuses the way back, so the reservation stays until the next wake.
inline void r10(AssemblyRig &&r) {
    Rates x(r);
    QVERIFY(ending_with_the_save(x));
    r.exec(QString("CREATE TRIGGER refusing BEFORE UPDATE ON subathon_rate_sync_state WHEN ") +
           ended + " BEGIN SELECT RAISE(ABORT,'x'); END");
    const auto press = AssemblyRig::post_json(refresh_path, body(R"("02")", R"("3")"), r.auth());
    QCOMPARE(r.ending(press), closed_at_once);
    QCOMPARE(x.stored(), "1 sent, 4 2/1/1 1,1.0 2,1,1 EUR=1 USD=13/10");
    r.exec("DROP TRIGGER refusing");
    QVERIFY(x.fire(1));
    QCOMPARE(x.stored(), "1 sent, 5 1/0/0 1,1.0 2,1,1 EUR=1 USD=13/10");
}
} // namespace assembly::rates
