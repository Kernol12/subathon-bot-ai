// SPDX-License-Identifier: GPL-3.0-or-later
// #1468 (API-009a-3) wire rig: the #1467 Stack (real Program, production Host, shipping
// transport over loopback, real SQL) with a scripted reference clock and a manual scheduler, so
// Start and pause observations are the row's samples. The owner session comes from the composed
// flows themselves: M4 console code, M1 owner setup, then login (whose committed grant gives the
// owner the timer USE, 1467.3 Q3). Expected bytes come from BF §5, http-api-v1 (H) §4/§4.1,
// session-transport-v1 §2 and TL (http-api-timer-lifecycle-v1), never from the program.
#pragma once
#include "../api_009a/start_seed.hpp"
#include "fixture.hpp"
#include "sqlite_successor_catalog.hpp"

#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/sqlite_permission_graph.hpp>

namespace api009a3host {
using namespace api009ahost;
namespace seed = api009a_seed;

constexpr auto timer_path = "/api/v1/timer"sv, start_path = "/api/v1/timer/start"sv,
               pause_path = "/api/v1/timer/manual-pause"sv;
constexpr auto start_body = R"({"operation_id":"01"})"sv;
constexpr auto pause_body = R"({"operation_id":"02","paused":true})"sv;
inline const std::string origin_line = "Origin: " + std::string(origin) + "\r\n";

// BF §5 head with the H §4 headers; an admitted correlation is echoed after them (RH l.94-99).
inline std::string ok_reply(std::string_view body, std::string_view correlation = {}) {
    std::string out = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                      "\r\nConnection: close\r\nCache-Control: no-store\r\n"
                      "Content-Type: application/json\r\nX-Content-Type-Options: nosniff\r\n";
    if (!correlation.empty())
        out += "X-Subathon-Correlation-Id: " + std::string(correlation) + "\r\n";
    return out + "\r\n" + std::string(body);
}
// TL l.224-227 (L01, L02, L04).
constexpr auto l01 =
    R"({"lifecycle":"ready","phase":null,"main_ms":null,"grace_ms":null,)"
    R"("awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":null})"sv;
constexpr auto l02 = R"({"lifecycle":"active","phase":"main","main_ms":"3600000",)"
                     R"("grace_ms":"120000","awaiting_confirmation":false,"pause_reasons":[],)"
                     R"("observed_utc_ms":"1000"})"sv;
constexpr auto l04 = R"({"lifecycle":"active","phase":"main","main_ms":"3598000",)"
                     R"("grace_ms":"120000","awaiting_confirmation":false,)"
                     R"("pause_reasons":["manual"],"observed_utc_ms":"3000"})"sv;
inline QByteArray bytes_of(std::string_view s) { return {s.data(), qsizetype(s.size())}; }

// The scripted reference clock and manual scheduler; a base before Stack, so they outlive it.
struct Script : ReferenceClockSampler, sd::LiveScheduler {
    ReferenceClockSample now{0, 1000};
    std::function<void()> wake;
    ReferenceClockSampleResult sample() override { return now; }
    void arm(std::int64_t, std::function<void()> fn) override { wake = std::move(fn); }
    void cancel() override { wake = {}; }
};

struct TimerStack : Script, Stack {
    SqliteWriter *writer = nullptr; // the program's writer, lent by the production activation
    std::string token;              // the owner's bearer token

    // A startup that ends unready after activation (base: review_pending is clock_unavailable)
    // leaves Serving serving, which Stack::stop does not stop: stop Serving here first.
    ~TimerStack() {
        if (stopped || ready() || !served || served->first != Serve::serving)
            return;
        stopped = true;
        auto done = std::make_shared<bool>(false);
        serving->stop([done] { *done = true; });
        if (!QTest::qWaitFor([done] { return *done; }, 30000))
            std::_Exit(90); // fixture: no fabricated shutdown
    }

    // Stack::launch with the scripted clock and scheduler.
    void launch_scripted(pg::Deployment d) {
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(*this),
                                                entropy, static_cast<sd::LiveScheduler &>(*this));
        serving = std::make_unique<pg::Serving>(std::move(d));
        program->start(
            arguments(), limits,
            [this](const pg::Program::Bound &bound, std::function<void(bool)> proceed) {
                writer = &bound.writer;
                serving->start(bound, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    proceed(s == Serve::serving);
                });
            },
            [this](pg::Startup s) {
                active_at_ready = serving->host() && serving->host()->inspect().storage_active;
                startup = std::move(s);
            });
        require(QTest::qWaitFor([this] { return startup.has_value(); }, 60000),
                "FIXTURE: startup completion");
    }
    // M4 code, M1 owner setup, login; the login's grant work is settled through the writer.
    bool owner() {
        if (!enroll())
            return false;
        const auto e = login();
        const auto m = QRegularExpression(R"re(^\{"session_token":"([0-9a-f]{64})"\}$)re")
                           .match(QString::fromStdString(payload(e)));
        if (status_line(e) != "HTTP/1.1 200 OK" || !m.hasMatch())
            return false;
        token = m.captured(1).toStdString();
        return through_writer("SELECT count(*) FROM subathon_identity_security_audit WHERE "
                              "category='owner_permissions_provisioned'") ==
               std::optional<qint64>(1);
    }
    std::string auth() const { return bearer(token); }
    // The three family requests with the given credential lines (and extra field lines).
    static std::string get(std::string_view lines) { return request("GET", timer_path, lines); }
    static std::string post_json(std::string_view target, std::string_view body,
                                 std::string_view lines) {
        return request("POST", target,
                       std::string(lines) + "Content-Type: application/json\r\nContent-Length: " +
                           std::to_string(body.size()) + "\r\n") +
               std::string(body);
    }
    static std::vector<std::string> family(std::string_view lines) {
        return {get(lines), post_json(start_path, start_body, lines),
                post_json(pause_path, pause_body, lines)};
    }
    std::string exchange(std::string_view text) { return send(text).bytes; }
};

// A store sealed by the production fresh-store entry with installation I, an independent W1
// of the sample file at UTC 1000 and a pending keyed pair (start_seed.hpp), before launch.
inline void pending_store(const QString &db) {
    {
        SqliteWriter w;
        require(w.open(db) == StorageError::none, "FIXTURE: blank store");
        auto result = std::make_shared<std::optional<MigrationResult>>();
        require(
            sd::enqueue_fresh_store(w, {}, [result](auto r) { *result = std::move(r); }).error ==
                    StorageError::none &&
                QTest::qWaitFor([result] { return result->has_value(); }, 10000) &&
                (**result).work.transaction == TransactionOutcome::committed,
            "FIXTURE: fresh store committed");
    }
    QFile sample(API_009A_SAMPLE);
    require(sample.open(QIODevice::ReadOnly), "FIXTURE: sample file");
    const auto decoded = decode_server_file(sample.readAll());
    const auto *file = std::get_if<ServerFileConfiguration>(&decoded);
    require(file, "FIXTURE: sample resolves");
    seed::commit(db, [](const SqliteWorkSession &s) {
        (void)s.execute(
            {"INSERT INTO subathon_account_installation VALUES(1,X'49',X'69',X'6a')", {}});
    });
    seed::started(db, *file, 1000);
    seed::pending_pair(db,
                       {subathon::core::TimerLifecycle::Active,
                        subathon::core::CountdownPhase::Main, 3600000, 120000, false},
                       file->timer.config, 0);
}
} // namespace api009a3host
