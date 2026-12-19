// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560) Q rows: the reference snapshot route as one RouteId::protected_route command
// on the real Host over real SQL (host_fixture.hpp). Each row states its expected reply from
// reference-http-v1 (RH) and the 560.2/560.7 rulings; the code under test supplies none of them.
#include "host_fixture.hpp"

#include <QtTest>

using namespace api010;

class HostTests final : public QObject {
    Q_OBJECT
  private slots:
    // R01 (BND l.116): committed read of an active head → the whole RH §2 200 reply.
    void r01_committed_snapshot_is_200() {
        HostRig rig;
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), standard_ok);
    }
    // R02 (RH l.199–200): the unit reads the "debt" head (debt 1) but the encoder refuses it
    // (S06) → 503 unavailable, never 200.
    void r02_encoder_refusal_is_503() {
        HostRig rig({"debt"});
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), unavailable);
    }
    // R03 (RH l.332 H06; 560.2 Q2 C): a valid session without the timer.snapshot.read grant →
    // typed forbidden → 403 not_authorized.
    void r03_missing_grant_is_403() {
        HostRig rig({"standard", false});
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), forbidden);
    }
    // R03b (RH l.193: "Check current disclosure BEFORE protected state/readiness/existence
    // lookup"; l.186–188: the timer binding comes from the trusted current permission
    // catalog/policy; 560.13): a session without the grant on a store with no head → the
    // permission check still runs first → 403 not_authorized, never 503.
    void r03b_missing_grant_without_head_is_403() {
        HostRig rig({nullptr, false});
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), forbidden);
    }
    // R04a (RH l.331 H05; 560.2 Q2 C): a revoked session → typed unauthenticated → 401 +
    // challenge. One rig per row (560.13): the native profile installs once per process.
    void r04a_revoked_session_is_401() {
        HostRig rig({"standard",
                     true,
                     {"UPDATE subathon_account_sessions SET state=1 WHERE session_ref=X'53'"}});
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), unauthorized);
    }
    // R04b (RH l.331 H05; 560.2 Q2 C): an expired session (clock at the stored expiry
    // 86401000) → typed unauthenticated → 401 + challenge.
    void r04b_expired_session_is_401() {
        HostRig rig;
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), standard_ok); // control: the same session before expiry
        rig.clock->now = 86401000;
        QCOMPARE(rig.get(p), unauthorized);
    }
    // R05a (RH l.338 H12, l.198–200): no head → not_ready → 503. One rig per row (560.13).
    void r05a_no_head_is_503() {
        HostRig rig({nullptr});
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), unavailable);
    }
    // R05b (RH l.338 H12, l.198–200): a finished head → not_ready → 503.
    void r05b_finished_head_is_503() {
        HostRig rig({"finished"});
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), unavailable);
    }
    // R06 (Archive l.119–122): the stored head names a state that does not exist, so the read
    // fails inside the unit before commit → 503, never 200.
    void r06_failing_read_is_503() {
        HostRig rig;
        // While the writer is idle, outside the writer and without constraints.
        account_sessions_fixture::corrupt(rig.store.path,
                                          {"UPDATE subathon_app_head SET token=X'7a'"});
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), unavailable);
    }
    // R07 (#278 busy_begin_is_actual_failure, BND l.119): an outside connection holds the write
    // lock, the unit cannot begin → 503; after release the same GET is 200 (control).
    void r07_busy_begin_is_503() {
        HostRig rig;
        const auto p = rig.peer();
        {
            account_sessions_fixture::Observer lock(rig.store.path);
            (void)lock.rows("BEGIN IMMEDIATE");
            QCOMPARE(rig.get(p), unavailable);
            (void)lock.rows("ROLLBACK");
        }
        QCOMPARE(rig.get(p), standard_ok);
    }
    // R09 (BND l.115, l.127–129): the commit acknowledgement is lost (outcome_unknown) → the
    // command ends without a reply.
    void r09_unknown_outcome_has_no_reply() {
        HostRig rig;
        const auto p = rig.peer();
        success(
            hooks::HostAccess::inject_next_control_ack_loss(
                *rig.instance, subathon::server::testing::WorkControlFault::lose_next_commit_ack),
            "FIXTURE: ack loss armed");
        QCOMPARE(rig.get(p), std::string(no_reply));
    }
    // R10 (#662 acceptance 1; 560.2 Q5): a test unit on the installation route rotates the
    // installation session epoch and commits; the session of the old epoch is then refused
    // → 401 + challenge.
    void r10_epoch_rotation_refuses_old_session() {
        HostRig rig;
        rig.hooks->installation = [](host::CommandHandle h) {
            auto shared = std::make_shared<host::CommandHandle>(std::move(h));
            (void)shared->forward(
                [](SqliteWorkContext context) -> QVariant {
                    auto t = context.begin();
                    account_sessions_fixture::Cleanup cleanup{t};
                    (void)t.execute(
                        {"UPDATE subathon_account_installation SET "
                         "session_epoch_ref=X'52', revision_ref=X'4e' WHERE singleton=1",
                         {}});
                    t.commit();
                    return 1;
                },
                [shared](SqliteWorkResult) { (void)shared->finish(); });
        };
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), standard_ok); // control before the rotation
        QCOMPARE(rig.command(p, {}, host::RouteId::installation), std::string(no_reply));
        QCOMPARE(rig.get(p), unauthorized);
    }
    // R12 (api_host.hpp l.292–295): with one pending batch, a unit forwarded ahead of the
    // production execute fills the writer queue; the snapshot unit's forward is refused and
    // the command ends without a reply.
    void r12_refused_forward_has_no_reply() {
        HostRig rig({}, true, [](host::Options &o) {
            o.limits.associations = o.limits.per_peer = 1;
            o.writer_limits.pending_batches = 1;
            o.auth.requests = 1; // within associations (api_host.cpp start validation)
        });
        rig.hooks->before_protected = [](host::CommandHandle &h) {
            (void)h.forward([](SqliteWorkContext) -> QVariant { return 1; },
                            [](SqliteWorkResult) {});
        };
        const auto refused = rig.log->count(K::forward_refused);
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), std::string(no_reply));
        QCOMPARE(rig.log->count(K::forward_refused), refused + 1);
    }
    // P02 (RH l.333 H07, l.183–185): a session older than 300000 ms and unexpired → the R01
    // reply, without an X-Subathon-Reauthenticate header.
    void p02_old_session_has_no_reauthentication_header() {
        HostRig rig;
        rig.clock->now = 301001;
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), standard_ok);
    }
    // P04 (RH l.337 H11; 560.2 Q2): the session clock source is unavailable → 503.
    void p04_clock_unavailable_is_503() {
        HostRig rig;
        rig.clock->available = false;
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), unavailable);
    }
    // P05 (RH l.154, l.338): the timer capability is off at composition → 503 after access,
    // and no writer unit runs.
    void p05_capability_off_is_503_without_state() {
        HostRig rig({}, false);
        const auto units = rig.log->count(K::unit_entered);
        const auto p = rig.peer();
        QCOMPARE(rig.get(p), unavailable);
        QCOMPARE(rig.log->count(K::unit_entered), units);
    }
    // B1 (H1): a protected_route command whose input does not decode ends without a reply; a
    // valid one on the same peer is admitted and answered while serving.
    void b1_undecodable_input_has_no_reply() {
        HostRig rig;
        const auto p = rig.peer();
        const std::vector<std::byte> junk{std::byte{0xff}};
        QCOMPARE(rig.command(p, junk), std::string(no_reply));
        QCOMPARE(rig.get(p), standard_ok);
    }
};

QTEST_GUILESS_MAIN(HostTests)
#include "host_tests.moc"
