// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560) pure rows S01-S08, R08, R11 and the gate half of P06 (EXAMPLES.md): the
// TimerSnapshot projection, the reply rule of the one-unit GET command and the in-flight bound.
// Expected replies are written out by hand from reference-http-v1 (RH) §1-§4, the RP01 literal
// (reference-path-v1 l.196-199, schemas/http/reference-v1/examples/timer-rp01.json) and
// api-host-lifecycle-boundary-v1 (BND) l.110-126; nothing is taken from the code under test.
#include <QtTest>
#include <limits>
#include <subathon/server/protected_route.hpp>
#include <subathon/server/reference_http.hpp>

namespace {
namespace an = subathon::server::api_negotiation;
namespace rh = subathon::server::reference_http;
namespace pr = subathon::server::protected_route;
using namespace subathon::server;
using subathon::core::CountdownPhase;
using subathon::core::TimerLifecycle;

constexpr auto max64 = std::numeric_limits<std::int64_t>::max();
constexpr auto min64 = std::numeric_limits<std::int64_t>::min();

using Lines = std::vector<std::pair<std::string, std::string>>;
const Lines json = {{"Cache-Control", "no-store"},
                    {"Content-Type", "application/json"},
                    {"X-Content-Type-Options", "nosniff"}};
QByteArray render(std::uint16_t status, const Lines &headers, std::string_view body) {
    QByteArray out = QByteArray::number(status) + '\n';
    for (const auto &[name, value] : headers)
        out += QByteArray::fromStdString(name + ": " + value + '\n');
    return out + '\n' + QByteArray(body.data(), qsizetype(body.size()));
}
QByteArray render(const an::Reply &reply) {
    Lines lines;
    for (const auto &h : reply.headers)
        lines.emplace_back(h.name, h.value);
    return render(reply.status, lines, reply.body);
}
QByteArray render(const std::optional<an::Reply> &reply) {
    return reply ? render(*reply) : QByteArray("no reply");
}
// RH §4 phase 6 failures, CommonFailure with null correlation (GET: Q7-B cut, no echo).
const QByteArray unavailable = render(503, json, R"({"code":"unavailable","correlation_id":null})");
const QByteArray forbidden =
    render(403, json, R"({"code":"not_authorized","correlation_id":null})");
Lines challenge() {
    auto lines = json;
    lines.emplace_back("WWW-Authenticate", "Bearer realm=\"subathon\"");
    return lines;
}
const QByteArray unauthorized =
    render(401, challenge(), R"({"code":"not_authorized","correlation_id":null})");

// A committed observation with RP01's facts (state b, Main 3600000, Grace 120000, debt 0,
// observed 1000); each row changes the fact it is about.
struct Facts {
    std::string token = "b";
    TimerLifecycle lifecycle = TimerLifecycle::Active;
    CountdownPhase phase = CountdownPhase::Main;
    std::int64_t main = 3600000, grace = 120000, debt = 0, observed = 1000;
    std::optional<std::int64_t> cap = 3600000;
};
ReferenceSnapshot snapshot(const Facts &f) {
    ReferenceSnapshot s;
    auto &c = s.committed;
    c.snapshot.token = f.token;
    c.snapshot.configuration_ref = "D";
    c.snapshot.timer = {f.lifecycle, f.phase, f.main, f.grace, false};
    c.snapshot.time_debt_ms = f.debt;
    c.observation = {"L", "O", "D", "W", f.token, f.observed, {}};
    c.policy_revision_ref = "W";
    s.maximum_main_ms = f.cap;
    return s;
}
// The TimerSnapshot body in RH §2 field order, every value spelled out by the caller.
std::string body(std::string_view revision, std::string_view main, std::string_view grace,
                 std::string_view cap, std::string_view observed) {
    return R"({"profile_version":"reference.v1","state_revision":")" + std::string(revision) +
           R"(","lifecycle":"active","main_ms":")" + std::string(main) + R"(","grace_ms":")" +
           std::string(grace) + R"(","debt_ms":"0","maximum_main_ms":)" + std::string(cap) +
           R"(,"observed_utc_ms":")" + std::string(observed) + R"(","paused":false})";
}
QByteArray encode(const Facts &f) { return render(rh::encode_snapshot(snapshot(f))); }
// The RP01 wire projection, copied from reference-path-v1 l.196-199.
const QByteArray rp01 =
    render(200, json,
           R"({"profile_version":"reference.v1","state_revision":"62","lifecycle":"active",)"
           R"("main_ms":"3600000","grace_ms":"120000","debt_ms":"0","maximum_main_ms":"3600000",)"
           R"("observed_utc_ms":"1000","paused":false})");

