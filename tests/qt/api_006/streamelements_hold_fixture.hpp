// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1392. Only the Astro lane needs local grants. The eligible controls use #882 unchanged.
#include "../api_882/fixture.hpp"
#include "connector_intake_owner_p.hpp"
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/streamelements_hold_owner.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>

namespace hold_fixture {
using namespace api_882;
namespace astro = subathon::server::streamelements_astro;
namespace se = subathon::server::streamelements_intake;
using A = astro::Status;
using Role = astro::SourceAuthority;
using Policy = core::SettlementPolicy;
using Evidence = core::EvidencePolicy;
using Call = se::HoldCall;
using Verdict = std::optional<A>;
inline const intake::Scope scope{"install", "streamelements", "room-1", "astro"};
inline const astro::AcknowledgedRoute route{"room-1", 1, "install", "astro"};
inline const core::ReceiptArrival early{8000, "connection-1", "cfg", "arrival-L"};
inline const core::ReceiptArrival late{9000, "connection-2", "cfg", "arrival-H"};
inline const std::string payment_ns = "streamelements.transaction";
inline const QByteArray tip_ns = frame("astro") + frame("support") + frame("streamelements.tip");

inline se::DeliveryContext context(intake::Selection selected = {
                                       scope, {1, 2, 1, "g3"}, source.profile}) {
    return {selected,
            early,
            Evidence::accept_provider_report,
            "synthetic-policy-r1",
            Role::authoritative,
            astro::SettlementSetting{Policy::accept_provider_settlement, "synthetic-file-r2"}};
}

struct Tip {
    std::string id{"tip-1"}, transaction{"transaction-1"}, amount{"4.20"}, currency{"USD"},
        name{"Synthetic Donor"}, created{"2026-01-02T03:04:05.123Z"}, status{"success"},
        moderation{"allowed"}, provider{"synthetic"}, delivery{"delivery-1"}, room{"room-1"},
        topic{"channel.tips"};

    QByteArray key() const { return QByteArray::fromStdString("streamelements.tip:" + id); }
    std::string body() const {
        return R"({"type":"message","topic":")" + topic + R"(","room":")" + room + R"(","id":")" +
               delivery + R"(","data":{"channel":"room-1",)" +
               (id.empty() ? std::string{} : R"("_id":")" + id + R"(",)") +
               (transaction.empty() ? std::string{}
                                    : R"("transactionId":")" + transaction + R"(",)") +
               R"("provider":")" + provider + R"(","approved":")" + moderation +
               R"(","createdAt":")" + created + R"(",)" +
               (status.empty() ? std::string{} : R"("status":")" + status + R"(",)") +
               R"("donation":{"amount":)" + amount + R"(,"currency":")" + currency +
               R"(","user":{"username":")" + name + R"("}}}})";
    }

    intake::AmountOverflow expected() const {
        return {key(),
                {{"streamelements", "room-1"}, tip_ns.toStdString(), id},
                pay(transaction, payment_ns),
                QByteArray::fromStdString(amount),
                QByteArray::fromStdString(currency),
                early};
    }
};
inline const Tip giant{"tip-3", "transaction-9", one_zeros(599).toStdString()};

struct Journal : astro::CoverageJournal {
    std::vector<astro::Gap> gaps;
    void record(astro::Gap g) override { gaps.push_back(g); }
};

// Obtain a real #1078 input for the standalone capture tests only.
inline intake::Item from_astro(const Tip &tip) {
    struct Forward : astro::HoldOwner {
        std::optional<intake::Item> input;
        A submit(astro::Attempt a) override {
            input = se::to_item(a);
            return A::admitted;
        }
        A retain_overflow(astro::NumericOverflow) override { return A::held; }
    } forward;
    Journal journal;
    require(astro::ingest(tip.body(), 1, route, early, Evidence::accept_provider_report, forward,
                          journal) == A::admitted &&
                forward.input,
            "Ordinary synthetic tip forwarded");
    return *forward.input;
}

