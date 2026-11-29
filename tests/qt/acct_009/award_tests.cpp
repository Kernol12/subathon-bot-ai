// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-009 (#937): contract r4 §4 rows against the shipped OriginalApplicationService.
// Amounts: §2 rule over head Main 80000, debt 0, score 90, count 3, cap 100000; credit =
// min(request, cap - Main after elapsed), cap-limited = the rest. E2/E6/E7: review only.
// Intended red (stub access ApplicationAccessUnknown -> denied): A1-A3, E1b, E1c, E1d,
// both E1e, E3c, E3d, E4, E4b, E5, E8 get `denied` first; E1a and E3b pass `denied`, then
// their positive control is `denied`; E3a's `denied` commits, the lost ack gives
// outcome_unknown, and the readback after reopen finds no A3 bundle.
#include "award_fixture.hpp"

using namespace acct_009_fixture;
using testing::SqliteWriterWorkAccess;
using testing::WorkControlFault;

namespace {
template <class Body> void check(Body body) {
    try {
        body();
    } catch (const std::exception &failure) {
        QFAIL(failure.what());
    }
}

// E1e: exact command again on the unchanged head after a refusal that spent the sample.
void same_head_retry(const std::string &id, std::int64_t planned, bool missing_rate, D first) {
    Store s;
    AwardPorts ports;
    const auto item = s.seed(id, planned, false, missing_rate);
    const auto cmd = Store::command(id, item);
    const auto before = s.app_rows();
    ports.arm(s.award(id, item, missing_rate ? planned : 5000), all_grants, sample(id));
    normal(s.submit(ports, cmd), first);
    require(ports.evidence().samples_served == 1 && ports.evidence().refusals_served == 0 &&
                s.app_rows() == before,
            "First refusal spends the sample and writes no rows");
    refused_binding(s.submit(ports, cmd));
    require(ports.evidence().samples_served == 1 && ports.evidence().refusals_served == 1 &&
                s.app_rows() == before,
            "Retry gets the clock's refusal observation: no second result, no hold, no rows");
}

// E3d and E4 read back each of A1-A3 committed on its own fresh store.
template <class Readback> void each_award(Readback readback) {
    const std::pair<const char *, int> awards[]{{"A1", 5000}, {"A2", 60000}, {"A3", 120000}};
    for (const auto &[id, ms] : awards) {
        Store s;
        AwardPorts ports;
        const auto item = s.seed(id, ms);
        const auto cmd = Store::command(id, item);
        ports.arm(s.award(id, item, ms), all_grants, sample(id));
        normal(s.submit(ports, cmd), D::applied);
        readback(s, std::string(id), cmd);
    }
}
} // namespace

