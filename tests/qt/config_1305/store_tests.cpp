// SPDX-License-Identifier: GPL-3.0-or-later
// CONFIG (#1305) store rows: C6-C16 and R14 of the #1305 examples table on a disposable v22
// store (the SESSION-018 store: installation I, account A, active session s, no application
// head). One method per row; expected values come from that table and from the contract
// header (server/include/subathon/server/server_file_configuration.hpp), never from the
// implementation.
#include "../session_018/fixture.hpp"
#include "fixture.hpp"

#include <QRegularExpression>
#include <subathon/core/contribution.hpp>
#include <subathon/server/receipt_intake.hpp>
#include <subathon/server/sqlite_receipts.hpp>

using namespace config_1305;
using session_018::Clock;
using session_018::Permission;
namespace {
namespace s3 = storage_003_fixture;

// The SESSION-018 store (session_018::Store without a head), plus a work whose call commits
// on its own (an adopted receipt transaction owns the commit).
class Store final {
  public:
    Store() {
        file_.create_blank();
        {
            const auto witness = s3::candidate(file_, {0, detail::ClockPredecessor::blank, {}, {}});
            SqliteWriter migrator;
            require(migrator.open(file_.path(), s3::profile(s3::blank_advance)) ==
                        StorageError::none,
                    "Migration writer opens the blank disposable file");
            s3::expect_guarded_v22_advance(migrator, s3::compiled_successor(), witness);
        }
        (void)run<int>([](const SqliteWorkSession &s) {
            (void)s.execute(
                {"INSERT INTO subathon_account_installation VALUES(1,X'49',X'69',X'6a')", {}});
            (void)s.execute(
                {"INSERT INTO subathon_accounts VALUES(X'49',X'41',1,X'65',X'76')", {}});
            (void)s.execute({"INSERT INTO subathon_account_sessions VALUES(X'49',X'41',X'73',X'69',"
                             "X'65',X'76',1,?,0,0,1000,1000,86401000)",
                             {QByteArray(32, 's')}});
            return 1;
        });
    }

    // Runs `call` in one work and commits it (unless `call_commits`). An exception from the
    // call fails the row with its message; the work then rolls back.
    template <class R, class Call> R run(Call call, bool call_commits = false) {
        SqliteWriter writer;
        require(writer.open(file_.path(), session_018::work_limits) == StorageError::none,
                "Writer opens the v22 store");
        const auto out = std::make_shared<std::optional<R>>();
        const auto failure = std::make_shared<QString>();
        const auto result = qt_test_support::run_work(
            writer,
            [&call, out, failure, call_commits](SqliteWorkContext context) -> QVariant {
                try {
                    const auto session = context.begin();
                    out->emplace(call(session));
                    if (!call_commits)
                        session.commit();
                    return 1;
                } catch (const std::exception &error) {
                    *failure = QString::fromUtf8(error.what());
                    throw;
                }
            },
            storage_003_w2_w4::timeout_ms);
        require(failure->isEmpty(), "The work body threw: " + *failure);
        require(result.transaction == TransactionOutcome::committed &&
                    result.error == WorkError::none && out->has_value(),
                "The work commits");
        return std::move(**out);
    }

    std::optional<RetainedDocument> find(const RetainedKey &key) {
        return run<std::optional<RetainedDocument>>(
            [&](const SqliteWorkSession &s) { return SqliteRetainedContextStore(s).find(key); });
    }
    std::optional<ServerFileRefusal> retain(const ServerFileConfiguration &file) {
        return run<std::optional<ServerFileRefusal>>(
            [&](const SqliteWorkSession &s) { return retain_server_file(s, file); });
    }
    qint64 retained_rows() {
        return run<qint64>([](const SqliteWorkSession &s) {
            const auto rows =
                s.execute({"SELECT count(*) FROM main.subathon_retained_configurations", {}});
            return rows.at(0).at(0).toLongLong();
        });
    }