struct Grants final : intake::StartupAuthority {
    intake::StartupDecision resolve(const SqliteWorkSession &,
                                    const intake::StartupAuthorityRequest &r) override {
        if (r.scope != scope || (r.action != intake::StartupAction::register_first &&
                                 r.action != intake::StartupAction::activate_first))
            return intake::StartupDenied{};
        return intake::StartupPermit{
            r.action,
            scope,
            "operator",
            "account-rev",
            "permission-rev",
            "operator",
            r.action == intake::StartupAction::register_first ? "operator/D0" : "operator/D1"};
    }
};

struct Reply {
    struct State {
        int calls{};
        QThread *thread{};
        se::DeliveryOutcome out;
    };
    std::shared_ptr<State> state = std::make_shared<State>();
    se::DeliveryAdmission admission{StorageError::invalid_work};
    bool deferred{};
    se::DeliveryCompletion callback() const {
        return [s = state](se::DeliveryOutcome o) {
            ++s->calls;
            s->thread = QThread::currentThread();
            s->out = std::move(o);
        };
    }
    bool refused(se::DeliveryAdmission expected) const {
        QCoreApplication::processEvents();
        return admission == expected && state->calls == 0;
    }
    bool completed() const {
        if (admission != se::DeliveryAdmission{StorageError::none} || !deferred ||
            !QTest::qWaitFor([s = state] { return s->calls != 0; }, 10000))
            return false;
        QCoreApplication::processEvents();
        return state->calls == 1 && state->thread == QThread::currentThread();
    }
    bool matches(S status, Verdict verdict, Hold reason = {}, bool terminal = true) const {
        if (!completed())
            return false;
        const auto &o = state->out;
        const auto &i = o.intake;
        if (i.admission != StorageError::none || !i.result || i.result->status != status ||
            i.result->hold != reason || o.verdict != verdict || i.result->projection ||
            i.result->aggregate_delta || i.result->resolved_utc_start)
            return false;
        if ((status != S::held && status != S::exact_replay && status != S::pending_review) &&
            (i.result->attempt || i.result->contribution))
            return false;
        if (!terminal)
            return !i.completion;
        const auto *w = i.completion ? std::get_if<SqliteWorkResult>(&*i.completion) : nullptr;
        return w && w->transaction == TransactionOutcome::committed &&
               w->error == WorkError::none && w->value == QVariant(true);
    }
    const intake::IntakeResult &result() const { return *state->out.intake.result; }
};

// Services outlive both queued deliveries. Each invocation releases its frame immediately.
struct AstroStore {
    Holds &f;
    Grants grants;
    se::Registration registration{scope, "se.reg.r1", source.profile, cursor, "g3"};
    se::History history{registration};
    se::Live live;
    Journal journal;
    int consultations{};
    std::vector<intake::Item> sampled;
    intake::OwnerInputs inputs{[this](intake::Action action, const intake::Scope &s) {
                                   ++consultations;
                                   return action == intake::Action::live && s == scope
                                              ? f.authority
                                              : intake::Authorization::denied;
                               },
                               history,
                               [this](const intake::Item &i) {
                                   sampled.push_back(i);
                                   return f.inputs.capture(i);
                               },
                               f.inputs.zone, f.inputs.disjointness};
    intake::StartupOwner startup{f.store.db.writer(), f.configuration, f.registry, grants,
                                 api_031_fixture::session_lookup};
    ApplicationServicePorts ports = f.award.ports();
    intake::IntakeOwner owner{f.store.db.writer(),
                              startup,
                              inputs,
                              [this](const auto &s) { return f.profile(s); },
                              {},
                              {},
                              {},
                              f.handoff,
                              ports,
                              f.execution};
    se::DeliveryContext ctx;

