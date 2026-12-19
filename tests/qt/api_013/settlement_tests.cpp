// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600) tests stage T1b: policy, cancellation, stop, settlement and finish rows of
// the closing contract review's §5 list and the T1a carry list (T600-6, T600-11, C600T-3).
// Same sources and timing as T1a (continuation_tests.cpp): Q admitted at 1000 ms, edge
// 16000 ms, lease 13000 ms. Finish rule: RC4 and RC7. Admitted-path rows are simulated (R4).
// Round 7 (owner item F): B17/B18, HC41 foreign phase under RC20 (…-corrections-3.md).
#include "fixture.hpp"

using namespace api013;
namespace {
// A body that makes the bound read and returns a normal envelope; `during` runs after it.
void read_then(AuthRig &r, std::function<void()> during = {}) {
    r.consumer->body = [&r, during](auth::AuthExecution &e, auth::StageView) {
        (void)ok(bound_read(e), "Bound read");
        if (during)
            during();
        return std::optional{reply("env")};
    };
}
void require_ended(const auth::AuthRequestHandle &q, AuthFailure cause, const char *where) {
    require(q.status().state == auth::RequestState::ended && q.status().cause == cause, where);
}
// RC20: everything a foreign-kind refusal must leave as it was (no record, copy, job, permit,
// association, response reserve or writer unit).
struct Snapshot {
    auth::testing::AuthInspection a;
    std::uint64_t associations, response_capacity, units;
};
Snapshot snapshot(AuthRig &r) {
    const auto h = r.instance->inspect();
    return {r.inspect_auth(), h.associations, h.response.capacity, h.accepted_units};
}
bool unchanged(const Snapshot &b, const Snapshot &a) {
    return b.a.requests == a.a.requests && b.a.stage_records == a.a.stage_records &&
           b.a.jobs == a.a.jobs && b.a.permit_acquisitions == a.a.permit_acquisitions &&
           b.a.permit_releases == a.a.permit_releases &&
           b.a.stage_copy_bytes == a.a.stage_copy_bytes && b.a.permit_held == a.a.permit_held &&
           b.associations == a.associations && b.response_capacity == a.response_capacity &&
           b.units == a.units;
}
// RC20 example rows: the sign_in consumer registers {initial_read, accept_verified}.
void register_two(AuthRig &r) {
    r.consumer->kinds = {StageKind::initial_read, StageKind::accept_verified};
}
const QString epoch_f = QStringLiteral("UPDATE subathon_account_installation SET "
                                       "session_epoch_ref=X'46'");
} // namespace

