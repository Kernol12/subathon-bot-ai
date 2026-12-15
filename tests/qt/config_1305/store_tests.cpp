// SPDX-License-Identifier: GPL-3.0-or-later
// CONFIG (#1305) store rows: C6-C16 and R14 of the #1305 examples table, and S1-S14 of the
// #1103 examples table (per-source settlement), on a disposable v22 store (the SESSION-018
// store: installation I, account A, active session s, no application head). One method per
// row; expected values come from those tables and from the contract header
// (server/include/subathon/server/server_file_configuration.hpp), never from the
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

// #1103 rows S1-S14. F_review and F_record are F with only the settlement spelling changed;
// their digests are `sha256sum` of those edited bytes. R2(X) = "server-file/1/" + d(X) + "/file".
constexpr auto f_review_digest = "d047f0aefb15af623139ca6756d1e932bfa0365b03b974533b61b252f730873b";
constexpr auto f_record_digest = "81fbd2f22eaf5828c46fc045e7d57c707b462be29a15b8b3f209926ef4094b76";
std::string r2_of(const char *digest) { return ref_of(digest) + "/file"; }

QByteArray f_with_settlement(const QByteArray &spelling) {
    return edit(f(), R"("settlement_policy": "accept_provider_settlement")",
                R"("settlement_policy": ")" + spelling + R"(")");
}

const core::ReceiptOrigin se_origin{"streamelements", "room-a"};
const core::ReceiptOrigin twitch_origin{"twitch", "1234"};

QString settlement_text(const SourceSettlementResolution &resolution) {
    if (const auto *refusal = std::get_if<SourceSettlementRefusal>(&resolution))
        return QString("refusal %1").arg(static_cast<int>(*refusal));
    const auto &setting = std::get<SourceSettlementSetting>(resolution);
    return QString("setting {%1, '%2'}")
        .arg(static_cast<int>(setting.policy))
        .arg(QString::fromStdString(setting.policy_ref));
}

// The whole result: the expected setting (policy and policy_ref) or the expected refusal.
void expect_settlement(const SourceSettlementResolution &actual,
                       const SourceSettlementResolution &expected, const QString &label) {
    require(actual == expected,
            label + ": expected " + settlement_text(expected) + ", got " + settlement_text(actual));
}

SourceSettlementResolution resolve(Store &store, const ServerFileResolution &file,
                                   const core::ReceiptOrigin &origin) {
    return store.run<SourceSettlementResolution>([&](const SqliteWorkSession &session) {
        return resolve_source_settlement(session, file, origin);
    });
}

// Decodes `bytes`, which must resolve, and retains it in a committed work.
ServerFileResolution decode_and_retain(Store &store, const QByteArray &bytes) {
    auto result = decode_server_file(bytes);
    require(!store.retain(resolved(result)).has_value(), "Retention succeeds");
    return result;
}

// A completed StreamElements tip (confirmed evidence, EUR money with its resolution, review
// not required, unresolved gate) whose settlement admission carries `setting` and `reason`.
core::ContributionState completed_se_tip(const SourceSettlementSetting &setting,
                                         core::UnresolvedSettlementReason reason) {
    core::ContributionState state;
    state.payment_evidence = core::PaymentEvidence::confirmed;
    state.conditions.valuation = {true, core::ReceiptMoney{"5.00", "EUR"}, "same-currency", false};
    state.conditions.review = core::ContributionReview::not_required;
    state.conditions.settlement = core::SettlementGate::unresolved;
    state.conditions.settlement_admission = {setting.policy, setting.policy_ref, reason,
                                             std::nullopt};
    return state;
}