    explicit AstroStore(Holds &store, bool missing_lane = false) : f(store) {
        f.registry.bind(scope, se::profile(registration, history, live));
        if (missing_lane) {
            // Copy the active synthetic head alone, without a matching policy member.
            f.store.db.write([](const auto &s) {
                (void)s.execute(
                    {"INSERT INTO main.subathon_intake_sources SELECT "
                     "installation,?,?,?,epoch,generation,revision,policy_revision,baseline_state,"
                     "cut,frontier,document FROM main.subathon_intake_sources",
                     {scope.provider, scope.account, scope.stream}});
            });
        } else {
            intake::StartupLane lane{{scope, "individual", "main", "overlap", true, {}},
                                     "selected-primary",
                                     "g0",
                                     "g3",
                                     source.profile,
                                     cursor,
                                     true};
            lane.member.document = frame(lane.lane_ref) +
                                   frame(f.configuration.execution_principal) +
                                   frame(source.profile) + frame(cursor);
            f.configuration.lanes.append(lane);
            intake::RegisterRequest request{"install",     f.configuration.revision, {scope}, {},
                                            {lane.member}, {{scope, "g0"}}};
            Fixture::committed(f.startup(api_031_fixture::session_lookup, grants,
                                         [&](auto &o, auto done) {
                                             return intake::register_first(o, request,
                                                                           std::move(done));
                                         }),
                               "Register only the Astro lane");
            intake::ActivateRequest activation{
                1, f.configuration.revision, M::review, {{scope, f.fence(scope), "g3", "B0", {}}}};
            Reply activated;
            auto done = activated.callback();
            activated.admission =
                intake::submit(owner, activation, [done](auto i) { done({std::move(i), {}}); });
            activated.deferred = activated.state->calls == 0;
            require(activated.completed() && activated.state->out.intake.result &&
                        activated.result().status == S::committed,
                    "Activate the exact Astro scope");
        }
        ctx = context(f.selection(scope));
        require(ctx.source.fence.generation == "g3", "Read back the committed generation");
    }

    void qualifier(decltype(intake::StartupProfile::qualify_live_item) fn) {
        auto profile = *f.registry.select(scope, source.profile, cursor);
        profile.qualify_live_item = std::move(fn);
        f.registry.bind(scope, std::make_shared<const intake::StartupProfile>(profile));
    }
    Reply send(const Tip &tip = {}, std::uint64_t generation = 1, bool empty = false) {
        Reply r;
        r.admission = se::deliver(owner, ctx, tip.body(), generation, route, journal,
                                  empty ? se::DeliveryCompletion{} : r.callback());
        r.deferred = r.state->calls == 0;
        return r;
    }
};

inline bool no_credit(Holds &f, int contributors = 0) {
    return f.credit() == std::array<qint64, 3>{0, 0, 0} &&
           f.count("subathon_contributions") == contributors &&
           f.count("subathon_plan_headers") == contributors;
}

// Compare complete durable inputs on replay, conflicts and refusals, including provenance.
inline auto snapshot(Holds &f) {
    auto &db = f.store.db;
    return std::tuple{
        f.holds(),
        f.keys(),
        db.rows("SELECT * FROM main.subathon_intake_entries ORDER BY intake_ref"),
        db.rows("SELECT * FROM main.subathon_receipts ORDER BY receipt_id"),
        db.rows("SELECT * FROM main.subathon_receipt_attempts ORDER BY receipt_id,ordinal"),
        f.count("subathon_contributions"),
        f.count("subathon_plan_headers"),
        f.credit()};
}

inline bool same_plan(const intake::CapturedSupport &c, const intake::CapturedSupport &base) {
    return c.valuation == base.valuation && c.rules == base.rules &&
           c.modifiers == base.modifiers && c.requests == base.requests;
}