SqliteWorkResult result(TransactionOutcome t, WorkError e, bool value) {
    SqliteWorkResult r;
    r.transaction = t;
    r.error = e;
    if (value)
        r.value = QVariant(1);
    return r;
}
} // namespace

class SnapshotTests : public QObject {
    Q_OBJECT
  private slots:
    // S01 (RH l.123; RP01 literal): the exact projection; no correlation field in the body.
    void S01_rp01_projection() { QCOMPARE(encode({}), rp01); }
    // S02 (RH l.123, l.133, H23): no cap is an explicit null, never omitted or "0".
    void S02_no_cap_is_null() {
        Facts f;
        f.cap.reset();
        QCOMPARE(encode(f), render(200, json, body("62", "3600000", "120000", "null", "1000")));
    }
    // S03 (RH H20): the signed64 endpoints as exact decimal strings.
    void S03_signed64_endpoints() {
        Facts f;
        f.observed = min64;
        QCOMPARE(encode(f),
                 render(200, json,
                        body("62", "3600000", "120000", "\"3600000\"", "-9223372036854775808")));
        f.observed = max64;
        f.main = f.grace = max64;
        f.cap = max64;
        QCOMPARE(encode(f), render(200, json,
                                   body("62", "9223372036854775807", "9223372036854775807",
                                        "\"9223372036854775807\"", "9223372036854775807")));
    }
    // S04 (RH H22): a one-byte revision 00 and a 4096-byte revision as lowercase hex.
    void S04_revision_bytes() {
        Facts f;
        f.token = std::string(1, '\0');
        QCOMPARE(encode(f),
                 render(200, json, body("00", "3600000", "120000", "\"3600000\"", "1000")));
        f.token = std::string(4096, '\xab');
        std::string hex;
        for (int i = 0; i < 4096; ++i)
            hex += "ab";
        QCOMPARE(hex.size(), std::size_t(8192));
        QCOMPARE(encode(f),
                 render(200, json, body(hex, "3600000", "120000", "\"3600000\"", "1000")));
    }
    // S05 (RH l.222, H22): an empty or over-long source revision is 503, no body field.
    void S05_revision_outside_bounds() {
        Facts f;
        f.token.clear();
        QCOMPARE(encode(f), unavailable);
        f.token = std::string(4097, 'b');
        QCOMPARE(encode(f), unavailable);
    }
    // S06 (RH l.123, l.196-200, H23): debt, Grace and a lifecycle other than Active are 503,
    // never a 200 with substituted literals. (TimerState has no paused state.)
    void S06_unsupported_state() {
        Facts debt;
        debt.debt = 1;
        QCOMPARE(encode(debt), unavailable);
        Facts grace;
        grace.phase = CountdownPhase::Grace;
        QCOMPARE(encode(grace), unavailable);
        Facts finished;
        finished.lifecycle = TimerLifecycle::Finished;
        QCOMPARE(encode(finished), unavailable);
        Facts ready;
        ready.lifecycle = TimerLifecycle::Ready;
        QCOMPARE(encode(ready), unavailable);
    }
    // S07 (RH H21): a negative Main, Grace or cap is an invalid output fact: 503.
    void S07_negative_output_fact() {
        Facts main;
        main.main = -1;
        QCOMPARE(encode(main), unavailable);
        Facts grace;
        grace.grace = -1;
        QCOMPARE(encode(grace), unavailable);
        Facts cap;
        cap.cap = -1;
        QCOMPARE(encode(cap), unavailable);
    }
    // S08 (changed; RH l.222-223): the largest admitted snapshot (4096-byte revision, every
    // number at its widest) encodes whole: one complete body, no partial output.
    void S08_largest_snapshot_whole() {
        Facts f;
        f.token = std::string(4096, '\x01');
        f.main = f.grace = max64;
        f.cap = max64;
        f.observed = min64;
        std::string hex;
        for (int i = 0; i < 4096; ++i)
            hex += "01";
        QCOMPARE(encode(f), render(200, json,
                                   body(hex, "9223372036854775807", "9223372036854775807",
                                        "\"9223372036854775807\"", "-9223372036854775808")));
    }
    // R08 (changed, 560.7 O4; BND l.119; #278 6916926039): a unit that never started is 503.
    void R08_not_started_is_unavailable() {
        for (auto e :
             {WorkError::writer_unavailable, WorkError::missing_transaction, WorkError::busy}) {
            rh::SnapshotReadCompletion c{result(TransactionOutcome::not_started, e, false), {}, {}};
            QCOMPARE(render(rh::snapshot_reply(c)), unavailable);
        }
        // Control in the same run: the typed refusals and a normal completion.
        rh::SnapshotReadCompletion denied{
            result(TransactionOutcome::rolled_back, WorkError::not_committed, false),
            {},
            rh::SnapshotRefusal::unauthenticated};
        QCOMPARE(render(rh::snapshot_reply(denied)), unauthorized);
        denied.refusal = rh::SnapshotRefusal::forbidden;
        QCOMPARE(render(rh::snapshot_reply(denied)), forbidden);
        rh::SnapshotReadCompletion normal{
            result(TransactionOutcome::committed, WorkError::none, true), snapshot({}), {}};
        QCOMPARE(render(rh::snapshot_reply(normal)), rp01);
    }
    // R11 (changed, 560.7 O4; BND l.117, l.127): a commit with an error or without a normal value
    // gets no reply, also when a snapshot is present; an unknown outcome likewise (R09 pure).
    void R11_abnormal_commit_no_reply() {
        const QByteArray none("no reply");
        rh::SnapshotReadCompletion c{
            result(TransactionOutcome::committed, WorkError::protocol_error, false),
            snapshot({}),
            {}};
        QCOMPARE(render(rh::snapshot_reply(c)), none);
        c.work = result(TransactionOutcome::committed, WorkError::session_closed, false);
        QCOMPARE(render(rh::snapshot_reply(c)), none);
        c.work = result(TransactionOutcome::committed, WorkError::none, false);
        QCOMPARE(render(rh::snapshot_reply(c)), none);
        c.work = result(TransactionOutcome::outcome_unknown, WorkError::uncertain_outcome, false);
        QCOMPARE(render(rh::snapshot_reply(c)), none);
    }
    // P06, gate half (560.2 Q8; RH l.221): 64 places, the 65th is refused, a release frees one.
    void P06_in_flight_gate() {
        pr::InFlight gate;
        for (int i = 0; i < 64; ++i)
            QVERIFY(gate.try_acquire());
        QCOMPARE(gate.count(), std::uint64_t(64));
        QVERIFY(!gate.try_acquire());
        QCOMPARE(gate.count(), std::uint64_t(64));
        gate.release();
        QCOMPARE(gate.count(), std::uint64_t(63));
        QVERIFY(gate.try_acquire());
        QVERIFY(!gate.try_acquire());
    }
};

QTEST_GUILESS_MAIN(SnapshotTests)
#include "snapshot_tests.moc"