class Api013SettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    // HC05 (C:454-458, C:595; RC4, RC7): finish at 11000; handoff deadline
    // min(13000, 11000+5000, 16000-2000) = 13000; IO take at 12999 eligible, 13000 not.
    void B01_handoff_deadline_data() {
        QTest::addColumn<int>("t");
        QTest::newRow("12999") << 12999;
        QTest::newRow("13000") << 13000;
    }
    void B01_handoff_deadline() {
        QFETCH(int, t);
        scenario([t] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p); // pipeline drained before 11000
            r.transport->retain_replies = true;
            read_then(r, [&r] { r.at(11000); });
            r.consumer->done = [](auth::AuthCompletion &c, const auth::StageResultView &) {
                (void)ok(c.finish_auth(ReplyKind::success, reply("ok")), "Finish at 11000");
            };
            r.at(10000);
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Storing read stage");
            r.wait([&] { return r.transport->handoffs == 1; }, "Reply handed to the transport");
            r.at(t);
            auto taken = r.transport->on_io([&] { return r.transport->replies[0]->take(); });
            if (t == 12999)
                return (void)success(std::move(taken), "Take at 12999");
            failure(taken, host::Failure::expired);
        });
    }
    // HC11 (C:223-225 "Before posting, at actual entry ... check ... current policy",
    // C:309-313, C:601; R4): g2 published before posting refuses the post itself; g2
    // published after posting refuses at entry. Either way no lookup and Q ends unavailable.
    void B02_policy_changed_data() {
        QTest::addColumn<bool>("posted");
        QTest::newRow("before_post") << false;
        QTest::newRow("before_entry") << true;
    }
    void B02_policy_changed() {
        QFETCH(bool, posted);
        scenario([posted] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            read_then(r);
            if (posted) {
                (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage posted at g1");
                r.publish_g2(); // entry is queued; no owner turn has run
                r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
            } else {
                r.publish_g2();
                refused(q.try_stage(StageKind::initial_read, payload("a")),
                        AuthFailure::unavailable, "No post on a superseded pin");
                // C600B-1: C:215 closes Q but does not order the close against the return.
                r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
            }
            require_ended(q, AuthFailure::unavailable, "Q ends unavailable after g2");
            require(r.consumer->bodies == 0 && r.directory->calls == 0, "No lookup or body");
        });
    }
    // HC12/HC19/HC43 (C:376-378, C:602, C:609, C:633): the read commits, then completion sees
    // a disconnected peer, a pending stop or g2. Truth settles once; no complete or reply.
    void B03_revoked_during_read_data() {
        QTest::addColumn<int>("cause");
        QTest::newRow("disconnect") << 0;
        QTest::newRow("stop") << 1;
        QTest::newRow("policy") << 2;
    }
    void B03_revoked_during_read() {
        QFETCH(int, cause);
        scenario([cause] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            read_then(r, [&r, &p, cause] {
                if (cause == 0)
                    r.disconnect(p);
                else if (cause == 1)
                    r.instance->request_stop();
                else
                    r.publish_g2();
            });
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Read stage");
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Committed read settles");
            const auto &s = r.consumer->settled[0];
            require(s.transaction == TransactionOutcome::committed &&
                        s.envelope == auth::Envelope::normal,
                    "Actual committed truth settled");
            require(r.consumer->completions == 0 && r.transport->handoffs == 0,
                    "No positive reply, next stage or finish");
        });
    }
    // HC13 (C:305-308, C:603; R4): a pin of another policy owner, or the superseded g1 pin,
    // cannot register Q.
    void B04_guard_provenance_data() {
        QTest::addColumn<bool>("foreign");
        QTest::newRow("foreign") << true;
        QTest::newRow("superseded") << false;
    }
    void B04_guard_provenance() {
        QFETCH(bool, foreign);
        scenario([foreign] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto h = r.handoff(); // g1 of r's policy
            AuthRig other;        // a separate policy owner with its own g1
            if (foreign)
                h.provenance.pin = other.policy->acquire();
            else
                r.publish_g2();
            const auto before = r.instance->inspect();
            auto token = r.transport->on_io(
                [&] { return success(r.transport->ingress->auth_peer(p), "IO auth peer token"); });
            refused(r.auth_host->try_begin_auth(std::move(token), h, auth::AuthPurpose::sign_in),
                    AuthFailure::unavailable, "Unproven provenance cannot register Q");
            r.nothing_reserved(before, "Provenance refusal reserves nothing");
        });
    }
    // HC15 revised (R:141-150 with RC1 case (a), RC18): E->F commits after Q stored E.
    void B05_installation_rebind_data() {
        QTest::addColumn<char>("c");
        QTest::newRow("a_save_E") << 'a';
        QTest::newRow("b_read_F") << 'b';
        QTest::newRow("c_expected_F") << 'c';
    }
    void B05_installation_rebind() {
        QFETCH(char, c);
        scenario([c] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            std::optional<CompleteLocalCredentialFacts> facts;
            std::optional<auth::AuthResult<LifecycleWriteResult>> save;
            std::optional<auth::AuthResult<auth::BoundRead>> read;
            r.consumer->body = [&](auth::AuthExecution &e, auth::StageView v) {
                if (v.kind == StageKind::initial_read) {
                    auto first = ok(bound_read(e), "Read E");
                    const auto *f = std::get_if<CompleteLocalCredentialFacts>(&first);
                    require(f != nullptr, "Storing read returns A's facts");
                    facts = *f;
                } else if (c == 'b') {
                    read = bound_read(e);
                } else {
                    require(facts.has_value(), "Storing read ran first");
                    auto expected = *facts;
                    if (c == 'c')
                        expected.installation.current.session_epoch_ref = "F";
                    const auto &k = facts->local.credential;
                    save = e.credentials().replace_bound_password_upgrade(
                        {"A", "q", k.revision_ref, k.encoded_verifier, k.encoded_verifier}, "N",
                        expected);
                }
                return std::optional{reply("env")};
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Storing read");
            r.wait([&] { return r.consumer->completions == 1; }, "Storing read completes");
            r.change(p, {epoch_f});
            const auto kind = c == 'b' ? StageKind::upgrade_read : StageKind::save_upgrade;
            (void)ok(q.try_stage(kind, payload("b")), "Stage after E->F");
            r.wait([&] { return r.consumer->settled.size() == 2; }, "Second stage settles");
            if (c == 'a')
                require(save && std::holds_alternative<LifecycleWriteResult>(*save) &&
                            std::get<LifecycleWriteResult>(*save) == LifecycleWriteResult::stale,
                        "(a) storage answers stale; no mutation");
            if (c == 'b') {
                require(read.has_value(), "(b) read made");
                refused(*read, AuthFailure::unavailable, "(b) F read refuses");
            }
            if (c == 'c') {
                require(save.has_value(), "(c) save attempted");
                refused(*save, AuthFailure::unavailable, "(c) expected F refuses");
            }
            require_ended(q, AuthFailure::unavailable, "Q ends unavailable");
            require(r.consumer->completions == 1 && r.transport->handoffs == 0,
                    "Failed comparison: no complete, no finish (RC11)");
        });
    }
    // HC16 (C:358, C:606): no directory producer -> unavailable before any lookup or read.
    void B06_missing_directory() {
        scenario([] {
            AuthRig r;
            r.directory = nullptr;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            std::optional<auth::AuthResult<auth::DirectoryAnswer>> resolved;
            r.consumer->body = [&](auth::AuthExecution &e, auth::StageView) {
                resolved = e.directory().resolve_original_username();
                return std::optional{reply("env")};
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Stage settles");
            require(resolved.has_value(), "The body called the directory facade");
            refused(*resolved, AuthFailure::unavailable, "Missing producer: unavailable");
        });
    }
    // HC18 "Writer already accepted stage; peer disconnect then wrapper enters" (C:608).
    // before_writer: the disconnect lands before host entry (R1 entry, B:95): no body,
    // unit or settle. writer_accepted: the disconnect lands at unit_entered, which the
    // shared forward wrapper (R1) emits after writer acceptance and before the unit body.
    // C:248-251 "Once writer-accepted, a cancelled/expired wrapper stays in FIFO ...; entry
    // returns before binding/domain/BEGIN. Its actual result is not_started/
    // missing_transaction ... Host cancellation is a SEPARATE field"; C:147-149 "Every
    // writer-accepted stage also receives settle(AuthSettlementView) once ... for its ACTUAL
    // matching outcome, regardless of cancellation".
    void B07_disconnect_before_entry_data() {
        QTest::addColumn<bool>("accepted");
        QTest::newRow("before_writer") << false;
        QTest::newRow("writer_accepted") << true;
    }
    void B07_disconnect_before_entry() {
        QFETCH(bool, accepted);
        scenario([accepted] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            if (accepted) // precedent: api_host_tests disconnect_after_commit_HL04_HL13
                r.log->set_observer([&](const auto &e) {
                    if (e.kind == hooks::EventKind::unit_entered)
                        r.disconnect(p);
                });
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage posted");
            require(r.inspect_auth().stage_records == 1, "Its record is reserved");
            if (!accepted) {
                r.disconnect(p);
                r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
                require_ended(q, AuthFailure::disconnected, "Q ends disconnected");
                return require(r.consumer->bodies == 0 && r.consumer->settled.empty(),
                               "No body, unit or writer result after a refused entry");
            }
            // T600-B8/V600B-3: settle and Q's close are both required; their order is open.
            r.wait(
                [&] {
                    return r.consumer->settled.size() == 1 &&
                           q.status().state == auth::RequestState::ended;
                },
                "Accepted wrapper settles and Q ends");
            const auto &s = r.consumer->settled[0];
            require(s.transaction == TransactionOutcome::not_started &&
                        s.error == WorkError::missing_transaction,
                    "Actual not_started/missing_transaction");
            require(r.consumer->bodies == 0 && r.consumer->completions == 0,
                    "Zero BEGIN, body or facade; no completion");
            require_ended(q, AuthFailure::disconnected, "Disconnect kept as Q's separate cause");
        });
    }
    // HC22 (C:530-536, C:612): stop before posting, with a queued stage, or with the password
    // pipeline live and no stage (no worker or cell is modelled); a repeated stop keeps one fence.
    void B08_stop_data() {
        QTest::addColumn<int>("at");
        QTest::newRow("before_post") << 0;
        QTest::newRow("queued") << 1;
        QTest::newRow("pipeline_live") << 2;
    }
    void B08_stop() {
        QFETCH(int, at);
        scenario([at] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, at != 2);
            if (at == 1)
                (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Queued stage");
            r.instance->request_stop();
            r.instance->request_stop();
            if (at == 0)
                refused(q.try_stage(StageKind::initial_read, payload("a")), AuthFailure::stopping,
                        "No stage after stop");
            r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
            require_ended(q, AuthFailure::stopping, "Q ends stopping");
            require(r.consumer->bodies == 0 && r.consumer->settled.empty() &&
                        r.instance->inspect().stop_fences == 1,
                    "No stage entered; one stop fence");
        });
    }
    // HC24 (C:395 "outcome_unknown, cleanup uncertainty", C:614; R:139-140): a lost COMMIT
    // acknowledgement, or a body exception whose ROLLBACK acknowledgement is lost. HC44
    // (C:634): an unknown outcome after Q's cancellation still settles, without response authority.
    void B09_commit_uncertainty_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("commit_ack") << 0;
        QTest::newRow("rollback_ack") << 1;
        QTest::newRow("after_cancel") << 2;
    }
    void B09_commit_uncertainty() {
        QFETCH(int, variant);
        scenario([variant] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            r.consumer->body = [&q, variant](auth::AuthExecution &e, auth::StageView) {
                (void)ok(bound_read(e), "Bound read");
                if (variant == 1)
                    throw std::runtime_error("synthetic consumer body failure");
                if (variant == 2)
                    q.cancel();
                return std::optional{reply("env")};
            };
            using subathon::server::testing::WorkControlFault;
            success(hooks::HostAccess::inject_next_control_ack_loss(
                        *r.instance, variant == 1 ? WorkControlFault::lose_next_rollback_ack
                                                  : WorkControlFault::lose_next_commit_ack),
                    "Arm one lost control acknowledgement");
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Unknown outcome settles");
            require(r.consumer->settled[0].transaction == TransactionOutcome::outcome_unknown,
                    "Settles outcome_unknown, never a guessed rollback");
            require(r.consumer->completions == 0 && r.transport->handoffs == 0 &&
                        !r.instance->inspect().storage_active,
                    "No complete or reply; storage deactivated");
            if (variant != 2)
                refused(q.try_stage(StageKind::accept_verified, payload("b")),
                        AuthFailure::unavailable, "No later stage after an unknown outcome");
        });
    }
    // HC25/HC45 (C:158-163, C:615, C:635; R1): an absent envelope after a committing body, or
    // a body exception before COMMIT. Settle runs once; complete never.
    void B10_abnormal_envelope_data() {
        QTest::addColumn<bool>("throws");
        QTest::newRow("absent") << false;
        QTest::newRow("throws") << true;
    }
    void B10_abnormal_envelope() {
        QFETCH(bool, throws);
        scenario([throws] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            r.consumer->body = [throws](auth::AuthExecution &e, auth::StageView) {
                (void)ok(bound_read(e), "Bound read");
                if (throws)
                    throw std::runtime_error("synthetic consumer body failure");
                return std::optional<host::OwnedReply>{};
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Stage settles");
            const auto &s = r.consumer->settled[0];
            if (throws)
                require(s.transaction == TransactionOutcome::rolled_back &&
                            s.envelope == auth::Envelope::abnormal,
                        "Exception before COMMIT: rolled back, abnormal");
            else
                require(s.transaction == TransactionOutcome::committed &&
                            s.envelope == auth::Envelope::absent,
                        "Committed with an absent envelope");
            require(r.consumer->completions == 0 && r.transport->handoffs == 0,
                    "No success reconstructed");
        });
    }
    // HC29 (C:547-553, C:559-570, C:619): stop while a job borrow lives; stopped only after
    // the borrow returns, then every auth count is zero.
    void B11_teardown_drain() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> helper = ok(q.job(), "Native call borrows the job");
            r.instance->request_stop();
            r.wait(
                [&] {
                    const auto s = r.instance->inspect().state;
                    return s == host::State::stopping || s == host::State::stopped;
                },
                "Stop begins");
            require(r.instance->inspect().state == host::State::stopping &&
                        r.inspect_auth().permit_held,
                    "Not stopped while the native call holds the job");
            helper.reset();
            r.wait([&] { return r.instance->inspect().state == host::State::stopped; },
                   "Stopped after the borrow drains");
            const auto a = r.inspect_auth();
            require(a.requests == 0 && a.stage_records == 0 && a.jobs == 0 && !a.permit_held &&
                        a.permit_releases == 1,
                    "All auth counts zero; permit released once");
        });
    }
    // HC39 (C:129-131, C:629): the peer closes at 7000 after a committed stage while the
    // native call runs: Q cancelled at once, permit kept until the borrow drains.
    void B12_early_edge_closure() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> helper = ok(q.job(), "Native call borrows the job");
            read_then(r);
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return r.consumer->completions == 1; }, "Stage completes");
            r.at(7000);
            r.disconnect(p);
            r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
            require_ended(q, AuthFailure::disconnected, "Cancelled at the actual disconnect");
            require(r.inspect_auth().permit_held && r.transport->handoffs == 0,
                    "Permit retained until drain; no reply");
            helper.reset();
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Permit freed after drain");
        });
    }
    // HC41 (C:154-156, C:631; R5): a dispatcher only for another purpose refuses before
    // reservation (this also covers the case with no dispatcher at all, T600-B6).
    void B13_no_dispatcher() {
        scenario([] {
            AuthRig r;
            r.registered = {auth::AuthPurpose::reauthentication};
            r.start_auth();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            refused(r.begin(p), AuthFailure::unavailable, "Missing registration refuses");
            r.nothing_reserved(before, "No job ownership or post without a dispatcher");
        });
    }
    // HC41 foreign phase (C:631 "Host phase rejects before execute" as RC20 corrects it;
    // C:154-155, C:358): each kind outside the registered list, one try_stage call per row,
    // from the handle or from a committed stage's completion, refuses unavailable and leaves
    // every reservation, Q and the writer as they were. Values 6 and 255 are outside the six
    // named kinds (RC20: never members). Mutant: a host that skips the membership check
    // posts the stage; its body runs and the row fails.
    void B17_foreign_phase_data() {
        QTest::addColumn<int>("kind");
        QTest::addColumn<bool>("in_completion");
        const std::pair<const char *, int> kinds[] = {
            {"upgrade_read", static_cast<int>(StageKind::upgrade_read)},
            {"upgrade_check_before", static_cast<int>(StageKind::upgrade_check_before)},
            {"upgrade_check_after", static_cast<int>(StageKind::upgrade_check_after)},
            {"save_upgrade", static_cast<int>(StageKind::save_upgrade)},
            {"value_6", 6},
            {"value_255", 255}};
        for (const bool c : {false, true})
            for (const auto &[name, k] : kinds)
                QTest::newRow((std::string(c ? "completion_" : "handle_") + name).c_str())
                    << k << c;
    }
    void B17_foreign_phase() {
        QFETCH(int, kind);
        QFETCH(bool, in_completion);
        scenario([kind, in_completion] {
            AuthRig r;
            register_two(r);
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            const auto k = static_cast<StageKind>(kind);
            if (!in_completion) {
                const auto before = snapshot(r);
                refused(q.try_stage(k, payload("x")), AuthFailure::unavailable,
                        "Foreign kind from the handle refuses unavailable");
                require(unchanged(before, snapshot(r)),
                        "Refusal reserves, copies and posts nothing");
                QTest::qWait(200); // bounded drain: a posted foreign stage would run here
                require(r.consumer->bodies == 0 && r.consumer->settled.empty() &&
                            r.consumer->completions == 0 && r.directory->calls == 0,
                        "No body, settle, completion or lookup after the refusal");
                require(q.status().state == auth::RequestState::live && !q.status().cause,
                        "Q stays live with no cause");
                (void)ok(q.try_stage(StageKind::initial_read, payload("a")),
                         "A registered stage still admits after the refusal");
                r.wait([&] { return r.consumer->bodies == 1; }, "The registered stage runs");
                return;
            }
            read_then(r);
            std::optional<auth::AuthResult<std::uint64_t>> later;
            std::optional<Snapshot> before, after;
            // C600R7-1 (RC20 l.54 "calls no directory port"): the first body's lookup is
            // counted already; the refusal adds none, around the call or after the drain.
            std::optional<unsigned> calls_before, calls_after;
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &) {
                if (later)
                    return;
                before = snapshot(r);
                calls_before = r.directory->calls;
                later = c.try_stage(k, payload("x"));
                calls_after = r.directory->calls;
                after = snapshot(r);
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Registered first stage");
            r.wait([&] { return later.has_value(); }, "The first stage's completion runs");
            refused(*later, AuthFailure::unavailable,
                    "Foreign kind from the completion refuses unavailable");
            require(unchanged(*before, *after), "Refusal reserves, copies and posts nothing");
            require(*calls_after == *calls_before, "The refusal calls no directory port");
            QTest::qWait(200); // bounded drain: a posted foreign stage would run here
            require(r.consumer->bodies == 1 && r.consumer->settled.size() == 1 &&
                        r.consumer->completions == 1,
                    "Only the first stage ran; no foreign body or settle");
            require(r.directory->calls == *calls_before, "No directory lookup after the refusal");
            require(q.status().state == auth::RequestState::live && !q.status().cause,
                    "Q stays live with no cause");
        });
    }
    // RC20 control: both registered kinds admit, from the handle and from a completion, and
    // each body sees the posted kind.
    void B18_registered_phase() {
        scenario([] {
            AuthRig r;
            register_two(r);
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            std::vector<StageKind> seen;
            r.consumer->body = [&seen](auth::AuthExecution &, auth::StageView v) {
                seen.push_back(v.kind);
                return std::optional{reply("env")};
            };
            std::optional<auth::AuthResult<std::uint64_t>> second;
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &) {
                if (!second)
                    second = c.try_stage(StageKind::accept_verified, payload("b"));
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")),
                     "Registered initial_read admits from the handle");
            r.wait([&] { return second.has_value(); }, "The first stage's completion runs");
            (void)ok(std::move(*second), "Registered accept_verified admits from the completion");
            r.wait([&] { return seen.size() == 2; }, "Both registered stages run");
            require(seen[0] == StageKind::initial_read && seen[1] == StageKind::accept_verified,
                    "Each body sees the posted kind");
        });
    }
    // #1127 HC40 row 40.6 (C:630; local_login.hpp: the stock MVP composition registers only
    // sign_in, reauthentication moved to #1436 under advisor 1127.2 Q3 = A), characterisation: a
    // reauthentication begin refuses unavailable and reserves nothing. Control on the same rig:
    // a sign_in begin is admitted.
    void B19_reauthentication_unregistered() {
        scenario([] {
            AuthRig r;
            r.registered = {auth::AuthPurpose::sign_in};
            r.start_auth();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            auto token = r.transport->on_io(
                [&] { return success(r.transport->ingress->auth_peer(p), "IO auth peer token"); });
            refused(r.auth_host->try_begin_auth(std::move(token), r.handoff(),
                                                auth::AuthPurpose::reauthentication),
                    AuthFailure::unavailable, "Reauthentication is not registered");
            r.nothing_reserved(before, "The refusal reserves nothing");
            auto control = r.peer();
            (void)r.admit(control);
        });
    }
    // HC44 (C:183-191, C:634): settle throws once; actual outcome kept, the consumer
    // registration generation revoked for this and new requests; drain continues.
    void B14_settle_throws() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            read_then(r);
            r.consumer->throw_settle = true;
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Settle called once");
            require(r.consumer->settled[0].transaction == TransactionOutcome::committed &&
                        r.consumer->completions == 0,
                    "Committed truth kept; no completion authority");
            refused(q.try_stage(StageKind::accept_verified, payload("b")), AuthFailure::unavailable,
                    "Revoked registration: no stage");
            refused(r.begin(r.peer()), AuthFailure::unavailable,
                    "Revoked registration: no new request");
            r.instance->request_stop(); // C:189: the drain continues; settle is never retried
            r.wait([&] { return r.instance->inspect().state == host::State::stopped; }, "Stopped");
            require(r.consumer->settled.size() == 1, "Settle never retried through the drain");
        });
    }
    // T600-11 (C:81): a live Q's lease is admission+12000 = 13000; a stage then expires.
    void B15_stage_at_lease() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            r.at(13000);
            refused(q.try_stage(StageKind::initial_read, payload("a")), AuthFailure::expired,
                    "Stage at admission+12000 expires");
        });
    }
    // C600T-3 (C:212, C:597, R:242; release per C:74 "active+queued+completing"): q1's
    // first record still counts while its completion runs. A later q1 stage posted from
    // inside that completion meets the full pool (q1 completing + q2 reserved) and refuses
    // before copy; nothing retries after release, and a fresh explicit stage then admits.
    void B16_record_pool_full_later_stage() {
        scenario([] {
            AuthRig r([](host::Options &o) { o.auth.stage_records = 2; });
            r.start_auth();
            auto p = r.peer();
            auto q1 = r.admit(p);
            auto q2 = r.admit(p);
            read_then(r);
            std::optional<auth::AuthResult<std::uint64_t>> later;
            std::uint64_t copies_before = 0, copies_after = 0;
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &) {
                if (later)
                    return;
                copies_before = r.inspect_auth().stage_copy_bytes;
                later = c.try_stage(StageKind::accept_verified, payload("b"));
                copies_after = r.inspect_auth().stage_copy_bytes;
            };
            (void)ok(q1.try_stage(StageKind::initial_read, payload("a")), "q1 first stage");
            r.wait([&] { return later.has_value(); }, "q1's completion runs");
            refused(*later, AuthFailure::resource_limit, "Completing record keeps the pool full");
            require(copies_after == copies_before, "No payload copy at the refused stage");
            r.wait([&] { return r.inspect_auth().stage_records == 1; }, "q1's record released");
            QTest::qWait(200); // bounded drain: a deferred retry would run here
            require(r.consumer->bodies == 1, "The refused stage is never retried");
            (void)ok(q1.try_stage(StageKind::accept_verified, payload("c")), "Fresh stage admits");
            (void)q2;
        });
    }
    // I2 (T2b; #1129 twin, H3 real-admission mode): B11_teardown_drain's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB11TeardownDrain() {
        RealMode real;
        B11_teardown_drain();
    }
    // I3 (T2b; #1129 twin, H3 real-admission mode): B12_early_edge_closure's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB12EarlyEdgeClosure() {
        RealMode real;
        B12_early_edge_closure();
    }
    // I38 (T2c; #1129 twin, H3 real-admission mode): B03_revoked_during_read's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB03RevokedDuringRead_data() { B03_revoked_during_read_data(); }
    void RealB03RevokedDuringRead() {
        RealMode real;
        B03_revoked_during_read();
    }
    // I39 (T2c; #1129 twin, H3 real-admission mode): B05_installation_rebind's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB05InstallationRebind_data() { B05_installation_rebind_data(); }
    void RealB05InstallationRebind() {
        RealMode real;
        B05_installation_rebind();
    }
    // I40 (T2c; #1129 twin, H3 real-admission mode): B07_disconnect_before_entry's scenario and
    // every assertion, unchanged, with Q admitted on the real path.
    void RealB07DisconnectBeforeEntry_data() { B07_disconnect_before_entry_data(); }
    void RealB07DisconnectBeforeEntry() {
        RealMode real;
        B07_disconnect_before_entry();
    }
    // I41 (T2c; #1129 twin, H3 real-admission mode): B08_stop's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB08Stop_data() { B08_stop_data(); }
    void RealB08Stop() {
        RealMode real;
        B08_stop();
    }
    // I42 (T2c; #1129 twin, H3 real-admission mode): B09_commit_uncertainty's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB09CommitUncertainty_data() { B09_commit_uncertainty_data(); }
    void RealB09CommitUncertainty() {
        RealMode real;
        B09_commit_uncertainty();
    }
    // I43 (T2c; #1129 twin, H3 real-admission mode): B10_abnormal_envelope's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB10AbnormalEnvelope_data() { B10_abnormal_envelope_data(); }
    void RealB10AbnormalEnvelope() {
        RealMode real;
        B10_abnormal_envelope();
    }
    // I44 (T2c; #1129 twin, H3 real-admission mode): B14_settle_throws's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    // Tests-stage obligation C1129R5-4 (1129.15), E8b's setup: B14's new request (a fresh
    // peer, the current pin, the permit free after admit) is refused at P8 only after its
    // IO reservation succeeded.
    void RealB14SettleThrows() {
        io_reserved.clear();
        {
            RealMode real;
            B14_settle_throws();
        }
        QVERIFY2(io_reserved.size() == 2 && io_reserved[1],
                 "C1129R5-4: the new request's IO reservation succeeded before P8");
    }
    // I45 (T2c; #1129 twin, H3 real-admission mode): B16_record_pool_full_later_stage's scenario
    // and every assertion, unchanged, with Q admitted on the real path.
    void RealB16RecordPoolFullLaterStage() {
        RealMode real;
        B16_record_pool_full_later_stage();
    }
    // I50 (T2c; #1129 twin, H3 real-admission mode): B01_handoff_deadline's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB01HandoffDeadline_data() { B01_handoff_deadline_data(); }
    void RealB01HandoffDeadline() {
        RealMode real;
        B01_handoff_deadline();
    }
    // I51 (T2c; #1129 twin, H3 real-admission mode): B02_policy_changed's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB02PolicyChanged_data() { B02_policy_changed_data(); }
    void RealB02PolicyChanged() {
        RealMode real;
        B02_policy_changed();
    }
    // I52 (T2c; #1129 twin, H3 real-admission mode): B06_missing_directory's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB06MissingDirectory() {
        RealMode real;
        B06_missing_directory();
    }
    // I53 (T2c; #1129 twin, H3 real-admission mode): B17_foreign_phase's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB17ForeignPhase_data() { B17_foreign_phase_data(); }
    void RealB17ForeignPhase() {
        RealMode real;
        B17_foreign_phase();
    }
    // I54 (T2c; #1129 twin, H3 real-admission mode): B18_registered_phase's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB18RegisteredPhase() {
        RealMode real;
        B18_registered_phase();
    }
    // I55 (T2c; #1129 twin, H3 real-admission mode): B15_stage_at_lease's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealB15StageAtLease() {
        RealMode real;
        B15_stage_at_lease();
    }
};
QTEST_GUILESS_MAIN(Api013SettlementTests)
#include "settlement_tests.moc"