  private:
    s3::DisposableFile file_;
};

RetainedKey configuration(const std::string &reference) {
    return {RetainedKind::configuration, reference};
}

// Wraps the source under test and records what it answered.
struct Spy final : TimerStartSource {
    explicit Spy(TimerStartSource &inner) : inner_(inner) {}
    std::optional<std::optional<TimerStartFacts>> facts_seen;
    int lineage_calls{0};
    std::optional<TimerStartFacts> facts(const ApplicationReferenceReadView &view) override {
        auto answer = inner_.facts(view);
        facts_seen = answer;
        return answer;
    }
    std::optional<std::string> issue_lineage() override {
        ++lineage_calls;
        return inner_.issue_lineage();
    }

  private:
    TimerStartSource &inner_;
};

// The base Start of SESSION-018 (operation (S, J), session s) with the source under test.
// The session clock reads 1,000 (session s is valid then); the source has its own clock.
struct StartRig {
    Clock session_clock;
    Permission permission;
    Clock source_clock;
    ServerFileTimerStartSource source;
    Spy spy{source};
    TimerCommandPorts ports{session_clock, permission, spy};
    explicit StartRig(const ServerFileResolution &resolution) : source(resolution, source_clock) {
        source_clock.next = SessionClockSample{1'700'000'000'000};
    }
    std::variant<AdmittedTimerStart, TimerStartRefusal> admit(Store &store) {
        return store.run<std::variant<AdmittedTimerStart, TimerStartRefusal>>(
            [&](const SqliteWorkSession &session) {
                return admit_timer_start(session, {{"S", "J"}, session_018::session_s()}, ports);
            });
    }
};

// A refused Start whose facts were nullopt and that issued no lineage.
void expect_unavailable(StartRig &rig, Store &store) {
    session_018::expect_refusal(rig.admit(store), TimerStartRefusal::configuration_unavailable);
    require(rig.spy.facts_seen.has_value() && !rig.spy.facts_seen->has_value(),
            "The source answered no facts");
    require(rig.spy.lineage_calls == 0, "No lineage is issued");
}

core::ContributionState completed_tip(const ServerFileConfiguration &settings,
                                      const std::string &policy_ref) {
    core::ContributionState state;
    state.payment_evidence = core::PaymentEvidence::confirmed;
    state.conditions.valuation = {true, core::ReceiptMoney{"5.00", "EUR"}, "same-currency", false};
    state.conditions.review = core::ContributionReview::not_required;
    state.conditions.settlement = core::SettlementGate::unresolved;
    state.conditions.settlement_admission = {
        settings.streamelements_settlement, policy_ref,
        core::UnresolvedSettlementReason::refund_coverage_unverified, std::nullopt};
    return state;
}
} // namespace