inline core::ContributionConditions
expected_conditions(const se::DeliveryContext &ctx, const core::ReceiptMoney &money,
                    core::PaymentEvidence evidence = core::PaymentEvidence::confirmed,
                    bool missing = false) {
    using Reason = core::UnresolvedSettlementReason;
    core::SettlementAdmission settlement;
    if (ctx.settlement && !ctx.settlement->policy_ref.empty())
        settlement = {ctx.settlement->policy,
                      ctx.settlement->policy_ref,
                      evidence == core::PaymentEvidence::confirmed
                          ? Reason::refund_coverage_unverified
                          : Reason::unclassified,
                      {}};
    return {{true, money, missing ? std::nullopt : std::optional<std::string>{"VL"}, missing},
            ctx.authority == Role::unselected ? core::ContributionReview::pending
                                              : core::ContributionReview::not_required,
            {ctx.authority == Role::mirror ? Evidence::record_only : ctx.policy,
             ctx.evidence_policy_ref,
             {}},
            core::ContributionApplication::not_applied,
            core::ContributionReversal::none,
            core::SettlementGate::unresolved,
            settlement};
}

inline bool audit(Holds &f, const Reply &r, const Tip &tip, const se::DeliveryContext &ctx) {
    if (!r.matches(S::held, A::recorded) || !r.result().attempt || r.result().contribution ||
        f.disjointness_calls || !no_credit(f))
        return false;
    const auto a = *r.result().attempt;
    const auto id = blob8(a.receipt.value);
    const auto entries = f.store.db.rows(
        "SELECT receipt_id,attempt_ordinal,phase,disposition,contribution_id,input,arrival_ms FROM "
        "main.subathon_intake_entries WHERE intake_ref=?",
        {tip.key()});
    if (a.ordinal != 1 ||
        !storage::matches_sql_rows(
            entries, {{id, 1, 2, 3, QVariant{}, QByteArray("streamelements.astro.tip.v1"),
                       qint64(ctx.arrival.server_timestamp_utc_ms)}}))
        return false;
    const auto bytes = f.store.db.rows(
        "SELECT provenance FROM main.subathon_intake_entries WHERE intake_ref=?", {tip.key()});
    const auto capture = intake::owner::decode_capture(bytes[0][0].toByteArray());
    const intake::owner::CapturedItem fields{intake::SourceTimeQuality::reliable,
                                             core::PaymentEvidence::confirmed,
                                             ContributionObservationKind::support,
                                             "individual",
                                             {},
                                             {},
                                             {},
                                             {}};
    const core::ReceiptMoney money{tip.amount, tip.currency};
    // The fixture's trusted plan producer selects by key and exact money alone.
    intake::Item plan_input{};
    plan_input.key = tip.key();
    plan_input.facts.money = money;
    if (!capture || capture->item != fields || capture->support.arrival != ctx.arrival ||
        capture->support.conditions != expected_conditions(ctx, money) ||
        !same_plan(capture->support, f.inputs.capture(plan_input)))
        return false;
    const core::ReceiptFacts facts{"streamelements.tip.completed",
                                   1,
                                   tip.created == "2026-01-02T03:04:05.123Z" ? 1767323045123LL
                                                                             : 1767323046123LL,
                                   {},
                                   tip.name,
                                   money,
                                   pay(tip.transaction, payment_ns),
                                   {}};
    const core::ReceiptRecord expected{a.receipt,
                                       tip.expected().identity,
                                       facts,
                                       ctx.arrival,
                                       {{ctx.arrival, facts, core::ReceiptDisposition::created}}};
    std::optional<core::ReceiptRecord> record;
    const auto work = qt_test_support::run_work(
        f.store.db.writer(),
        [&](auto w) -> QVariant {
            auto tx = SqliteReceiptRepository(w).begin();
            record = tx->find(expected.identity);
            tx->commit();
            return true;
        },
        10000);
    return work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
           record == expected;
}

inline bool held_rows(Holds &f, const intake::AmountOverflow &g,
                      const intake::Scope &lane = scope) {
    auto row = hold1(g);
    row[1] = lane.provider;
    row[2] = lane.account;
    row[3] = lane.stream;
    const SqlRow key{lane.provider,
                     lane.account,
                     QByteArray::fromStdString(g.payment->identifier_namespace),
                     QByteArray::fromStdString(g.payment->opaque_id),
                     QVariant{},
                     lane.installation,
                     lane.provider,
                     lane.account,
                     lane.stream,
                     g.key};
    return f.holds() == SqlRows{row} && f.keys() == SqlRows{key};
}
inline bool held(const Reply &r) {
    return r.matches(S::held, A::held, HR::numeric_overflow) && !r.result().attempt &&
           !r.result().contribution;
}