class Acct009AwardTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // A1: pre-gap item, request 5000 -> 5000 / 0 / 0, Main 80000 + 5000.
    void a1PreGapItemApplies() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("A1", 5000);
            ports.arm(s.award("A1", item, 5000), all_grants, sample("A1"));
            normal(s.submit(ports, Store::command("A1", item)), D::applied);
            s.recorded(ports, "A1", item, 5000, 0, 85000, 5000);
        });
    }

    // A2: live support, request 60000 -> headroom 20000, cap-limited 40000 (937.OQ-4).
    void a2LegacyPostCutItemApplies() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("A2", 60000);
            ports.arm(s.award("A2", item, 60000), all_grants, sample("A2"));
            const auto r = normal(s.submit(ports, Store::command("A2", item)), D::applied);
            const auto *record = std::get_if<RecordedApplicationBundle>(&r.payload);
            // 937.6: ContributionId0 is valid (sqlite-contributions-v1.md:140-150); the
            // allocator gives a fresh store's first contribution 0 (absent ? 0 : last + 1).
            require(record && record->intent.contribution_id &&
                        record->intent.contribution_id->value == 0,
                    "Applied bundle names contribution 0, the store's first allocation");
            s.recorded(ports, "A2", item, 20000, 40000, 100000);
        });
    }

    // A3: recovered support, request 120000 -> 20000 / 0 / 100000.
    void a3CatchUpItemApplies() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("A3", 120000);
            ports.arm(s.award("A3", item, 120000), all_grants, sample("A3"));
            normal(s.submit(ports, Store::command("A3", item)), D::applied);
            s.recorded(ports, "A3", item, 20000, 100000, 100000, 120000);
        });
    }

    // E1a: a non-matching principal is denied before sealing; the matching one applies.
    void e1aOtherPrincipalDeniedThenMatchingApplies() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E1a", 5000);
            const auto before = s.app_rows();
            ports.arm(s.award("E1a", item, 5000), all_grants, sample("E1a"));
            normal(s.submit(ports, Store::command("E1a", item, p_other)), D::denied);
            require(s.app_rows() == before && ports.evidence().samples_served == 0 &&
                        !ports.evidence().sealed_command,
                    "Denied command writes nothing, seals nothing and spends no sample");
            normal(s.submit(ports, Store::command("E1a", item)), D::applied);
            s.recorded(ports, "E1a", item, 5000, 0, 85000, 5000);
        });
    }

    // E1b: A3 on separate ports moves the head; A1, armed on H_seed, is then refused.
    void e1bStaleHeadRollsBack() {
        check([] {
            Store s;
            AwardPorts first, mover;
            const auto a1 = s.seed("E1b", 5000);
            const auto a3 = s.seed("E1b.A3", 120000);
            require(s.head_token() == h_seed, "Both cases are armed on H_seed");
            first.arm(s.award("E1b", a1, 5000), all_grants, sample("E1b"));
            mover.arm(s.award("E1b.A3", a3, 120000), all_grants, sample("E1b.A3"));
            normal(s.submit(mover, Store::command("E1b.A3", a3)), D::applied);
            s.recorded(mover, "E1b.A3", a3, 20000, 100000, 100000, 120000);
            const auto moved = s.app_rows();
            refused_binding(s.submit(first, Store::command("E1b", a1)));
            require(s.app_rows() == moved && first.evidence().samples_served == 0 &&
                        first.evidence().refusals_served == 0,
                    "Policy echo refuses before the clock; head stays A3's");
        });
    }

    // E1c: exact replay after commit returns the recorded bundle, spending nothing.
    void e1cExactReplayReturnsExistingOperation() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E1c", 5000);
            const auto cmd = Store::command("E1c", item);
            ports.arm(s.award("E1c", item, 5000), all_grants, sample("E1c"));
            const auto first = normal(s.submit(ports, cmd), D::applied);
            const auto committed = s.app_rows();
            const auto replay = normal(s.submit(ports, cmd), D::existing_operation);
            const auto *original = std::get_if<RecordedApplicationBundle>(&first.payload);
            const auto *again = std::get_if<RecordedApplicationBundle>(&replay.payload);
            require(original && again && again->after.token == original->after.token &&
                        again->result.document == original->result.document,
                    "Replay carries the original recorded bundle");
            require(ports.evidence().samples_served == 1 && s.app_rows() == committed,
                    "Replay spends no new sample and writes no rows");
        });
    }

    // E1d: captured request 5001 differs from the armed 5000 -> deny_with_reason R_deny.
    void e1dPolicyMismatchIsNotReady() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E1d", 5001);
            const auto before = s.app_rows();
            ports.arm(s.award("E1d", item, 5000), all_grants, sample("E1d"));
            const auto r = normal(s.submit(ports, Store::command("E1d", item)), D::not_ready);
            const auto *reason = std::get_if<ApplicationNotReadyPayload>(&r.payload);
            require(reason && reason->reason_ref == r_deny, "not_ready carries R_deny");
            require(s.app_rows() == before && ports.evidence().samples_served == 1,
                    "Mismatch writes no rows and spends the sample");
        });
    }

    void e1eRetryAfterPolicyMismatch() {
        check([] { same_head_retry("E1e.E1d", 5001, false, D::not_ready); });
    }

    void e1eRetryAfterMissingRate() {
        check([] { same_head_retry("E1e.E8", 120000, true, D::ineligible); });
    }

    // E3a: COMMIT ack lost on A3's unit; after reopen only the restored seal replays.
    void e3aLostCommitAckReadsBackAfterReopen() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E3a", 120000);
            const auto cmd = Store::command("E3a", item);
            ports.arm(s.award("E3a", item, 120000), all_grants, sample("E3a"));
            require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        s.db.writer(), WorkControlFault::lose_next_commit_ack) ==
                        StorageError::none,
                    "Lost-ack seam is armed on the idle writer");
            const auto lost = s.submit(ports, cmd);
            require(lost.transaction == TransactionOutcome::outcome_unknown &&
                        lost.work_error == WorkError::uncertain_outcome && !lost.failure &&
                        !lost.response,
                    "Expected outcome_unknown/uncertain_outcome, no response; observed " +
                        seen(lost));
            s.db.reopen(finance::limits());
            s.recorded(ports, "E3a", item, 20000, 100000, 100000);
            AwardPorts restored;
            restored.arm(s.award("E3a", item, 120000), all_grants, std::nullopt);
            restored.restore_seal(*ports.evidence().sealed_command);
            auto changed = cmd; // valid, same key, one metadata field changed
            changed.reason = "acct009.changed";
            normal(s.submit(restored, changed), D::denied);
            normal(s.submit(restored, cmd), D::existing_operation);
            require(s.claims() == 1, "Resubmission adds no second claim");
        });
    }

    // E3b: execution USE false is denied without sampling; USE true then applies.
    void e3bExecutionUseRequired() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E3b", 5000);
            const auto before = s.app_rows();
            ports.arm(s.award("E3b", item, 5000), {true, true, false}, sample("E3b"));
            normal(s.submit(ports, Store::command("E3b", item)), D::denied);
            require(s.app_rows() == before && ports.evidence().samples_served == 0,
                    "Missing execution USE writes nothing and spends no sample");
            ports.arm(s.award("E3b", item, 5000), all_grants, sample("E3b"));
            normal(s.submit(ports, Store::command("E3b", item)), D::applied);
            s.recorded(ports, "E3b", item, 5000, 0, 85000, 5000);
        });
    }

    // E3c: no sample armed -> the service records its own held_policy hold (R_noclk).
    void e3cUnarmedClockRecordsPolicyHold() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E3c", 120000);
            ports.arm(s.award("E3c", item, 120000), all_grants, std::nullopt);
            normal(s.submit(ports, Store::command("E3c", item)), D::held_policy);
            const auto cause = s.db.rows("SELECT missing_policy_reason FROM subathon_hold_causes");
            require(cause.size() == 1 && cause[0][0].toByteArray().toStdString() == r_noclk,
                    "The one hold cause retains R_noclk");
            // Clock hold (.cpp:1465): R_pol set, clock fields absent (.cpp:1359-1375).
            const auto at = s.db.rows("SELECT policy_revision_ref,observed_utc_ms IS NULL AND "
                                      "elapsed_ms IS NULL FROM subathon_hold_cause_observations");
            require(at.size() == 1 && at[0][0].toByteArray().toStdString() == r_pol &&
                        at[0][1].toInt() == 1,
                    "Cause observation has R_pol and no clock fields");
            require(s.claims() == 0 && s.db.rows("SELECT unit FROM subathon_app_effects").isEmpty(),
                    "No claim or effect");
            s.head(80000);
        });
    }

    // E3d: decoded after-state (J01/937.2) carries exactly the award's own §2 sample.
    void e3dAfterStateCarriesTheAwardSample() {
        check([] {
            each_award([](Store &s, const std::string &id, const OriginalApplicationCommand &c) {
                const auto o = decode_reference_state(s.lookup(c.operation).after).observation;
                require(o.observation_ref == "acct009.obs." + id && o.observed_utc_ms == t_award &&
                            o.clock_lineage_ref == l_clk && o.segments.size() == 1 &&
                            o.segments[0].elapsed_ms == 0 && o.segments[0].utc_now_ms == t_award &&
                            !o.segments[0].paused,
                        "After-state observation is O_" + id + " at T on L_clk, one zero segment");
            });
        });
    }

    // E4: A1-A3 bundles use the application formats, not contribution-review.v1.
    void e4BundlesUseApplicationFormats() {
        check([] {
            each_award([](Store &s, const std::string &id, const OriginalApplicationCommand &) {
                require(s.db.rows("SELECT o.choices_format_ref,a.format_ref FROM "
                                  "subathon_app_operations o JOIN subathon_app_audit a ON "
                                  "a.operation_scope=o.operation_scope AND "
                                  "a.operation_ref=o.operation_ref WHERE o.operation_scope=? "
                                  "AND o.operation_ref=?",
                                  {scope, QByteArray::fromStdString(id)}) ==
                            SqlRows{{QByteArray("subathon.internal.application-command.v1"),
                                     QByteArray("subathon.internal.application-audit.v1")}},
                        "Intent and audit formats of " + id);
            });
        });
    }

    // E4b (937.OQ-1): Review applies a pending 60000 on A1's head; if not, stop.
    void e4bReviewAppliesOnServiceHead() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E4b", 5000);
            const auto pending = s.seed("E4b.review", 60000, true);
            ports.arm(s.award("E4b", item, 5000), all_grants, sample("E4b"));
            normal(s.submit(ports, Store::command("E4b", item)), D::applied);
            auto review = s.review();
            ReviewEntryIntent entry;
            entry.selector = {pending.cid, pending.receipt};
            entry.milestones = std::vector<MilestoneAcceptanceChoice>{};
            const auto preview = await<ContributionReview::PreviewResult>([&](auto done) {
                review.preview({principal, {entry}}, "synthetic", std::move(done));
            });
            const auto *rows = std::get_if<std::vector<ReviewPreviewRow>>(&preview);
            require(rows && rows->size() == 1 && rows->front().facts,
                    "Review previews the pending item");
            const ReviewCommand cmd{
                {"review", "acct009.review"},
                principal,
                "operator",
                {{entry, rows->front().facts->basis, "decision-1", "synthetic reason 1"}}};
            const auto result = await<ContributionReview::Result>(
                [&](auto done) { review.execute(cmd, "synthetic", std::move(done)); });
            const auto *reply = std::get_if<ReviewReply>(&result);
            require(reply && reply->rows.size() == 1 && reply->rows.front().outcome &&
                        reply->rows.front().outcome->status == ReviewStatus::applied,
                    "Review applies on the service-format head");
            require(s.db.rows("SELECT requested_units FROM subathon_app_effects ORDER BY "
                              "requested_units") == SqlRows{{5000}, {60000}},
                    "Effects ordered by request are 5000 and 60000");
        });
    }

    // E5: 3000 elapsed first: Main 77000 before credit -> 23000 / 0 / 97000.
    void e5ElapsedSampleIsConsumed() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E5", 120000);
            ports.arm(s.award("E5", item, 120000), all_grants, sample("E5", 3000));
            normal(s.submit(ports, Store::command("E5", item)), D::applied);
            require(s.db.rows("SELECT s.main_remaining_ms FROM subathon_app_operations o JOIN "
                              "subathon_app_states s ON s.token=o.before_token WHERE "
                              "o.operation_scope=? AND o.operation_ref=?",
                              {scope, QByteArray("E5")}) == SqlRows{{77000}},
                    "Clock-advanced Main before credit is 77000");
            s.recorded(ports, "E5", item, 23000, 97000, 100000, 120000);
        });
    }

    // E8: full arming, missing rate -> ineligible {missing_rate}; sample spent, no rows.
    void e8MissingRateIsIneligible() {
        check([] {
            Store s;
            AwardPorts ports;
            const auto item = s.seed("E8", 120000, false, true);
            const auto before = s.app_rows();
            ports.arm(s.award("E8", item, 120000), all_grants, sample("E8"));
            const auto r = normal(s.submit(ports, Store::command("E8", item)), D::ineligible);
            const auto *blockers = std::get_if<std::vector<core::ContributionBlocker>>(&r.payload);
            require(blockers && *blockers == std::vector{core::ContributionBlocker::missing_rate},
                    "The only blocker is missing_rate");
            require(s.app_rows() == before && ports.evidence().samples_served == 1,
                    "Sample spent before eligibility; no rows");
        });
    }
};

QTEST_GUILESS_MAIN(Acct009AwardTests)
#include "award_tests.moc"
