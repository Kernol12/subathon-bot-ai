// SPDX-License-Identifier: GPL-3.0-or-later
// API-002 (#280): the timer lifecycle routes of docs/contracts/http-api-timer-lifecycle-v1.md
// (TL). One method per row of TL §7 that the family's dispatcher decides, driven against fake
// ports; the capability registry rows (gate G3, http-api-v1 §6 l.206); and the Start admission
// with the work's own observation (gate G5, row S12) on the SESSION-018 store. Every expected
// status and body is written by hand from TL §2-§5 and §7, never produced by the code under test.
// Rows decided before the dispatcher (L08, P09, C01, the §4.1 half of S09) are the host's.
#include "../session_018/fixture.hpp"
#include "timer_lifecycle_routes.hpp"

#include <QFile>
#include <string>
#include <vector>

namespace {
using namespace session_018;
namespace tl = subathon::server::timer_lifecycle;
namespace sd = subathon::server::detail;
namespace an = subathon::server::api_negotiation;
using L = core::TimerLifecycle;
using Ph = core::CountdownPhase;
using Unavailable = sd::LiveUnavailable;

// ---- Fake ports: scripted answers, counted calls ----
struct FakePorts final : tl::Ports {
    tl::StateRead state = tl::NoCut{};
    tl::StartResult start_result = tl::StartCommitted{};
    std::optional<Unavailable> before, after; // clock_unavailable() before / after the pause
    sd::LiveOutcome pause_outcome;
    int reads{0}, starts{0}, pauses{0};
    std::optional<ApplicationOperationKey> key;
    std::optional<bool> on;
    void read_state(std::function<void(tl::StateRead)> done) override {
        ++reads;
        done(state);
    }
    void start(ApplicationOperationKey operation,
               std::function<void(tl::StartResult)> done) override {
        ++starts;
        key = std::move(operation);
        done(start_result);
    }
    std::optional<Unavailable> clock_unavailable() const override {
        return pauses ? after : before;
    }
    void set_manual_pause(bool paused, sd::LiveClockStore::Done done) override {
        ++pauses;
        on = paused;
        done(pause_outcome);
    }
};

// The TL §7 server file's timer configuration: Grace 120,000, fresh, no hard end.
const core::TimerConfig tl_config{core::TimerEndMode::Grace, 120'000, core::GraceReuse::Fresh,
                                  std::nullopt};
// The http-api-v1 §4 headers of every application reply, in its order.
const std::vector<an::Header> json_headers{{"Cache-Control", "no-store"},
                                           {"Content-Type", "application/json"},
                                           {"X-Content-Type-Options", "nosniff"}};

std::string failure(std::string_view code) {
    return R"({"code":")" + std::string(code) + R"(","correlation_id":null})";
}
std::string disposition(std::string_view value) {
    return R"({"disposition":")" + std::string(value) + R"("})";
}
std::string pause_body(std::string_view paused) {
    return R"({"operation_id":"01","paused":)" + std::string(paused) + "}";
}
const std::string start_body = R"({"operation_id":"01"})";

// One request through a dispatcher; exactly one callback, carrying a reply.
an::Reply call(FakePorts &ports, tl::Route route, std::string_view body = {}, bool enabled = true) {
    tl::Dispatcher dispatcher(enabled, ports);
    const auto *data = reinterpret_cast<const std::byte *>(body.data());
    int callbacks = 0;
    std::optional<an::Reply> reply;
    dispatcher.execute(static_cast<std::uint32_t>(route), {data, body.size()},
                       [&](std::optional<an::Reply> r) {
                           ++callbacks;
                           reply = std::move(r);
                       });
    require(callbacks == 1, QString("One callback, got %1").arg(callbacks));
    require(reply.has_value(), "A reply");
    return *reply;
}
// One assertion per reply value: status, the three headers, the exact body.
void expect(const an::Reply &reply, int status, const std::string &body, const QString &what) {
    require(reply.status == status,
            what + QString(": status %1, got %2").arg(status).arg(reply.status));
    require(reply.headers == json_headers, what + ": the three http-api-v1 §4 headers in order");
    require(reply.body == body, what + ": body " + QString::fromStdString(body) + ", got " +
                                    QString::fromStdString(reply.body));
}
void expect_no_port(const FakePorts &ports, const QString &what) {
    require(ports.reads == 0 && ports.starts == 0 && ports.pauses == 0,
            what + QString(": no port called (reads %1, starts %2, pauses %3)")
                       .arg(ports.reads)
                       .arg(ports.starts)
                       .arg(ports.pauses));
}

// A GET over one fake cut: the reply, then exactly one state read.
void get(const tl::StateRead &state, int status, const std::string &body, const QString &what) {
    FakePorts ports;
    ports.state = state;
    expect(call(ports, tl::Route::state), status, body, what);
    require(ports.reads == 1, what + ": one state read");
}
tl::StateCut cut(const core::TimerState &head, std::int64_t utc,
                 std::optional<core::TimerClockStep> heartbeat = {},
                 core::PauseReasons reasons = {}) {
    return {head, heartbeat, tl_config, std::move(reasons), utc};
}
core::TimerState active(std::int64_t main) { return {L::Active, Ph::Main, main, 120'000, false}; }

// A Start with one scripted producer result.
an::Reply start_with(const tl::StartResult &result, FakePorts &ports) {
    ports.start_result = result;
    return call(ports, tl::Route::start, start_body);
}
// A pause with one scripted store outcome.
sd::LiveOutcome refused(sd::LiveRefusal refusal) {
    sd::LiveOutcome o;
    o.transaction = TransactionOutcome::rolled_back;
    o.refused = refusal;
    return o;
}
sd::LiveOutcome committed() {
    sd::LiveOutcome o;
    o.transaction = TransactionOutcome::committed;
    o.write = sd::LiveWrite::semantic;
    o.head.emplace();
    return o;
}
sd::LiveOutcome failed(WorkError error) {
    sd::LiveOutcome o;
    o.error = error;
    return o;
}
an::Reply pause_with(const sd::LiveOutcome &outcome, FakePorts &ports,
                     std::string_view paused = "true") {
    ports.pause_outcome = outcome;
    return call(ports, tl::Route::manual_pause, pause_body(paused));
}

// The G5 piece on the SESSION-018 store: installation I, account A, session s, plus the
// server file's R and R2 retained. The file is CONFIG's synthetic f.json (Main 3,600,000, Grace
// 120,000, fresh) with hard end 1,000 (S03, S04, S12).
ServerFileResolution server_file() {
    QFile file(QStringLiteral(API_002_SERVER_FILE));
    require(file.open(QIODevice::ReadOnly), "f.json opens");
    auto bytes = file.readAll();
    require(bytes.count(R"("hard_end_utc_ms": null)") == 1, "f.json has no hard end");
    bytes.replace(R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 1000)");
    auto resolution = decode_server_file(bytes);
    require(std::holds_alternative<ServerFileConfiguration>(resolution), "The file decodes");
    return resolution;
}
using Admission = std::variant<AdmittedTimerStart, TimerStartRefusal>;
// Admits one Start whose issue_start() sample is `sample`; `second` is the session port clock.
Admission admit_at(std::int64_t sample, Clock &second) {
    Store store;
    const auto resolution = server_file();
    store.setup([&](const SqliteWorkSession &s) {
        require(!retain_server_file(s, std::get<ServerFileConfiguration>(resolution)),
                "R and R2 are retained");
    });
    Permission permission;
    const sd::LiveStartObservation observation{"O", "L", sample};
    const TimerStartCommand command{{std::string(tl::start_scope), std::string(1, '\x01')},
                                    session_s()};
    return store.run<Admission>([&](const SqliteWorkSession &s) {
        return tl::admit_observed_start(s, command, observation, resolution, second, permission);
    });
}
} // namespace

class Api002RouteTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // ---- GET /api/v1/timer (TL §2) ----
    void l01_empty_store_is_ready() {
        row([] {
            get(tl::NoCut{}, 200,
                R"({"lifecycle":"ready","phase":null,"main_ms":null,"grace_ms":null,)"
                R"("awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":null})",
                "L01");
        });
    }
    void l02_head_without_heartbeat() {
        row([] {
            get(cut(active(3'600'000), 1'000), 200,
                R"({"lifecycle":"active","phase":"main","main_ms":"3600000","grace_ms":"120000",)"
                R"("awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":"1000"})",
                "L02");
        });
    }
    void l03_heartbeat_advances_the_head() {
        row([] {
            get(cut(active(3'600'000), 1'000, core::TimerClockStep{5'000, 6'000, false}), 200,
                R"({"lifecycle":"active","phase":"main","main_ms":"3595000","grace_ms":"120000",)"
                R"("awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":"6000"})",
                "L03 (3600000 - 5000)");
        });
    }
    void l04_after_the_manual_pause() {
        row([] {
            get(cut(active(3'598'000), 3'000, {}, {core::PauseReason::Manual}), 200,
                R"({"lifecycle":"active","phase":"main","main_ms":"3598000","grace_ms":"120000",)"
                R"("awaiting_confirmation":false,"pause_reasons":["manual"],)"
                R"("observed_utc_ms":"3000"})",
                "L04");
        });
    }
    void l05_finished_after_grace() {
        row([] {
            get(cut({L::Finished, Ph::Grace, 0, 0, false}, 9'000), 200,
                R"({"lifecycle":"finished","phase":"grace","main_ms":"0","grace_ms":"0",)"
                R"("awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":"9000"})",
                "L05");
        });
    }
    void p03_get_after_the_resume() {
        row([] {
            get(cut(active(3'598'000), 13'000), 200,
                R"({"lifecycle":"active","phase":"main","main_ms":"3598000","grace_ms":"120000",)"
                R"("awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":"13000"})",
                "P03 GET");
        });
    }
    // TL §2: pause_reasons in the fixed order of its six spellings.
    void get_pause_reasons_in_contract_order() {
        row([] {
            using R = core::PauseReason;
            get(cut(active(3'600'000), 1'000, {},
                    {R::StreamStatusUnknown, R::RecoveryReview, R::DesignatedClientDisconnected,
                     R::StreamOffline, R::Schedule, R::Manual}),
                200,
                R"({"lifecycle":"active","phase":"main","main_ms":"3600000","grace_ms":"120000",)"
                R"("awaiting_confirmation":false,"pause_reasons":["manual","schedule",)"
                R"("stream_offline","designated_client_disconnected","recovery_review",)"
                R"("stream_status_unknown"],"observed_utc_ms":"1000"})",
                "TL §2 reason order");
        });
    }
    // L06, L07 and P08's GET: the state port refuses (latched, entering, pending, no LiveConfig).
    void l06_l07_unavailable_state_is_503() {
        row([] { get(tl::StateUnavailable{}, 503, failure("unavailable"), "L06/L07"); });
    }

    // ---- Capability (TL §1, §5): disabled after negotiation, 503 after access ----
    void capability_disabled_is_503_without_a_port() {
        row([] {
            const std::pair<tl::Route, std::string> requests[] = {
                {tl::Route::state, ""},
                {tl::Route::start, start_body},
                {tl::Route::manual_pause, pause_body("true")}};
            for (const auto &[route, body] : requests) {
                FakePorts ports;
                const QString what = QString("disabled route %1").arg(int(route));
                expect(call(ports, route, body, false), 503, failure("unavailable"), what);
                expect_no_port(ports, what);
            }
        });
    }

    // ---- POST /api/v1/timer/start (TL §3) ----
    void s01_committed_start_is_started() {
        row([] {
            FakePorts ports;
            expect(start_with(tl::StartCommitted{}, ports), 200, disposition("started"), "S01");
            require(ports.starts == 1, "S01: one Start work");
            require(ports.key && ports.key->operation_scope == "api.timer-lifecycle.v1.start",
                    "S01: scope api.timer-lifecycle.v1.start");
            require(ports.key->operation_ref == std::string(1, '\x01'),
                    "S01: ref = the decoded operation_id bytes {0x01}");
        });
    }
    void s02_already_started_from_admission_or_stage() {
        row([] {
            FakePorts a, b;
            expect(start_with(TimerStartRefusal::already_started, a), 200,
                   disposition("already_started"), "S02 admission");
            expect(start_with(sd::TimerStartStageResult::already_started, b), 200,
                   disposition("already_started"), "S02 stage");
        });
    }
    void s03_deadline_reached() {
        row([] {
            FakePorts ports;
            expect(start_with(TimerStartRefusal::deadline_reached, ports), 200,
                   disposition("deadline_reached"), "S03");
        });
    }
    void s09_denied_inside_the_work_is_403() {
        row([] {
            for (const auto refusal :
                 {TimerStartRefusal::denied, TimerStartRefusal::access_unknown}) {
                FakePorts ports;
                expect(start_with(refusal, ports), 403, failure("not_authorized"),
                       QString("S09 refusal %1").arg(int(refusal)));
            }
        });
    }
    // S05 (configuration_unavailable), S10 (entering, unqualified), P08 (review_pending) and
    // every other producer value of the TL §3 503 row.
    void s05_s10_unavailable_producers_are_503() {
        row([] {
            std::vector<tl::StartResult> results{TimerStartRefusal::invalid_input,
                                                 TimerStartRefusal::configuration_unavailable,
                                                 TimerStartRefusal::lineage_unavailable,
                                                 sd::TimerStartStageResult::invalid_input,
                                                 sd::TimerStartStageResult::observation_mismatch,
                                                 sd::TimerStartStageResult::store_refused};
            for (int e = int(WorkError::feature_not_implemented);
                 e <= int(WorkError::writer_unavailable); ++e)
                if (WorkError(e) != WorkError::uncertain_outcome)
                    results.push_back(WorkError(e));
            for (int u = int(Unavailable::not_started); u <= int(Unavailable::stopped); ++u)
                results.push_back(Unavailable(u));
            for (std::size_t i = 0; i < results.size(); ++i) {
                FakePorts ports;
                expect(start_with(results[i], ports), 503, failure("unavailable"),
                       QString("TL §3 503 producer %1 (index %2)").arg(i).arg(results[i].index()));
            }
        });
    }
    void s11_outcome_unknown() {
        row([] {
            FakePorts ports;
            expect(start_with(tl::OutcomeUnknown{}, ports), 503, failure("outcome_unknown"), "S11");
        });
    }
    // The longest valid operation_id: 256 bytes, 512 hex characters.
    void start_operation_id_of_256_bytes() {
        row([] {
            FakePorts ports;
            const std::string body = R"({"operation_id":")" + std::string(512, 'a') + R"("})";
            expect(call(ports, tl::Route::start, body), 200, disposition("started"), "256 bytes");
            require(ports.key && ports.key->operation_ref == std::string(256, '\xaa'),
                    "256 bytes: the 256 decoded bytes 0xaa");
        });
    }
    // S06, S07, S08 and the TL §5 body rows: one invalid property each; no Start work.
    void s06_s08_start_body_refusals() {
        row([] {
            const std::pair<std::string, std::pair<int, std::string>> rows[] = {
                {R"({"operation_id":"01","main_ms":"1"})", {400, "invalid_primitive"}},
                {R"({"operation_id":"01","expected_revision":"1"})", {400, "invalid_primitive"}},
                {R"({"operation_id":"01","actor":"a"})", {400, "invalid_primitive"}},
                {R"({"operation_id":")" + std::string(514, 'a') + R"("})", {413, "resource_limit"}},
                {R"({"operation_id":""})", {400, "invalid_primitive"}},
                {R"({"operation_id":"0"})", {400, "invalid_primitive"}},
                {R"({"operation_id":"AB"})", {400, "invalid_primitive"}},
                {R"({"operation_id":"01","operation_id":"01"})", {400, "invalid_json"}},
                {R"({})", {400, "invalid_primitive"}},
                {R"({"operation_id":1})", {400, "invalid_primitive"}},
                {R"({"operation_id":"01")", {400, "invalid_json"}},
                {start_body + std::string(4097 - start_body.size(), ' '), {413, "resource_limit"}}};
            for (std::size_t i = 0; i < std::size(rows); ++i) {
                FakePorts ports;
                const QString what = QString("start body row %1").arg(i);
                expect(call(ports, tl::Route::start, rows[i].first), rows[i].second.first,
                       failure(rows[i].second.second), what);
                expect_no_port(ports, what);
            }
        });
    }

    // ---- POST /api/v1/timer/manual-pause (TL §4) ----
    void p01_pause_applied() {
        row([] {
            FakePorts ports;
            expect(pause_with(committed(), ports), 200, disposition("applied"), "P01");
            require(ports.pauses == 1 && ports.on == true, "P01: set_manual_pause(true) once");
        });
    }
    void p02_unchanged() {
        row([] {
            FakePorts ports;
            expect(pause_with(refused(sd::LiveRefusal::unchanged), ports), 200,
                   disposition("unchanged"), "P02");
        });
    }
    void p03_resume_applied() {
        row([] {
            FakePorts ports;
            expect(pause_with(committed(), ports, "false"), 200, disposition("applied"), "P03");
            require(ports.pauses == 1 && ports.on == false, "P03: set_manual_pause(false) once");
        });
    }
    void p04_not_started_calls_nothing() {
        row([] {
            FakePorts ports;
            ports.before = Unavailable::not_started;
            expect(call(ports, tl::Route::manual_pause, pause_body("true")), 200,
                   disposition("not_started"), "P04");
            expect_no_port(ports, "P04");
        });
    }
    void p05_finished() {
        row([] {
            FakePorts ports;
            expect(pause_with(refused(sd::LiveRefusal::finished), ports), 200,
                   disposition("finished"), "P05");
        });
    }
    void p06_pause_body_refusals() {
        row([] {
            const std::string rows[] = {R"({"operation_id":"01"})", pause_body(R"("true")"),
                                        pause_body("1"),
                                        R"({"operation_id":"01","paused":true,)"
                                        R"("expected_revision":"1"})"};
            for (std::size_t i = 0; i < std::size(rows); ++i) {
                FakePorts ports;
                const QString what = QString("P06 row %1").arg(i);
                expect(call(ports, tl::Route::manual_pause, rows[i]), 400,
                       failure("invalid_primitive"), what);
                expect_no_port(ports, what);
            }
        });
    }
    // P07, P08: a latched or entering clock answers the pause writer_unavailable.
    void p07_p08_latched_clock_is_503() {
        row([] {
            for (int u = int(Unavailable::entering); u <= int(Unavailable::stopped); ++u) {
                FakePorts ports;
                ports.before = ports.after = Unavailable(u);
                expect(pause_with(failed(WorkError::writer_unavailable), ports), 503,
                       failure("unavailable"), QString("P07/P08 clock %1").arg(u));
            }
        });
    }
    // P10 and TL §4 "any other refusal or WorkError": 503, one reply.
    void p10_failed_pause_is_503() {
        row([] {
            std::vector<sd::LiveOutcome> outcomes;
            for (const auto r :
                 {sd::LiveRefusal::invalid_input, sd::LiveRefusal::stale_head,
                  sd::LiveRefusal::stale_revision, sd::LiveRefusal::stale_configuration,
                  sd::LiveRefusal::stale_lineage, sd::LiveRefusal::regressed,
                  sd::LiveRefusal::review_pending, sd::LiveRefusal::contradictory,
                  sd::LiveRefusal::policy_unavailable})
                outcomes.push_back(refused(r));
            for (const auto e : {WorkError::busy, WorkError::sql_failure,
                                 WorkError::writer_unavailable, WorkError::work_exception})
                outcomes.push_back(failed(e));
            for (std::size_t i = 0; i < outcomes.size(); ++i) {
                FakePorts ports;
                ports.after = Unavailable::stopped;
                expect(pause_with(outcomes[i], ports), 503, failure("unavailable"),
                       QString("P10 outcome %1").arg(i));
            }
        });
    }
    // G2: the prerequisite resync found no head or a Ready head.
    void g2_resync_without_a_head_is_not_started() {
        row([] {
            FakePorts ports;
            ports.after = Unavailable::not_started;
            expect(pause_with(failed(WorkError::writer_unavailable), ports), 200,
                   disposition("not_started"), "G2");
            require(ports.pauses == 1, "G2: the pause was asked once");
        });
    }
    void pause_outcome_unknown() {
        row([] {
            FakePorts ports;
            sd::LiveOutcome o;
            o.transaction = TransactionOutcome::outcome_unknown;
            o.error = WorkError::uncertain_outcome;
            expect(pause_with(o, ports), 503, failure("outcome_unknown"), "pause outcome unknown");
        });
    }

    // ---- Registry (gate G3, http-api-v1 §6 l.206) ----
    void g3_registry_advertises_the_capability() {
        const std::array<std::string_view, 1> enabled{"api.timer-lifecycle.v1"};
        const auto made = an::make_profile(true, enabled, "https://example.test");
        QVERIFY(std::holds_alternative<an::Profile>(made));
        QCOMPARE(std::get<an::Profile>(made).advertised(),
                 std::vector<std::string>{"api.timer-lifecycle.v1"});
    }
    void g3_registry_order() {
        const std::array<std::string_view, 3> enabled{
            "api.timer-lifecycle.v1", "api.milestone-progress.v1", "api.timer-editorial.v1"};
        const auto made = an::make_profile(true, enabled, "https://example.test");
        QVERIFY(std::holds_alternative<an::Profile>(made));
        QCOMPARE(std::get<an::Profile>(made).advertised(),
                 (std::vector<std::string>{"api.timer-editorial.v1", "api.milestone-progress.v1",
                                           "api.timer-lifecycle.v1"}));
    }

    // ---- G5: one Start observation (TL §3, S03/S04, S12) ----
    void s12_admission_uses_the_start_observation() {
        row([] {
            Clock second; // its next read would give 1,000
            const auto result = admit_at(999, second);
            const auto *admitted = std::get_if<AdmittedTimerStart>(&result);
            require(admitted != nullptr, "S12: admitted (started), not deadline_reached");
            require(admitted->observed_utc_ms == 999,
                    QString("S12: observed_utc_ms 999, got %1").arg(admitted->observed_utc_ms));
            require(second.calls == 1,
                    QString("S12: the session clock is read once, by the session step only "
                            "(no second sample), got %1")
                        .arg(second.calls));
        });
    }
    void s03_admission_at_the_hard_end() {
        row([] {
            Clock second;
            expect_refusal(admit_at(1'000, second), TimerStartRefusal::deadline_reached);
        });
    }
};

QTEST_GUILESS_MAIN(Api002RouteTests)
#include "route_tests.moc"