// Direct owner controls for values that cannot be represented in an Astro delivery.
inline Reply direct(Holds &f, const intake::Command &command, Call call = Call::retain_overflow,
                    const intake::Scope &lane = source.scope, se::ItemCapture capture = {}) {
    auto inputs = f.inputs;
    if (capture)
        inputs.capture = std::move(capture);
    const auto selected = f.selection(lane);
    Reply r;
    f.complete(f.execution_account, [&](auto &base, auto done) {
        intake::IntakeOwner owner{base.writer,      base.startup,  inputs,   base.history,
                                  base.successor,   base.gap,      base.cut, base.handoff,
                                  base.application, base.execution};
        const auto admission =
            intake::submit(owner, selected, command, [call, done, cb = r.callback()](auto actual) {
                cb(se::project(call, actual));
                done(std::move(actual));
            });
        r.admission = admission;
        r.deferred = r.state->calls == 0;
        return admission;
    });
    return r;
}

// Only #882's synthetic disjoint partition can reach creation and a reason-0 hold.
inline intake::Item eligible(const QByteArray &id, const core::ReceiptLinkReference &tx) {
    auto input = support(id, id, tx, "4.20");
    input.facts.money->currency = "USD";
    return input;
}

inline bool pending(Holds &f, const Reply &r, const intake::Item &item,
                    const se::DeliveryContext &ctx) {
    if (!r.result().attempt || !r.result().contribution)
        return false;
    const auto [receipt, ordinal] = *r.result().attempt;
    const auto cid = *r.result().contribution;
    const auto &lane = ctx.source.scope;
    const auto id = identity(*item.identifier, lane.account);
    if (ordinal != 1 || f.receipt(*item.identifier, lane.account) != blob8(receipt.value) ||
        f.attempts_of(blob8(receipt.value)) != 1 || f.contributions(blob8(receipt.value)) != 1)
        return false;
    auto conditions = expected_conditions(ctx, {"4.20", "USD"});
    conditions.review = core::ContributionReview::pending;
    const core::ContributionState state{core::PaymentEvidence::confirmed, conditions};
    const ContributionRecord current{cid, {}, receipt, item.facts, ctx.arrival, state};
    const ContributionEvidenceRecord anchor{{{receipt, id, item.facts, ctx.arrival},
                                             ContributionObservationKind::support,
                                             core::PaymentEvidence::confirmed,
                                             {},
                                             conditions},
                                            cid};
    const auto base = f.inputs.capture(item);
    const auto refs = f.store.db.rows("SELECT plan_ref FROM main.subathon_plan_headers");
    int matches = 0;
    f.store.db.write([&](const auto &session) {
        for (const auto &row : refs) {
            const auto ref = row[0].toByteArray().toStdString();
            const auto event = ref + "/event";
            const core::CapturedPlanRevision revision{
                1,
                {},
                {{event, {}, event, receipt, id, item.facts, ctx.arrival, cid},
                 state,
                 base.valuation,
                 base.requests},
                base.rules,
                base.modifiers,
                {}};
            const auto plan = SqliteApplicationPlanStore(session).find(ref);
            if (plan != core::ApplicationPlan{ref, {revision}})
                continue;
            const auto inputs = SqliteApplicationBundleStore(session).read_inputs(
                {ref, 1}, ApplicationSubjectKind::contribution);
            if (!inputs.inputs || !inputs.inputs->current_contribution)
                continue;
            const auto &stored = *inputs.inputs->current_contribution;
            if (stored.contribution == current && stored.support_anchor == anchor)
                ++matches;
        }
    });
    return matches == 1;
}

} // namespace hold_fixture