using Blockers = std::set<core::ContributionBlocker>;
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

    // #1103 S1 (CY = A): StreamElements resolves to F's setting with policy_ref R2(F).
    void s1StreamElementsResolvesTheFileSetting() {
        row([] {
            Store store;
            const auto file = decode_and_retain(store, f());
            expect_settlement(
                resolve(store, file, se_origin),
                SourceSettlementSetting{core::SettlementPolicy::accept_provider_settlement,
                                        r2_of(f_digest)},
                "S1");
        });
    }

    // #1103 S2: F_review resolves to require_settlement_review with R2(F_review).
    void s2ReviewSpellingResolves() {
        row([] {
            Store store;
            const auto file =
                decode_and_retain(store, f_with_settlement("require_settlement_review"));
            expect_settlement(
                resolve(store, file, se_origin),
                SourceSettlementSetting{core::SettlementPolicy::require_settlement_review,
                                        r2_of(f_review_digest)},
                "S2");
        });
    }

    // #1103 S3: F_record resolves to record_only with R2(F_record).
    void s3RecordOnlySpellingResolves() {
        row([] {
            Store store;
            const auto file = decode_and_retain(store, f_with_settlement("record_only"));
            expect_settlement(resolve(store, file, se_origin),
                              SourceSettlementSetting{core::SettlementPolicy::record_only,
                                                      r2_of(f_record_digest)},
                              "S3");
        });
    }

    // #1103 S4 (1103.1 Q2): the source account is not consulted; another account gets S1.
    void s4OtherStreamElementsAccountGetsTheSameSetting() {
        row([] {
            Store store;
            const auto file = decode_and_retain(store, f());
            expect_settlement(
                resolve(store, file, {"streamelements", "room-b"}),
                SourceSettlementSetting{core::SettlementPolicy::accept_provider_settlement,
                                        r2_of(f_digest)},
                "S4");
        });
    }

    // #1103 S5 (1103.1 Q1): Twitch has no setting and no default.
    void s5TwitchIsNotConfigured() {
        row([] {
            Store store;
            const auto file = decode_and_retain(store, f());
            expect_settlement(resolve(store, file, twitch_origin),
                              SourceSettlementRefusal::source_not_configured, "S5");
        });
    }

    // #1103 S6: the providers outside revision 1 have no setting and no default.
    void s6OtherProvidersAreNotConfigured() {
        row([] {
            Store store;
            const auto file = decode_and_retain(store, f());
            for (const auto *provider :
                 {"betterplace", "patreon", "streamlabs", "kofi", "tipeeestream"})
                expect_settlement(resolve(store, file, {provider, "a"}),
                                  SourceSettlementRefusal::source_not_configured,
                                  QString("S6 %1").arg(provider));
        });
    }

    // #1103 S7 (1103.1 Q2): near-miss provider spellings are not "streamelements".
    void s7NearMissProvidersAreNotConfigured() {
        row([] {
            Store store;
            const auto file = decode_and_retain(store, f());
            for (const auto *provider : {"StreamElements", "streamelements ", ""})
                expect_settlement(resolve(store, file, {provider, "room-a"}),
                                  SourceSettlementRefusal::source_not_configured,
                                  QString("S7 '%1'").arg(provider));
        });
    }

    // #1103 S8: an unknown settlement spelling leaves the file unresolved, so every origin is
    // configuration_unavailable before the provider is looked at.
    void s8UnknownSpellingIsConfigurationUnavailable() {
        row([] {
            Store store;
            const auto file = decode_server_file(f_with_settlement("accept"));
            expect_unresolved(file, ServerFileRefusal::invalid_value,
                              "providers.streamelements.settlement_policy");
            for (const auto &origin : {se_origin, twitch_origin})
                expect_settlement(resolve(store, file, origin),
                                  SourceSettlementRefusal::configuration_unavailable,
                                  "S8 " + QString::fromStdString(origin.provider));
        });
    }

    // #1103 S9: a decoded file with nothing retained is unresolved (header l.76-77).
    void s9UnretainedFileIsConfigurationUnavailable() {
        row([] {
            Store store;
            const auto file = decode_server_file(f());
            (void)resolved(file);
            for (const auto &origin : {se_origin, twitch_origin})
                expect_settlement(resolve(store, file, origin),
                                  SourceSettlementRefusal::configuration_unavailable,
                                  "S9 " + QString::fromStdString(origin.provider));
        });
    }

    // #1103 S10: R retained by hand without R2: the policy reference would not resolve.
    void s10MissingR2IsConfigurationUnavailable() {
        row([] {
            Store store;
            const auto file = decode_server_file(f());
            const auto &settings = resolved(file);
            (void)store.run<int>([&](const SqliteWorkSession &session) {
                require(SqliteRetainedContextStore(session).retain(
                            {configuration(ref_of(f_digest)), settings.rules_document,
                             std::nullopt}) == RetainDisposition::inserted,
                        "R alone is retained");
                return 1;
            });
            for (const auto &origin : {se_origin, twitch_origin})
                expect_settlement(resolve(store, file, origin),
                                  SourceSettlementRefusal::configuration_unavailable,
                                  "S10 " + QString::fromStdString(origin.provider));
        });
    }

    // #1103 S11: R retained with its rules document, R2 retained with other bytes.
    void s11DifferentR2IsConfigurationUnavailable() {
        row([] {
            Store store;
            const auto file = decode_server_file(f());
            const auto &settings = resolved(file);
            (void)store.run<int>([&](const SqliteWorkSession &session) {
                const SqliteRetainedContextStore retained(session);
                require(retained.retain({configuration(ref_of(f_digest)), settings.rules_document,
                                         std::nullopt}) == RetainDisposition::inserted,
                        "R is retained with F's rules");
                require(retained.retain({configuration(r2_of(f_digest)), "other bytes",
                                         std::nullopt}) == RetainDisposition::inserted,
                        "R2 is retained with other bytes");
                return 1;
            });
            for (const auto &origin : {se_origin, twitch_origin})
                expect_settlement(resolve(store, file, origin),
                                  SourceSettlementRefusal::configuration_unavailable,
                                  "S11 " + QString::fromStdString(origin.provider));
        });
    }

    // #1103 S12 (A5): resolving makes no write: the retained configuration rows and the
    // connection's change count are the same before and after the call.
    void s12ResolveMakesNoWrite() {
        row([] {
            Store store;
            const auto file = decode_and_retain(store, f());
            struct Observed {
                SqlRows rows_before, rows_after;
                qint64 changes_before{0}, changes_after{0};
                SourceSettlementResolution resolution;
            };
            const auto observed = store.run<Observed>([&](const SqliteWorkSession &session) {
                const auto rows = [&] {
                    return session.execute({"SELECT * FROM main.subathon_retained_configurations "
                                            "ORDER BY reference",
                                            {}});
                };
                const auto changes = [&] {
                    return session.execute({"SELECT total_changes()", {}}).at(0).at(0).toLongLong();
                };
                Observed out{rows(), {}, changes(), 0, SourceSettlementRefusal{}};
                out.resolution = resolve_source_settlement(session, file, se_origin);
                out.changes_after = changes();
                out.rows_after = rows();
                return out;
            });
            expect_settlement(
                observed.resolution,
                SourceSettlementSetting{core::SettlementPolicy::accept_provider_settlement,
                                        r2_of(f_digest)},
                "S12");
            require(observed.rows_before.size() == 2, "R and R2 are the retained rows");
            require(observed.rows_after == observed.rows_before,
                    "The retained configuration rows are unchanged (count and bytes)");
            require(observed.changes_after == observed.changes_before, "The call changed no row");
        });
    }

    // #1103 S13 (eligibility l.110, l.111, l.114): a completed StreamElements tip with
    // unverified refund coverage, admitted under the setting resolved from F / F_review /
    // F_record.
    void s13CompletedTipUnderEachResolvedSetting() {
        row([] {
            struct Case {
                QByteArray spelling;
                SourceSettlementSetting setting;
                Blockers blockers;
            };
            const std::initializer_list<Case> cases{
                {"accept_provider_settlement",
                 {core::SettlementPolicy::accept_provider_settlement, r2_of(f_digest)},
                 {}},
                {"require_settlement_review",
                 {core::SettlementPolicy::require_settlement_review, r2_of(f_review_digest)},
                 {core::ContributionBlocker::settlement_review_required}},
                {"record_only",
                 {core::SettlementPolicy::record_only, r2_of(f_record_digest)},
                 {core::ContributionBlocker::settlement_record_only,
                  core::ContributionBlocker::settlement_review_required}}};
            for (const auto &c : cases) {
                Store store;
                const auto file = decode_and_retain(store, f_with_settlement(c.spelling));
                const auto resolution = resolve(store, file, se_origin);
                expect_settlement(resolution, c.setting, "S13 " + QString::fromUtf8(c.spelling));
                const auto state =
                    completed_se_tip(std::get<SourceSettlementSetting>(resolution),
                                     core::UnresolvedSettlementReason::refund_coverage_unverified);
                require(core::assess_contribution_eligibility(state).blockers == c.blockers,
                        "S13 blockers under " + c.spelling.toStdString());
            }
        });
    }

    // #1103 S14 (eligibility l.110 column 3, rule 1): S1's setting does not admit an
    // unclassified reason.
    void s14UnclassifiedReasonStaysHeld() {
        row([] {
            Store store;
            const auto file = decode_and_retain(store, f());
            const auto resolution = resolve(store, file, se_origin);
            expect_settlement(
                resolution,
                SourceSettlementSetting{core::SettlementPolicy::accept_provider_settlement,
                                        r2_of(f_digest)},
                "S14");
            const auto state = completed_se_tip(std::get<SourceSettlementSetting>(resolution),
                                                core::UnresolvedSettlementReason::unclassified);
            require(core::assess_contribution_eligibility(state).blockers ==
                        Blockers{core::ContributionBlocker::settlement_review_required},
                    "S14 blockers: settlement_review_required");
        });
    }
};

QTEST_GUILESS_MAIN(Config1305StoreTests)
#include "store_tests.moc"