class Config1305StoreTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qt_test_support::fail_on_sql_warnings(); }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // C6: retaining F stores R (RCF1) and R2 (F's bytes), both kind configuration, no link.
    void c6RetainStoresBothDocuments() {
        row([] {
            Store store;
            const auto result = decode_server_file(f());
            const auto &file = resolved(result);
            require(!store.retain(file).has_value(), "Retention succeeds");
            const RetainedDocument rules{configuration(ref_of(f_digest)), file.rules_document,
                                         std::nullopt};
            const RetainedDocument bytes{configuration(ref_of(f_digest) + "/file"), f(),
                                         std::nullopt};
            require(store.find(configuration(ref_of(f_digest))) == rules,
                    "R holds the rules document without a link");
            require(store.find(configuration(ref_of(f_digest) + "/file")) == bytes,
                    "R2 holds F's exact bytes without a link");
        });
    }

    // C7: retaining the same file again (a restart) succeeds and adds no row.
    void c7RetainAgainIsAlreadyPresent() {
        row([] {
            Store store;
            const auto result = decode_server_file(f());
            require(!store.retain(resolved(result)).has_value(), "First retention succeeds");
            const auto rows = store.retained_rows();
            require(!store.retain(resolved(result)).has_value(), "Second retention succeeds");
            require(store.retained_rows() == rows, "No row is added");
        });
    }

    // C8: a changed file is a new version; the older one stays resolvable.
    void c8ChangedFileIsANewVersion() {
        row([] {
            Store store;
            const auto first = decode_server_file(f());
            const auto second = decode_server_file(f() + "\n");
            require(!store.retain(resolved(first)).has_value(), "F is retained");
            require(!store.retain(resolved(second)).has_value(), "F plus a newline is retained");
            require(resolved(second).configuration_ref == ref_of(f_newline_digest), "R' of F+\\n");
            for (const auto &reference : {ref_of(f_digest), ref_of(f_newline_digest)}) {
                require(store.find(configuration(reference)).has_value(), "R and R' are found");
                require(store.find(configuration(reference + "/file")).has_value(),
                        "R2 and R2' are found");
            }
        });
    }

    // C9: after retention the source supplies the configured Start facts.
    void c9StartSourceSuppliesTheFacts() {
        row([] {
            Store store;
            const auto result = decode_server_file(f());
            const auto &file = resolved(result);
            require(!store.retain(file).has_value(), "Retention succeeds");
            StartRig rig(result);
            (void)rig.admit(store);
            require(rig.spy.facts_seen.has_value() && rig.spy.facts_seen->has_value(),
                    "The source answered facts");
            const auto &facts = **rig.spy.facts_seen;
            require(facts.configuration == RetainedDocument{configuration(ref_of(f_digest)),
                                                            file.rules_document, std::nullopt},
                    "The retained document of R");
            require(facts.timer_ref == "main", "Timer main");
            require(same_config(facts.config, f_config()), "Grace, 120,000, fresh, no hard end");
            require(facts.main_ms == 3'600'000, "Main 3,600,000");
            require(facts.observed_utc_ms == 1'700'000'000'000, "The source clock's sample");
        });
    }

    // C10: admit_timer_start with the source admits the first Start under R.
    void c10StartIsAdmittedUnderR() {
        row([] {
            Store store;
            const auto result = decode_server_file(f());
            require(!store.retain(resolved(result)).has_value(), "Retention succeeds");
            StartRig rig(result);
            const auto admitted_result = rig.admit(store);
            const auto *admitted = std::get_if<AdmittedTimerStart>(&admitted_result);
            require(admitted != nullptr, "The Start is admitted");
            require(admitted->configuration_ref == ref_of(f_digest), "configuration_ref R");
            require(admitted->timer == "main" && admitted->installation == "I", "Timer main on I");
            session_018::expect_timer(admitted->timer_state,
                                      {core::TimerLifecycle::Active, core::CountdownPhase::Main,
                                       3'600'000, 120'000, false});
            require(admitted->observed_utc_ms == 1'700'000'000'000, "Observed by the source");
            require(admitted->lineage.size() == 36 && rig.spy.lineage_calls == 1,
                    "One 36-byte lineage");
        });
    }

    // C11: an unresolved file answers no facts; Start is configuration_unavailable.
    void c11UnresolvedFileRefusesStart() {
        row([] {
            Store store;
            const auto result =
                decode_server_file(edit(f(), R"("end_mode": "grace")", R"("end_mode": "Grace")"));
            expect_unresolved(result, ServerFileRefusal::invalid_value, "timer.end_mode");
            StartRig rig(result);
            expect_unavailable(rig, store);
        });
    }

    // C12: a decoded file that is not retained answers no facts.
    void c12UnretainedFileRefusesStart() {
        row([] {
            Store store;
            const auto result = decode_server_file(f());
            (void)resolved(result);
            StartRig rig(result);
            expect_unavailable(rig, store);
        });
    }

    // C13: an unavailable clock answers no facts.
    void c13UnavailableClockRefusesStart() {
        row([] {
            Store store;
            const auto result = decode_server_file(f());
            require(!store.retain(resolved(result)).has_value(), "Retention succeeds");
            StartRig rig(result);
            rig.source_clock.next = SessionSourceUnavailable{};
            expect_unavailable(rig, store);
        });
    }

    // C14: each lineage is a fresh version-4 UUID text.
    void c14LineageIsAFreshV4Uuid() {
        row([] {
            const auto result = decode_server_file(f());
            Clock clock;
            ServerFileTimerStartSource source(result, clock);
            const auto first = source.issue_lineage();
            const auto second = source.issue_lineage();
            const QRegularExpression v4(
                "^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$");
            for (const auto &lineage : {first, second})
                require(lineage.has_value() && lineage->size() == 36 &&
                            v4.match(QString::fromStdString(*lineage)).hasMatch(),
                        "A 36-byte lower-case version-4 UUID text");
            require(*first != *second, "Two calls give two lineages");
        });
    }

    // C15: a receipt recorded with arrival configuration_ref R resolves to F's rules through
    // the existing RCF1 resolver.
    void c15ReceiptResolvesTheRulesOfR() {
        row([] {
            Store store;
            const auto result = decode_server_file(f());
            const auto &file = resolved(result);
            const auto id = store.run<core::ReceiptId>(
                [&](const SqliteWorkSession &session) {
                    require(!retain_server_file(session, file).has_value(), "R is retained");
                    require(SqliteRetainedContextStore(session).retain(
                                {{RetainedKind::arrival_context, "ctx"},
                                 "context",
                                 ConfigurationReference{ref_of(f_digest)}}) ==
                                RetainDisposition::inserted,
                            "The arrival context links R");
                    SqliteReceiptRepository repository(adopt_active_receipt_session, session);
                    const auto transaction = repository.begin();
                    const core::ReceiptArrival arrival{1'000, "conn", ref_of(f_digest), "ctx"};
                    const auto receipt =
                        transaction->create({{"streamelements", "acct"}, "tip", "1"},
                                            {"tip", 1, std::nullopt, std::nullopt, std::nullopt,
                                             std::nullopt, std::nullopt, std::nullopt},
                                            arrival);
                    transaction->append_attempt(
                        receipt, {arrival,
                                  {"tip", 1, std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                                   std::nullopt, std::nullopt},
                                  core::ReceiptDisposition::created});
                    transaction->commit();
                    return receipt;
                },
                true);
            const auto arrival =
                store.run<ArrivalRuleConfiguration>([&](const SqliteWorkSession &session) {
                    return resolve_arrival_rule_configuration(session, id);
                });
            require(arrival.status == ArrivalRuleConfigurationStatus::resolved &&
                        arrival.configuration.has_value(),
                    "The arrival rules resolve");
            require(same_rules(encode_rule_configuration(*arrival.configuration),
                               f_rules(ref_of(f_digest))),
                    "They are F's rules under R");
        });
    }

    // C16 (CY = A): a completed EUR StreamElements tip with unverified refund coverage, under
    // the settlement policy read back from R2, has no settlement blocker; the same tip under
    // the built-in default policy would be held for settlement review.
    void c16CompletedTipIsAdmittedUnderTheFileSetting() {
        row([] {
            Store store;
            const auto result = decode_server_file(f());
            require(!store.retain(resolved(result)).has_value(), "Retention succeeds");
            const auto r2 = store.find(configuration(ref_of(f_digest) + "/file"));
            require(r2.has_value(), "R2 is found");
            const auto settings_result = decode_server_file(r2->document);
            const auto &settings = resolved(settings_result);
            require(settings.streamelements_settlement ==
                        core::SettlementPolicy::accept_provider_settlement,
                    "R2 holds accept_provider_settlement");
            const auto state = completed_tip(settings, ref_of(f_digest) + "/file");
            require(core::assess_contribution_eligibility(state).blockers.empty(),
                    "Admitted with the retained label: no blocker");
            auto held = state;
            held.conditions.settlement_admission.policy =
                core::SettlementPolicy::require_settlement_review;
            require(core::assess_contribution_eligibility(held).blockers ==
                        std::set<core::ContributionBlocker>{
                            core::ContributionBlocker::settlement_review_required},
                    "Under the default policy the tip is held");
        });
    }

    // R14: R or R2 already retained with other bytes is retention_conflict, and Start stays
    // refused.
    void r14RetentionConflict() {
        row([] {
            const auto result = decode_server_file(f());
            const auto &file = resolved(result);
            for (const auto &taken : {ref_of(f_digest), ref_of(f_digest) + "/file"}) {
                Store store;
                (void)store.run<int>([&](const SqliteWorkSession &session) {
                    require(SqliteRetainedContextStore(session).retain(
                                {configuration(taken), "other bytes", std::nullopt}) ==
                                RetainDisposition::inserted,
                            "Other bytes are retained first");
                    return 1;
                });
                require(store.retain(file) ==
                            std::optional<ServerFileRefusal>{ServerFileRefusal::retention_conflict},
                        "retention_conflict");
                if (taken == ref_of(f_digest)) {
                    StartRig rig(result);
                    expect_unavailable(rig, store);
                }
            }
        });
    }
};

QTEST_GUILESS_MAIN(Config1305StoreTests)
#include "store_tests.moc"
