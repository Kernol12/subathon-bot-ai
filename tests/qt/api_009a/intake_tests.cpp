// SPDX-License-Identifier: GPL-3.0-or-later
#include "../support/credential_key_fixture.hpp"
#include "adjustment_cases.hpp"
#include "live_arrival_cases.hpp"
#include "program/restore.hpp"
#include "program/restore_review.hpp"
#include "program/review_routes.hpp"
#include "program/review_service.hpp"
#include "program/writer_profile.hpp"
#include "providers.hpp"
#include "reviewed_decision_cases.hpp"
#include "rule_chain_codec.hpp"
#include "sqlite_receipt_read.hpp"
#include "tip_rates.hpp"
#include <set>
#include <subathon/core/refund_entitlement.hpp>
#include <subathon/server/testing/rule_chain_state_access.hpp>
#include <subathon/server/twitch_authorization_records.hpp>

using namespace api009a4;
namespace {
using Proof = ci::DisjointnessVerdict;

std::string notification(std::string type, std::string fields, std::string id = "m1") {
    return R"({"metadata":{"message_id":")" + id +
           R"(","message_type":"notification","subscription_type":")" + type +
           R"(","subscription_version":"1"},"payload":{"subscription":{"type":")" + type +
           R"(","version":"1","condition":{"broadcaster_user_id":"1001"}},"event":{)"
           R"("broadcaster_user_id":"1001","user_id":"2001","user_name":"Viewer",)" +
           fields + "}}}";
}
std::string tip(std::string id = "one", std::string status = "success",
                std::string currency = "EUR", std::string amount = "4.20") {
    return R"({"type":"message","topic":"channel.tips","room":"room-1","id":"event-)" + id +
           R"(","data":{"channel":"room-1","_id":")" + id +
           R"(","transactionId":"shared","createdAt":"2026-01-02T03:04:05.123Z","status":")" +
           status + R"(","donation":{"amount":)" + amount + R"(,"currency":")" + currency +
           R"(","user":{"username":"Viewer"}}}})";
}

// Independent #369 forwarding for C06. Never promote an item to eligible
// just to observe a capture that audit-only intake need not materialize.
struct Forward final : astro::HoldOwner, astro::CoverageJournal {
    std::optional<ci::Item> item;
    Verdict submit(astro::Attempt a) override {
        item = se::to_item(a);
        return Verdict::admitted;
    }
    Verdict retain_overflow(astro::NumericOverflow) override { return Verdict::held; }
    void record(astro::Gap) override { throw std::runtime_error("unexpected item gap"); }
    ci::Item parse(const std::string &frame) {
        auto result = astro::ingest(frame, 1, {"room-1", 1, "I", "astro"},
                                    {1000, "connection", "R", "context"},
                                    core::EvidencePolicy::require_evidence_review, *this, *this);
        require(result == Verdict::admitted && item.has_value(), "forwarded tip");
        return *item;
    }
};

ci::Item cheer() {
    auto frame = notification("channel.cheer", R"("is_anonymous":false,"bits":250)");
    return tw::to_item(
        std::get<es::Event>(es::normalize(frame, {"1001"}, {1000, "connection", "R", "context"})));
}
IntakeResult receive(Providers &p, ci::Selection s, ci::Item item) {
    auto binding = p.intake->status().lanes->twitch.value();
    return awaitResult<IntakeResult>([&](auto done) {
        p.intake->receive(
            s, item, {1000, "connection", binding.configuration, binding.modifier_context}, done);
    });
}

bool capture(bool confirmed, bool setting, bool foreign) {
    const std::string currency = foreign ? "USD" : "EUR";
    auto item = Forward{}.parse(tip("one", confirmed ? "success" : "unknown", currency));
    require(item.evidence ==
                (confirmed ? core::PaymentEvidence::confirmed : core::PaymentEvidence::unknown),
            "reported evidence");
    Providers p;
    if (!p.activate() || !p.ack())
        return false;
    auto ctx = p.intake->status().lanes->astro.value();
    auto &file = p.c.file;
    if (ctx.policy != core::EvidencePolicy::require_evidence_review ||
        ctx.authority != astro::SourceAuthority::authoritative ||
        ctx.evidence_policy_ref == file.configuration_ref ||
        ctx.evidence_policy_ref == file.file_ref ||
        ctx.arrival.configuration_ref != file.configuration_ref || !ctx.settlement ||
        ctx.settlement->policy_ref != file.file_ref ||
        ctx.settlement->policy != core::SettlementPolicy::accept_provider_settlement)
        return false;
    p.c.work([&](auto &s) {
        SqliteRetainedContextStore store(s);
        auto policy = store.find({RetainedKind::configuration, ctx.evidence_policy_ref});
        auto r2 = store.find({RetainedKind::configuration, file.file_ref});
        auto modifiers =
            store.find({RetainedKind::arrival_context, ctx.arrival.modifier_context_ref});
        require(policy && !policy->document.isEmpty() && r2 && r2->document == file.file_document &&
                    modifiers &&
                    modifiers->configuration == ConfigurationReference{file.configuration_ref},
                "retained source, R2 and R-linked modifier context");
    });
    if (!setting)
        ctx.settlement.reset();
    auto value = p.intake->capture(ctx, item);
    auto result = std::get_if<std::optional<ci::CapturedSupport>>(&value);
    if (!result || !*result)
        return false;
    auto &facts = (**result).conditions;
    using Reason = core::UnresolvedSettlementReason;
    core::SettlementAdmission expected{};
    if (setting)
        expected = {core::SettlementPolicy::accept_provider_settlement,
                    file.file_ref,
                    confirmed ? Reason::refund_coverage_unverified : Reason::unclassified,
                    {}};
    return (**result).arrival == ctx.arrival &&
           facts.evidence_admission ==
               core::EvidenceAdmission{
                   core::EvidencePolicy::require_evidence_review, ctx.evidence_policy_ref, {}} &&
           facts.settlement == core::SettlementGate::unresolved &&
           facts.settlement_admission == expected && facts.valuation.monetary &&
           facts.valuation.original_money == core::ReceiptMoney{"4.20", currency} &&
           facts.valuation.missing_rate == foreign &&
           facts.valuation.resolution_ref.has_value() != foreign &&
           (!foreign ||
            ((**result).valuation.state == core::PlanValuationState::missing_historical &&
             !(**result).valuation.historical && !(**result).valuation.exact));
}

bool admittedBoth(Providers &p) {
    if (!p.activate() || !p.ack())
        return false;
    const auto set = *p.intake->status().lanes;
    if (!set.twitch || !set.astro || set.twitch->active.scope != twitchScope ||
        set.astro->source.scope != astroScope ||
        set.twitch->active.profile == set.astro->source.profile)
        return false;
    const auto item = cheer();
    auto proof = p.intake->validate(set.twitch->active, item);
    if (std::get_if<Proof>(&proof) == nullptr || std::get<Proof>(proof) != Proof::proved)
        return false;
    auto out = receive(p, set.twitch->active, item);
    if (!out.intake || !out.intake->result ||
        out.intake->result->status != ci::IntakeStatus::committed)
        return false;
    p.drive();
    return p.c.follows(85000) && p.c.r.count("subathon_contributions") == 1 &&
           p.final(tip(), 1, Verdict::admitted) && p.c.r.count("subathon_receipts") == 2 &&
           p.c.r.count("subathon_contributions") == 2 && p.c.r.count("subathon_app_effects") == 1 &&
           p.c.follows(85000);
}

// #1587. The file M of streamelements-live-tips-v1.md section 8: a confirmed tip of at least 4.20
// EUR earns 5,000 ms, under a cap of 82,000, and 2.5 points towards the targets 1, 2 and 4.
using Blocker = core::ContributionBlocker;
using Blockers = std::set<Blocker>;
const Targets tipTargets{point, 2 * point, 4 * point};
QByteArray tipFile(bool twitch = false,
                   const QByteArray &settlement = "accept_provider_settlement") {
    auto file = providerFile(twitch, true, R"({"kind":"payment_received","condition":[
{"all":[1,2,3,4]},{"text":{"field":"provider","op":"equal","value":"streamelements"}},
{"text":{"field":"payment_kind","op":"equal","value":"tip"}},
{"payment_evidence":{"value":"confirmed","op":"equal"}},
{"money":{"field":"source_amount","op":"at_least","amount":"4.20","currency":"EUR"}}]})");
    file = edit(file, R"("maximum_main_ms": null)", R"("maximum_main_ms": 82000)");
    file = edit(file, R"("targets": [)", R"("targets": [{"milestone_ref":"m1","target_points":"1"},
{"milestone_ref":"m2","target_points":"2"},{"milestone_ref":"m3","target_points":"4"})");
    file = edit(file, R"("actions": [)", R"("actions": [{"action_ref":"points","version_ref":"1",
"delta":{"unit":"micro_points","target_ref":"track","fixed":"2500000"}},)");
    return edit(file, "accept_provider_settlement", settlement);
}
std::string altered(const std::string &frame, const QByteArray &from, const QByteArray &to) {
    return edit(QByteArray::fromStdString(frame), from, to).toStdString();
}
// A tip with its own transaction.
std::string paid(const std::string &id = "one", std::string status = "success",
                 std::string currency = "EUR", std::string amount = "4.20") {
    return altered(tip(id, status, currency, amount), "shared",
                   "paid-" + QByteArray::fromStdString(id));
}
QString blob(int receipt) {
    return "X'" + QString::fromLatin1(encode_receipt_uint64(std::uint64_t(receipt)).toHex()) + "'";
}
// -1 without custody.
int phase(Credit &c, int receipt = 1) {
    const auto rows =
        c.r.inspect("SELECT phase FROM subathon_rule_intake WHERE receipt_id=" + blob(receipt));
    return rows.empty() ? -1 : rows.front().front().toInt();
}
// The intake plans with their revisions, without those of the rule chain.
SqlRows intakePlans(Credit &c) {
    return c.r.inspect("SELECT plan_ref,revision FROM subathon_plan_revisions WHERE "
                       "substr(plan_ref,1,12)=CAST('rule-intake:' AS BLOB) ORDER BY 1,2");
}
// The retained context of receipt 1. Its fourth byte is the pause at the receipt.
QByteArray arrivalContext(Credit &c) {
    const auto rows = c.r.inspect("SELECT document FROM subathon_retained_contexts WHERE "
                                  "reference=CAST('rule-intake:1/arrival' AS BLOB)");
    return rows.at(0)[0].toByteArray();
}
void awards(Credit &c, int passes, int effects) {
    for (const auto *table : {"app_claims", "app_operations", "rule_chain_units"})
        require(c.r.count(QString("subathon_") + table) == passes, "one row for each pass");
    require(c.r.count("subathon_app_effects") == effects && !c.r.count("subathon_app_jobs"),
            "effects and no job");
}
SqlRows components(Credit &c, int receipt) {
    return c.r.inspect("SELECT component_kind,units FROM subathon_app_components JOIN "
                       "subathon_app_operations USING(operation_scope,operation_ref) WHERE "
                       "receipt_id=" +
                       blob(receipt) + " ORDER BY component_kind");
}
// The totals of T01, once: 2,000 of the 5,000 ms fit, m1 and m2 are reached, 1.5 points to m3.
void earned(Credit &c, int receipt = 1, int unit = 1) {
    require(phase(c, receipt) == 4, "the tip is applied");
    require(c.follows(82000, 2500000), "82,000 ms left, no debt and 2.5 points");
    awards(c, 1, 2);
    require(components(c, receipt) == SqlRows{{0, 2000}, {1, 0}, {2, 2500000}, {5, 3000}},
            "the applied and the limited time");
    reached(c, tipTargets, {{receipt, 2500000, 2, unit}});
    require(figures(c) == std::vector<qint64>{2, 0, 1500000, 500000, 2000000}, "the way to m3");
}
// #1936: the one tip counts once, on the first connection, and nothing of Twitch counts.
void onlyTip(Providers &p) {
    earned(p.c);
    require(p.c.r.count("subathon_receipts") == 1 && p.c.r.count("subathon_contributions") == 1 &&
                p.c.r.count("subathon_intake_entries WHERE receipt_id IS NOT NULL AND provider="
                            "CAST('streamelements' AS BLOB)") == 1,
            "one receipt, and it is of StreamElements");
    require(p.tipOpens == 1 && !p.tipCloses, "StreamElements stays connected");
}
// `passes` units that matched no rule, and no effect of any tip.
void unpaid(Credit &c, int passes) {
    awards(c, passes, 0);
    reached(c, tipTargets, {});
    const auto h = c.head();
    require(h.timer.main_remaining_ms == 80000 && !h.time_debt_ms && h.balances.size() == 1 &&
                !h.balances.front().units,
            "unchanged balances");
}
// A tip in phase 3 has its one initial plan, exactly these stored reasons and no award.
core::ContributionState waits(Credit &c, const Blockers &reasons, int receipt = 1) {
    const auto plan = "rule-intake:" + std::to_string(receipt) + "/plan";
    std::optional<core::ContributionState> state;
    c.work([&](auto &s) {
        const auto read = SqliteApplicationBundleStore(s)
                              .read_inputs({plan, 1}, ApplicationSubjectKind::contribution)
                              .inputs;
        if (read && read->actual_plan_head == 1 && read->current_contribution)
            state = read->current_contribution->contribution.state;
    });
    require(state && c.r.count("subathon_plan_revisions WHERE plan_ref=CAST('" +
                               QString::fromStdString(plan) + "' AS BLOB)") == 1,
            "one initial plan");
    const auto blockers = core::assess_contribution_eligibility(*state).blockers;
    require(blockers == reasons, "exactly the expected reasons");
    require(!c.r.count("subathon_app_operations WHERE receipt_id=" + blob(receipt)) &&
                !c.r.count("subathon_rule_chain_units WHERE receipt_id=" + blob(receipt)),
            "no award of the held tip");
    return *state;
}
// Tips that a file with a Cheer rule only does not reward. `passes` of them could run.
// Every tip has one entry with the live proof, linked to its contribution, and no hold is stored
// except for the repeated payment of receipt `repeated`.
bool unrewarded(Providers &p, int tips, int passes, int repeated = 0) {
    p.drive();
    const auto entries = p.c.r.inspect("SELECT provenance FROM subathon_intake_entries");
    if (entries.size() != tips)
        return false;
    for (const auto &row : entries) {
        const auto captured = ci::owner::decode_capture(row[0].toByteArray());
        if (!captured || !captured->item.position.isEmpty() ||
            captured->item.disjointness_proof != "streamelements.astro:channel.tips.v1")
            return false;
    }
    const auto holds = p.c.r.inspect("SELECT reason,receipt_id FROM subathon_intake_holds");
    if (holds !=
            (repeated ? SqlRows{{0, encode_receipt_uint64(std::uint64_t(repeated))}} : SqlRows{}) ||
        (repeated && phase(p.c, repeated) != 3))
        return false;
    return p.c.r.count("subathon_intake_entries e JOIN subathon_rule_intake r "
                       "USING(receipt_id,contribution_id) WHERE e.phase=3") == tips &&
           p.c.r.count("subathon_receipts") == tips &&
           p.c.r.count("subathon_contributions") == tips &&
           p.c.r.count("subathon_rule_intake") == tips &&
           p.c.r.count("subathon_rule_intake WHERE phase=4") == passes &&
           p.c.r.count("subathon_app_operations") == passes &&
           !p.c.r.count("subathon_app_effects") && p.c.follows(80000);
}
// The rule host holds only this tip, whose stored data contradict each other, and offers nothing.
void contradicted(Providers &p, int receipt) {
    const auto result = p.drive();
    require(result.state == IntakeState::held && result.review && result.review->held &&
                result.review->held->size() == 1,
            "one held item");
    const auto &item = result.review->held->front();
    require(!item.chain && item.receipt == core::ReceiptId{std::uint64_t(receipt)} &&
                item.reason == rs::HoldReason::no_root_capture && item.offers.empty(),
            "held without an offer");
    for (const auto *table : {"app_operations", "rule_chain_units"})
        require(!p.c.r.count(QString("subathon_") + table + " WHERE receipt_id=" + blob(receipt)),
                "no award of the damaged tip");
    require(components(p.c, receipt).empty() && p.opens == 1, "no effect, and connected once");
}

// The real owners on the enrollment of `p`, for one stored step beside the program.
struct Owner final : ci::StartupProfileRegistry {
    Providers &p;
    const LaneSet lanes = *p.intake->status().lanes;
    const ci::StartupLane &lane = lanes.configuration.lanes.front();
    se::Registration reg{astroScope, "providers.v1", lane.profile_revision, lane.cursor_contract,
                         lane.planned_generation};
    se::History history{reg};
    se::Live live;
    ci::HistoryProfile route{*this, se::profile(reg, history, live), {}};
    IntakeAuthority authority{p.c.r.db, p.policy, p.c.file, lanes};
    ci::StartupOwner startup{*p.c.r.writer, lanes.configuration, *this, authority,
                             ci::StartupExecutionAccount{"I", "A"}};
    bool binds = false; // as the program does it (#1944)
    explicit Owner(Providers &providers) : p(providers) {}
    std::shared_ptr<const ci::StartupProfile> select(const ci::Scope &scope, const QByteArray &,
                                                     const QByteArray &) override {
        return scope == astroScope ? route.snapshot : nullptr;
    }
    template <class Result> Result run(decltype(ci::OwnerInputs::capture) capture, auto submit) {
        ci::OwnerInputs inputs{[this](auto action, const auto &scope) {
                                   return std::get<ci::Authorization>(
                                       authority.current(action, scope));
                               },
                               history,
                               std::move(capture),
                               {},
                               [this](const auto &source, const auto &item) {
                                   return std::get<Proof>(p.intake->validate(source, item));
                               }};
        if (binds)
            inputs.bind_arrival = [this](auto &arrival) { bind_arrival(*p.c.r.program, arrival); };
        acct_004_award::AwardPorts unused;
        auto ports = unused.ports();
        const ci::HandoffValidators validators{};
        ci::IntakeOwner owner{
            *p.c.r.writer,
            startup,
            inputs,
            [this](auto &scope) { return scope == astroScope ? &route : nullptr; },
            {},
            {},
            {},
            validators,
            ports,
            {ApplicationPrincipalKind::automation, "I", "A"}};
        return awaitResult<Result>([&](auto done) { submit(owner, done); });
    }
    // The delivery without a cut, which recorded every tip before #1587. With one, that of #1587.
    Verdict record(const std::string &frame, const rule_intake::Capture &cut = {}) {
        auto context = lanes.astro.value();
        context.arrival.server_timestamp_utc_ms = 1000;
        context.arrival.connection_ref = "astro-1";
        Forward journal;
        const auto capture = [&](const ci::Item &item) {
            return std::get<std::optional<ci::CapturedSupport>>(p.intake->capture(context, item))
                .value();
        };
        const auto out = run<se::DeliveryOutcome>(capture, [&](auto &owner, auto done) {
            const astro::AcknowledgedRoute room{"room-1", 1, "I", "astro"};
            require((cut ? se::deliver_live(owner, context, frame, 1, room, journal, cut, done)
                         : se::deliver(owner, context, frame, 1, room, journal, done)) ==
                        se::DeliveryAdmission{StorageError::none},
                    "queued");
        });
        return out.verdict.value();
    }
    void advance() {
        const auto out = run<ci::IntakeOutcome>({}, [](auto &owner, auto done) {
            require(rule_intake::advance(owner, done) == StorageError::none, "queued step");
        });
        require(out.result && out.result->attempt, "one committed step of the custody");
    }
};
// The server ends directly after the receipt of a tip and `steps` more committed steps.
void stopAfter(Providers &p, int steps, const std::string &frame = paid(), int receipt = 1) {
    Owner owner(p);
    p.astroSink(ws::Text{p.connection, frame});
    p.detach();
    for (int i = 0; phase(p.c, receipt) == i && i < steps; ++i)
        owner.advance();
}
// #1877: the stopped store with one saved receipt becomes a restored copy. Its owner continues it,
// and the next ordinary start has the saved credit in phase 4 before its first connection.
void continueRestored(Providers &p) {
    auto &r = p.c.r;
    const auto uncredited = [&] {
        return phase(p.c) == 0 && r.count("subathon_receipts") == 1 &&
               !r.count("subathon_contributions") && !r.count("subathon_app_effects");
    };
    require(uncredited(), "one saved receipt without a credit");
    p.c.rules.reset();
    r.stop();
    const QByteArray id(32, 'r');
    auto session = epoch::record('A');
    session.installation_epoch_ref = "F";
    session.session_ref = "FA";
    session.digest.fill(std::uint8_t('F'));
    std::optional<RestoreFacts> facts;
    seed::commit(r.db, [&](const auto &s) { facts = restore_facts(s, "I"); });
    {
        SqliteWriter w;
        require(facts && w.open(r.db, production_profile.writer) == StorageError::none &&
                    mark_restored(w, *facts, {id, "F", "NF", 2000}),
                "PREREQUISITE: the restore is committed");
    }
    seed::commit(r.db, [&](const auto &s) {
        (void)s.execute({"INSERT INTO main.subathon_account_sessions "
                         "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",
                         epoch::session_row(session)});
    });
    const auto folder = r.dir.filePath("restored-" + QString::fromLatin1(id.toHex()));
    require(!QFile::exists(r.db + "-wal") && QDir().mkdir(folder) &&
                QFile::rename(r.db, folder + "/store"),
            "PREREQUISITE: the copy is published");
    r.db = folder + "/store";
    p.opens = p.tipOpens = p.tipCloses = 0;
    r.session_clock.now = 3000;
    std::optional<Program::Waiting> waiting;
    const auto started = r.launch(production_profile.writer,
                                  Program::Restricted([&](const auto &copy, auto proceed) {
                                      waiting.emplace(copy);
                                      r.writer = &copy.writer;
                                      proceed(true);
                                  }));
    const auto quiet = [&] { return !r.wake && !r.connects && !p.opens && uncredited(); };
    require(waiting && started.status == Status::restricted && quiet(), "the copy only waits");
    const restore_review::Ports ports{*waiting, r.session_clock, [] { return true; }};
    const auto seen = restore_review::read(ports, epoch::lookup(session));
    const auto *review = std::get_if<restore_review::Review>(&seen);
    require(review && !review->continued && quiet(), "the owner reads and nothing runs");
    require(!restore_review::proceed(ports, epoch::lookup(session), review->revision) && quiet(),
            "Continue itself credits nothing");
    r.stop();
    p.c.launch();
    auto before = std::make_shared<std::optional<int>>();
    p.opening = [&p, before] {
        if (!*before)
            *before = phase(p.c);
    };
    p.attach();
    require(p.activate() && *before == 4, "the credit comes before the first connection");
    p.opening = {};
}
// The shipped rule host beside the stopped intake, for steps that no route offers yet.
struct Host {
    rs::RootCapture root;
    rule_intake::Arrivals arrivals{"I", root, 1};
    SetupPorts clock;
    ServerFileResolution file;
    ServerFileRuleActions actions{file, clock};
    ProgramMilestones milestones;
    PermissionGraphRuleAuthority authority{"I", combined_permission_graph_trust()};
    rs::RuleChainHost host;
    explicit Host(Credit &c)
        : root{c.file.rules, std::vector<std::string>(c.file.rules.data().rules.size(), "A")},
          clock(c), file(c.file),
          host(*c.r.writer, "I", {arrivals, actions, milestones, &authority}) {
        require(host.start() == rs::ChainRefusal::none, "rule host");
    }
};

// #1577. File M with another currency, and with another amount that the tip has to reach.
QByteArray fileIn(const QByteArray &currency, const QByteArray &least = "4.20",
                  const QByteArray &unit = {}) {
    auto bytes = edit(tipFile(), R"("amount": "4.20")", R"("amount": ")" + least + "\"");
    bytes.replace(R"("currency": "EUR")",
                  R"("currency": ")" + (unit.isEmpty() ? currency : unit) + "\"");
    auto root = QJsonDocument::fromJson(bytes).object();
    root["currency"] = QString::fromLatin1(currency);
    return QJsonDocument(root).toJson();
}
// The same in EUR, where 32 actions add 1 ms each.
QByteArray manyActions() {
    auto root = QJsonDocument::fromJson(fileIn("EUR")).object();
    auto rules = root["rules"].toObject();
    auto rule = rules["definitions"].toArray().first().toObject();
    QJsonArray actions;
    for (int i = 1; i <= 32; ++i)
        actions.append(QJsonObject{
            {"action_ref", QString("add-%1").arg(i)},
            {"version_ref", "1"},
            {"delta",
             QJsonObject{{"unit", "milliseconds"}, {"target_ref", "main"}, {"fixed", "1"}}}});
    rule["actions"] = actions;
    rules["definitions"] = QJsonArray{rule};
    root["rules"] = rules;
    return QJsonDocument(root).toJson();
}
// What a converted tip keeps: its own money, the reduced rate to the file currency and these
// sources in any order, because each gets a random reference. All of it is written here by hand.
struct Kept {
    core::ReceiptMoney money;
    std::string currency, numerator, denominator;
    std::vector<tip_rates::Reply> replies{tip_rates::F};
    bool pinned = false;
};
const Kept usdTip{{"5.04", "USD"}, "EUR", "5", "6"};
const Kept eurTip{{"4.20", "EUR"}, "EUR", "1", "1"};
void quoted(const core::EffectiveRateSnapshotData &data, const Kept &kept);
void carries(const core::CapturedPlanRevision &plan, const Kept &kept,
             const core::EffectiveRateSnapshot &rates) {
    const auto &value = plan.captured.valuation;
    require(value.state == core::PlanValuationState::resolved && !value.historical && value.exact,
            "one exact valuation");
    const auto &exact = value.exact->data();
    require(exact.resolution_ref == rates.data().snapshot_ref &&
                exact.original_money == kept.money && exact.comparison_currency == kept.currency &&
                exact.effective_numerator == kept.numerator &&
                exact.effective_denominator == kept.denominator,
            "the original money and the exact rate");
    const auto &snapshot = std::get<core::SnapshotValuationBasis>(exact.basis).snapshot;
    require(core::encode_valuation_snapshot(snapshot).document ==
                core::encode_valuation_snapshot(rates).document,
            "the whole snapshot of the receipt");
    quoted(snapshot.data(), kept);
}
void quoted(const core::EffectiveRateSnapshotData &data, const Kept &kept) {
    require(data.sources.size() == kept.replies.size() && data.overrides.size() == kept.pinned,
            "every source and every pin");
    for (const auto &reply : kept.replies) {
        const auto source = std::ranges::find(data.sources, reply.utc, [](const auto &s) {
            return s.data().context.fetched_at_utc_ms;
        });
        require(source != data.sources.end(), "one source from each reply");
        const auto &[context, quotes] = source->data();
        require(context.provider_ref == "Frankfurter/ECB" &&
                    context.fetched_at_utc_ms == reply.utc &&
                    context.source_rate_time.original_text == reply.date &&
                    !context.source_rate_time.utc_ms && !context.publication_time.original_text &&
                    !context.publication_time.utc_ms && quotes.size() == reply.quotes.size(),
                "the source and its times, also the absent ones");
        for (std::size_t q = 0; q < quotes.size(); ++q)
            require(quotes[q].from_currency == "EUR" &&
                        quotes[q].to_currency == reply.quotes[q].first &&
                        quotes[q].rate.original() == reply.quotes[q].second,
                    "the quote as it was sent");
    }
    for (const auto &pin : data.overrides)
        require(pin.override_ref == "pin-1" && pin.kind == core::RateOverrideKind::pinned &&
                    pin.from_currency == "EUR" && pin.to_currency == "USD" &&
                    pin.rate.original() == "1.50" && pin.decision_ref == "decision-pin" &&
                    pin.actor_ref == "A" && pin.reason == "r",
                "the pin and its decision");
}
// The receipt, the initial plan and the plan of the pass agree and share the one stored snapshot.
void converted(Credit &c, const Kept &kept, const core::EffectiveRateSnapshot &rates) {
    const auto image = c.r.image();
    c.work([&](auto &s) {
        require(read_receipt(s, {1}).value().original_facts.money == kept.money, "the receipt");
        for (const auto &plan :
             {QByteArray("rule-intake:1/plan"), "rule-chain.plan:" + unitOperation(1, 1)})
            carries(
                SqliteApplicationPlanStore(s).find_revision(plan.toStdString(), 1).value().revision,
                kept, rates);
    });
    require(c.r.inspect("SELECT snapshot_ref FROM subathon_valuation_snapshots") ==
                    SqlRows{{QByteArray::fromStdString(rates.data().snapshot_ref)}} &&
                c.r.image() == image,
            "one stored snapshot, and reading changes nothing");
}
using RuleAnswer = core::RuleSelectionDisposition;
using Table = std::optional<core::EffectiveRateSnapshot>;
// A connected server whose rates were saved in this order: F, G or P of tip_rates.hpp.
struct Converting {
    Providers p;
    tip_rates::Rates rates{p.c.r.writer};
    std::string policy; // the reference of the identity rate
    explicit Converting(const QByteArray &file, const QByteArray &setup = "F",
                        std::int64_t utc = tip_rates::on(2, 9))
        : p(file) {
        for (const char step : setup)
            step == 'P' ? rates.pin() : rates.publish(step == 'F' ? tip_rates::F : tip_rates::G);
        p.now = utc - 1000;
        require(p.activate() && p.ack(), "connected with these rates");
        policy = p.intake->status().lanes->astro->evidence_policy_ref;
    }
    void damage() {
        account_sessions_fixture::Observer(p.c.r.db).rows(
            "UPDATE subathon_rate_decisions SET decision_format=CAST("
            "substr(decision_format,1,length(decision_format)-1)||'x' AS BLOB)");
        require(std::holds_alternative<RateStoreRefusal>(rates.read()), "the head is refused");
    }
    // The next start, at the writer limits of the server program.
    void production() {
        p.detach();
        p.c.rules.reset();
        p.c.r.stop();
        p.c.launch(production_profile.writer);
        require(production_chain_limits(*p.c.r.writer).has_value(), "production limits");
        p.opens = 0;
        p.attach();
        require(p.activate() && p.ack(), "connected at the production limits");
    }
    // #1957: the identity value of a tip in the file currency. Only its snapshot reference names
    // the table that compares it, by the SHA-256 of the whole document.
    static std::string key(const core::EffectiveRateSnapshot &table) {
        const auto document = core::encode_valuation_snapshot(table).document;
        return "tip-fx:" + QCryptographicHash::hash(QByteArray::fromStdString(document),
                                                    QCryptographicHash::Sha256)
                               .toHex()
                               .toStdString();
    }
    core::PlanValuation identity(const Kept &kept, const Table &table) const {
        return {core::PlanValuationState::resolved,
                core::HistoricalValuation{policy,
                                          kept.money,
                                          kept.currency,
                                          "1",
                                          {},
                                          table ? key(*table) : policy,
                                          {},
                                          {},
                                          {},
                                          {}},
                {}};
    }
    // The receipt and these plans have the identity value. `table` has the rates of `kept` and is
    // stored once, whole and without a link. Without a table there is none.
    void keeps(const Kept &kept, const Table &table, const QByteArrayList &plans) {
        const auto image = p.c.r.image();
        const auto expected = identity(kept, table);
        const auto entry = p.c.r.inspect("SELECT provenance FROM subathon_intake_entries");
        require(entry.size() == 1 && entry[0][0].toByteArray().startsWith("AIC1"), "one entry");
        const auto support = ci::owner::decode_capture(entry[0][0].toByteArray()).value().support;
        const auto &value = support.conditions.valuation;
        require(value.original_money == kept.money && value.resolution_ref == policy &&
                    !value.missing_rate,
                "the money and the resolution of the receipt");
        require(support.valuation == expected, "the value of the receipt and its table");
        p.c.work([&](auto &s) {
            for (const auto &plan : plans)
                require(SqliteApplicationPlanStore(s)
                                .find_revision(plan.toStdString(), 1)
                                .value()
                                .revision.captured.valuation == expected,
                        "the value of the plan and its table");
            if (!table)
                return;
            quoted(table->data(), kept);
            const auto stored =
                SqliteRetainedContextStore(s).find({RetainedKind::arrival_context, key(*table)});
            require(stored && !stored->configuration &&
                        stored->document.toStdString() ==
                            core::encode_valuation_snapshot(*table).document,
                    "the whole table without a link");
        });
        require(p.c.r.count("subathon_retained_contexts WHERE substr(reference,1,7)="
                            "CAST('tip-fx:' AS BLOB)") == int(table.has_value()) &&
                    !p.c.r.count("subathon_valuation_snapshots") && p.c.r.image() == image,
                "one stored table at most, no snapshot of a conversion, and only a read");
    }
    // The value in the stored receipt, and in the first plan of the tip.
    core::PlanValuation received() {
        const auto entry = p.c.r.inspect("SELECT provenance FROM subathon_intake_entries LIMIT 1");
        return ci::owner::decode_capture(entry.at(0)[0].toByteArray()).value().support.valuation;
    }
    core::PlanValuation planned() {
        core::PlanValuation found;
        p.c.work([&](auto &s) {
            found = SqliteApplicationPlanStore(s)
                        .find_revision("rule-intake:1/plan", 1)
                        .value()
                        .revision.captured.valuation;
        });
        return found;
    }
    // Changes only the first byte of the name of the table in the stored receipt, and returns the
    // value that the receipt then has.
    core::PlanValuation misnamed(const core::EffectiveRateSnapshot &table) {
        auto entry =
            p.c.r.inspect("SELECT provenance FROM subathon_intake_entries").at(0)[0].toByteArray();
        const auto name = QByteArray::fromStdString(key(table));
        require(entry.count(name) == 1, "the receipt names its table once");
        entry[entry.indexOf(name)] = 'x';
        account_sessions_fixture::Observer(p.c.r.db).rows(
            "UPDATE subathon_intake_entries SET provenance=X'" +
            QString::fromLatin1(entry.toHex()) + "'");
        auto expected = identity(eurTip, table);
        expected.historical->snapshot_ref[0] = 'x';
        require(received() == expected, "a readable receipt with another name of its table");
        return expected;
    }
    // The one root of that tip, which has the same table.
    auto root(const Table &table) {
        const auto rows = p.c.r.inspect("SELECT document FROM subathon_rule_chain_captures");
        require(rows.size() == 1, "one root");
        const auto document = rows[0][0].toByteArray();
        require(document.startsWith(table ? "RCC2" : "RCC1"), "a root with rates has RCC2");
        auto decoded = rs::codec::decode_capture(document);
        const auto *found = decoded.arrival_rates ? &*decoded.arrival_rates : nullptr;
        require(!found == !table &&
                    (!found || core::encode_valuation_snapshot(*found).document ==
                                   core::encode_valuation_snapshot(*table).document),
                "the root has the same table");
        return decoded;
    }
    // The credit of that tip: the rule gives `answer`, on the root alone as well.
    void compared(const Kept &kept, const Table &table, RuleAnswer answer) {
        require(phase(p.c) == 4, "the pass is committed");
        answer == RuleAnswer::selected ? earned(p.c) : unpaid(p.c, 1);
        const auto stored = root(table);
        const auto *found = stored.arrival_rates ? &*stored.arrival_rates : nullptr;
        core::RuleCapturedInput input{
            "tip", p.c.file.configuration_ref, stored.kind, stored.facts, found, {}};
        if (found)
            input.arrival_snapshot_ref = found->data().snapshot_ref;
        require(core::select_rules(p.c.file.rules, input).decisions ==
                    std::vector<core::RuleSelectionDecision>{{answer, {}}},
                "the answer of the rule");
        keeps(kept, table, {"rule-intake:1/plan", "rule-chain.plan:" + unitOperation(1, 1)});
    }
    bool sends(const std::string &currency, const std::string &amount) {
        return p.final(paid("one", "success", currency, amount), 1, Verdict::admitted);
    }
    // The server ends after the receipt of the USD tip, or of the EUR tip that is compared in USD,
    // and `steps` more steps. After `change` the next start completes the tip before it connects.
    void resumes(int steps, const std::function<void()> &change, bool identical = false) {
        const auto kept = rates.head();
        stopAfter(p, steps, identical ? paid() : paid("one", "success", "USD", "5.04"));
        change();
        const auto read = [this](const char *sql) { return p.c.r.inspect(sql); };
        const auto *id = "SELECT contribution_id FROM subathon_rule_intake";
        const auto *plans = "SELECT * FROM subathon_plan_revisions WHERE plan_ref="
                            "CAST('rule-intake:1/plan' AS BLOB)";
        const auto first = read(id), plan = read(plans);
        require(phase(p.c) == steps && plan.size() == (steps == 2), "stopped after this step");
        int reached = -1;
        p.opening = [&] { reached = phase(p.c); };
        for (int launch = 0; launch < 2; ++launch) {
            p.relaunch();
            require(p.activate() && reached == 4, "complete before the first connection");
            require(!steps || (read(id) == first && read(plans) == plan),
                    "the same contribution and plan");
            earned(p.c);
            identical ? compared(eurTip, kept, RuleAnswer::selected) : converted(p.c, usdTip, kept);
        }
    }
};
// #1957. File M, which asks for USD 4.20 or EUR 4.20.
QByteArray eitherAmount() {
    const QByteArray money =
        R"({"money":{"amount":"4.20","currency":"EUR","field":"source_amount","op":"at_least"}})";
    auto dollars = money;
    dollars.replace("EUR", "USD");
    return edit(QJsonDocument::fromJson(tipFile()).toJson(QJsonDocument::Compact), money,
                R"({"any":[5,6]},)" + dollars + ',' + money);
}
// The stored values of the first tip contradict its receipt, so the host stops it and no other.
void stopped(Providers &p) {
    const auto review = p.drive().review;
    require(phase(p.c) == 2 && review && review->held && review->held->size() == 1,
            "one stopped tip");
    const auto &held = review->held->front();
    require(held.receipt == core::ReceiptId{1} &&
                held.reason == rs::HoldReason::automatic_attempts_stopped &&
                held.cause == rs::StopCause::conflict,
            "stopped by the conflict");
}
void conflicted(Providers &p) {
    stopped(p);
    unpaid(p.c, 0);
}

// #1847: the four routes for the held tips of `p`, as the Host calls them. Every expected body is
// written by hand from http-api-contribution-review-v1.md revision 3.
namespace rv = subathon::server::program::review;
using Pair = rv::credit::Selector;
constexpr auto accept = rv::credit::Intent::accept, reject = rv::credit::Intent::reject;
const Pair firstTip{{0}, {1}}, secondTip{{1}, {2}};
QJsonObject parsed(const std::string &text) {
    const auto body = QJsonDocument::fromJson(QByteArray::fromStdString(text));
    require(body.isObject(), "a JSON object");
    return body.object();
}
QJsonArray names(const char *text) {
    return QJsonArray::fromStringList(QString(text).split(' ', Qt::SkipEmptyParts));
}
QJsonObject about(const Pair &pair) {
    return {{"contribution_id", QString::number(pair.cid.value)},
            {"receipt_id", QString::number(pair.receipt.value)}};
}
// The other members of a row of Viewer without an open attempt.
QJsonObject rowOf(const Pair &pair, const char *kind, std::int64_t arrival = 1000) {
    auto row = about(pair);
    row["kind"] = kind;
    row["amount"] = QJsonValue::Null;
    row["arrival_utc_ms"] = QString::number(arrival);
    row["supporter_name"] = "Viewer";
    row["needs_resume"] = false;
    row["resume_unit"] = QJsonValue::Null;
    return row;
}
QJsonObject tipRow(const Pair &pair, const char *reasons, const char *amount = "4.20",
                   const char *currency = "EUR", std::int64_t arrival = 1000,
                   const char *settlement = "refund_coverage_unverified") {
    auto row = rowOf(pair, "tip", arrival);
    row["tip"] = QJsonObject{{"amount", amount},
                             {"currency", currency},
                             {"settlement_reason", settlement},
                             {"reasons", names(reasons)}};
    return row;
}
// What a tip of file M would earn at 80,000 ms and no points. References are in hex.
QJsonObject suppressed() {
    return parsed(R"({"main_added_ms":"2000","debt_repaid_ms":"0","cap_loss_ms":"3000",
"micro_points":"2500000","track_ref":"747261636b","crossings":[
{"milestone_ref":"6d31","target_micro_points":"1000000"},
{"milestone_ref":"6d32","target_micro_points":"2000000"}]})");
}
// Without a running intake they use the rule host of `p.c`, which then runs the turns.
RulePorts *hostOf(Providers &p) { return p.intake ? p.intake->idle_rules() : p.c.rules.get(); }
struct Reviewing {
    Providers &p;
    SqliteReader reader{};
    char account = 'A';
    explicit Reviewing(Providers &providers) : p(providers) {
        require(reader.open(p.c.r.db) == StorageError::none, "milestone reader");
    }
    std::string post(const rv::Request &request, int status = 200) {
        const auto reply = rv::answer({*p.c.r.writer, p.c.r.session_clock, reader,
                                       [] { return true; }, StartRig::lookup(account), request},
                                      [this] { return hostOf(p); });
        if (reply.status != status)
            qInfo("status %d, expected %d", int(reply.status), status);
        require(reply.status == status, "the status of the reply");
        return reply.body;
    }
    // The same request twice: the same bytes, and nothing is written.
    void reads(const rv::Request &request, const QJsonObject &expected, int status = 200) {
        const auto image = p.c.r.image();
        const auto body = post(request, status);
        require(parsed(body) == expected, "the expected body");
        require(post(request, status) == body && p.c.r.image() == image, "only a read");
    }
    void refuses(const rv::Request &request, int status, const char *code) {
        reads(request, {{"code", code}, {"correlation_id", QJsonValue::Null}}, status);
    }
    void lists(const QJsonArray &rows, std::optional<std::uint64_t> after = {},
               const QJsonValue &next = QJsonValue::Null) {
        reads(rv::ListRequest{after}, {{"items", rows}, {"next_after_receipt_id", next}});
    }
    // A preview or a decision that decides nothing. `blockers` are names or null.
    static QJsonObject undecided(const Pair &pair, rv::credit::Intent intent, const char *status,
                                 const QJsonValue &blockers) {
        auto body = about(pair);
        body["intent"] = intent == accept ? "accept" : "reject";
        body["status"] = status;
        body["blockers"] = blockers;
        return body;
    }
    void previews(const Pair &pair, rv::credit::Intent intent, const char *status,
                  const QJsonValue &blockers) {
        unready(rv::PreviewRequest{pair, intent}, undecided(pair, intent, status, blockers));
    }
    void unready(const rv::Request &request, QJsonObject body) {
        body["award"] = QJsonValue::Null;
        body["expected_revision"] = QJsonValue::Null;
        reads(request, body);
    }
    // The revision of a ready preview, in hex. Also its first read writes nothing.
    QByteArray revision(const rv::Request &request, QJsonObject body, const QJsonValue &award) {
        const auto image = p.c.r.image();
        const auto first = post(request);
        require(p.c.r.image() == image, "the first preview only reads");
        const auto revision = parsed(first)["expected_revision"].toString();
        static const QRegularExpression form("\\A[0-9a-f]{64}\\z");
        require(form.match(revision).hasMatch(), "a revision");
        body["award"] = award;
        body["expected_revision"] = revision;
        reads(request, body);
        return revision.toLatin1();
    }
    // The revision of a ready Reject.
    rv::credit::Basis ready(const Pair &pair, const char *blockers,
                            const QJsonValue &award = QJsonValue::Null) {
        rv::credit::Basis basis;
        std::ranges::copy(
            QByteArray::fromHex(revision(rv::PreviewRequest{pair, reject},
                                         undecided(pair, reject, "ready", names(blockers)), award)),
            basis.begin());
        return basis;
    }
};
// A Reject by operation "r", and its result.
rv::DecisionRequest rejecting(const Pair &pair, const rv::credit::Basis &revision = {}) {
    return {pair, reject, "r", revision, "duplicate"};
}
QJsonObject rejected() {
    return parsed(R"({"contribution_id":"0","receipt_id":"1","intent":"reject",
"operation_id":"72","status":"rejected","actual":null})");
}

// #1847: a request about one tip as the client sends it, decoded as the Host does it. `settle` is
// JSON text, or empty without the member, and `manual` has the whole members of a rate entered by
// hand (#1967). The operation is in hex.
const char *const onlyPause = R"(["paused"])",
                  *const onlyLabel = R"(["accept_labelled_completion"])",
                  *const bothChoices = R"(["paused","accept_labelled_completion"])";
struct Consent {
    std::string settle;
    Pair pair = firstTip;
    std::string intent = "accept", operation = "61", reason = "checked";
    QByteArray revision = QByteArray(64, '0');
    std::string manual{};
    std::optional<auth_body::BodyCause> refused(rv::Route route, rv::Request &out) const {
        auto text = R"({"contribution_id":")" + std::to_string(pair.cid.value) +
                    R"(","receipt_id":")" + std::to_string(pair.receipt.value) + R"(","intent":")" +
                    intent + "\"";
        if (route == rv::Route::decision)
            text += R"(,"operation_id":")" + operation + R"(","expected_revision":")" +
                    revision.toStdString() + R"(","reason":")" + reason + "\"";
        text += (settle.empty() ? "" : R"(,"settle":)" + settle) +
                (manual.empty() ? "" : "," + manual) + '}';
        const auto body = std::as_bytes(std::span(text));
        const auto cause = rv::decode(route, body, out);
        require(rv::routes()[std::size_t(route)].check(body) == cause, "both checks agree");
        return cause;
    }
    rv::Request request(rv::Route route) const {
        rv::Request out;
        require(!refused(route, out), "a valid request with settle " + settle + " and " + manual);
        return out;
    }
    rv::Request preview() const { return request(rv::Route::preview); }
    rv::Request decision() const { return request(rv::Route::decision); }
    Consent with(const QByteArray &fresh) const {
        auto out = *this;
        out.revision = fresh;
        return out;
    }
    // `actual` has the added, repaid and lost time and the micro-points.
    QJsonObject applied(const char *actual = "2000 0 3000 2500000") const {
        const auto units = names(actual);
        auto body = about(pair);
        body["intent"] = "accept";
        body["operation_id"] = QString::fromStdString(operation);
        body["status"] = "applied";
        body["actual"] = QJsonObject{{"main_added_ms", units[0]},
                                     {"debt_repaid_ms", units[1]},
                                     {"cap_loss_ms", units[2]},
                                     {"micro_points", units[3]}};
        return body;
    }
};
using Step = ReviewFixture::Step;
enum class Pause { no, ended, stays };
// One tip that the owner decides. Its row was checked before anything else.
struct Tip {
    Providers &p;
    std::optional<Reviewing> review;
    explicit Tip(Providers &providers) : p(providers) {
        if (!p.opens)
            require(p.activate() && p.ack(), "connected");
        review.emplace(p);
    }
    Tip(Providers &providers, Pause pause, const QJsonObject &row,
        const std::string &frame = paid(), std::uint64_t count = 1,
        std::optional<ci::HoldReason> hold = {})
        : Tip(providers) {
        if (pause != Pause::no)
            p.c.manual(true);
        require(p.final(frame, count, hold ? Verdict::held : Verdict::admitted, hold),
                "the tip is recorded");
        if (pause == Pause::ended) {
            p.c.manual(false);
            p.drive();
        }
        review->lists({row});
    }
    void connect() {
        require(p.activate() && p.ack(), "connected again");
        review.emplace(p);
    }
    void restart(const QStringList &damage = {}) {
        review.reset();
        p.relaunch(damage);
        connect();
    }
    // With other writer limits, or on a copy after an unknown result, as in T17.
    void reopen(const StorageLimits &writer, bool copy = false) {
        review.reset();
        if (p.intake)
            p.detach();
        p.c.rules.reset();
        p.c.r.stop();
        if (copy)
            p.c.r.db = restart_store::copy(p.c.r.db);
        p.c.launch(writer);
        p.opens = 0;
        p.attach();
        connect();
    }
    // The next COMMIT stays unknown.
    void loses() {
        require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *p.c.r.writer, decision::Fault::lose_next_commit_ack) == StorageError::none,
                "lose the next acknowledgement");
    }
    // Preview and decision decide nothing.
    void answers(const Consent &c, const char *status, const QJsonValue &blockers) {
        const auto body =
            Reviewing::undecided(c.pair, c.intent == "accept" ? accept : reject, status, blockers);
        review->unready(c.preview(), body);
        review->reads(c.decision(), body);
    }
    void unsupported(const Consent &c) { answers(c, "unsupported", QJsonValue::Null); }
    // Only an Accept at a recorded or an entered rate has the member `conversion`.
    Consent offers(const Consent &c, const QJsonValue &award = suppressed(),
                   const QJsonObject &conversion = {}) {
        auto body = Reviewing::undecided(c.pair, accept, "ready", QJsonArray{});
        if (!conversion.isEmpty())
            body["conversion"] = conversion;
        return c.with(review->revision(c.preview(), body, award));
    }
    void applies(const Consent &c, const char *actual = "2000 0 3000 2500000") {
        require(parsed(review->post(c.decision())) == c.applied(actual), "applied with its totals");
        review->lists({});
    }
    void conflicts(const Consent &c) { review->refuses(c.decision(), 409, "conflict"); }
    void repeats(const Consent &c) { review->reads(c.decision(), c.applied()); }
    // `damage` contradicts the stored credit: every repeat is refused and nothing else changes.
    void contradicts(const QString &damage, const std::vector<Consent> &repeats) {
        restart({damage});
        require(p.intake->idle_rules(), "the rule host runs");
        review->lists({});
        earned(p.c);
        for (const auto &c : repeats)
            review->refuses(c.decision(), 503, "unavailable");
        earned(p.c);
    }
    // Closes U1 by operation "r", now or before. The repeat writes nothing.
    void resumes() {
        auto body = about(firstTip);
        body["unit"] = "U1";
        body["operation_id"] = "72";
        body["status"] = "resumed";
        const rv::ResumeRequest request{firstTip, "U1", "r"};
        require(parsed(review->post(request)) == body, "the unit is closed");
        review->reads(request, body);
    }
    // The decision meets `at` and answers 503. Then all routes do so until a restart.
    void cut(const Consent &c, std::function<void(Step)> at, const char *code = "unavailable") {
        const auto request = c.decision();
        auto &facts = ReviewFixture::facts(*p.intake->idle_rules());
        facts.at = [at](Step step, const auto *) { at(step); };
        const auto body = parsed(review->post(request, 503));
        facts.at = {};
        require(body == QJsonObject{{"code", code}, {"correlation_id", QJsonValue::Null}},
                "cut off");
        for (const auto &next : std::vector<rv::Request>{rv::ListRequest{}, c.preview(), request,
                                                         rv::ResumeRequest{firstTip, "U1", "r"}})
            review->refuses(next, 503, "unavailable");
    }
};
std::function<void(Step)> dies(std::set<Step> steps) {
    return [steps](Step step) {
        if (steps.contains(step))
            throw std::runtime_error("the process ends here");
    };
}
// Every carrier of the settlement: the current contribution, the plan and the bundle of the pass,
// then the receipt and its plan, with one row for each of its `revisions`. Only the first three may
// have the owner's choice.
void settled(Credit &c, int unit, int policy, bool labelled, int revisions = 1) {
    const SqlRow kept{policy,      QByteArray::fromStdString(c.file.file_ref), 1, -1, QByteArray(),
                      QByteArray()},
        chosen{policy, kept[1], 1, 1, QByteArray("61"), QByteArray("A")};
    const auto &own = labelled ? chosen : kept;
    const auto plan = [](const QByteArray &ref) {
        return "plan_revision_settlements WHERE plan_ref=CAST('" + ref + "' AS BLOB)";
    };
    for (const auto &[table, rows] : std::vector<std::pair<QByteArray, SqlRows>>{
             {"contribution_settlements", {own}},
             {plan("rule-chain.plan:" + unitOperation(1, unit)), {own}},
             {"app_contribution_settlements", {own}},
             {"observation_settlements", {kept}},
             {plan("rule-intake:1/plan"), SqlRows(revisions, kept)}})
        require(c.r.inspect("SELECT policy,policy_ref,reason,ifnull(decision_choice,-1),"
                            "ifnull(decision_ref,X''),ifnull(decision_actor_ref,X'') FROM "
                            "subathon_" +
                            table) == rows,
                "the settlement in " + table.toStdString());
    require(c.r.inspect("SELECT settlement FROM subathon_contributions") == SqlRows{{0}},
            "the settlement stays unresolved");
}
// The accepted tip counts once in `unit`, with one decision of the owner.
void counted(Credit &c, int unit = 1, int policy = 0, bool labelled = true, int revisions = 1) {
    earned(c, 1, unit);
    require(c.r.inspect("SELECT review,application,phase,entry_count,next_ordinal,ordinal,status,"
                        "decision_kind,application_scope,application_ref FROM "
                        "subathon_contributions JOIN subathon_intake_entries "
                        "USING(contribution_id) JOIN subathon_review_entries "
                        "USING(contribution_id,receipt_id) JOIN subathon_review_work "
                        "USING(installation_ref,work_scope,work_ref)") ==
                SqlRows{{2, 1, 3, 1, 2, 1, 1, 1, QByteArray("I"), unitOperation(1, unit)}},
            "one linked decision");
    settled(c, unit, policy, labelled, revisions);
}
// The units of the tip, each with the kind and the decision of its closure, and no credit.
void attempted(Credit &c, const SqlRows &closures) {
    const QByteArray root = "rule-intake:1";
    SqlRows units;
    for (const auto &closure : closures)
        units.append(SqlRow{"U" + QByteArray::number(units.size() + 1), root, root, 0} + closure);
    require(c.r.inspect("SELECT unit_ref,anchor_ref,normalized_occurrence_ref,purpose,"
                        "ifnull(kind,-1),ifnull(decision_ref,X'') FROM "
                        "subathon_rule_chain_attempts LEFT JOIN subathon_rule_chain_closures "
                        "USING(installation_ref,root_ref,unit_ref) WHERE root_ref="
                        "CAST('rule-intake:1' AS BLOB) ORDER BY unit_ref") == units,
            "the units and their closures");
    require(!c.r.count("subathon_rule_chain_roots") && !c.r.count("subathon_review_work") &&
                !c.r.count("subathon_review_entries") &&
                !c.r.count("subathon_contribution_settlements WHERE decision_ref IS NOT NULL") &&
                phase(c) == 3,
            "no root, no decision and no choice");
    unpaid(c, 0);
}
// What holds a tip that no choice releases.
enum Kind { rate, resolution, recorded, repeated, unknown, absent };
const SqlRow openUnit{-1, QByteArray()}, rolledBack{0, QByteArray()},
    resumedUnit{1, QByteArray("72")};
const char *const reviewed = "settlement_review_required";
QByteArray reviewFile() { return tipFile(false, "require_settlement_review"); }
// The one rule of `file` with the longest description.
QByteArray longRules(const QByteArray &file) {
    auto root = QJsonDocument::fromJson(file).object();
    auto rules = root["rules"].toObject();
    auto rule = rules["definitions"].toArray().first().toObject();
    rule["description"] = QString(4096, 'd');
    rules["definitions"] = QJsonArray{rule};
    root["rules"] = rules;
    return QJsonDocument(root).toJson();
}
// The stored rules in force are above the 4,100 bytes of an arrival and within their own limit.
void storedLong(Credit &c) {
    c.work([&](auto &s) {
        const auto rules = SqliteRetainedContextStore(s).find(
            {RetainedKind::configuration, c.file.configuration_ref});
        require(rules && rules->document.startsWith("RCF1") && rules->document.size() > 4100 &&
                    rules->document.size() <= 32768,
                "long rules");
    });
}
QJsonObject bothRow() { return tipRow(firstTip, "settlement_review_required paused"); }
// F with 29 currencies.
tip_rates::Reply everyCurrency() {
    auto table = tip_rates::F;
    for (const auto &code :
         QByteArray("AUD BRL CAD CHF CNY CZK DKK HKD HUF IDR ILS INR ISK JPY KRW MXN MYR "
                    "NOK NZD PHP PLN RON SEK SGD THB TRY ZAR")
             .split(' '))
        table.quotes.emplace_back(code.toStdString(), "1");
    require(table.quotes.size() == 29, "29 quotes");
    return table;
}
// 31 of the actions of manyActions() and one of 64 points, which reaches 64 targets with the
// longest names at once.
QByteArray largestFile() {
    auto root = QJsonDocument::fromJson(
                    edit(manyActions(), "accept_provider_settlement", "require_settlement_review"))
                    .object();
    auto rules = root["rules"].toObject();
    auto rule = rules["definitions"].toArray().first().toObject();
    auto actions = rule["actions"].toArray();
    actions[31] = QJsonObject{
        {"action_ref", "points"},
        {"version_ref", "1"},
        {"delta",
         QJsonObject{{"unit", "micro_points"}, {"target_ref", "track"}, {"fixed", "64000000"}}}};
    rule["actions"] = actions;
    rules["definitions"] = QJsonArray{rule};
    root["rules"] = rules;
    QJsonArray targets;
    for (int i = 1; i <= 64; ++i)
        targets.append(QJsonObject{{"milestone_ref", QString("m%1").arg(i)},
                                   {"target_points", QString::number(i)},
                                   {"name", QString(160, 'n')}});
    root["milestones"] = QJsonObject{{"track_ref", "track"}, {"targets", targets}};
    root["revision"] = 3;
    return QJsonDocument(root).toJson();
}

// #1576: R01 to R23. A tip whose rate was not known when it came, and the owner's Accept at the
// recorded rate in force.
const char *const onlyRate = R"(["use_recorded_rate"])",
                  *const pauseRate = R"(["paused","use_recorded_rate"])",
                  *const labelRate = R"(["accept_labelled_completion","use_recorded_rate"])",
                  *const allChoices =
                      R"(["paused","accept_labelled_completion","use_recorded_rate"])";
QJsonObject ratio(const char *text) {
    const auto parts = QString(text).split('/');
    return {{"numerator", parts.at(0)}, {"denominator", parts.at(1)}};
}
// The conversion of a preview, written by hand: a day of Frankfurter/ECB, after the pin if any.
QJsonObject conversion(const char *rate, const char *value, const char *day = "2026-12-01",
                       const char *currency = "EUR", bool pinned = false) {
    QJsonArray sources;
    if (pinned)
        sources.append(QJsonObject{
            {"kind", "pinned"}, {"provider_ref", QJsonValue::Null}, {"day", QJsonValue::Null}});
    sources.append(QJsonObject{
        {"kind", "fetched"}, {"provider_ref", "4672616e6b6675727465722f454342"}, {"day", day}});
    return {{"currency", currency},
            {"rate", ratio(rate)},
            {"value", ratio(value)},
            {"sources", sources}};
}
QJsonObject nothingEarned() {
    return parsed(R"({"main_added_ms":"0","debt_repaid_ms":"0","cap_loss_ms":"0",
"micro_points":"0","track_ref":"747261636b","crossings":[]})");
}
// Everything that was stored with the tip. An Accept leaves all of it as it is.
std::vector<SqlRows> stored(Credit &c) {
    std::vector<SqlRows> out;
    for (const auto *table :
         {"receipts", "receipt_attempts", "contribution_observations", "observation_settlements",
          "intake_entries", "intake_holds",
          "plan_revisions WHERE plan_ref=CAST('rule-intake:1/plan' AS BLOB) AND parent_revision IS "
          "NULL",
          "retained_contexts WHERE reference=CAST('rule-intake:1/arrival' AS BLOB)"})
        out.push_back(c.r.inspect(QString("SELECT * FROM subathon_") + table));
    return out;
}
struct Setup {
    QByteArray file = fileIn("EUR");
    const char *amount = "5.04", *currency = "USD";
    Pause pause = Pause::no;
    Blockers blockers{Blocker::missing_rate};
    const char *reasons = "missing_rate";
    bool damaged = false; // F is saved and unreadable when the tip comes
    std::string frame{};  // instead of a paid tip of this amount
    const char *settlement = "refund_coverage_unverified";
    std::optional<ci::HoldReason> hold{};
};
struct Unvalued : Converting {
    Setup setup;
    QJsonObject row;
    QByteArray format; // of the decision of F, before the damage
    std::optional<Tip> tip;
    std::vector<SqlRows> before;
    Table used; // the rates in force after the last publish()
    explicit Unvalued(Setup given = {})
        : Converting(given.file, given.damaged ? "F" : "",
                     tip_rates::on(given.damaged ? 2 : 1, given.damaged ? 9 : 7)),
          setup(std::move(given)), row(tipRow(firstTip, setup.reasons, setup.amount, setup.currency,
                                              p.now + 1000, setup.settlement)) {
        if (setup.damaged) {
            const auto rows = p.c.r.inspect("SELECT decision_format FROM subathon_rate_decisions");
            require(rows.size() == 1, "one decision");
            format = rows[0][0].toByteArray();
            damage();
        }
        if (setup.hold)
            require(p.final(::tip("large", "success", "EUR", "1" + std::string(599, '0')), 1,
                            Verdict::held, ci::HoldReason::numeric_overflow),
                    "the first of the two tips has no receipt");
        tip.emplace(p, setup.pause, row,
                    setup.frame.empty() ? paid("one", "success", setup.currency, setup.amount)
                                        : setup.frame,
                    setup.hold ? 2 : 1, setup.hold);
        before = stored(p.c);
        waiting();
    }
    void publish(const tip_rates::Reply &reply) {
        rates.publish(reply);
        used = rates.head();
    }
    // The tip is still held, with its first plan alone and without a value. `units` were closed.
    void waiting(const SqlRows &units = {}) {
        const auto value = waits(p.c, setup.blockers).conditions.valuation;
        require(value.original_money == core::ReceiptMoney{setup.amount, setup.currency} &&
                    value.missing_rate == !setup.damaged && !value.resolution_ref,
                "the original money without a rate");
        attempted(p.c, units);
        require(!p.c.r.count("subathon_valuation_snapshots") && stored(p.c) == before,
                "no conversion, and the tip as it came");
        tip->review->lists({row});
    }
    Consent offers(const Consent &c, const QJsonObject &shown,
                   const QJsonValue &award = suppressed()) {
        return tip->offers(c, award, shown);
    }
    // The second plan has the confirmed value and its audit, and nothing else is new in it. The
    // plan of the pass and the root have the same rates, and the tip is stored as it came.
    void valued(const Consent &c, const Kept &kept, int unit = 1) {
        const auto image = p.c.r.image();
        const auto chain = "rule-chain.plan:" + unitOperation(1, unit);
        p.c.work([&](auto &s) {
            const SqliteApplicationPlanStore plans(s);
            const auto first = plans.find_revision("rule-intake:1/plan", 1).value().revision,
                       second = plans.find_revision("rule-intake:1/plan", 2).value().revision;
            carries(second, kept, *used);
            carries(plans.find_revision(chain.toStdString(), 1).value().revision, kept, *used);
            auto expected = first;
            expected.revision = 2;
            expected.parent_revision = 1;
            expected.captured.valuation = second.captured.valuation;
            auto &value = expected.captured.contribution_state.conditions.valuation;
            value.missing_rate = false;
            value.resolution_ref = used->data().snapshot_ref;
            expected.override_decision = core::PlanOverrideDecision{
                core::OverrideAuthority::authorized, "A", c.reason, c.operation};
            require(second == expected, "only the value and its audit are new");
        });
        const auto ref = QByteArray::fromStdString(used->data().snapshot_ref);
        const auto inspect = [this](const QString &sql) { return p.c.r.inspect(sql); };
        require(inspect("SELECT plan_ref,count(*) FROM subathon_plan_revisions GROUP BY plan_ref "
                        "ORDER BY plan_ref DESC") ==
                        SqlRows{{QByteArray("rule-intake:1/plan"), 2}, {chain, 1}} &&
                    inspect("SELECT snapshot_ref FROM subathon_valuation_snapshots") ==
                        SqlRows{{ref}} &&
                    inspect("SELECT original_decimal,currency,missing_rate,resolution_ref FROM "
                            "subathon_contributions") ==
                        SqlRows{{QByteArray(setup.amount), QByteArray(setup.currency), 0, ref}},
                "two plans of the tip, one table of rates and the value in force");
        const auto root = inspect("SELECT document FROM subathon_rule_chain_captures");
        require(root.size() == 1 && root[0][0].toByteArray().startsWith("RCC2"), "one root");
        const auto table = rs::codec::decode_capture(root[0][0].toByteArray()).arrival_rates;
        require(table && core::encode_valuation_snapshot(*table).document ==
                             core::encode_valuation_snapshot(*used).document,
                "the root compares with the confirmed rates");
        const auto outcome = inspect("SELECT outcome FROM subathon_review_entries");
        using decision::field, decision::num;
        require(outcome.size() == 1 && outcome[0][0].toByteArray().startsWith("SRO1") &&
                    outcome[0][0].toByteArray().count(field("rule-intake:1/plan") + num(1) +
                                                      num(2)) == 1,
                "the decision names the first and the second plan");
        require(stored(p.c) == before && p.c.r.image() == image, "the tip as it came");
    }
    // The tip counts once, by this decision, as in file M.
    void counted(const Consent &c, const Kept &kept = usdTip, int unit = 1, bool review = false) {
        ::counted(p.c, unit, review ? 0 : 1, review, 2);
        valued(c, kept, unit);
    }
};
// #1967: M01 to M19. The same tips, and the owner's Accept at a rate entered by hand for one tip:
// EUR for one unit of the tip or, `inverse`, units of the tip for one EUR. `rate` and `value` are
// the conversion that the preview shows, written by hand.
struct Entered {
    std::string decimal;
    const char *rate = "1/1", *value = "126/25";
    bool inverse = false;
    const char *member() const { return inverse ? "manual_inverse_rate" : "manual_rate"; }
    std::string json() const { return "\"" + std::string(member()) + "\":\"" + decimal + "\""; }
    Consent with(const char *settle = "") const {
        Consent out{settle};
        out.manual = json();
        return out;
    }
    QJsonObject shown() const {
        return {{"currency", "EUR"},
                {"rate", ratio(rate)},
                {"value", ratio(value)},
                {member(), QString::fromStdString(decimal)}};
    }
};
const Entered byHand{"1.2000", "5/6", "21/5", true};
struct ByHand : Unvalued {
    using Unvalued::offers;
    using Unvalued::Unvalued;
    Consent offers(const Entered &e, const char *settle = "",
                   const QJsonValue &award = suppressed()) {
        return tip->offers(e.with(settle), award, e.shown());
    }
    // Every row of every table of rates.
    std::vector<SqlRows> saved() {
        std::vector<SqlRows> out;
        for (const auto &table : p.c.r.inspect("SELECT name FROM sqlite_master WHERE type='table' "
                                               "AND substr(name,1,14)='subathon_rate_'"))
            out.push_back(p.c.r.inspect("SELECT * FROM " + table[0].toString()));
        require(!out.empty(), "the tables of rates");
        return out;
    }
    // The credit neither reads nor changes a rate that is in force.
    void applies(const Consent &c, const char *actual = "2000 0 3000 2500000") {
        const auto rows = saved();
        tip->applies(c, actual);
        require(saved() == rows, "the same rates");
    }
    // The value of the tip that only this decision states.
    core::PlanValuation value(const Consent &c, const Entered &e) const {
        const auto parts = QByteArray(e.rate).split('/');
        const std::string own = setup.currency, file = "EUR";
        return {
            core::PlanValuationState::resolved,
            {},
            core::make_exact_retained_valuation({"rule-intake:1/manual",
                                                 {setup.amount, own},
                                                 file,
                                                 parts[0].toStdString(),
                                                 parts[1].toStdString(),
                                                 core::ManualValuationBasis{e.inverse ? file : own,
                                                                            e.inverse ? own : file,
                                                                            e.decimal,
                                                                            c.operation,
                                                                            "A",
                                                                            c.reason,
                                                                            {}}})};
    }
    core::CapturedPlanRevision plan(const QByteArray &ref, std::uint64_t revision) {
        std::optional<core::CapturedPlanRevision> found;
        p.c.work([&](auto &s) {
            found = SqliteApplicationPlanStore(s)
                        .find_revision(ref.toStdString(), revision)
                        .value()
                        .revision;
        });
        return *found;
    }
    // The second plan has the entered value and its audit, and nothing else is new in it. The plan
    // of the pass has the same value, the root says only that there is one, and the tip and its
    // first plan are stored as they came.
    void valued(const Consent &c, const Entered &e, int unit = 1) {
        const auto image = p.c.r.image();
        const auto chain = "rule-chain.plan:" + unitOperation(1, unit);
        auto expected = plan("rule-intake:1/plan", 1);
        expected.revision = 2;
        expected.parent_revision = 1;
        expected.captured.valuation = value(c, e);
        auto &state = expected.captured.contribution_state.conditions.valuation;
        state.missing_rate = false;
        state.resolution_ref = "rule-intake:1/manual";
        expected.override_decision = core::PlanOverrideDecision{core::OverrideAuthority::authorized,
                                                                "A", c.reason, c.operation};
        require(plan("rule-intake:1/plan", 2) == expected, "only the value and its audit are new");
        require(plan(chain, 1).captured.valuation == expected.captured.valuation,
                "the same value in the plan of the pass");
        const auto inspect = [this](const QString &sql) { return p.c.r.inspect(sql); };
        require(inspect("SELECT plan_ref,revision,substr(exact_document,1,4),exact_snapshot_ref IS "
                        "NULL FROM subathon_plan_revisions WHERE exact_document IS NOT NULL ORDER "
                        "BY plan_ref DESC") ==
                        SqlRows{{QByteArray("rule-intake:1/plan"), encode_receipt_uint64(2),
                                 QByteArray("EVK1"), 1},
                                {chain, encode_receipt_uint64(1), QByteArray("EVK1"), 1}} &&
                    p.c.r.count("subathon_plan_revisions") == 3 &&
                    !p.c.r.count("subathon_valuation_snapshots") &&
                    inspect("SELECT original_decimal,currency,missing_rate,resolution_ref FROM "
                            "subathon_contributions") ==
                        SqlRows{{QByteArray(setup.amount), QByteArray(setup.currency), 0,
                                 QByteArray("rule-intake:1/manual")}},
                "two plans of the tip, no table of rates and the value in force");
        auto root =
            inspect("SELECT document FROM subathon_rule_chain_captures").at(0)[0].toByteArray();
        require(p.c.r.count("subathon_rule_chain_captures") == 1 && root.startsWith("RCC3"),
                "one root of a value by hand");
        require(!rs::codec::decode_capture(root.replace(0, 4, "RCC1")).arrival_rates,
                "the root has the members of RCC1");
        const auto outcome = inspect("SELECT outcome FROM subathon_review_entries");
        using decision::field, decision::num;
        require(outcome.size() == 1 && outcome[0][0].toByteArray().startsWith("SRO1") &&
                    outcome[0][0].toByteArray().count(field("rule-intake:1/plan") + num(1) +
                                                      num(2)) == 1,
                "the decision names the first and the second plan");
        require(stored(p.c) == before && p.c.r.image() == image, "the tip as it came");
    }
    // The tip counts once, by this decision, as in file M.
    void counted(const Consent &c, const Entered &e = byHand, int unit = 1, bool review = false) {
        ::counted(p.c, unit, review ? 0 : 1, review, 2);
        valued(c, e, unit);
    }
    // The tip is decided and closed, and no rule matches its value.
    void matchless(const Consent &c, const Entered &e) {
        require(phase(p.c) == 4 &&
                    p.c.r.inspect("SELECT decision_kind,application_ref FROM "
                                  "subathon_review_entries") == SqlRows{{1, unitOperation(1, 1)}},
                "one linked decision");
        unpaid(p.c, 1);
        valued(c, e);
    }
    // Changes only the spelling 1.2000 in this stored plan, which stays valid and as large.
    QString respelling(const QByteArray &ref, int revision) {
        const QString at = " WHERE plan_ref=CAST('" + QString::fromLatin1(ref) +
                           "' AS BLOB) AND revision=" + blob(revision);
        auto document = p.c.r.inspect("SELECT exact_document FROM subathon_plan_revisions" + at)
                            .at(0)[0]
                            .toByteArray();
        const auto spelled = [](const char *text) { return decision::field(text); };
        require(document.count(spelled("1.2000")) == 1, "one entered rate");
        document.replace(spelled("1.2000"), spelled("1.20e0"));
        return "UPDATE subathon_plan_revisions SET exact_document=X'" +
               QString::fromLatin1(document.toHex()) + "'" + at;
    }
    void respelled(const Consent &c, const QByteArray &ref, int revision) {
        auto other = byHand;
        other.decimal = "1.20e0";
        require(plan(ref, revision).captured.valuation == value(c, other),
                "a valid value with another spelling");
    }
};
const Setup damagedRates{.blockers = {Blocker::valuation_unresolved},
                         .reasons = "valuation_unresolved",
                         .damaged = true};
// A synthetic refund of the first credited tip, by default all of it. No route offers it: this
// tests the storage. `name` is its delivery, its refund, its operation and its audit.
struct TipRefund final : LiveFinancialRefundInputs, FinancialRefundAuthority {
    Providers &p;
    ApplicationOperationKey credit;
    FinancialRefundCommand command{};
    int observed = 0; // how often a refund asked for the clock
    explicit TipRefund(Providers &providers, const std::string &name = "refund",
                       std::optional<core::ReceiptMoney> money = {}, std::int64_t position = 0)
        : p(providers), credit{"I", unitOperation(1, 1).toStdString()} {
        core::ReceiptInput input;
        p.c.work([&](auto &s) {
            const auto support = read_receipt(s, {1}).value();
            const auto &facts = support.original_facts;
            input = {
                {support.identity.origin, "delivery", name},
                {"refund", 1, {}, {}, {}, money ? money : facts.money, facts.payment_reference, {}},
                support.original_arrival};
        });
        core::ReceiptId receipt{};
        fin::normal(qt_test_support::run_work(
            *p.c.r.writer,
            [&](auto context) {
                SqliteReceiptRepository receipts(context);
                const auto out = ReceiptIntake(receipts).ingest(input);
                require(out.disposition == core::ReceiptDisposition::created, "the refund receipt");
                receipt = out.receipt_id;
                return 1;
            },
            10000));
        const ApplicationPlanKey plan{"rule-chain.plan:" + credit.operation_ref, 1};
        p.c.work([&](auto &s) {
            const auto now = SqliteApplicationBundleStore(s)
                                 .read_inputs(plan, ApplicationSubjectKind::contribution)
                                 .inputs.value();
            command = {{"test", name},
                       receipt,
                       VerifiedRefundCorrelation{
                           {input.identity.origin, input.facts.payment_reference.value(), {1}},
                           {"refund", name},
                           "verified",
                           {0},
                           credit,
                           plan},
                       {name + "-plan", 1},
                       position,
                       now.current_state.token,
                       now.current_contribution.value().contribution.state,
                       {ApplicationPrincipalKind::account, "I", "A"},
                       {"A", name, "synthetic", fin::document()}};
        });
    }
    bool allows(const SqliteWorkSession &, FinancialAuthorityUse use,
                const ApplicationPrincipalBinding &who, const ApplicationOperationKey &key,
                const FinancialPaymentKey &payment) override {
        return (use == FinancialAuthorityUse::accept || use == FinancialAuthorityUse::disclose) &&
               who.principal_ref == "A" && fin::same(key, command.operation) &&
               payment == command.correlation->payment;
    }
    std::optional<LiveFinancialRefundFacts> select(const SqliteWorkSession &s,
                                                   const ApplicationStateSnapshot &h) override {
        ++observed;
        auto cut = hostOf(p)->credit_cut(s, h);
        const auto *issued = std::get_if<std::optional<RuleCreditCut>>(&cut);
        if (!issued || !*issued)
            return {};
        auto m = sd::clock_head::decode_sas1((*issued)->advanced.envelope.document).value();
        m.clock.configuration_ref = m.configuration;
        m.clock.policy_revision_ref = m.policy;
        m.clock.checked_head_token = m.basis ? *m.basis : h.token;
        return LiveFinancialRefundFacts{m.clock,
                                        p.c.file.timer.config,
                                        "pause",
                                        (*issued)->paused,
                                        false,
                                        {},
                                        core::RefundDeficitPolicy::CarryTimeDebt,
                                        {"I", "track"},
                                        MilestoneRefundPolicy::review};
    }
    // All of USD 5.04 takes back the 2,000 ms of action 2 and the 2.5 points of action 1.
    FinancialRefundRecord run(FinancialDisposition expected) {
        return run(expected, {0,
                              core::Exact(504) / 100,
                              1,
                              true,
                              fin::time(0, {}, {2000, 0}, 2000, -2000, 0),
                              {fin::link(fin::CK::score, 2, 1, 0, 0, 2500000, 1, 2500000, true)}});
    }
    // This part of the credit. Its time and its score name the effects of file M here.
    FinancialRefundRecord run(FinancialDisposition expected, FinancialEntitlement all) {
        all.time.value().original = {credit, 2, fin::CK::main_delta};
        all.components.at(0).original.operation = credit;
        const auto result = qt_test_support::run_work(
            *p.c.r.writer,
            [&](auto context) {
                auto s = context.begin();
                auto reply = stage_live_financial_refund(s, command, all, *this, *this);
                s.commit();
                return QVariant::fromValue(std::move(reply));
            },
            10000);
        return fin::accepted(acknowledged_financial_reply(result).value(), expected);
    }
};

// #1847, part C: the server ended in the first automatic credit of a receipt, U1. C01 to C17 are in
// section 7 of http-api-contribution-review-v1.md. This is the row that the host commits before it
// credits, as in T16.
void writeAttempt(const SqliteWorkSession &s, int receipt) {
    const auto root = "rule-intake:" + QByteArray::number(receipt);
    (void)s.execute({"INSERT INTO subathon_rule_chain_attempts(installation_ref,root_ref,unit_ref,"
                     "purpose,anchor_ref,receipt_id,normalized_occurrence_ref) "
                     "VALUES(X'49',?,X'5531',0,?,?,?)",
                     {root, root, encode_receipt_uint64(std::uint64_t(receipt)), root}});
}
// The units of one receipt, each with the kind and the decision of its closure.
void history(Credit &c, const SqlRows &closures, int receipt = 1) {
    const auto root = "rule-intake:" + QByteArray::number(receipt);
    SqlRows units;
    for (const auto &closure : closures)
        units.append(SqlRow{"U" + QByteArray::number(units.size() + 1), root, root,
                            encode_receipt_uint64(std::uint64_t(receipt)), 0} +
                     closure);
    require(c.r.inspect("SELECT unit_ref,anchor_ref,normalized_occurrence_ref,receipt_id,purpose,"
                        "ifnull(kind,-1),ifnull(decision_ref,X'') FROM "
                        "subathon_rule_chain_attempts LEFT JOIN subathon_rule_chain_closures "
                        "USING(installation_ref,root_ref,unit_ref) WHERE root_ref=CAST('" +
                        root + "' AS BLOB) ORDER BY unit_ref") == units,
            "the units and their closures");
}
// How often one receipt is credited, in each table that shows it.
SqlRow credits(Credit &c, int receipt) {
    const auto id = blob(receipt), of = " WHERE receipt_id=" + id;
    return c.r
        .inspect("SELECT (SELECT count(*) FROM subathon_rule_chain_roots WHERE root_ref="
                 "CAST('rule-intake:" +
                 QString::number(receipt) +
                 "' AS BLOB)),(SELECT count(*) FROM subathon_rule_chain_units" + of +
                 "),(SELECT count(*) FROM subathon_app_operations" + of +
                 "),(SELECT count(*) FROM subathon_app_claims WHERE (subject_kind,subject_id) IN "
                 "(VALUES(0,(SELECT contribution_id FROM subathon_rule_intake" +
                 of + ")),(1," + id + "))),(SELECT count(*) FROM subathon_review_entries" + of +
                 "),(SELECT count(*) FROM subathon_app_jobs)")
        .front();
}
// Only reads and never turns the event loop, so a queued wake still waits.
void cutOff(Credit &c, const SqlRows &closures = {openUnit}, int receipt = 1, qint64 main = 80000) {
    history(c, closures, receipt);
    require(phase(c, receipt) == 2 && credits(c, receipt) == SqlRow{0, 0, 0, 0, 0, 0} &&
                c.r.inspect("SELECT main_ms FROM subathon_clock_checkpoint") == SqlRows{{main}},
            "no credit of this receipt");
}
// The server ends after the receipts of these tips and with their open units, before another turn.
void cutTips(Providers &p, const std::vector<std::string> &frames = {paid()}, int first = 1) {
    Owner owner(p);
    for (const auto &frame : frames)
        p.astroSink(ws::Text{p.connection, frame});
    p.detach();
    const int end = first + int(frames.size());
    for (int step = 0; step < 2 * (end - first); ++step)
        owner.advance();
    for (int receipt = first; receipt < end; ++receipt) {
        require(phase(p.c, receipt) == 2, "a planned tip");
        p.c.work([&](auto &s) { writeAttempt(s, receipt); });
        cutOff(p.c, {openUnit}, receipt);
    }
    unpaid(p.c, 0);
}
// Requests as the client sends them, decoded as the Host does it.
rv::Request sent(rv::Route route, const QJsonObject &body) {
    const auto text = QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
    const auto bytes = std::as_bytes(std::span(text));
    rv::Request out;
    require(!rv::routes()[std::size_t(route)].check(bytes) && !rv::decode(route, bytes, out),
            "a valid request");
    return out;
}
QJsonObject closing(const Pair &pair = firstTip, const char *unit = "U1",
                    const QByteArray &operation = "72") {
    auto body = about(pair);
    body["unit"] = unit;
    body["operation_id"] = QString::fromLatin1(operation);
    return body;
}
rv::Request resuming(const QJsonObject &body = closing()) { return sent(rv::Route::resume, body); }
void listed(Reviewing &review, const QJsonArray &rows, const QJsonValue &after = QJsonValue::Null,
            const QJsonValue &next = QJsonValue::Null) {
    review.reads(sent(rv::Route::list, {{"after_receipt_id", after}}),
                 {{"items", rows}, {"next_after_receipt_id", next}});
}
QJsonObject automatic(QJsonObject row) {
    row["automatic"] = true;
    row["needs_resume"] = true;
    row["resume_unit"] = "U1";
    return row;
}
QJsonObject automaticTip() { return automatic(tipRow(firstTip, "")); }
// The owner closes U1. Nothing is credited before the next turn, and only the memory has the owner.
void resumes(Reviewing &review, const QJsonObject &body = closing(), qint64 main = 80000) {
    auto expected = body;
    expected["status"] = "resumed";
    require(parsed(review.post(resuming(body))) == expected, "the unit is closed");
    const int receipt = body["receipt_id"].toString().toInt();
    const auto operation = body["operation_id"].toString().toLatin1();
    cutOff(review.p.c, {{1, operation}}, receipt, main);
    auto *rules = review.p.intake->idle_rules();
    require(rules, "the wake is queued");
    const auto audits = std::get<RuleReview>(rules->review()).audits.value();
    require(audits.size() == 1 && audits[0].kind == rs::AuditKind::decision &&
                audits[0].ref == operation.toStdString() && audits[0].principal == "A" &&
                audits[0].chain->root == "rule-intake:" + std::to_string(receipt),
            "one audited decision of the owner");
}
// The server alone credits the receipt, and `closures` are its earlier units.
void credited(Providers &p, SqlRows closures, int receipt = 1) {
    require(QTest::qWaitFor([&] { return phase(p.c, receipt) == 4 && hostOf(p); }, 5000),
            "the next turn credits");
    closures.append(openUnit);
    history(p.c, closures, receipt);
    require(credits(p.c, receipt) == SqlRow{1, 1, 1, 1, 0, 0} &&
                p.c.r.inspect("SELECT unit_ref,sequence FROM subathon_rule_chain_units WHERE "
                              "receipt_id=" +
                              blob(receipt)) ==
                    SqlRows{{"U" + QByteArray::number(closures.size()), 0}},
            "one first pass");
    const auto cid = encode_contribution_id({std::uint64_t(receipt) - 1});
    require(p.c.r.inspect("SELECT c.subject_kind,c.subject_id,o.contribution_id FROM "
                          "subathon_app_claims c JOIN subathon_app_operations o "
                          "USING(operation_scope,operation_ref) WHERE o.receipt_id=" +
                          blob(receipt)) == SqlRows{{0, cid, cid}},
            "the claim names the contribution of this receipt");
}
// The tip of file M counts once, also after a restart, and nothing resumes it again.
void once(Tip &tip, const SqlRows &closures, const QJsonArray &rows = {},
          const QJsonObject &repeat = closing(), const StorageLimits &writer = limits) {
    const int receipt = repeat["receipt_id"].toString().toInt();
    for (int launch = 0; launch < 2; ++launch) {
        if (launch)
            tip.reopen(writer);
        credited(tip.p, closures, receipt);
        earned(tip.p.c, receipt, int(closures.size()) + 1);
        require(!tip.p.c.r.count("subathon_contribution_settlements WHERE policy<>1 OR reason<>1 "
                                 "OR decision_choice IS NOT NULL OR decision_ref IS NOT NULL OR "
                                 "decision_actor_ref IS NOT NULL"),
                "the label of the provider and no decision");
        listed(*tip.review, rows);
        auto other = repeat;
        other["operation_id"] = "73";
        for (const auto &body : {repeat, other})
            tip.review->refuses(resuming(body), 503, "unavailable");
    }
}

// #1986: N01 to N11 are in section 7 of http-api-contribution-review-v1.md. The read of support
// whose first automatic credit stopped, and its answer.
rv::Request asking(const QJsonValue &after = QJsonValue::Null) {
    return sent(rv::Route::list, {{"stopped_after_receipt_id", after}});
}
QJsonObject stopRow(const Pair &pair, const char *provider, const char *reason) {
    auto row = about(pair);
    row["provider"] = provider;
    row["reason"] = reason;
    return row;
}
QJsonObject stopPage(const QJsonArray &rows = {}, const QJsonValue &next = QJsonValue::Null) {
    return {{"stopped", rows}, {"next_after_receipt_id", next}};
}
// The rule host knows this stop, after `closures` attempts. Nothing is credited.
void halted(Providers &p, const std::string &reason, int closures, int receipt = 1) {
    cutOff(p.c, SqlRows(closures, rolledBack), receipt);
    require(p.c.follows(80000) && !p.c.r.count("subathon_app_effects"), "no time and no score");
    const auto *rules = hostOf(p);
    const auto held = rules->held().held.value();
    const auto item = std::ranges::find(
        held, std::optional(core::ReceiptId{std::uint64_t(receipt)}), &rs::HeldItem::receipt);
    if (reason == "capacity") // Only the turn shows it.
        return require(item == held.end(), "no item of the review");
    const bool stop = reason != "no_root_capture";
    std::optional<rs::StopCause> cause;
    if (stop)
        cause = reason == "conflict" ? rs::StopCause::conflict : rs::StopCause::writer_rollback;
    require(item != held.end() && item->cause == cause &&
                item->reason == (stop ? rs::HoldReason::automatic_attempts_stopped
                                      : rs::HoldReason::no_root_capture) &&
                rules->has_paused() == (reason == "paused"),
            "the stop is " + reason);
}
// Receipt 1 has this stop. Only the new read shows it.
void stops(Providers &p, const char *provider, const char *reason, int closures) {
    halted(p, reason, closures);
    Reviewing review(p);
    listed(review, {});
    review.refuses(resuming(), 503, "unavailable");
    review.reads(asking(), stopPage({stopRow(firstTip, provider, reason)}));
}
// Changes exactly one stored value, by hand in the running store and without a turn.
void alters(Providers &p, const QString &table, const QString &change) {
    const auto before = p.c.r.image();
    p.c.work(
        [&](auto &s) { (void)s.execute({"UPDATE subathon_" + table + " SET " + change, {}}); });
    const auto after = p.c.r.image();
    require(after.size() == before.size(), "the same tables");
    int changed = 0;
    for (std::size_t t = 0; t < after.size(); ++t) {
        require(after[t].size() == before[t].size(), "the same rows");
        for (qsizetype n = 0; n < after[t].size(); ++n)
            for (qsizetype i = 0; i < after[t][n].size(); ++i)
                changed += after[t][n][i] != before[t][n][i];
    }
    require(changed == 1, "one stored value changed");
}
// Originals of one provider, planned while the timer runs and before their first turn. No intake
// runs, so each turn is asked for.
struct Planned {
    const bool twitch;
    Providers p;
    explicit Planned(bool cheer, int cheers = 1, const StorageLimits &writer = limits,
                     const QByteArray &file = providerFile(true, false))
        : twitch(cheer), p(cheer ? file : tipFile()) {
        if (twitch) {
            p.detach();
            restart(writer);
            Cheer lane(p.c, true);
            if (!cheers) // One without its author.
                missingAuthor(lane);
            for (int n = 1; n <= cheers; ++n)
                lane.ready(n);
        } else {
            require(p.activate() && p.ack(), "connected");
            stopAfter(p, 2);
            host();
        }
    }
    void restart(const StorageLimits &writer = limits) {
        p.c.rules.reset();
        p.c.r.stop();
        p.c.launch(writer);
        host();
    }
    void host(const rs::ChainStoreLimits &chain = {}) {
        p.c.rules =
            std::make_unique<RulePorts>(*p.c.r.program, "I", "A", ProgramMilestones{}, chain);
        require(p.c.enter().status == rs::ChainRefusal::none, "the rule host runs");
    }
    void turns(std::initializer_list<Outcome> expected) {
        for (const auto outcome : expected)
            require(p.c.turn(outcome), "the outcome of the turn");
    }
    void shows(const char *reason, int closures) {
        stops(p, twitch ? "twitch" : "streamelements", reason, closures);
    }
    // The next turn credits it once, after `closures` attempts, and a restart changes nothing.
    void recovers(int closures) {
        for (const auto outcome : {Outcome::committed, Outcome::idle}) {
            if (outcome == Outcome::idle)
                restart();
            turns({outcome});
            credited(p, SqlRows(closures, rolledBack));
            twitch ? require(p.c.follows(85000), "5,000 ms more") : earned(p.c, 1, closures + 1);
            Reviewing review(p);
            listed(review, {});
            review.reads(asking(), stopPage());
        }
    }
};

// #2029 part B: "Credited support" of sqlite-refund-entitlements-v1.md. One expected row, written
// by hand. Only a tip has money, and only a readable history has what is left of it.
struct Credited {
    struct Left {
        FinancialPaymentBalance balance;
        std::optional<RefundTimeAllocation> unused_time;
        std::vector<std::int64_t> unused_units;
        std::optional<FinancialQuoteRefusal> refusal; // of all that is left
        FinancialRefundPreview all;
        std::optional<core::ReceiptMoney> offer; // the exact receipt text of all that is left
    };
    struct Money {
        core::ReceiptMoney paid;
        core::Exact value; // in EUR
        std::optional<Left> left;
    };
    Pair pair;
    rv::Kind kind;
    std::optional<std::uint64_t> amount;
    rv::Totals actual;
    bool timed = true;
    std::optional<Money> money = {};
    std::int64_t arrival = 1000;
    std::optional<core::Exact> loss = {}; // to the cap, instead of a loss that 64 bits can hold
};
const rv::Totals tipTotals{2000, 0, 3000, 2500000};
FinancialRefundPreview determined(const RefundTimerActual &actual) {
    return {FinancialPreviewStatus::determined,
            FinancialTimerProjection{{RefundTimerDisposition::applied, actual}, 0}};
}
// A tip of file M that added `added` ms and 2.5 points. `main` and `score` are requested back, and
// the timer gave back all of `main`. The timer also covers the rest.
Credited::Left left(std::int64_t position, const core::Exact &accepted, const core::Exact &rest,
                    std::int64_t added, std::int64_t main, std::int64_t score,
                    std::variant<core::ReceiptMoney, FinancialQuoteRefusal> offer) {
    Credited::Left out{{position,
                        accepted,
                        rest,
                        RefundTimeAllocation{main, 0},
                        {{1, ApplicationComponentKind::score, score}},
                        {main},
                        false},
                       RefundTimeAllocation{added - main, 0},
                       {2500000 - score},
                       {},
                       {FinancialPreviewStatus::unavailable},
                       {}};
    if (const auto *refusal = std::get_if<FinancialQuoteRefusal>(&offer))
        out.refusal = *refusal;
    else {
        out.offer = std::get<core::ReceiptMoney>(offer);
        out.all = determined({added - main});
    }
    return out;
}
// The untouched tip `pair` of EUR 4.20.
Credited untouched(const Pair &pair = firstTip, const rv::Totals &actual = tipTotals) {
    const auto all = fin::fraction(21, 5);
    return {pair,
            rv::Kind::tip,
            {},
            actual,
            true,
            Credited::Money{
                {"4.20", "EUR"},
                all,
                left(0, 0, all, actual.main_added_ms, 0, 0, core::ReceiptMoney{"42e-1", "EUR"})}};
}
void sameRow(const rv::CreditedRow &row, const Credited &expected) {
    const auto &want = expected.money;
    require(row.subject.cid == expected.pair.cid && row.subject.receipt == expected.pair.receipt &&
                row.kind == expected.kind && row.arrival_utc_ms == expected.arrival,
            "the pair, the kind and the arrival");
    require(row.amount == expected.amount && row.supporter_name == "Viewer",
            "the count of a Cheer or a gift, and the name");
    const auto &actual = expected.actual;
    require(row.actual.main_added_ms == actual.main_added_ms &&
                row.actual.debt_repaid_ms == actual.debt_repaid_ms &&
                core::Exact(row.actual.cap_loss_ms) == expected.loss.value_or(actual.cap_loss_ms) &&
                row.actual.micro_points == actual.micro_points && row.timed == expected.timed,
            "the actual effects, and whether there is any time");
    require(row.tip.has_value() == want.has_value(), "money for a tip only");
    if (!want)
        return;
    const auto &tip = *row.tip;
    using History = rv::CreditedTip::History;
    require(tip.money == want->paid && tip.comparison_money == want->value &&
                tip.comparison_currency == "EUR" &&
                tip.settlement == core::UnresolvedSettlementReason::refund_coverage_unverified,
            "the money as it came, its exact value and the label");
    require(tip.history == (want->left ? History::shown : History::unavailable) &&
                tip.refunds.has_value() == want->left.has_value(),
            "progress and offer only from a readable history");
    if (!want->left)
        return;
    const auto &got = *tip.refunds;
    const auto fields = [](const FinancialPaymentBalance &b) {
        return std::tie(b.position, b.accepted_money, b.remaining_money, b.time, b.units, b.timer,
                        b.timer_open);
    };
    require(fields(got.balance) == fields(want->left->balance),
            "position " + std::to_string(got.balance.position) + ", " +
                got.balance.remaining_money.str() + " left, and the progress");
    require(got.unused_time == want->left->unused_time &&
                got.unused_units == want->left->unused_units,
            "what is not requested back yet");
    const auto &all = want->left->all;
    require(got.refusal == want->left->refusal && got.all.status == all.status &&
                got.all.outcome == all.outcome && got.all.stop == all.stop &&
                got.all.carry == all.carry && got.offer == want->left->offer,
            "the answer for all that is left");
}
// Reads the list on the host that credited. The clocks stand still, and no read writes.
struct Credits final : CurrentSessionClock {
    Credit &c;
    std::function<RulePorts *()> host;
    int checks{}, expires{}; // the session is over from this check on
    bool pinned = true;
    char account = 'A';
    SqliteReader reader{};
    rv::Service service;
    Credits(Credit &credit, std::function<RulePorts *()> rules)
        : c(credit), host(std::move(rules)),
          service(
              {*c.r.writer, *this, reader, [this] { return pinned; }, [this] { return host(); }}) {
        require(reader.open(c.r.db) == StorageError::none, "milestone reader");
    }
    explicit Credits(Providers &p) : Credits(p.c, [&p] { return hostOf(p); }) {}
    SessionClockResolution sample_current() override {
        ++checks;
        return SessionClockSample{expires && checks >= expires ? 86'401'000 : 2000};
    }
    auto read(std::optional<std::uint64_t> after = {}) {
        checks = 0;
        const auto image = c.r.image();
        auto result = service.credited(StartRig::lookup(account), after);
        require(c.r.image() == image, "only a read");
        return result;
    }
    void fails(rv::Failure expected, std::optional<std::uint64_t> after = {}) {
        const auto result = read(after);
        const auto *failure = std::get_if<rv::Failure>(&result);
        const int got = failure ? int(*failure) : -1;
        require(got == int(expected),
                "failure " + std::to_string(got) + ", expected " + std::to_string(int(expected)));
    }
    // Exactly these rows, once and in this order, over every page. Returns the size of each page.
    std::vector<std::size_t> shows(const std::vector<Credited> &rows) {
        std::vector<std::size_t> pages;
        std::size_t seen = 0;
        std::optional<std::uint64_t> after;
        do {
            const auto result = read(after);
            const auto *page = std::get_if<1>(&result);
            require(page, "a page, not failure " +
                              std::to_string(page ? -1 : int(std::get<rv::Failure>(result))));
            for (const auto &row : page->items) {
                require(seen < rows.size(), "no further row");
                sameRow(row, rows[seen++]);
            }
            after = page->next;
            pages.push_back(page->items.size());
            require(pages.back() <= 16 && (!after || (pages.back() && seen < rows.size() &&
                                                      *after == rows[seen - 1].pair.receipt.value)),
                    "at most 16 rows, and the last receipt while more follow");
        } while (after);
        require(seen == rows.size(),
                std::to_string(seen) + " credited rows, expected " + std::to_string(rows.size()));
        return pages;
    }
    // The same list over its route (part C), as the Host calls it. A reply is never printed.
    api_negotiation::Reply sends(const QJsonValue &after = QJsonValue::Null) {
        const auto &all = rv::routes();
        const auto route = std::ranges::find(all, std::string("/api/v1/support/credited"),
                                             &protected_post::PostRoute::target);
        require(route != all.end(), "the route of credited support");
        const auto text = QJsonDocument(QJsonObject{{"after_receipt_id", after}})
                              .toJson(QJsonDocument::Compact)
                              .toStdString();
        const auto body = std::as_bytes(std::span(text));
        rv::Request request;
        require(!route->check(body) && !rv::decode(rv::Route(route - all.begin()), body, request),
                "a valid request");
        checks = 0;
        const auto image = c.r.image();
        auto reply = rv::answer({*c.r.writer, *this, reader, [this] { return pinned; },
                                 StartRig::lookup(account), request},
                                [this] { return host(); });
        require(c.r.image() == image, "only a read");
        return reply;
    }
    void replies(const QJsonArray &rows, const QJsonValue &after = QJsonValue::Null) {
        const auto reply = sends(after);
        require(reply.status == 200 &&
                    parsed(reply.body) ==
                        QJsonObject{{"items", rows}, {"next_after_receipt_id", QJsonValue::Null}},
                "the whole page over the route");
    }
    void refuses(int status, const std::string &code) {
        const auto reply = sends();
        require(reply.status == status &&
                    reply.body == R"({"code":")" + code + R"(","correlation_id":null})",
                "a closed failure over the route");
    }
};
// #2029 part C: rows of http-api-credited-support-v1.md, written by hand. Removed Main, new debt
// and unapplied Main of a timer.
QJsonObject taken(const char *removed, const char *debt = "0", const char *unapplied = "0") {
    return {{"main_removed_ms", removed},
            {"restored_ms", "0"},
            {"deficit_debt_ms", debt},
            {"unapplied_main_ms", unapplied},
            {"unapplied_restoration_ms", "0"}};
}
QJsonObject projected(const QJsonObject &timer, const char *debt = "0") {
    return {{"disposition", "applied"}, {"timer", timer}, {"time_debt_ms", debt}};
}
// Nothing of EUR 4.20 is refunded, and the timer covers the `added` ms.
QJsonObject nothingBack(const char *added) {
    return {{"position", "0"},
            {"accepted_money", ratio("0/1")},
            {"remaining_money", ratio("21/5")},
            {"time", QJsonObject{{"main_ms", "0"},
                                 {"restoration_ms", "0"},
                                 {"unused_main_ms", added},
                                 {"unused_restoration_ms", "0"}}},
            {"units", QJsonArray{QJsonObject{{"request_ordinal", "1"},
                                             {"kind", "score"},
                                             {"cumulative", "0"},
                                             {"unused", "2500000"}}}},
            {"timer", taken("0")},
            {"timer_open", false},
            {"refusal", QJsonValue::Null},
            {"status", "determined"},
            {"outcome", projected(taken(added))},
            {"stop", QJsonValue::Null},
            {"carry", QJsonValue::Null},
            {"offer", "42e-1"}};
}
// A tip of EUR 4.20 with 2.5 points. Without `refunds` its history is unavailable.
QJsonObject creditedTip(const Pair &pair, const char *added, const char *lost,
                        const std::optional<QJsonObject> &refunds) {
    QJsonObject tip{{"amount", "4.20"},
                    {"currency", "EUR"},
                    {"settlement_reason", "refund_coverage_unverified"},
                    {"comparison_currency", "EUR"},
                    {"comparison_money", ratio("21/5")},
                    {"history", refunds ? "shown" : "unavailable"}};
    if (refunds)
        tip["refunds"] = *refunds;
    auto row = about(pair);
    row["kind"] = "tip";
    row["amount"] = QJsonValue::Null;
    row["arrival_utc_ms"] = "1000";
    row["supporter_name"] = "Viewer";
    row["timed"] = true;
    row["actual"] = QJsonObject{{"main_added_ms", added},
                                {"debt_repaid_ms", "0"},
                                {"cap_loss_ms", lost},
                                {"micro_points", "2500000"}};
    row["tip"] = tip;
    return row;
}

// #2066: the rows M02 to M12 refund a tip of EUR 4.20 with many credits. File M with `scores`
// scores of 2.5 points, then `times` additions of 10 ms each, or one of 5,000, and `targets`.
QByteArray manyCredits(int scores, int times, const Targets &targets) {
    auto root = QJsonDocument::fromJson(tipFile()).object();
    auto rules = root["rules"].toObject();
    auto rule = rules["definitions"].toArray().first().toObject();
    QJsonArray actions;
    for (int i = 1; i <= scores + times; ++i) {
        const bool score = i <= scores;
        actions.append(
            QJsonObject{{"action_ref", QString("add-%1").arg(i)},
                        {"version_ref", "1"},
                        {"delta", QJsonObject{{"unit", score ? "micro_points" : "milliseconds"},
                                              {"target_ref", score ? "track" : "main"},
                                              {"fixed", score        ? "2500000"
                                                        : times == 1 ? "5000"
                                                                     : "10"}}}});
    }
    rule["actions"] = actions;
    rules["definitions"] = QJsonArray{rule};
    root["rules"] = rules;
    QJsonArray milestones;
    for (const auto target : targets)
        milestones.append(QJsonObject{{"milestone_ref", QString("m%1").arg(milestones.size() + 1)},
                                      {"target_points", QString::number(target / point)}});
    root["milestones"] = QJsonObject{{"track_ref", "track"}, {"targets", milestones}};
    return QJsonDocument(root).toJson();
}
using Storage = SqliteBundleStorageReason;
// One work of the writer. The reason of a storage refusal is taken where it is thrown.
struct Tried {
    std::optional<Storage> reason;
    SqliteWorkResult result;
    sd::IntakeRecoveryRemaining used{};
};
template <class Body> Tried tries(Providers &p, Body body) {
    using Work = sd::IntakeRecoveryWriterAccess;
    Tried out;
    out.result = qt_test_support::run_work(
        *p.c.r.writer,
        [&](auto context) {
            auto s = context.begin();
            const auto all = Work::remaining(s);
            try {
                auto value = QVariant::fromValue(body(s));
                const auto left = Work::remaining(s);
                out.used = {all.statements - left.statements, all.bound_bytes - left.bound_bytes,
                            all.result_rows - left.result_rows,
                            all.result_bytes - left.result_bytes};
                s.commit();
                return value;
            } catch (const SqliteBundleStorageFailure &e) {
                out.reason = e.reason();
                throw;
            } catch (const SqliteWorkFailure &e) {
                if (e.error() == WorkError::resource_limit)
                    out.reason = Storage::resource_limit;
                if (e.error() == WorkError::result_limit)
                    out.reason = Storage::result_limit;
                throw;
            }
        },
        10000);
    return out;
}
Targets pointsUpTo(int last) {
    Targets out;
    for (int i = 1; i <= last; ++i)
        out.push_back(i * point);
    return out;
}
// The credited tip and its refunds: the first and the second are a tenth each, the third is the
// rest. Every expected number is a product of the tenths and of the numbers in the file.
struct ManyCredits {
    const int scores, times;
    const Targets targets;
    bool whole = false; // the first refund takes all back
    Providers p;
    Tip tip;
    const std::string credit = unitOperation(1, 1).toStdString();
    std::deque<TipRefund> steps;
    int copies = 0;
    ManyCredits(int n, int m, const Targets &goals = tipTargets)
        : scores(n), times(m), targets(goals), p(manyCredits(n, m, goals)), tip(p) {
        tip.reopen(production_profile.writer);
        require(p.final(paid(), 1, Verdict::admitted), "the tip is recorded");
        const auto &rules = p.c.file.rules.data().rules;
        require(rules.size() == 1 && int(rules[0].actions.size()) == n + m, "actions of the file");
        require(phase(p.c) == 4 && credits(p.c, 1) == SqlRow{1, 1, 1, 1, 0, 0}, "one credit");
        awards(p.c, 1, n + m);
        require(p.c.r.inspect("SELECT component_kind,count(*),sum(units) FROM "
                              "subathon_app_components GROUP BY component_kind") ==
                    SqlRows{{0, m, 2000},
                            {1, m, 0},
                            {2, n, n * 2500000LL},
                            {5, m, m == 1 ? 3000 : 10 * m - 2000}},
                "the time up to the cap and all points");
        counts(0);
    }
    int tenths(int position) const { return position == 3 || (whole && position) ? 10 : position; }
    // The timer, the score and the milestones that stay reached.
    void counts(int position) {
        const auto back = tenths(position);
        require(p.c.follows(82000 - 200 * back, scores * (2500000LL - 250000 * back)),
                "the time and the points after refund " + std::to_string(position));
        const auto score = scores * 2500000LL;
        const auto count = std::ranges::count_if(targets, [&](auto goal) { return goal <= score; });
        reached(p.c, targets, {{1, score, int(count)}});
    }
    FinancialEntitlement asks(int position) const {
        const auto before = tenths(position - 1), after = tenths(position);
        const auto part = fin::fraction(after, 10);
        const ApplicationOperationKey original{"I", credit};
        auto time = fin::time(position - 1, {200 * before, 0}, {200 * after, 0}, 200 * after,
                              -200 * (after - before), 0);
        time.original = {original, scores + 1, fin::CK::main_delta};
        for (int i = 2; i <= times; ++i)
            time.additional_ordinals.push_back(scores + i);
        FinancialEntitlement all{fin::fraction(42 * before, 100),
                                 fin::fraction(42 * after, 100),
                                 part,
                                 after == 10,
                                 std::move(time),
                                 {}};
        for (int i = 1; i <= scores; ++i) {
            all.components.push_back(fin::link(fin::CK::score, i + 1, i, position - 1,
                                               250000 * before, 250000 * after, part,
                                               250000 * after, after == 10));
            all.components.back().original.operation = original;
        }
        return all;
    }
    // Records the receipt of the next refund and reads what its command names.
    TipRefund &step(int position) {
        return steps.emplace_back(p, "refund-" + std::to_string(position),
                                  core::ReceiptMoney{whole           ? "4.20"
                                                     : position == 3 ? "3.36"
                                                                     : "0.42",
                                                     "EUR"},
                                  position - 1);
    }
    auto quote(const SqliteWorkSession &s, const FinancialRefundAmount &amount) {
        const auto support = read_receipt(s, {1}).value();
        return SqliteFinancialRefundStore(s)
            .calculate({support.identity.origin, *support.original_facts.payment_reference, {1}},
                       {0}, {"4.20", "EUR"}, 8, amount)
            .value();
    }
    FinancialRefundAmount amount() const {
        if (whole)
            return AllRemainingMoney{};
        return core::ReceiptMoney{"0.42", "EUR"};
    }
    // The list and the calculations of the rest and of a tenth. Without `rest` the work of
    // recording a refund is refused at this position.
    void offers(int position, const char *rest) {
        const std::int64_t back = 200 * position, points = 250000 * position;
        const auto accepted = fin::fraction(42 * position, 100);
        using Offer = std::variant<core::ReceiptMoney, FinancialQuoteRefusal>;
        auto row =
            shown(left(position, accepted, fin::fraction(21, 5) - accepted, 2000, back, points,
                       rest ? Offer(core::ReceiptMoney{rest, "EUR"})
                            : Offer(FinancialQuoteRefusal::resource_limit)));
        auto &expected = *row.money->left;
        expected.balance.units.clear();
        for (int i = 1; i <= scores; ++i)
            expected.balance.units.push_back({i, fin::CK::score, points});
        expected.unused_units.assign(std::size_t(scores), 2500000 - points);
        Credits(p).shows({row});
        const auto image = p.c.r.image();
        for (const bool tenth : {false, true}) {
            const core::ReceiptMoney asked{tenth ? "0.42" : rest ? rest : "", "EUR"};
            std::optional<FinancialRefundQuote> got;
            p.c.work([&](auto &s) {
                got = quote(s, tenth ? FinancialRefundAmount(asked) : AllRemainingMoney{});
            });
            const auto &b = got->balance;
            require(b.position == position && b.accepted_money == accepted &&
                        b.remaining_money == expected.balance.remaining_money &&
                        b.time == expected.balance.time && b.units == expected.balance.units &&
                        b.timer == RefundTimerActual{back} && !b.timer_open,
                    "the checked balance of a calculation");
            const auto *all = std::get_if<FinancialEntitlement>(&got->proposal);
            const auto *no = std::get_if<FinancialQuoteRefusal>(&got->proposal);
            require(rest ? all && got->money == asked
                         : no && *no == FinancialQuoteRefusal::resource_limit && !got->money,
                    "a calculation says what the list says");
            const int part = tenth ? 1 : 10 - position;
            require(!all || (all->time->main_request == -200 * part &&
                             int(all->components.size()) == scores &&
                             std::ranges::all_of(all->components,
                                                 [&](const auto &link) {
                                                     return link.requested_increment ==
                                                            -250000 * part;
                                                 })),
                    "the calculated part of every credit");
        }
        require(p.c.r.image() == image, "a calculation only reads");
    }
    Credited shown(std::optional<Credited::Left> left) const {
        auto row = untouched(firstTip,
                             {2000, 0, times == 1 ? 3000 : 10 * times - 2000, scores * 2500000LL});
        row.money->left = std::move(left);
        return row;
    }
    // The refund once, or its repeat, which writes nothing.
    void records(int position, FinancialDisposition expected = FinancialDisposition::applied,
                 bool calculated = false) {
        const bool again = expected == FinancialDisposition::existing;
        auto &refund = again ? steps.at(std::size_t(position - 1)) : step(position);
        const auto all = asks(position);
        const auto image = p.c.r.image();
        const auto tried = tries(p, [&](const auto &s) {
            if (calculated)
                require(std::holds_alternative<FinancialEntitlement>(quote(s, amount()).proposal),
                        "this refund is offered");
            return stage_live_financial_refund(s, refund.command, all, refund, refund);
        });
        const auto name = "refund " + std::to_string(position);
        require(!tried.reason, name + (tried.reason == Storage::resource_limit ? ": resource_limit"
                                       : tried.reason == Storage::result_limit ? ": result_limit"
                                                                               : ": refused"));
        const auto record =
            fin::accepted(acknowledged_financial_reply(tried.result).value(), expected);
        qInfo("%d scores, %d times, %s%s%s: %lld statements, %lld rows, %lld and %lld bytes",
              scores, times, name.c_str(), again ? " again" : "",
              calculated ? " with its calculation" : "", qlonglong(tried.used.statements),
              qlonglong(tried.used.result_rows), qlonglong(tried.used.bound_bytes),
              qlonglong(tried.used.result_bytes));
        same(record, all, position);
        if (again)
            return require(p.c.r.image() == image, "a repeat writes nothing");
        counts(position);
        stored(position);
    }
    static void same(const FinancialRefundRecord &record, const FinancialEntitlement &all,
                     int position) {
        const auto &got = record.entitlement;
        const auto time = [](const GroupedRefundEntitlement &t) {
            return std::tie(t.original.operation.operation_ref, t.original.request_ordinal,
                            t.request_ordinal, t.expected_basis_position, t.previous, t.cumulative,
                            t.exact_cumulative, t.residual, t.main_request, t.restoration_request,
                            t.additional_ordinals);
        };
        const auto link = [](const ApplicationReversalLink &l) {
            return std::tie(l.request_ordinal, l.original.operation.operation_ref,
                            l.original.request_ordinal, l.original.component_kind,
                            l.expected_prior_position, l.expected_prior_cumulative, l.cumulative,
                            l.requested_increment, l.cumulative_fraction, l.exact_entitlement,
                            l.rounding_residual, l.full_refund);
        };
        require(record.payment_position == position && got.previous_money == all.previous_money &&
                    got.accepted_money == all.accepted_money && got.fraction == all.fraction &&
                    got.full == all.full && time(got.time.value()) == time(*all.time) &&
                    std::ranges::equal(got.components, all.components, {}, link, link),
                "the exact request of refund " + std::to_string(position));
        const RefundTimerOutcome applied{RefundTimerDisposition::applied,
                                         {-all.time->main_request}};
        require(record.timer == applied && !record.hold && record.milestone_observations.empty(),
                "the time is taken back, with no debt, no hold and no milestone to decide");
    }
    // Every head and every occurrence of this refund.
    void stored(int position) {
        const auto before = tenths(position - 1), after = tenths(position);
        const auto name = "refund-" + QByteArray::number(position);
        SqlRows bases, heads, links;
        for (int i = 1; i <= scores + times; ++i)
            bases.append({i, i <= scores ? 2 : 0, position, name});
        for (int i = 1; i <= scores; ++i) {
            heads.append({i, 2, position, 250000 * after, name, i + 1});
            links.append({i + 1, i, 2, position, 250000 * before, 250000 * after,
                          250000 * (before - after), int(after == 10)});
        }
        const auto inspect = [this](const char *sql) { return p.c.r.inspect(sql); };
        require(inspect("SELECT original_ordinal,kind,position,operation_ref FROM "
                        "subathon_financial_bases ORDER BY original_ordinal") == bases,
                "a financial head of every credit");
        require(inspect("SELECT original_request_ordinal,original_component_kind,basis_position,"
                        "cumulative,last_operation,last_request_ordinal FROM "
                        "subathon_app_reversal_heads ORDER BY original_request_ordinal") == heads,
                "a head of every score");
        require(p.c.r.inspect("SELECT request_ordinal,original_request_ordinal,"
                              "original_component_kind,basis_position,previous_cumulative,"
                              "cumulative,requested_increment,full_refund FROM "
                              "subathon_app_reversals WHERE operation_ref=CAST('" +
                              QString::fromLatin1(name) + "' AS BLOB) ORDER BY request_ordinal") ==
                    links,
                "one occurrence of every score");
        require(inspect("SELECT support_receipt,position FROM "
                        "subathon_financial_payment_heads") ==
                        SqlRows{{encode_receipt_uint64(1), position}} &&
                    p.c.r.count("subathon_financial_refunds") == position &&
                    !p.c.r.count("subathon_financial_resolutions"),
                "the head of the payment");
    }
    // This work ends with a rollback for this reason, and the store stays as it is.
    void refuses(const Tried &tried, Storage expected, const std::vector<SqlRows> &image) {
        require(tried.reason == expected,
                "storage reason " + std::to_string(tried.reason ? int(*tried.reason) : -1));
        require(!acknowledged_financial_reply(tried.result) &&
                    tried.result.transaction == Tx::rolled_back && p.c.r.image() == image,
                "no acknowledged refund and no change");
    }
    void refuses(TipRefund &refund, int position, Storage expected) {
        const auto image = p.c.r.image();
        const auto all = asks(position);
        refuses(tries(p,
                      [&](const auto &s) {
                          return stage_live_financial_refund(s, refund.command, all, refund,
                                                             refund);
                      }),
                expected, image);
    }
    // The next process on this store, or on a new copy of the store `from`, which is closed then.
    // The intake refuses a writer with less room, so that one has no provider.
    void restart(const QString &from = {},
                 const StorageLimits &writer = production_profile.writer) {
        tip.review.reset();
        if (p.intake)
            p.detach();
        p.c.rules.reset();
        p.c.r.stop();
        if (!from.isEmpty()) {
            p.c.r.db = from + "-" + QString::number(++copies);
            p.c.r.reads = 100; // the same entropy for every copy
            require(!QFile::exists(from + "-wal") && QFile::copy(from, p.c.r.db),
                    "a copy of the closed store");
        }
        p.c.launch(writer);
        if (writer.statements_per_batch == production_profile.writer.statements_per_batch) {
            p.opens = 0;
            p.attach();
            tip.connect();
        }
    }
    // This refund and its calculation leave 512 statements and 640 rows of one work for the command
    // that will record it (#2029, part E).
    void leavesRoom(int position) {
        auto less = production_profile.writer;
        less.statements_per_batch -= 512;
        less.result_rows -= 640;
        restart({}, less);
        records(position, FinancialDisposition::applied, true);
        restart();
    }
    void repeats() {
        restart();
        for (int position = 1; position <= int(steps.size()); ++position)
            records(position, FinancialDisposition::existing);
    }
    // Every cell of every table with its SQLite type and its exact bytes.
    std::vector<SqlRows> cells() {
        SqliteReader reader;
        require(reader.open(p.c.r.db) == StorageError::none, "reader of every cell");
        std::vector<SqlRows> out;
        for (const auto &table : p.c.r.inspect("SELECT name FROM sqlite_schema WHERE type='table' "
                                               "AND name NOT LIKE 'sqlite_%' ORDER BY name")) {
            const auto name = table[0].toString();
            QStringList columns, order;
            for (const auto &column :
                 p.c.r.inspect("SELECT name FROM pragma_table_info('" + name + "') ORDER BY cid")) {
                const auto cell = '"' + column[0].toString() + '"';
                columns += "typeof(" + cell + ")||':'||hex(" + cell + ")";
                order += QString::number(columns.size());
            }
            const auto rows = reader.read({"SELECT " + columns.join(',') + " FROM \"" + name +
                                               "\" ORDER BY " + order.join(','),
                                           {}},
                                          65536);
            require(rows.error == StorageError::none, "every cell of a table");
            out.push_back({{name}});
            out.back() += rows.rows;
        }
        return out;
    }
};

// #2029 part E: a refund that the owner reports, as review_service.hpp says. Every expected number
// is written by hand.
using Taken = std::vector<std::array<std::int64_t, 3>>; // the ordinal, kind and units of a credit
using Policy = core::RefundDeficitPolicy;
struct RefundAsk {
    std::string money, currency = "EUR", operation = "one", reason = "checked";
    std::optional<Policy> policy = Policy::StopAtZero;
    std::int64_t position = 0;
    rv::credit::Basis revision{};
    Pair pair = firstTip;
};
// The money accepted before and after a refund, and what it asks back.
struct Taking {
    core::Exact before, after, total = fin::fraction(21, 5);
    std::optional<RefundTimeAllocation> time{};
    Taken units{};
};
// From one tenth to another of a tip with 2,000 ms and `scores` credits of 2.5 points each.
Taking tenths(int from, int to, int scores = 1, const core::Exact &total = fin::fraction(21, 5)) {
    Taking out{total * from / 10, total * to / 10, total,
               RefundTimeAllocation{200 * (to - from), 0}};
    for (int i = 1; i <= scores; ++i)
        out.units.push_back({i, int(fin::CK::score), 250000 * (to - from)});
    return out;
}
// The position, the accepted and the remaining money, the requested time and points, the refusal,
// and the status, outcome, Stop and Carry of the preview.
using Projected = std::optional<FinancialTimerProjection>;
using Quote =
    std::tuple<std::int64_t, core::Exact, core::Exact, std::optional<RefundTimeAllocation>, Taken,
               std::optional<FinancialQuoteRefusal>, FinancialPreviewStatus, Projected, Projected,
               Projected>;
// The receipt, actor, reason, UTC, position, money, policy, requests, timer and debt of a report.
using Report = std::tuple<std::uint64_t, std::string, std::string, std::int64_t, std::int64_t,
                          core::ReceiptMoney, Policy, std::optional<RefundTimeAllocation>, Taken,
                          std::optional<RefundTimerOutcome>, std::int64_t>;
// An entry as a Report by "you" or "another". One of unknown origin has no name and no reason, and
// RequireReview, which no report has.
using History = std::variant<rv::Failure, std::optional<Report>>;
template <class T> struct Answered {
    std::optional<rv::Failure> failure{};
    std::optional<T> value{};
    std::optional<rv::credit::Basis> revision{};
};
struct Balances {
    std::int64_t main, score, debt = 0;
};
FinancialTimerProjection projects(const RefundTimerActual &actual, std::int64_t debt = 0,
                                  RefundTimerDisposition how = RefundTimerDisposition::applied) {
    return {{how, actual}, debt};
}
const FinancialRefundPreview noPreview{FinancialPreviewStatus::unavailable};
// The service on the store of `p`, whose first tip reached `goals` as `earned` says.
struct Reported {
    Providers &p;
    Targets goals = tipTargets;
    std::vector<Reached> earned{{1, 2500000, 2}};
    std::optional<Credits> list{};
    std::optional<SessionLookupRequest> other{}; // another session of A
    explicit Reported(Providers &providers) : p(providers) { list.emplace(p); }
    explicit Reported(ManyCredits &t) : p(t.p), goals(t.targets), list(std::in_place, t.p) {
        const auto score = t.scores * 2500000LL;
        const auto count = std::ranges::count_if(goals, [&](auto goal) { return goal <= score; });
        earned = {{1, score, int(count)}};
    }
    void reopens(const std::function<void()> &restart) {
        list.reset(); // its reader
        restart();
        list.emplace(p);
    }
    SessionLookupRequest who() const { return other ? *other : StartRig::lookup(list->account); }
    static Taken taken(const auto &units) {
        Taken out;
        for (const auto &one : units)
            out.push_back({one.request_ordinal, int(one.kind), one.units});
        return out;
    }
    Answered<Quote> preview(const RefundAsk &ask) {
        const core::ReceiptMoney money{ask.money, ask.currency};
        list->checks = 0;
        const auto result = list->service.refund_preview(who(), ask.pair, money);
        if (const auto *failure = std::get_if<rv::Failure>(&result))
            return {*failure};
        const auto &got = std::get<1>(result);
        const auto &[status, outcome, stop, carry] = got.effects;
        return {{},
                Quote{got.position, got.accepted_money, got.remaining_money, got.asked.time,
                      taken(got.asked.units), got.refusal, status, outcome, stop, carry},
                got.expected_revision};
    }
    Answered<Report> refund(const RefundAsk &ask) {
        const core::ReceiptMoney money{ask.money, ask.currency};
        list->checks = 0;
        const auto result =
            list->service.refund({who(), ask.pair, money, ask.position, ask.revision, ask.policy,
                                  ask.operation, ask.reason});
        if (const auto *failure = std::get_if<rv::Failure>(&result))
            return {*failure};
        const auto &got = std::get<1>(result);
        return {{},
                Report{got.receipt.value, got.actor_ref, got.reason, got.recorded_utc_ms,
                       got.position, got.money, got.policy, got.asked.time, taken(got.asked.units),
                       got.timer, got.time_debt_ms}};
    }
    // Gives the request that confirms this preview at `ask.position`.
    RefundAsk previews(RefundAsk ask, const Taking &t, const FinancialRefundPreview &effects,
                       std::optional<FinancialQuoteRefusal> refusal = {}) {
        const auto image = p.c.r.image();
        const auto got = preview(ask);
        require(got.value == Quote{ask.position, t.before, t.total - t.before, t.time, t.units,
                                   refusal, effects.status, effects.outcome, effects.stop,
                                   effects.carry},
                "the selected preview");
        require(got.revision.has_value() == (effects.status != noPreview.status) &&
                    p.c.r.image() == image,
                "a revision only for a possible refund, and only a read");
        ask.revision = got.revision.value_or(ask.revision);
        return ask;
    }
    RefundAsk tenth() { return previews({.money = "0.42"}, tenths(0, 1), determined({200})); }
    void unseen(const RefundAsk &ask, rv::Failure expected) {
        const auto image = p.c.r.image();
        require(preview(ask).failure == expected && p.c.r.image() == image,
                "the failure of a preview");
    }
    // Reads no store, because an uncertain end has closed it.
    void answers(const RefundAsk &ask, rv::Failure expected) {
        const auto got = refund(ask);
        require(!got.value && got.failure == expected,
                "failure " + std::to_string(got.failure ? int(*got.failure) : -1) + ", expected " +
                    std::to_string(int(expected)));
    }
    void fails(const RefundAsk &ask, rv::Failure expected) {
        const auto image = p.c.r.image();
        answers(ask, expected);
        require(p.c.r.image() == image, "a refusal writes nothing");
    }
    // The tip has receipt 1 and nothing else has any.
    Report report(const RefundAsk &ask, const Taking &t, std::optional<RefundTimerOutcome> timer,
                  std::int64_t debt = 0) const {
        const core::ReceiptMoney money{ask.money, ask.currency};
        return Report(ask.position + 2, "A", ask.reason, p.c.r.now.utc_ms, ask.position + 1, money,
                      *ask.policy, t.time, t.units, timer, debt);
    }
    Report records(const RefundAsk &ask, const Taking &t, std::optional<RefundTimerOutcome> timer,
                   const Balances &now) {
        const auto want = report(ask, t, timer, now.debt);
        require(refund(ask).value == want, "the report of this refund");
        kept(ask, t, timer, now);
        return want;
    }
    Report records(const RefundAsk &first) {
        return records(first, tenths(0, 1), projects({200}).timer, {81800, 2250000});
    }
    void repeats(const RefundAsk &ask, const Report &want) {
        const auto image = p.c.r.image();
        require(refund(ask).value == want && p.c.r.image() == image,
                "the first report again, and nothing written");
    }
    static History past(rv::Service &service, const SessionLookupRequest &who, Pair pair,
                        std::int64_t at) {
        const auto result = service.refund_history(who, pair, at);
        if (const auto *failure = std::get_if<rv::Failure>(&result))
            return *failure;
        const auto &[subject, e, resolution] = std::get<1>(result);
        require(subject.cid == pair.cid && subject.receipt == pair.receipt && !resolution,
                "this pair, and no later resolution");
        if (!e)
            return std::optional<Report>{};
        const auto &by = e->report;
        const char *actor = !by ? "" : by->actor == decltype(by->actor)::you ? "you" : "another";
        return Report{e->receipt.value,
                      actor,
                      by ? by->reason : "",
                      e->recorded_utc_ms,
                      e->position,
                      e->money,
                      by ? by->policy : Policy::RequireReview,
                      e->asked.time,
                      taken(e->asked.units),
                      e->timer,
                      e->time_debt_ms};
    }
    // At one position, zero for the latest. Answer 0 is a failure and 1 a history.
    void tells(std::int64_t at, const History &want, const Pair &pair = firstTip) {
        list->checks = 0;
        const auto image = p.c.r.image();
        const auto got = past(list->service, who(), pair, at);
        require(p.c.r.image() == image, "a history only reads");
        require(got == want, "history at " + std::to_string(at) + ": answer " +
                                 std::to_string(got.index()) + ", expected " +
                                 std::to_string(want.index()));
    }
    // What the store says about this refund, read apart from the answer.
    void kept(const RefundAsk &ask, const Taking &t, std::optional<RefundTimerOutcome> timer,
              const Balances &now) {
        std::optional<FinancialRefundRecord> found;
        p.c.work([&](auto &s) {
            const auto key = s.execute({"SELECT operation_scope,operation_ref FROM "
                                        "main.subathon_financial_refunds WHERE position=?",
                                        {qint64(ask.position + 1)}});
            require(key.size() == 1, "one row of the journal");
            found = SqliteFinancialRefundStore(s).lookup(
                {key[0][0].toByteArray().toStdString(), key[0][1].toByteArray().toStdString()});
        });
        const auto &r = found.value();
        const auto &all = r.entitlement;
        Taken units;
        for (const auto &link : all.components)
            units.push_back({link.original.request_ordinal, int(link.original.component_kind),
                             -link.requested_increment});
        std::optional<RefundTimeAllocation> time;
        if (all.time)
            time = {-all.time->main_request, all.time->restoration_request};
        require(all.previous_money == t.before && all.accepted_money == t.after &&
                    units == t.units && time == t.time && r.timer == timer && !r.hold &&
                    r.milestone_observations.empty() &&
                    r.application.after.time_debt_ms == now.debt,
                "the journal of this refund");
        const auto &who = r.command.principal;
        const auto &audit = r.command.audit;
        const auto chosen = [&](const auto &effect) {
            return !effect.deficit_policy || effect.deficit_policy == ask.policy;
        };
        require(who.kind == ApplicationPrincipalKind::account && who.installation_ref == "I" &&
                    who.principal_ref == "A" && audit.actor_ref == "A" && audit.decision_ref &&
                    audit.reason == ask.reason && !audit.envelope.document.isEmpty() &&
                    std::ranges::all_of(r.application.effects, chosen),
                "the audit and the policy");
        const auto &own = r.refund_receipt, &tip = r.support_receipt;
        const auto &arrival = own.original_arrival;
        auto facts = own.original_facts;
        require(own.id.value == std::uint64_t(ask.position + 2) && own.attempts.size() == 1 &&
                    own.attempts[0] ==
                        core::ReceiptAttempt{arrival, facts, core::ReceiptDisposition::created} &&
                    p.c.r.count("subathon_receipt_attempts WHERE receipt_id=" +
                                blob(int(ask.position + 2))) == 1 &&
                    own.identity.origin == tip.identity.origin &&
                    own.identity.identifier_namespace != tip.identity.identifier_namespace &&
                    arrival.server_timestamp_utc_ms == p.c.r.now.utc_ms &&
                    arrival.connection_ref != tip.original_arrival.connection_ref &&
                    std::exchange(facts.event_type, "") != tip.original_facts.event_type,
                "the receipt of the owner's report and its one attempt");
        core::ReceiptFacts only{};
        only.schema_version = facts.schema_version;
        only.money = {ask.money, ask.currency};
        only.payment_reference = tip.original_facts.payment_reference;
        require(facts == only, "the money and its payment, and no fact of the provider");
        require(p.c.follows(now.main, now.score, now.debt), "the head, the clock and the balances");
        reached(p.c, goals, earned);
    }
};
// File M or another one with its one credited tip.
struct OneTip {
    Providers p;
    Tip tip;
    Reported r;
    explicit OneTip(const QByteArray &file = tipFile(), const std::string &frame = paid())
        : p(file), tip(p), r(p) {
        require(p.final(frame, 1, Verdict::admitted), "the tip is recorded");
        earned(p.c);
        r.list->shows({untouched()});
    }
    void at(std::int64_t elapsed) {
        p.now = elapsed;
        p.c.r.now = {elapsed, 1000 + elapsed};
    }
};
// The report of a tenth of EUR 4.20 at this position.
Report tenthBack(int at, std::int64_t utc = 1000, const char *money = "0.42",
                 const char *reason = "checked") {
    return Report(at + 1, "you", reason, utc, at, core::ReceiptMoney{money, "EUR"},
                  Policy::StopAtZero, RefundTimeAllocation{200, 0},
                  Taken{{1, int(fin::CK::score), 250000}}, projects({200}).timer, 0);
}
// #2029 part F2: the three routes of http-api-support-refund-v1.md, as the Host calls them. Every
// expected body is written by hand, and no reply is printed.
const std::string refundPath = "/api/v1/support/refund", refundPreview = refundPath + "/preview",
                  refundHistory = refundPath + "/history";
QJsonObject with(QJsonObject fields, const QJsonObject &more) {
    for (auto i = more.begin(); i != more.end(); ++i)
        fields[i.key()] = i.value();
    return fields;
}
QJsonObject refunding(const char *amount, const char *currency = "EUR",
                      const Pair &pair = firstTip) {
    return with(about(pair), {{"amount", amount}, {"currency", currency}});
}
// Time and points of the one score, or neither for a tip that earned nothing.
QJsonObject takesBack(const char *ms, const char *points) {
    return {{"time", QJsonObject{{"main_ms", ms}, {"restoration_ms", "0"}}},
            {"units", QJsonArray{QJsonObject{
                          {"request_ordinal", "1"}, {"kind", "score"}, {"units", points}}}}};
}
const QJsonObject takesNothing{{"time", QJsonValue::Null}, {"units", QJsonArray{}}};
// The report of `ask` as the first refund. `more` has what differs from a confirmation at 1000.
QJsonObject refundEntry(const QJsonObject &ask, const QJsonObject &asked, const QJsonValue &timer,
                        const QJsonObject &more = {}) {
    static const auto first = parsed(R"({"position":"1","refund_receipt_id":"2",
"recorded_utc_ms":"1000","source":"owner_report","actor":"you","reason":"checked",
"policy":"stop_at_zero","disposition":"applied","time_debt_ms":"0"})");
    return with(with(with(ask, first), {{"asked", asked}, {"timer", timer}}), more);
}
QJsonObject failed(const char *code) {
    return {{"code", code}, {"correlation_id", QJsonValue::Null}};
}
// #1677: an Accept among several previews, and its expected row. Without an award it is held for
// its value. Of two tips of file M the first has the award suppressed(), the second this one.
const std::string severalPreviews = "/api/v1/review/previews";
QJsonObject accepting(const Pair &pair, const QJsonObject &choices = {}) {
    return with(with(about(pair), {{"intent", "accept"}}), choices);
}
QJsonObject secondAward() {
    return parsed(R"({"main_added_ms":"0","debt_repaid_ms":"0","cap_loss_ms":"5000",
"micro_points":"2500000","track_ref":"747261636b","crossings":[
{"milestone_ref":"6d33","target_micro_points":"4000000"}]})");
}
QJsonObject rowFor(const Pair &pair, const QJsonValue &award, const QJsonObject &shown = {}) {
    const bool ready = award.isObject();
    auto row = Reviewing::undecided(pair, accept, ready ? "ready" : "held",
                                    names(ready ? "" : "valuation"));
    row["award"] = award;
    row["expected_revision"] = QJsonValue::Null;
    if (!shown.isEmpty())
        row["conversion"] = shown;
    return row;
}
struct Posted {
    Reported &r;
    api_negotiation::Reply sends(const std::string &path, const QJsonObject &body) {
        const auto &all = rv::routes();
        const auto route = std::ranges::find(all, path, &protected_post::PostRoute::target);
        require(route != all.end(), "the route " + path);
        const auto text = QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
        const auto bytes = std::as_bytes(std::span(text));
        rv::Request request;
        require(!route->check(bytes) && !rv::decode(rv::Route(route - all.begin()), bytes, request),
                "a valid request");
        auto &list = *r.list;
        list.checks = 0;
        return rv::answer(
            {*r.p.c.r.writer, list, list.reader, [&] { return list.pinned; }, r.who(), request},
            [&] { return list.host(); });
    }
    // Reads no store, because an uncertain end has closed it.
    QJsonObject answers(const std::string &path, const QJsonObject &body, int status = 200) {
        static const std::vector<api_negotiation::Header> headers{
            {"Cache-Control", "no-store"},
            {"Content-Type", "application/json"},
            {"X-Content-Type-Options", "nosniff"}};
        const auto reply = sends(path, body);
        require(reply.status == status && reply.headers == headers,
                "status " + std::to_string(reply.status) + ", expected " + std::to_string(status));
        return parsed(reply.body);
    }
    // The whole body of a read, a refusal or a repeat.
    void reads(const std::string &path, const QJsonObject &body, const QJsonObject &expected,
               int status = 200) {
        const auto image = r.p.c.r.image();
        require(answers(path, body, status) == expected && r.p.c.r.image() == image,
                "the whole body, and nothing written");
    }
    void refuses(const std::string &path, const QJsonObject &body, int status, const char *code) {
        reads(path, body, failed(code), status);
    }
    // #1677: these whole rows, twice, where a ready one gets its opaque revision from the reply.
    // Gives the revisions of the ready rows.
    std::vector<QByteArray> previews(const QJsonArray &items, QJsonArray rows) {
        static const QRegularExpression form("\\A[0-9a-f]{64}\\z");
        const auto image = r.p.c.r.image();
        const QJsonObject body{{"items", items}};
        const auto reply = answers(severalPreviews, body);
        const auto got = reply["items"].toArray();
        require(got.size() == rows.size() && r.p.c.r.image() == image,
                "one row for each, only a read");
        std::vector<QByteArray> revisions;
        for (qsizetype i = 0; i < rows.size(); ++i) {
            auto row = rows[i].toObject();
            if (row["status"] != "ready")
                continue;
            const auto revision = got[i].toObject()["expected_revision"].toString();
            require(form.match(revision).hasMatch(), "a revision");
            row["expected_revision"] = revision;
            rows[i] = row;
            revisions.push_back(revision.toLatin1());
        }
        reads(severalPreviews, body, {{"items", rows}});
        return revisions;
    }
    // The first refund of a tip. `shown` has what differs from a refused one of EUR 4.20, and the
    // answer confirms it by operation 01.
    QJsonObject previews(const QJsonObject &ask, const QJsonObject &shown) {
        static const auto refused = parsed(R"({"position":"0","asked":null,"refusal":null,
"accepted_money":{"numerator":"0","denominator":"1"},"remaining_money":{"numerator":"21",
"denominator":"5"},"status":"unavailable","outcome":null,"stop":null,"carry":null})");
        static const QRegularExpression form("\\A[0-9a-f]{64}\\z");
        const auto image = r.p.c.r.image();
        const auto got = answers(refundPreview, ask);
        const QJsonObject revision{{"expected_revision", got["expected_revision"]}};
        require(got == with(with(with(ask, refused), shown), revision) && r.p.c.r.image() == image,
                "the whole preview, and nothing written");
        require(got["status"] == "unavailable"
                    ? got["expected_revision"].isNull()
                    : form.match(got["expected_revision"].toString()).hasMatch(),
                "a revision only for a possible refund");
        static const auto first = parsed(R"({"position":"0","operation_id":"01","reason":"checked",
"policy":"stop_at_zero"})");
        return with(with(ask, first), revision);
    }
    QJsonObject offers(const QJsonObject &ask, const QJsonObject &asked, const char *ms) {
        return previews(
            ask, {{"asked", asked}, {"status", "determined"}, {"outcome", projected(taken(ms))}});
    }
    void records(const QJsonObject &body, const QJsonObject &entry) {
        require(answers(refundPath, body) == QJsonObject{{"operation_id", "01"}, {"entry", entry}},
                "the whole report");
    }
    void repeats(const QJsonObject &body, const QJsonObject &entry) {
        reads(refundPath, body, {{"operation_id", "01"}, {"entry", entry}});
    }
    void tells(const char *at, const QJsonValue &entry, const Pair &pair = firstTip) {
        reads(refundHistory, with(about(pair), {{"position", at}}),
              {{"entry", entry}, {"resolution", QJsonValue::Null}});
    }
};
// A tip of EUR 4.19 that earned nothing and the confirmation of one cent. Since its preview the
// stored result of the tip is damaged, which only the recording finds.
struct Damaged {
    Providers p{tipFile()};
    Tip tip{p};
    Reported r{p};
    Posted over{r};
    QJsonObject confirmed;
    Damaged() {
        require(p.final(paid("one", "success", "EUR", "4.19"), 1, Verdict::admitted), "a tip");
        unpaid(p.c, 1);
        confirmed = over.previews(refunding("0.01"), {{"remaining_money", ratio("419/100")},
                                                      {"asked", takesNothing},
                                                      {"status", "determined"}});
        alters(p, "app_results",
               "component_count=1 WHERE component_count=0 AND operation_ref=CAST('" +
                   QString::fromLatin1(unitOperation(1, 1)) + "' AS BLOB)");
    }
};
qint64 refundCount(Providers &p) { return p.c.r.count("subathon_financial_refunds"); }
// 64 milestones, of which a tip with 10 scores reaches the first three.
Targets farGoals() {
    Targets goals{point, 2 * point, 4 * point};
    for (int i = 26; i <= 86; ++i)
        goals.push_back(i * point);
    return goals;
}
// The whole refund or two of a tenth, and each again in the next process.
void refunds(ManyCredits &t, bool whole) {
    Reported r(t);
    std::vector<std::pair<RefundAsk, Report>> done;
    const int size = whole ? 10 : 1;
    for (int i = 0; i < (whole ? 1 : 2); ++i) {
        const auto part = tenths(size * i, size * (i + 1), t.scores);
        RefundAsk ask{.money = whole ? "42e-1" : "0.42", .position = i};
        ask.operation += char('1' + i);
        ask = r.previews(ask, part, determined({200 * size}));
        const auto back = size * (i + 1);
        done.emplace_back(ask,
                          r.records(ask, part, projects({200 * size}).timer,
                                    {82000 - 200 * back, t.scores * (2500000LL - 250000 * back)}));
    }
    r.reopens([&] { t.restart(); });
    for (const auto &[ask, report] : done)
        r.repeats(ask, report);
}

// #1690: the first Cheer is credited, so the clock reads its head again at its next step. Then one
// support event waits in the Qt event loop, as a delivery of either provider does.
struct Waiting {
    using Originals = std::vector<std::pair<std::string, std::int64_t>>;
    QObject here;
    Providers p{true, true};
    explicit Waiting(std::function<void()> turn = {}) {
        if (turn) { // called on the Qt thread whenever a lane asks for its permission
            p.policy.broadcaster = [this, turn] {
                turn();
                return p.broadcaster;
            };
            p.detach();
            p.attach();
        }
        require(p.welcome() && p.ack(), "both lanes connected");
        cheer("m1");
        p.now = 500;
    }
    void credited() {
        p.drive();
        require(p.c.follows(85000) && p.c.r.wake, "the first Cheer is credited");
    }
    void cheer(std::string id) {
        p.event(ws::Text{
            1, notification("channel.cheer", R"("is_anonymous":false,"bits":250)", std::move(id))});
    }
    void post(bool twitch) {
        if (twitch)
            return cheer("m2");
        QMetaObject::invokeMethod(
            &here, [this] { p.astroSink(ws::Text{p.connection, tip()}); }, Qt::QueuedConnection);
    }
    bool wake() {
        auto armed = std::exchange(p.c.r.wake, {});
        if (armed)
            armed();
        return bool(armed);
    }
    // Each expected receipt in its order, as (id of the source, first arrival), with one entry.
    void kept(const Originals &expected) {
        p.drive();
        Originals found;
        p.c.work([&](auto &s) {
            for (std::uint64_t id = 1; auto r = read_receipt(s, {id}); ++id)
                found.emplace_back(r->identity.opaque_id,
                                   r->original_arrival.server_timestamp_utc_ms);
        });
        require(found == expected, "every event is kept once, as it arrived");
        require(p.c.r.count("subathon_intake_entries") == std::ssize(expected), "one entry each");
    }
    void once(bool twitch, std::int64_t main) {
        kept({{"m1", 1000}, {twitch ? "m2" : "one", 1500}});
        require(p.c.follows(main), "the timer after the event");
        if (twitch)
            return;
        auto lane = p.intake->status().astro.value();
        require(lane.completions == 1 && lane.terminal &&
                    lane.terminal->verdict == Verdict::admitted &&
                    p.c.r.count("subathon_contributions") == 2 &&
                    p.c.r.count("subathon_app_effects") == 1,
                "the tip has custody, and no rule rewards it");
    }
    std::optional<core::TimerClockStep> heartbeat() {
        auto slot = awaitResult<sd::LiveReadOutcome>([&](auto done) {
            require(sd::LiveClockStore::read(*p.c.r.writer, done) == StorageError::none, "slot");
        });
        return slot.cut.value().heartbeat;
    }
};
// #1692: the first Cheer (85,000 at 0) is credited and the clock has adopted its head. The wake at
// 1,000 finds the writer's queue full, so the clock's read is refused and tried again.
struct Retrying : Waiting {
    Retrying() {
        credited();
        auto &program = *p.c.r.program;
        require(std::holds_alternative<sd::LiveCut>(program.project(p.c.head())), "head adopted");
        refuse(1000);
    }
    void at(std::int64_t ms) {
        p.now = ms;
        p.c.r.now = {ms, 1000 + ms};
    }
    void refuse(std::int64_t ms) {
        at(ms);
        auto &r = p.c.r;
        int admitted = 0, done = 0;
        auto last = StorageError::none;
        while ((last = r.writer->enqueue_work([](SqliteWorkContext) -> QVariant { return {}; },
                                              [&](SqliteWorkResult) { ++done; })) ==
               StorageError::none)
            ++admitted;
        const bool woken = wake(), available = !r.program->unavailable(), armed = bool(r.wake);
        require(QTest::qWaitFor([&] { return done == admitted; }, 10000), "the queue drains");
        require(last == StorageError::queue_full && woken, "the wake meets a full queue");
        require(available, "the clock runs on");
        require(armed, "the clock tries again");
    }
    bool fire(std::int64_t ms) {
        p.now = ms;
        return p.c.r.fire({ms, 1000 + ms});
    }
    // The successful read writes nothing; the due wake after it stores `main`.
    void recovers(std::int64_t ms, std::int64_t elapsed, std::int64_t main) {
        require(fire(ms) && !heartbeat() && !p.c.r.program->unavailable(), "the read only");
        require(fire(ms), "the due wake");
        auto beat = heartbeat();
        require(beat && beat->elapsed_ms == elapsed, "one checkpoint at its actual time");
        require(p.c.r.inspect("SELECT main_ms FROM subathon_clock_checkpoint") ==
                    SqlRows{{qlonglong(main)}},
                "the time that is left");
    }
    // `credits` Cheers of 5,000 each, `tips` that no rule rewards, and nothing twice.
    void credited(const Originals &receipts, int credits, std::int64_t head, int tips = 0) {
        kept(receipts);
        require(p.c.r.count("subathon_contributions") == credits + tips &&
                    p.c.r.count("subathon_app_effects") == credits &&
                    p.c.head().timer.main_remaining_ms == head,
                "every Cheer is credited once");
    }
    using Waiting::credited;
};
// #1924: an event with StreamElements alone, its drained intake and a stored active Twitch grant.
// The expected rows are written here from the issue, never from the program.
QByteArray integer(qint64 value) {
    QByteArray bytes(8, '\0');
    qToBigEndian(value, bytes.data());
    return bytes;
}
using Rows = QList<QStringList>;
QStringList plain(const SqlRow &row) {
    QStringList out;
    for (const auto &value : row)
        if (value.isNull())
            out += "NULL";
        else if (value.typeId() == QMetaType::Type::QByteArray)
            out += "X" + QString::fromLatin1(value.toByteArray().toHex());
        else
            out += value.toString();
    return out;
}
struct Stored {
    Rows policies, members, sources, operations;
    bool operator==(const Stored &) const = default;
};
struct Joining {
    using Status = ci::IntakeStatus;
    credential_test_support::KeyFixture folder;
    std::optional<CredentialKey> key;
    Providers p;
    LaneSet old;
    QByteArray grant; // the operation that gave the owner the permissions

    explicit Joining(const QByteArray &file = tipFile(), bool linked = false)
        : p(file, linked ? 2 : 1, !linked, true) {
        const auto path = folder.file();
        folder.write(path);
        key.emplace(std::get<CredentialKey>(credential_test_support::provision_path(path)));
        grant = p.c.r
                    .inspect("SELECT operation_ref FROM subathon_identity_security_audit WHERE "
                             "category='owner_permissions_provisioned'")
                    .at(0)
                    .at(0)
                    .toByteArray();
        p.c.work([&](auto &s) { link(s, 1); });
        p.policy.key = &*key;
        require(p.activate() && p.ack(), "the event runs");
        old = p.intake->status().lanes.value();
        require(linked || stored() == before(), "StreamElements alone, and activated");
        p.broadcaster = "1001";
    }
    ~Joining() {
        if (p.intake) // it borrows the key
            p.detach();
    }
    // The active grant of user 1001.
    void link(const SqliteWorkSession &s, std::uint64_t generation) {
        const std::vector<unsigned char> placeholder(12, 'a');
        const auto token = [&] { return twitch::SecretBytes::copy_of(placeholder); };
        const auto bytes =
            twitch::encode_record(twitch::GrantRecord{twitch::GrantRole::broadcaster,
                                                      twitch::GrantRecordState::active,
                                                      twitch::RecordReason::none,
                                                      generation,
                                                      "client",
                                                      "1001",
                                                      "streamer",
                                                      token(),
                                                      token(),
                                                      1,
                                                      {}});
        const auto put = CredentialRepository(s, *key).stage_put({"I", ConnectorProvider::twitch,
                                                                  "twitch", InstallationSubject{},
                                                                  "twitch.grant.broadcaster"},
                                                                 bytes.bytes());
        require(std::holds_alternative<CredentialStaged>(put), "the grant is stored");
    }
    ci::StartupOutcome join(ci::StartupFaults faults = {}, std::uint64_t generation = 1) {
        return awaitResult<ci::StartupOutcome>([&](auto done) {
            require(Intake::join(*p.c.r.program, p.policy, old, {"1001", generation}, done,
                                 std::move(faults)) == StorageError::none,
                    "the join is queued");
        });
    }
    // No status: the result of the commit is unknown or it did not happen.
    static void answers(const ci::StartupOutcome &out, std::optional<Status> expected) {
        const auto got = out.result ? std::optional(out.result->status) : std::nullopt;
        const auto name = [](std::optional<Status> status) {
            return !status                           ? std::string("no result")
                   : status == Status::invalid_input ? std::string("invalid_input")
                                                     : "status " + std::to_string(int(*status));
        };
        require(got == expected, "the join answers " + name(got) + ", expected " + name(expected));
        require(out.admission == StorageError::none, "admitted");
        const bool joined = expected == Status::committed || expected == Status::exact_replay;
        require(joined == (out.result && out.result->projection), "a projection only of a success");
        if (!joined)
            return;
        const auto &shown = *out.result->projection;
        require(out.work && out.work->transaction == Tx::committed && shown.policy_head == 3 &&
                    shown.members.size() == 2 && shown.sources.size() == 2 &&
                    shown.operations.size() == 2,
                "revision 3 of both");
        for (const auto &source : shown.sources) {
            const bool tw = source.scope == twitchScope;
            const ci::Fence fence{2, tw ? 2 : 3, 3, lane(source.scope) + ".live"};
            require((tw || source.scope == astroScope) && source.fence == fence &&
                        source.state == 1 && source.cut == cut({source.scope, fence, {}}) &&
                        !source.frontier,
                    "a live source with its first cut");
        }
        require(shown.sources[0].scope != shown.sources[1].scope, "two different sources");
    }

    static QByteArray lane(const ci::Scope &s) { return s.provider + "." + s.stream; }
    static SqlRow scoped(const ci::Scope &s) { return {s.provider, s.account, s.stream}; }
    // The permission of the owner for one action (register 0, activate 1, enroll 4).
    QByteArray decision(const ci::Scope &s, int action) const {
        return QCryptographicHash::hash(framed(s.installation) + framed(s.provider) +
                                            framed(s.account) + framed(s.stream) +
                                            framed(QByteArray::fromStdString(p.c.file.file_ref)) +
                                            framed(grant) + char(action),
                                        QCryptographicHash::Sha256)
            .toHex();
    }
    QStringList policy(int revision, const QByteArray &decision) const {
        return plain({QByteArray("I"), revision,
                      framed("review") + framed("providers.v1") + framed(decision)});
    }
    static QStringList member(int revision, const ci::Scope &s) {
        const auto l = lane(s);
        return plain(
            SqlRow{s.installation, revision} + scoped(s) +
            SqlRow{QByteArray("individual"), QByteArray("main"), l, 1,
                   framed(l) + framed("A") + framed(l + ".v1") + framed(l + ".positionless.v1")});
    }
    static QStringList source(const ci::Scope &s, int revision, int policy) {
        const auto live = lane(s) + ".live";
        return plain(SqlRow{s.installation} + scoped(s) +
                     SqlRow{2, live, revision, policy, 1, cut({s, {2, revision, policy, live}, {}}),
                            QVariant{}, lane(s) + ".positionless.v1"});
    }
    static QByteArray head(const ci::Scope &s, int revision, int policy) {
        return framed(s.installation) + framed(s.provider) + framed(s.account) + framed(s.stream) +
               integer(2) + integer(revision) + integer(policy) + framed(lane(s) + ".live") +
               char(0);
    }
    Stored stored() {
        const auto read = [&](const char *table, const char *order) {
            Rows rows;
            for (const auto &row : p.c.r.inspect(QString("SELECT * FROM subathon_intake_%1 ORDER "
                                                         "BY %2")
                                                     .arg(table, order)))
                rows += plain(row);
            return rows;
        };
        return {read("policies", "revision"), read("members", "policy_revision,provider"),
                read("sources", "provider"), read("operations", "provider,operation_ref")};
    }
    // Old. Its one activation is a shipped record, so it is only named here.
    Stored before() {
        auto operations = stored().operations;
        require(operations.size() == 1 &&
                    operations[0][1] == "X" + QByteArray("streamelements.astro.activation").toHex(),
                "one activation");
        return {{policy(1, decision(astroScope, 0)), policy(2, decision(astroScope, 1))},
                {member(1, astroScope), member(2, astroScope)},
                {source(astroScope, 2, 2)},
                operations};
    }
    // New: Old with revision 3, both live sources and the evidence of the join.
    Stored after() {
        auto rows = stored().operations;
        const auto activation = rows.isEmpty() ? QStringList{} : rows[0];
        const auto permit = decision(twitchScope, 4);
        const QByteArray live = "twitch.eventsub.live";
        const auto intent = "TJ1" + head(astroScope, 2, 2) + head(astroScope, 3, 3) +
                            head(twitchScope, 2, 3) + framed("twitch.eventsub.positionless.v1") +
                            framed(permit) + framed("twitch.eventsub.first-connect.v1");
        return {{policy(1, decision(astroScope, 0)), policy(2, decision(astroScope, 1)),
                 policy(3, permit)},
                {member(1, astroScope), member(2, astroScope), member(3, astroScope),
                 member(3, twitchScope)},
                {source(astroScope, 3, 3), source(twitchScope, 2, 3)},
                {activation, plain(SqlRow{QByteArray("I"), QByteArray("twitch.eventsub.join")} +
                                   scoped(twitchScope) +
                                   SqlRow{2, 3, QVariant{}, 2, live, 1, intent, QVariant{}, 1, 0, 1,
                                          QVariant{}, cut({twitchScope, {2, 2, 3, live}, {}})})}};
    }
    // `kept` is the state before the join, whose activation must stay as it was.
    void joined(const Stored &kept) {
        const auto now = stored();
        require(now == after() && now.operations[0] == kept.operations[0], "exactly New is stored");
    }
    void commits() {
        const auto kept = stored();
        answers(join(), Status::committed);
        joined(kept);
    }
    // Repeats the stored join. The live user changes after its admission, before Qt goes on.
    void denies(std::optional<std::string> user) {
        const auto image = p.c.r.image();
        const auto out = awaitResult<ci::StartupOutcome>([&](auto done) {
            require(Intake::join(*p.c.r.program, p.policy, old, {"1001", 1}, done) ==
                        StorageError::none,
                    "the join is queued");
            p.broadcaster = user;
        });
        answers(out, Status::denied);
        require(p.c.r.image() == image && p.opens == 1, "nothing is written or opened");
    }
    void refuses(Status status) {
        const auto image = p.c.r.image();
        answers(join(), status);
        require(p.c.r.image() == image, "nothing is written");
    }
    // The next process of the server with both providers, or before the join with one.
    void relaunch(int providers = 2) {
        p.selected = providers;
        p.creates = 0;
        p.relaunch();
    }
    // The next process on a store whose policy 1 carries the document of policy 2, so the decision
    // of the activation stands in place of that of the registration. Nothing else is damaged.
    Stored loseRegistration(int providers) {
        auto expected = stored();
        expected.policies[0][2] = expected.policies[1][2];
        p.selected = providers;
        p.relaunch({"UPDATE subathon_intake_policies SET document=(SELECT document FROM "
                    "subathon_intake_policies WHERE revision=2) WHERE revision=1"});
        require(stored() == expected, "only the document of policy 1 is damaged");
        return expected;
    }
    void connects() { require(p.welcome() && p.ack() && p.opens == 2, "both connect once"); }
    // The plan of the tip, as in T13. The credit stores further plans.
    SqlRows plan() {
        return p.c.r.inspect("SELECT * FROM subathon_plan_revisions WHERE plan_ref="
                             "CAST('rule-intake:1/plan' AS BLOB)");
    }
    // The one tip of 4.20 EUR, credited once with its captured identity and one plan.
    void credited() {
        earned(p.c);
        p.c.work([](auto &s) {
            const auto kept = read_receipt(s, {1}).value();
            const auto &facts = kept.original_facts;
            require(kept.identity.opaque_id == "one" &&
                        facts.money == core::ReceiptMoney{"4.20", "EUR"} &&
                        facts.payment_reference ==
                            core::ReceiptLinkReference{"streamelements.transaction", "paid-one"},
                    "the captured identity");
        });
        require(p.c.r.count("subathon_receipts") == 1 &&
                    p.c.r.count("subathon_contributions") == 1 && plan().size() == 1,
                "one of each");
    }
    // The committed steps of T13, with a tip that the join must not overtake.
    void interrupted(int steps) {
        stopAfter(p, steps);
        require(phase(p.c) == steps && p.c.r.count("subathon_receipts") == 1 &&
                    p.c.r.count("subathon_contributions") == (steps ? 1 : 0) &&
                    p.c.r.count("subathon_plan_revisions") == (steps == 2 ? 1 : 0),
                "stopped at the step");
    }
    void busy(int steps) {
        interrupted(steps);
        const QString cid = "SELECT contribution_id FROM subathon_rule_intake";
        const auto first = p.c.r.inspect(cid);
        refuses(Status::busy);
        require(stored() == before(), "Old");
        relaunch(1);
        require(p.activate() && (!steps || p.c.r.inspect(cid) == first), "the same contribution");
        credited();
        p.detach();
        commits();
        credited();
    }
};
// #1944: the one tip under the changed rules `less` of live_arrival_cases.hpp.
void earnedLess(Credit &c) {
    require(phase(c) == 4 && c.follows(81000, 1000000), "81,000 ms left and 1 point");
    awards(c, 1, 2);
    require(components(c, 1) == SqlRows{{0, 1000}, {1, 0}, {2, 1000000}, {5, 0}},
            "the whole time and the point");
    reached(c, tipTargets, {{1, 1000000, 1}});
}
live_arrival::Source astroSource(const Providers &p, qint64 utc = 1000) {
    return {"astro-" + QByteArray::number(qulonglong(p.connection)), utc};
}
const QByteArray digits = '1' + QByteArray(599, '0');
// The counts of one credited Cheer.
bool oneCheer(Credit &c, std::int64_t main) {
    return c.follows(main) && c.r.count("subathon_app_effects") == 1 &&
           c.r.count("subathon_app_operations") == 1 && c.r.count("subathon_contributions") == 1;
}
void lanes() {
    QTest::addColumn<bool>("twitch");
    QTest::newRow("twitch") << true;
    QTest::newRow("astro") << false;
}
} // namespace

class IntakeTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void C02a_exact_cohort() {
        row([] {
            Providers p(true, true, {}, true);
            auto pending = p.drive();
            QVERIFY(pending.state == IntakeState::waiting && !p.opens &&
                    !p.c.r.count("subathon_intake_sources"));
            p.broadcaster = "1001";
            QVERIFY(admittedBoth(p));
            auto set = *p.intake->status().lanes;
            IntakeAuthority auth(p.c.r.db, p.policy, p.c.file, set);
            auto allowed = [&](ci::Action action, ci::Scope scope) {
                auto value = auth.current(action, scope);
                auto decision = std::get_if<ci::Authorization>(&value);
                return decision && *decision == ci::Authorization::allowed;
            };
            QVERIFY(allowed(ci::Action::live, twitchScope) &&
                    allowed(ci::Action::resume, astroScope));
            auto other = astroScope;
            other.installation = "other";
            QVERIFY(!allowed(ci::Action::live, other));
            other = astroScope;
            other.account = "room-2";
            QVERIFY(!allowed(ci::Action::resume, other));
            QVERIFY(!allowed(ci::Action::gap, twitchScope) &&
                    !allowed(ci::Action::import, astroScope));
            p.c.work([](auto &s) {
                (void)s.execute({"UPDATE subathon_accounts SET application_access_enabled=0 "
                                 "WHERE account_ref=X'41'",
                                 {}});
            });
            QVERIFY(!allowed(ci::Action::live, twitchScope) &&
                    !allowed(ci::Action::resume, astroScope));
        });
    }
    void C02b_changed_broadcaster() {
        row([] {
            Providers p(tipFile(true), 2);
            QVERIFY(p.activate() && p.intake->status().lanes->twitch && p.ack());
            auto old = p.intake->status().lanes->twitch->active;
            p.broadcaster = "1002";
            QCOMPARE(p.drive().state, IntakeState::committed);
            QCOMPARE(p.opens.load(), 2);
            QVERIFY(receive(p, old, cheer()).state == IntakeState::refused);
            QVERIFY(!p.c.r.count("subathon_receipts") && p.c.follows(80000));
            QVERIFY(p.final(paid(), 1, Verdict::admitted) && p.final(paid(), 2, Verdict::retry));
            onlyTip(p);
            QCOMPARE(p.opens.load(), 2);
        });
    }
    void C02c_substituted_proof() {
        row([] {
            Providers p(true, true);
            QVERIFY(p.activate() && p.intake->status().lanes->astro);
            auto lanes = *p.intake->status().lanes;
            auto item = cheer();
            auto unproved = [&](const ci::Selection &s) {
                auto value = p.intake->validate(s, item);
                auto proof = std::get_if<Proof>(&value);
                return proof && *proof == Proof::unproved;
            };
            const auto tipProof = [&](const ci::Selection &s, const ci::Item &i) {
                return std::get<Proof>(p.intake->validate(s, i));
            };
            const auto tips = lanes.astro->source;
            const auto old = Forward{}.parse(tip());
            auto live = old;
            live.normalized = "streamelements.astro.tip.v2";
            live.disjointness_proof = "streamelements.astro:channel.tips.v1";
            QCOMPARE(tipProof(tips, live), Proof::proved);
            QCOMPARE(tipProof(tips, old), Proof::unproved);
            QCOMPARE(tipProof(lanes.twitch->active, live), Proof::unproved);
            auto elsewhere = tips;
            elsewhere.scope.account = "room-2";
            QCOMPARE(tipProof(elsewhere, live), Proof::unproved);
            elsewhere = tips;
            elsewhere.fence.generation = "other";
            QCOMPARE(tipProof(elsewhere, live), Proof::unproved);
            live.disjointness_proof = "twitch.eventsub:channel.cheer.v1";
            QCOMPARE(tipProof(tips, live), Proof::unproved);
            QVERIFY(unproved(lanes.astro->source));
            auto wrong = lanes.twitch->active;
            wrong.profile = lanes.astro->source.profile;
            QVERIFY(unproved(wrong));
            item.disjointness_proof = "twitch.eventsub:channel.subscribe.v1";
            QVERIFY(unproved(lanes.twitch->active));
            receive(p, lanes.twitch->active, item);
            p.drive();
            QVERIFY(!p.c.r.count("subathon_contributions") && p.c.follows(80000));
        });
    }
    void C02d_old_selection() {
        row([] {
            Providers p(true, false);
            QVERIFY(p.activate() && p.intake->status().lanes->twitch);
            auto old = p.intake->status().lanes->twitch->active;
            old.fence.generation =
                p.intake->status().lanes->configuration.lanes.front().enrollment_generation;
            --old.fence.revision;
            auto out = receive(p, old, cheer());
            QVERIFY(out.intake && out.intake->result &&
                    out.intake->result->status == ci::IntakeStatus::stale);
            QVERIFY(!p.c.r.count("subathon_receipts") && p.c.follows(80000));
        });
    }
    void C04a_unknown_tier() {
        row([] {
            Providers p(
                true, false,
                R"({"kind":"subscription","condition":[{"text":{"field":"subscription_tier","op":"equal","value":"1000"}}]})");
            QVERIFY(p.welcome());
            p.event(ws::Text{
                1, notification("channel.subscribe", R"("tier":"other","is_gift":false)")});
            p.drive();
            QVERIFY(p.c.r.count("subathon_receipts") == 1 && !p.c.r.count("subathon_app_effects") &&
                    p.c.follows(80000));
            auto rows = p.c.r.inspect("SELECT input,provenance FROM subathon_intake_entries");
            QCOMPARE(rows.size(), 1);
            auto input = es::rule_input(rows.front()[0].toByteArray().toStdString());
            auto facts = std::get_if<es::RuleInput>(&input);
            QVERIFY(facts && std::ranges::none_of(facts->facts, [](const auto &fact) {
                        auto text = std::get_if<core::RuleText>(&fact);
                        return text && text->field == core::RuleTextField::subscription_tier;
                    }));
            auto kept = ci::owner::decode_capture(rows.front()[1].toByteArray());
            QVERIFY(kept && kept->item.evidence == core::PaymentEvidence::not_applicable &&
                    !kept->support.conditions.valuation.monetary &&
                    kept->support.valuation.state == core::PlanValuationState::not_applicable);
            p.c.work([](auto &s) {
                auto receipt = read_receipt(s, {1});
                require(receipt && !receipt->original_facts.money, "no guessed cash");
            });
        });
    }
    void C04b_bundle_and_recipient() {
        row([] {
            Providers p(
                true, false,
                R"({"kind":"gift_bundle","condition":[{"count":{"field":"gift_count","op":"equal","value":3}}]})");
            QVERIFY(p.welcome());
            p.event(ws::Text{1, notification("channel.subscription.gift",
                                             R"("tier":"1000","total":3,"is_anonymous":false)")});
            p.drive();
            QVERIFY(p.c.follows(85000) && p.c.r.count("subathon_app_effects") == 1);
            p.event(ws::Text{
                1, notification("channel.subscribe", R"("tier":"1000","is_gift":true)", "m2")});
            p.drive();
            QVERIFY(p.c.r.count("subathon_receipts") == 2 &&
                    p.c.r.count("subathon_contributions") == 1 &&
                    p.c.r.count("subathon_app_effects") == 1 && p.c.follows(85000));
        });
    }
    void C05a_replay() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::admitted));
            QVERIFY(p.final(tip(), 2, Verdict::retry) && unrewarded(p, 1, 1));
        });
    }
    void C05b_shared_transaction() {
        row([] {
            Providers p;
            QVERIFY(
                p.activate() && p.ack() && p.final(tip(), 1, Verdict::admitted) &&
                p.final(tip("two"), 2, Verdict::held, ci::HoldReason::repeated_payment_reference));
            QVERIFY(unrewarded(p, 2, 1, 2));
            p.c.work([](auto &s) {
                auto a = read_receipt(s, {1}), b = read_receipt(s, {2});
                require(
                    a && b && a->identity.opaque_id == "one" && b->identity.opaque_id == "two" &&
                        a->original_facts.payment_reference ==
                            core::ReceiptLinkReference{"streamelements.transaction", "shared"} &&
                        a->original_facts.payment_reference ==
                            b->original_facts.payment_reference &&
                        !a->original_facts.activity_reference &&
                        !b->original_facts.activity_reference,
                    "distinct tips without activity identity");
            });
        });
    }
    void C06a_confirmed() {
        row([] { QVERIFY(capture(true, true, false)); });
    }
    void C06b_unknown() {
        row([] { QVERIFY(capture(false, true, false)); });
    }
    void C06c_absent_setting() {
        row([] { QVERIFY(capture(true, false, false)); });
    }
    void C06d_foreign() {
        row([] { QVERIFY(capture(true, true, true)); });
    }
    void C07a_provisional() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack());
            // No Qt turn between submission and the provisional observation.
            p.astroSink(ws::Text{p.connection, tip()});
            auto before = p.intake->status().astro;
            QVERIFY(before && before->admission == se::DeliveryAdmission{StorageError::none} &&
                    !before->terminal && !before->completions);
            auto after = p.drive().astro;
            QVERIFY(after && after->terminal && after->terminal->verdict == Verdict::admitted &&
                    after->terminal->intake.completion && after->completions == 1);
            auto &work = std::get<SqliteWorkResult>(*after->terminal->intake.completion);
            QVERIFY(work.transaction == Tx::committed && work.error == WorkError::none &&
                    unrewarded(p, 1, 1));
            QCOMPARE(p.intake->status().astro->completions, 1u);
        });
    }
    void C07b_retired() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack() && p.connection == 1);
            p.astroSink(ws::Closed{1, {1001, {}, {}}});
            p.now = 1000;
            QVERIFY(p.retry);
            std::exchange(p.retry, {})();
            QVERIFY(p.connection == 2 && p.ack());
            auto before = p.intake->status().astro.value();
            p.astroSink(ws::Text{1, tip()});
            auto r = p.drive().astro.value();
            QVERIFY(r.retired == before.retired + 1 && r.item_gaps == before.item_gaps + 1 &&
                    !r.completions && r.gaps == before.gaps && p.audit(0));
        });
    }
    void C07c_gap_history() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack());
            for (int i = 1; i <= 257; ++i) {
                p.astroSink(ws::Closed{p.connection, {1001, {}, {}}});
                p.now += 1000;
                QVERIFY(p.retry);
                std::exchange(p.retry, {})();
                QVERIFY(p.ack());
            }
            auto r = p.intake->status().astro.value();
            QVERIFY(r.gaps.size() == 256 && r.dropped == 1 && !r.gaps.back().open &&
                    r.connector.gap == ConnectorGap::unrecoverable && !r.completions && p.audit(0));
        });
    }
    void C07d_overflow() {
        row([] {
            Providers p;
            auto huge = tip("large", "success", "EUR", "1" + std::string(599, '0'));
            QVERIFY(p.activate() && p.ack() &&
                    p.final(huge, 1, Verdict::held, ci::HoldReason::numeric_overflow));
            auto report = p.intake->status().astro.value();
            QVERIFY(!report.item_gaps && report.gaps.empty() &&
                    p.c.r.count("subathon_intake_holds WHERE reason=1 AND amount_length=600") ==
                        1 &&
                    !p.c.r.count("subathon_contributions") && !p.c.r.count("subathon_receipts") &&
                    p.c.follows(80000));
        });
    }
    // #1690: an event that waits while the clock reads its head again is handled once.
    void waitingAtWake_data() { lanes(); }
    void waitingAtWake() {
        QFETCH(bool, twitch);
        row([&] {
            Waiting w;
            w.credited();
            w.post(twitch);
            QVERIFY(w.p.c.r.fire({0, 1000}));
            w.once(twitch, twitch ? 90000 : 85000);
            w.p.detach();
        });
    }
    void twoWaitingAtWake() {
        row([] {
            Waiting w;
            w.credited();
            w.cheer("m2");
            w.p.now = 600;
            w.cheer("m3");
            QVERIFY(w.p.c.r.fire({0, 1000}));
            w.kept({{"m1", 1000}, {"m2", 1500}, {"m3", 1600}});
            QVERIFY(w.p.c.follows(95000));
            w.p.detach();
        });
    }
    void waitingAtPause_data() { lanes(); }
    void waitingAtPause() {
        QFETCH(bool, twitch);
        row([&] {
            bool woken = false;
            Waiting w;
            w.credited();
            w.post(twitch);
            // The old wake comes while the read of the pause still waits.
            QMetaObject::invokeMethod(&w.here, [&] { woken = w.wake(); }, Qt::QueuedConnection);
            w.p.c.manual(true);
            w.once(twitch, 85000);
            QVERIFY(w.p.c.r.count("subathon_rule_intake WHERE phase=3 AND receipt_id="
                                  "X'0000000000000002'") == 1);
            QVERIFY(woken);
            // The clock runs again after the pause and writes its next checkpoint.
            w.p.c.manual(false);
            QVERIFY(w.p.c.r.fire({2000, 3000}));
            auto beat = w.heartbeat();
            QVERIFY(beat && beat->elapsed_ms == 2000);
            w.p.detach();
        });
    }
    // While the read of a pause waits, the writer's queue fills up and the clock is asked again.
    void fullQueueAtPause_data() {
        QTest::addColumn<bool>("on");     // the timer runs, so a request for "off" writes nothing
        QTest::addColumn<bool>("second"); // a second request, otherwise the old wake
        QTest::newRow("wake") << true << false;
        QTest::newRow("wake-nothing-to-write") << false << false;
        QTest::newRow("second-pause") << true << true;
    }
    void fullQueueAtPause() {
        QFETCH(bool, on);
        QFETCH(bool, second);
        row([&] {
            Waiting w;
            w.credited();
            auto &r = w.p.c.r;
            auto admitted = StorageError::none;
            std::string answer;
            bool woken = false;
            auto again = [&] {
                while (admitted == StorageError::none)
                    admitted = r.writer->enqueue_work(
                        [](SqliteWorkContext) -> QVariant { return {}; }, [](SqliteWorkResult) {});
                if (second)
                    answer = r.call(Route::manual_pause, api009a3::pause(true, "04"));
                else
                    woken = w.wake();
            };
            QMetaObject::invokeMethod(&w.here, again, Qt::QueuedConnection);
            const auto first = r.call(Route::manual_pause, api009a3::pause(on));
            QCOMPARE(first, disposition(on ? "applied" : "unchanged"));
            QVERIFY(!r.program->unavailable());
            QVERIFY(admitted == StorageError::queue_full && woken != second);
            QCOMPARE(answer, second ? unavailable : std::string());
            if (on) {
                r.now = {1000, 2000};
                w.p.c.manual(false);
            }
            // 85,000 less the time since the first credit without the pause; the Cheer adds 5,000.
            r.now = {3000, 4000};
            w.post(true);
            w.once(true, on ? 88000 : 87000);
            // One wake reads the head again, the next one writes the checkpoint.
            QVERIFY(r.fire({5000, 6000}) && r.fire({5000, 6000}));
            auto beat = w.heartbeat();
            QVERIFY(beat && beat->elapsed_ms == 2000);
            w.p.detach();
        });
    }
    // The clock's checkpoint still carries the head before the credit, so it is refused.
    void waitingAtStaleCheckpoint_data() { lanes(); }
    void waitingAtStaleCheckpoint() {
        QFETCH(bool, twitch);
        row([&] {
            Waiting *rig = nullptr;
            bool met = false;
            Waiting w([&] {
                if (met || !rig || !rig->p.c.r.count("subathon_app_effects"))
                    return;
                rig->p.c.r.now = {6000, 7000};
                met = rig->wake();
                rig->post(twitch);
            });
            rig = &w;
            w.p.drive();
            QVERIFY(met);
            // 85,000 less the 6,000 since the first credit; only a second Cheer adds 5,000.
            w.once(twitch, twitch ? 84000 : 79000);
            // Nothing was written by the checkpoint, and the clock is armed again.
            QVERIFY(!w.heartbeat() && w.p.c.r.wake);
            auto last = sd::clock_head::decode_sas1(w.p.c.head().envelope.document).value();
            QCOMPARE(last.clock.segments.size(), 1u);
            QCOMPARE(last.clock.segments.front().elapsed_ms, 6000);
            w.p.detach();
        });
    }
    // The wake comes after 1, 2, ... works of the writer, until the Cheer is stored before it.
    void acceptedBeforeWake() {
        row([] {
            bool stored = false;
            for (int turns = 1; !stored && turns <= 20; ++turns) {
                Waiting w;
                w.credited();
                w.cheer("m2");
                int left = turns;
                std::function<void()> next = [&] {
                    require(w.p.c.r.writer->enqueue_work(
                                [](SqliteWorkContext) -> QVariant { return {}; },
                                [&](SqliteWorkResult) {
                                    if (--left)
                                        return next();
                                    stored = w.p.c.r.count("subathon_receipts") == 2;
                                    w.wake();
                                }) == StorageError::none,
                            "writer turn");
                };
                next();
                QVERIFY(QTest::qWaitFor([&] { return !left; }, 5000));
                w.once(true, 90000);
                w.p.detach();
            }
            QVERIFY(stored);
        });
    }
    void latchedClockRefuses() {
        row([] {
            Waiting w;
            w.credited();
            w.p.c.r.qualified = false;
            QVERIFY(w.p.c.r.fire({0, 1000}));
            QVERIFY(w.p.c.r.program->unavailable() == sd::LiveUnavailable::unqualified);
            // The refusal of the one Cheer, before a drive reports the latch itself.
            auto refused = [&] {
                auto now = w.p.intake->status();
                return now.state == IntakeState::refused && now.reason == IntakeReason::authority;
            };
            QVERIFY(!refused());
            w.post(true);
            QVERIFY(QTest::qWaitFor(refused, 5000));
            w.post(false);
            w.kept({{"m1", 1000}});
            auto result = w.p.intake->status();
            QVERIFY(result.state == IntakeState::refused &&
                    result.reason == IntakeReason::authority && result.astro &&
                    result.astro->admission == se::DeliveryAdmission{StorageError::invalid_work} &&
                    !result.astro->completions);
            w.p.detach();
        });
    }
    // #1692: while the clock tries its read again, it serves as it did during the read.
    void retryingReplies() { // I1
        row([] {
            Retrying w;
            auto &r = w.p.c.r;
            QCOMPARE(r.call(Route::state),
                     api009a3::state("active", "main", 85000, 120000, "[]", 1000));
            const auto before = r.image();
            QCOMPARE(r.call(Route::manual_pause, api009a3::pause(true, "04")), unavailable);
            QCOMPARE(r.call(Route::manual_pause, api009a3::pause(false, "05")), unavailable);
            QVERIFY(r.image() == before);
            w.recovers(2000, 2000, 83000);
            QCOMPARE(r.call(Route::state),
                     api009a3::state("active", "main", 83000, 120000, "[]", 3000));
            w.p.detach();
        });
    }
    void retryingCheer() { // I2: 85,000 - 1,500 + 5,000, then - 750 + 5,000
        row([] {
            Retrying w;
            w.at(1500);
            w.cheer("m2");
            w.credited({{"m1", 1000}, {"m2", 2500}}, 2, 88500);
            QVERIFY(w.fire(2000));
            QVERIFY(!w.p.c.r.program->unavailable() && w.p.c.r.wake && !w.heartbeat());
            w.credited({{"m1", 1000}, {"m2", 2500}}, 2, 88500);
            w.at(2250);
            w.cheer("m3");
            w.credited({{"m1", 1000}, {"m2", 2500}, {"m3", 3250}}, 3, 92750);
            w.p.detach();
        });
    }
    void retryingTip() { // I3: 85,000 - 1,500, then - 1,000
        row([] {
            Retrying w;
            w.at(1500);
            w.post(false);
            auto admitted = [&] {
                w.credited({{"m1", 1000}, {"one", 2500}}, 1, 83500, 1);
                auto lane = w.p.intake->status().astro.value();
                QVERIFY(lane.completions == 1 && lane.terminal &&
                        lane.terminal->verdict == Verdict::admitted);
            };
            admitted();
            w.recovers(2500, 1000, 82500);
            admitted();
            w.p.detach();
        });
    }
    void retryingCheerThenDue() { // I5: the read fails again, then 88,500 - 1,500
        row([] {
            Retrying w;
            w.at(1500);
            w.cheer("m2");
            w.credited({{"m1", 1000}, {"m2", 2500}}, 2, 88500);
            w.refuse(2000);
            w.recovers(3000, 1500, 87000);
            w.credited({{"m1", 1000}, {"m2", 2500}}, 2, 88500);
            w.p.detach();
        });
    }
    // #1587: T01 to T17 and K01 of streamelements-live-tips-v1.md section 8. The totals come from
    // that table, never from the program.
    void T01_confirmed_tip() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            auto frame = altered(paid(), R"("createdAt":"2026-01-02T03:04:05.123Z")",
                                 R"("approved":"rejected")");
            frame = altered(frame, R"(,"user":{"username":"Viewer"})", "");
            p.astroSink(ws::Text{p.connection, frame});
            // The acknowledged custody alone wakes the intake.
            QVERIFY(QTest::qWaitFor([&] { return phase(p.c) == 4; }, 5000));
            const auto lane = p.intake->status().astro.value();
            QVERIFY(lane.completions == 1 && lane.terminal->verdict == Verdict::admitted);
            earned(p.c);
            QVERIFY(p.c.r.count("subathon_receipts") == 1 &&
                    p.c.r.count("subathon_intake_entries") == 1 &&
                    p.c.r.count("subathon_contributions") == 1);
            p.c.work([](auto &s) {
                const auto kept = read_receipt(s, {1}).value();
                const auto &facts = kept.original_facts;
                require(kept.original_arrival.server_timestamp_utc_ms == 1000 &&
                            facts.money == core::ReceiptMoney{"4.20", "EUR"} && !facts.actor_id &&
                            !facts.actor_display_name && !facts.source_timestamp_utc_ms,
                        "the exact money and nothing invented");
            });
            QCOMPARE(p.c.r.inspect("SELECT receipt_id,ordinal FROM subathon_receipt_attempts"),
                     (SqlRows{{encode_receipt_uint64(1), 1}}));
            QCOMPARE(p.c.r.inspect("SELECT receipt_id,unit_ref FROM subathon_rule_chain_attempts"),
                     (SqlRows{{encode_receipt_uint64(1), QByteArray("U1")}}));
            const auto entry = p.c.r.inspect("SELECT provenance FROM subathon_intake_entries");
            const auto kept = ci::owner::decode_capture(entry.at(0)[0].toByteArray()).value();
            p.c.work([&](auto &s) {
                const auto plan =
                    SqliteApplicationPlanStore(s).find_revision("rule-intake:1/plan", 1).value();
                for (const auto &value :
                     {kept.support.valuation, plan.revision.captured.valuation}) {
                    const auto &rate = value.historical.value();
                    require(value.state == core::PlanValuationState::resolved && !value.exact &&
                                rate.original_money == core::ReceiptMoney{"4.20", "EUR"} &&
                                rate.comparison_currency == "EUR" &&
                                rate.effective_rate_decimal == "1",
                            "the identity rate in the receipt and in its plan");
                }
            });
        });
    }
    void T02_below_the_amount() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            QVERIFY(p.final(paid("one", "success", "EUR", "4.199999999999999999"), 1,
                            Verdict::admitted));
            QCOMPARE(phase(p.c), 4);
            unpaid(p.c, 1);
        });
    }
    void T03_topics_and_repeats() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            const auto other = altered(paid(), "channel.tips", "channel.tips.moderation");
            p.astroSink(ws::Text{p.connection, other});
            QVERIFY(!p.drive().astro->completions && !p.c.r.count("subathon_receipts"));
            QVERIFY(p.final(paid(), 1, Verdict::admitted));
            p.astroSink(ws::Text{p.connection, other});
            QCOMPARE(p.drive().astro->completions, 1u);
            QVERIFY(p.final(altered(paid(), "event-one", "event-two"), 2, Verdict::retry));
            QVERIFY(p.reconnect() && p.final(paid(), 3, Verdict::retry));
            QCOMPARE(p.c.r.count("subathon_receipts"), 1);
            earned(p.c);
        });
    }
    void T04_changed_repeat() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            QCOMPARE(phase(p.c), 4);
            p.relaunch();
            QVERIFY(p.activate() && p.ack());
            const auto before = p.c.r.image();
            QVERIFY(p.final(paid(), 1, Verdict::retry));
            int n = 1;
            for (const auto &frame :
                 {paid("one", "success", "EUR", "4.2"), altered(paid(), "paid-one", "paid-two"),
                  paid("one", "unknown")})
                QVERIFY(p.final(frame, ++n, Verdict::conflict));
            QVERIFY(p.c.r.image() == before);
            earned(p.c);
        });
    }
    void T05_recorded_before() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate());
            QCOMPARE(Owner(p).record(tip()), Verdict::recorded);
            const QString entry = "SELECT * FROM subathon_intake_entries WHERE receipt_id="
                                  "X'0000000000000001'";
            const auto old = p.c.r.inspect(entry);
            const auto untouched = [&] {
                const auto rows = p.c.r.inspect("SELECT input,provenance,disposition,phase FROM "
                                                "subathon_intake_entries WHERE receipt_id="
                                                "X'0000000000000001'");
                const auto kept = ci::owner::decode_capture(rows.at(0)[1].toByteArray());
                return rows.at(0)[0].toByteArray() == "streamelements.astro.tip.v1" &&
                       rows.at(0)[2] == 3 && rows.at(0)[3] == 2 && kept &&
                       kept->item.disjointness_proof.isEmpty() && phase(p.c) == -1 &&
                       p.c.r.inspect(entry) == old;
            };
            QVERIFY(untouched() && p.audit(1));
            p.relaunch();
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::retry));
            QVERIFY(p.final(tip("one", "success", "EUR", "4.2"), 2, Verdict::conflict));
            QVERIFY(p.reconnect() && p.final(tip(), 3, Verdict::retry));
            QVERIFY(untouched() && p.audit(1) && !p.c.r.count("subathon_intake_payment_keys"));
            QVERIFY(p.final(tip("two"), 4, Verdict::admitted));
            earned(p.c, 2);
            QVERIFY(untouched() && p.c.r.count("subathon_contributions") == 1 &&
                    p.c.r.count("subathon_intake_payment_keys") == 1);
        });
    }
    void T06_unknown_status() {
        row([] {
            Providers p(tipFile());
            const Blockers both{Blocker::evidence_review_required,
                                Blocker::settlement_review_required};
            QVERIFY(p.activate() && p.ack());
            QVERIFY(p.final(paid("one", "unknown"), 1, Verdict::admitted));
            QCOMPARE(phase(p.c), 3);
            QVERIFY(p.final(paid(), 2, Verdict::conflict));
            p.relaunch();
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::conflict));
            QCOMPARE(phase(p.c), 3);
            QCOMPARE(waits(p.c, both).payment_evidence, core::PaymentEvidence::unknown);
            unpaid(p.c, 0);
        });
    }
    void T07_settlement_review() {
        row([] {
            Providers p(tipFile(false, "require_settlement_review"));
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            QCOMPARE(phase(p.c), 3);
            const auto state = waits(p.c, {Blocker::settlement_review_required});
            QVERIFY(state.payment_evidence == core::PaymentEvidence::confirmed &&
                    state.conditions.settlement == core::SettlementGate::unresolved &&
                    state.conditions.settlement_admission.reason ==
                        core::UnresolvedSettlementReason::refund_coverage_unverified);
            unpaid(p.c, 0);
        });
    }
    void T08_every_reason() {
        row([] {
            Providers p(tipFile(false, "record_only"));
            QVERIFY(p.activate() && p.ack());
            p.c.manual(true);
            QVERIFY(p.final(altered(paid("one", "success", "USD"), R"("status":"success",)", ""), 1,
                            Verdict::admitted));
            p.c.manual(false);
            p.drive();
            QCOMPARE(phase(p.c), 3);
            waits(p.c, {Blocker::settlement_record_only, Blocker::settlement_review_required,
                        Blocker::evidence_review_required, Blocker::missing_rate,
                        Blocker::review_pending});
            unpaid(p.c, 0);
        });
    }
    void T09_foreign_currency() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            QVERIFY(p.final(paid("one", "success", "USD"), 1, Verdict::admitted));
            QCOMPARE(phase(p.c), 3);
            const auto value = waits(p.c, {Blocker::missing_rate}).conditions.valuation;
            QVERIFY(value.original_money == (core::ReceiptMoney{"4.20", "USD"}) &&
                    !value.resolution_ref);
            unpaid(p.c, 0);
        });
    }
    void T10_repeated_payment() {
        row([] {
            Providers p(tipFile());
            const auto hold = ci::HoldReason::repeated_payment_reference;
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::admitted));
            QVERIFY(p.final(tip("two"), 2, Verdict::held, hold) &&
                    p.final(tip("two"), 3, Verdict::retry, hold));
            for (int launch = 0; launch < 2; ++launch) {
                QCOMPARE(phase(p.c, 2), 3);
                waits(p.c, {Blocker::review_pending}, 2);
                QCOMPARE(p.c.r.count("subathon_intake_holds WHERE reason=0"), 1);
                QCOMPARE(p.c.r.count("subathon_contributions"), 2);
                const auto one = encode_receipt_uint64(1), two = encode_receipt_uint64(2);
                QCOMPARE(p.c.r.inspect("SELECT receipt_id FROM subathon_receipts ORDER BY 1"),
                         (SqlRows{{one}, {two}}));
                QCOMPARE(intakePlans(p.c), (SqlRows{{QByteArray("rule-intake:1/plan"), one},
                                                    {QByteArray("rule-intake:2/plan"), one}}));
                earned(p.c);
                if (launch)
                    break;
                p.relaunch();
                QVERIFY(p.activate() && p.ack() && p.final(tip("two"), 1, Verdict::retry, hold));
            }
        });
    }
    void T11_two_tips() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            QVERIFY(phase(p.c) == 4 && phase(p.c, 2) == 4);
            QVERIFY(p.c.follows(82000, 5000000));
            awards(p.c, 2, 4);
            QCOMPARE(components(p.c, 1), (SqlRows{{0, 2000}, {1, 0}, {2, 2500000}, {5, 3000}}));
            QCOMPARE(components(p.c, 2), (SqlRows{{0, 0}, {1, 0}, {2, 2500000}, {5, 5000}}));
            reached(p.c, tipTargets, {{1, 2500000, 2}, {2, 5000000, 1}});
        });
    }
    void T12_missing_facts() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            const auto gaps = p.intake->status().astro->item_gaps;
            p.astroSink(
                ws::Text{p.connection, altered(paid("a"), R"("transactionId":"paid-a",)", "")});
            p.astroSink(ws::Text{p.connection, paid("b", "success", "eur")});
            const auto lane = p.drive().astro.value();
            QVERIFY(lane.item_gaps == gaps + 2 && !lane.completions &&
                    !p.c.r.count("subathon_receipts"));
            QVERIFY(p.final(paid(), 1, Verdict::admitted));
            earned(p.c);
        });
    }
    // T13 to T15: the server ends after the receipt, the first or the second committed step.
    void T13_stopped_server_data() {
        QTest::addColumn<int>("steps");
        QTest::newRow("T13-receipt") << 0;
        QTest::newRow("T14-evidence") << 1;
        QTest::newRow("T15-captured") << 2;
    }
    void T13_stopped_server() {
        QFETCH(int, steps);
        row([&] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            stopAfter(p, steps);
            QCOMPARE(phase(p.c), steps);
            QCOMPARE(p.c.r.count("subathon_contributions"), steps ? 1 : 0);
            const QString plans = "SELECT * FROM subathon_plan_revisions WHERE plan_ref="
                                  "CAST('rule-intake:1/plan' AS BLOB)";
            const auto plan = p.c.r.inspect(plans);
            QCOMPARE(plan.size(), steps == 2 ? 1 : 0);
            const auto cid = "SELECT contribution_id FROM subathon_rule_intake";
            const auto first = p.c.r.inspect(cid);
            int before = -1;
            p.opening = [&] { before = phase(p.c); };
            p.relaunch();
            QVERIFY(p.activate());
            QCOMPARE(before, 4);
            QVERIFY(!steps || p.c.r.inspect(cid) == first);
            QVERIFY(steps < 2 || p.c.r.inspect(plans) == plan);
            earned(p.c);
        });
    }
    void T16_attempt_only() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            stopAfter(p, 2);
            QCOMPARE(phase(p.c), 2);
            p.c.work([](auto &s) {
                const QByteArray root = "rule-intake:1";
                (void)s.execute(
                    {"INSERT INTO subathon_rule_chain_attempts(installation_ref,root_ref,unit_ref,"
                     "purpose,anchor_ref,receipt_id,normalized_occurrence_ref) "
                     "VALUES(X'49',?,X'5531',0,?,?,?)",
                     {root, root, encode_receipt_uint64(1), root}});
            });
            p.relaunch();
            const auto held = p.drive().review->held.value();
            QVERIFY(held.size() == 1 && held.front().receipt == core::ReceiptId{1} &&
                    held.front().reason == rs::HoldReason::first_unit &&
                    held.front().offers == std::vector{rs::Offer::resume});
            QCOMPARE(phase(p.c), 2);
            unpaid(p.c, 0);
            p.detach();
            {
                Host host(p.c);
                const rs::Decision owner{"g1", "A"};
                QCOMPARE(host.host.resume(held.front(), owner), rs::ChainRefusal::none);
                QCOMPARE(host.host.resume(held.front(), owner), rs::ChainRefusal::not_offered);
            }
            QCOMPARE(p.c.r.inspect("SELECT kind,decision_ref FROM subathon_rule_chain_closures"),
                     (SqlRows{{1, QByteArray("g1")}}));
            for (int launch = 0; launch < 2; ++launch) {
                p.relaunch();
                QVERIFY(p.activate());
                earned(p.c, 1, 2);
            }
        });
    }
    // The next start runs on a copy, because this process keeps the path locked after a write with
    // an unknown result.
    void T17_unknown_commit() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            stopAfter(p, 2);
            QCOMPARE(phase(p.c), 2);
            {
                Host host(p.c);
                QCOMPARE(rs::testing::ChainStoreAccess::arm_unit_fault(
                             host.host,
                             subathon::server::testing::WorkControlFault::lose_next_commit_ack),
                         rs::ChainRefusal::none);
                QCOMPARE(host.host.step().outcome, Outcome::stopped);
            }
            p.c.rules.reset();
            p.c.r.stop();
            const auto copy = p.c.r.dir.filePath("copy");
            QVERIFY(QFile::copy(p.c.r.db, copy));
            for (const auto *side : {"-wal", "-shm"})
                if (QFile::exists(p.c.r.db + side))
                    QVERIFY(QFile::copy(p.c.r.db + side, copy + side));
            p.c.r.db = copy;
            p.c.launch();
            p.opens = 0;
            p.attach();
            QVERIFY(p.activate());
            earned(p.c);
            QVERIFY(p.c.r.count("subathon_rule_chain_attempts") == 1 &&
                    !p.c.r.count("subathon_rule_chain_closures"));
        });
    }
    // T18 and T19: stored data that contradict each other never credit a tip.
    void T18_lost_hold() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::admitted));
            p.astroSink(ws::Text{p.connection, tip("two")});
            p.detach();
            const auto id = [](int receipt) {
                return encode_receipt_uint64(std::uint64_t(receipt));
            };
            QCOMPARE(phase(p.c, 2), 0);
            QCOMPARE(p.c.r.inspect("SELECT payment_opaque_id,receipt_id FROM "
                                   "subathon_intake_payment_keys"),
                     (SqlRows{{QByteArray("shared"), id(1)}}));
            QCOMPARE(p.c.r.inspect("SELECT reason,receipt_id FROM subathon_intake_holds"),
                     (SqlRows{{0, id(2)}}));
            p.relaunch({"DELETE FROM subathon_intake_holds WHERE receipt_id=" + blob(2)});
            QCOMPARE(p.c.r.count("subathon_intake_holds"), 0);
            QVERIFY(p.activate() && p.ack());
            earned(p.c);
            contradicted(p, 2);
            QVERIFY(p.final(paid("three"), 1, Verdict::admitted));
            QCOMPARE(phase(p.c, 3), 4);
            QVERIFY(p.c.follows(82000, 5000000));
            awards(p.c, 2, 4);
            QCOMPARE(components(p.c, 1), (SqlRows{{0, 2000}, {1, 0}, {2, 2500000}, {5, 3000}}));
            QCOMPARE(components(p.c, 3), (SqlRows{{0, 0}, {1, 0}, {2, 2500000}, {5, 5000}}));
            reached(p.c, tipTargets, {{1, 2500000, 2}, {3, 5000000, 1}});
            contradicted(p, 2);
        });
    }
    void T19_changed_review() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            p.c.manual(true);
            stopAfter(p, 0);
            QCOMPARE(phase(p.c), 0);
            const auto custody = p.c.r.inspect("SELECT capture_ref FROM subathon_rule_intake");
            p.c.work([&](auto &s) {
                const auto context = SqliteRetainedContextStore(s).find(
                    {RetainedKind::arrival_context,
                     custody.front()[0].toByteArray().toStdString()});
                require(context && context->document.startsWith(QByteArray("RI1\1", 4)),
                        "paused at the receipt");
            });
            const auto entry = p.c.r.inspect("SELECT provenance FROM subathon_intake_entries");
            auto kept = ci::owner::decode_capture(entry.front()[0].toByteArray()).value();
            auto &review = kept.support.conditions.review;
            QCOMPARE(review, core::ContributionReview::pending);
            review = core::ContributionReview::not_required;
            p.relaunch({"UPDATE subathon_intake_entries SET provenance=X'" +
                        QString::fromLatin1(ci::owner::encode_capture(kept).toHex()) + "'"});
            QVERIFY(p.activate());
            p.c.manual(false);
            p.drive();
            unpaid(p.c, 0);
            contradicted(p, 1);
        });
    }
    // #1577: T20 to T40 of the contract, with the amounts worked out there.
    void T20_converted_data() {
        for (const auto *column :
             {"money", "amount", "file", "least", "unit", "setup", "numerator", "denominator"})
            QTest::addColumn<QByteArray>(column);
        QTest::addColumn<qint64>("utc");
        QTest::addColumn<bool>("wins");
        const auto add = [](const char *name, std::initializer_list<const char *> texts,
                            bool wins = true, qint64 utc = tip_rates::on(1, 13)) {
            auto &row = QTest::newRow(name);
            for (const auto *text : texts)
                row << QByteArray(text);
            row << utc << wins;
        };
        add("T20-direct", {"EUR", "3.50", "USD", "4.20", "USD", "F", "6", "5"});
        add("T21-inverse", {"USD", "5.04", "EUR", "4.20", "EUR", "F", "5", "6"});
        add("T22-cross", {"USD", "6.30", "GBP", "4.20", "GBP", "F", "2", "3"});
        add("T23-pin-direct", {"EUR", "2.80", "USD", "4.20", "USD", "FP", "3", "2"});
        add("T24-pin-inverse", {"USD", "6.30", "EUR", "4.20", "EUR", "FP", "2", "3"});
        add("T25-pin-cross", {"USD", "7.875", "GBP", "4.20", "GBP", "PF", "8", "15"});
        add("T26-third-currency", {"USD", "5.04", "EUR", "3.36", "GBP", "F", "5", "6"});
        add("T27-shortfall", {"USD", "5.039999999999999999", "EUR", "4.20", "EUR", "F", "5", "6"},
            false);
        add("T28-old-rates", {"USD", "5.04", "EUR", "4.20", "EUR", "F", "5", "6"}, true,
            tip_rates::on(5) + 1);
    }
    void T20_converted() {
        const auto text = [](const char *column) {
            return (*static_cast<const QByteArray *>(
                        QTest::qData(column, qMetaTypeId<QByteArray>())))
                .toStdString();
        };
        QFETCH(QByteArray, file);
        QFETCH(QByteArray, least);
        QFETCH(QByteArray, unit);
        QFETCH(QByteArray, setup);
        QFETCH(qint64, utc);
        QFETCH(bool, wins);
        row([&] {
            Converting c(fileIn(file, least, unit), setup, utc);
            const auto rates = c.rates.head();
            QVERIFY(c.sends(text("money"), text("amount")));
            QCOMPARE(phase(c.p.c), 4);
            wins ? earned(c.p.c) : unpaid(c.p.c, 1);
            converted(c.p.c,
                      {{text("amount"), text("money")},
                       text("file"),
                       text("numerator"),
                       text("denominator"),
                       {tip_rates::F},
                       setup.contains('P')},
                      rates);
        });
    }
    void T29_missing_quote() {
        row([] {
            Converting c(fileIn("EUR"));
            auto &p = c.p;
            const auto held = [&p] {
                QCOMPARE(phase(p.c), 3);
                const auto value = waits(p.c, {Blocker::missing_rate}).conditions.valuation;
                QVERIFY(value.original_money == (core::ReceiptMoney{"5.04", "CAD"}) &&
                        !value.resolution_ref);
                unpaid(p.c, 0);
            };
            QVERIFY(c.sends("CAD", "5.04"));
            held();
            c.rates.publish(tip_rates::G);
            QVERIFY(p.reconnect() &&
                    p.final(paid("one", "success", "CAD", "5.04"), 2, Verdict::retry));
            held();
        });
    }
    // The rates of the receipt stay, whatever changes them before the credit.
    void T30_sync_between() {
        row([] {
            Converting c(fileIn("EUR"));
            c.resumes(0, [&c] { c.rates.publish(tip_rates::G); });
            Converting later(fileIn("EUR"), "FG");
            const auto rates = later.rates.head();
            QVERIFY(later.sends("USD", "5.04"));
            QCOMPARE(phase(later.p.c), 4);
            unpaid(later.p.c, 1);
            converted(later.p.c, {{"5.04", "USD"}, "EUR", "5", "7", {tip_rates::G, tip_rates::F}},
                      rates);
        });
    }
    void T31_edit_between() {
        row([] {
            Converting c(fileIn("EUR"));
            c.resumes(0, [&c] { c.rates.pin(); });
        });
    }
    void T32_restart_after_the_plan() {
        row([] {
            Converting c(fileIn("EUR"));
            c.resumes(2, [&c] { c.rates.publish(tip_rates::G); });
            c.p.detach();
            Host host(c.p.c);
            QCOMPARE(host.host.load({"I", "rule-intake:1"}), rs::ChainRefusal::none);
        });
    }
    void T33_repeated_tip() {
        row([] {
            Converting c(fileIn("EUR"));
            const auto rates = c.rates.head();
            QVERIFY(c.sends("USD", "5.04"));
            earned(c.p.c);
            c.rates.publish(tip_rates::G);
            QVERIFY(c.p.reconnect() &&
                    c.p.final(paid("one", "success", "USD", "5.04"), 2, Verdict::retry));
            QCOMPARE(c.p.c.r.count("subathon_contributions"), 1);
            earned(c.p.c);
            converted(c.p.c, usdTip, rates);
        });
    }
    // No shipped route refunds a tip yet. The entitlement comes from the real credit.
    void T34_refund_after_a_sync() {
        row([] {
            Converting c(fileIn("EUR"));
            const auto rates = c.rates.head();
            QVERIFY(c.sends("USD", "5.04"));
            earned(c.p.c);
            c.rates.publish(tip_rates::G);
            const auto credits =
                c.p.c.r.inspect("SELECT operation_scope,operation_ref,request_ordinal,"
                                "component_kind FROM subathon_app_components WHERE "
                                "component_kind IN (0,2) ORDER BY component_kind");
            QCOMPARE(credits.size(), 2);
            c.p.c.work([&](auto &s) {
                for (const auto &credit : credits) {
                    const auto kind = ApplicationComponentKind(credit[3].toInt());
                    const bool time = kind == ApplicationComponentKind::main_delta;
                    const auto read = SqliteApplicationBundleStore(s).read_reversal_basis(
                        {{credit[0].toByteArray().toStdString(),
                          credit[1].toByteArray().toStdString()},
                         credit[2].toLongLong(),
                         kind});
                    require(read.disposition == SqliteBundleBasisDisposition::ready && read.basis,
                            "the basis of the credit");
                    carries(read.basis->selected_plan, usdTip, rates);
                    const auto amount = core::Exact(504) / 100;
                    const auto refund =
                        core::calculate_refund_entitlement({amount, 0, amount},
                                                           time ? core::RequestedUnit::milliseconds
                                                                : core::RequestedUnit::micro_points,
                                                           read.basis->actual_credit_units, 0);
                    require(refund.cumulative_fraction == 1 && refund.full_refund &&
                                refund.requested_increment == (time ? -2000 : -2500000) &&
                                refund.rounding_residual == 0,
                            "exactly the actual units");
                }
            });
        });
    }
    void T35_file_currency() {
        row([] {
            Converting c(fileIn("EUR"));
            QVERIFY(c.sends("EUR", "4.20"));
            earned(c.p.c);
            const auto policy = c.p.intake->status().lanes->astro->evidence_policy_ref;
            c.p.c.work([&](auto &s) {
                const auto plan =
                    SqliteApplicationPlanStore(s).find_revision("rule-intake:1/plan", 1).value();
                const auto &value = plan.revision.captured.valuation;
                require(!value.exact && value.historical &&
                            value.historical->effective_rate_decimal == "1" &&
                            value.historical->resolution_ref == policy &&
                            value.historical->snapshot_ref == policy,
                        "the identity rate of the policy");
            });
            QCOMPARE(c.p.c.r.count("subathon_valuation_snapshots"), 0);
        });
    }
    void T36_file_currency_and_foreign_amount() {
        row([] {
            Converting c(fileIn("EUR", "4.20", "USD"));
            QVERIFY(c.sends("EUR", "4.20"));
            QCOMPARE(phase(c.p.c), 4);
            earned(c.p.c);
            QCOMPARE(c.p.c.r.count("subathon_valuation_snapshots"), 0);
            c.compared(eurTip, c.rates.head(), RuleAnswer::selected);
        });
    }
    void T37_whole_table() {
        row([] {
            auto all = tip_rates::F;
            all.quotes.clear();
            for (const auto &code :
                 QByteArray("AUD BRL CAD CHF CNY CZK DKK GBP HKD HUF IDR ILS INR ISK JPY KRW MXN "
                            "MYR NOK NZD PHP PLN RON SEK SGD THB TRY USD ZAR")
                     .split(' '))
                all.quotes.emplace_back(code.toStdString(), code == "USD"   ? "1.20"
                                                            : code == "GBP" ? "0.80"
                                                                            : "1");
            Converting c(fileIn("EUR"), "");
            c.rates.publish(all);
            const auto rates = c.rates.head();
            QCOMPARE(rates.data().components.at(0).members.size(), std::size_t(30));
            QVERIFY(c.sends("USD", "5.04"));
            QCOMPARE(phase(c.p.c), 4);
            earned(c.p.c);
            converted(c.p.c, {{"5.04", "USD"}, "EUR", "5", "6", {all}}, rates);
            const auto root =
                c.p.c.r.inspect("SELECT document,(SELECT length(document) FROM "
                                "subathon_valuation_snapshots) FROM subathon_rule_chain_captures");
            QCOMPARE(root.size(), 1);
            const auto capture = root[0][0].toByteArray();
            QVERIFY(capture.startsWith("RCC2") && capture.count("RSV1") == 1);
            qInfo("29 quotes: snapshot %lld bytes, first root capture %lld bytes",
                  root[0][1].toLongLong(), qlonglong(capture.size()));
        });
    }
    void T38_damaged_rates() {
        row([] {
            Converting c(fileIn("EUR"));
            c.damage();
            QVERIFY(c.sends("USD", "5.04"));
            QCOMPARE(phase(c.p.c), 3);
            const auto value = waits(c.p.c, {Blocker::valuation_unresolved}).conditions.valuation;
            QVERIFY(value.original_money == (core::ReceiptMoney{"5.04", "USD"}) &&
                    !value.resolution_ref);
            unpaid(c.p.c, 0);
        });
    }
    // At the writer limits of the server program.
    void T39_full_delivery() {
        row([] {
            Converting c(manyActions());
            auto &p = c.p;
            c.production();
            const auto rates = c.rates.head();
            QVERIFY(c.sends("USD", "5.04"));
            QCOMPARE(phase(p.c), 4);
            QVERIFY(p.c.follows(80032));
            awards(p.c, 1, 32);
            reached(p.c, tipTargets, {});
            converted(p.c, usdTip, rates);
        });
    }
    // The stored plan names another pair of the same rates than the receipt. 0.80 / 1.20 = 2/3.
    void T40_changed_plan() {
        row([] {
            Converting c(fileIn("EUR"));
            auto &p = c.p;
            const auto rates = c.rates.head();
            stopAfter(p, 2, paid("one", "success", "USD", "5.04"));
            QCOMPARE(phase(p.c), 2);
            const auto framed = [](const QByteArrayList &texts) {
                QByteArray out;
                for (const auto &text : texts)
                    out += QByteArray(3, '\0') + char(text.size()) + text;
                return out;
            };
            const auto plans = p.c.r.inspect("SELECT exact_document FROM subathon_plan_revisions");
            QCOMPARE(plans.size(), 1);
            auto document = plans[0][0].toByteArray();
            QCOMPARE(document.count(framed({"EUR", "5", "6"})), 1);
            document.replace(framed({"EUR", "5", "6"}), framed({"GBP", "2", "3"}));
            account_sessions_fixture::Observer(p.c.r.db).rows(
                "UPDATE subathon_plan_revisions SET exact_document=X'" +
                QString::fromLatin1(document.toHex()) + "'");
            p.c.work([&](auto &s) {
                carries(SqliteApplicationPlanStore(s)
                            .find_revision("rule-intake:1/plan", 1)
                            .value()
                            .revision,
                        {{"5.04", "USD"}, "GBP", "2", "3"}, rates);
            });
            p.relaunch();
            conflicted(p);
        });
    }
    // #1962: the stored root names another snapshot than the plan of its credit, with equal rates.
    // T55 (#1957) does it to a tip in the file currency.
    void T41_changed_snapshot_name_data() {
        QTest::addColumn<bool>("identical");
        QTest::newRow("T41-converted") << false;
        QTest::newRow("T55-file-currency") << true;
    }
    void T41_changed_snapshot_name() {
        QFETCH(bool, identical);
        row([&] {
            Converting c(identical ? fileIn("EUR", "4.20", "USD") : fileIn("EUR"));
            const auto name = c.rates.head().data().snapshot_ref;
            QVERIFY(identical ? c.sends("EUR", "4.20") : c.sends("USD", "5.04"));
            earned(c.p.c);
            c.p.detach();
            const QString root = " WHERE (installation_ref,root_ref,capture_ref)=(SELECT "
                                 "installation_ref,root_ref,capture_ref FROM "
                                 "subathon_rule_chain_events WHERE installation_ref=CAST('I' AS "
                                 "BLOB) AND root_ref=CAST('rule-intake:1' AS BLOB) AND ordinal=0)";
            const auto stored = [&] {
                const auto rows =
                    c.p.c.r.inspect("SELECT document FROM subathon_rule_chain_captures" + root);
                require(rows.size() == 1, "one root capture");
                return rows[0][0].toByteArray();
            };
            const auto original = stored();
            QVERIFY(original.startsWith("RCC2") && original.count("RSV1") == 1);
            const auto at = original.indexOf("RSV1") + 8; // The name, after its length.
            QCOMPARE(original.mid(at, qsizetype(name.size())), QByteArray::fromStdString(name));
            auto changed = original;
            changed[at] = name[0] == 'x' ? 'y' : 'x';
            account_sessions_fixture::Observer(c.p.c.r.db)
                .rows("UPDATE subathon_rule_chain_captures SET document=X'" +
                      QString::fromLatin1(changed.toHex()) + "'" + root);
            auto kept = stored();
            const auto rates = rs::codec::decode_capture(kept).arrival_rates;
            QVERIFY(rates && rates->data().snapshot_ref == changed[at] + name.substr(1));
            kept[at] = name[0];
            QCOMPARE(kept, original);
            const auto image = c.p.c.r.image();
            Host host(c.p.c);
            QCOMPARE(host.host.load({"I", "rule-intake:1"}), rs::ChainRefusal::history_unavailable);
            earned(c.p.c);
            QCOMPARE(c.p.c.r.image(), image);
        });
    }
    // #1962: only a payment carries rates. RCC1 is its name, the tag of the cheer and three counts.
    void T42_rates_of_another_event() {
        row([] {
            Converting c(fileIn("EUR"));
            rs::codec::CaptureDocument cheer{core::RuleTriggerKind::cheer, {}, {}, {}, {}};
            QCOMPARE(rs::codec::encode_capture(cheer),
                     QByteArray("RCC1\x02") + QByteArray(12, '\0'));
            cheer.arrival_rates = c.rates.head();
            QVERIFY_THROWS_EXCEPTION(rs::codec::ChainDocumentFailure,
                                     (void)rs::codec::encode_capture(cheer));
        });
    }
    // #1971: one cell of the plan row of the credit disagrees with the documents beside it. The
    // control changes nothing. The documents of its last case still name the first snapshot. T61
    // (#1957) does it to a tip in the file currency, whose last case then names no table.
    void T43_changed_column_data() {
        QTest::addColumn<bool>("identical");
        QTest::addColumn<int>("cell");
        int cell = -1;
        for (const auto *name :
             {"T43-control", "T43-original_decimal", "T43-currency", "T43-resolution_ref",
              "T43-monetary", "T43-missing_rate", "T43-snapshot_key"})
            QTest::newRow(name) << false << cell++;
        cell = 0;
        for (const auto *name : {"T61-original_decimal", "T61-currency", "T61-resolution_ref",
                                 "T61-monetary", "T61-missing_rate", "T61-snapshot_ref"})
            QTest::newRow(name) << true << cell++;
    }
    void T43_changed_column() {
        QFETCH(bool, identical);
        QFETCH(int, cell);
        row([&] {
            Converting c(identical ? fileIn("EUR", "4.20", "USD") : fileIn("EUR"));
            const auto rates = c.rates.head();
            const auto &money = identical ? eurTip.money : usdTip.money;
            const auto name =
                QByteArray::fromStdString(identical ? c.policy : rates.data().snapshot_ref);
            const auto snapshot =
                identical ? QByteArray::fromStdString(Converting::key(rates)) : name;
            QVERIFY(c.sends(money.currency, money.original_decimal));
            earned(c.p.c);
            c.p.detach();
            const QStringList columns{
                "original_decimal", "currency",
                "resolution_ref",   "monetary",
                "missing_rate",     identical ? "snapshot_ref" : "exact_snapshot_ref"};
            const QString plan = " WHERE plan_ref=CAST('rule-chain.plan:" + unitOperation(1, 1) +
                                 "' AS BLOB) AND revision=X'0000000000000001'";
            const auto stored = [&] {
                return c.p.c.r.inspect("SELECT " + columns.join(',') +
                                       " FROM subathon_plan_revisions" + plan);
            };
            SqlRow cells{QByteArray::fromStdString(money.original_decimal),
                         QByteArray::fromStdString(money.currency),
                         name,
                         1,
                         0,
                         snapshot};
            QCOMPARE(stored(), SqlRows{cells});
            if (cell >= 0) {
                auto other = name;
                other[0] = name[0] == 'x' ? 'y' : 'x';
                const auto text = [](const QByteArray &value) {
                    return "CAST('" + QString::fromLatin1(value) + "' AS BLOB)";
                };
                account_sessions_fixture::Observer store(c.p.c.r.db);
                store.rows("PRAGMA foreign_keys=ON");
                if (cell == 5 && !identical)
                    store.rows("INSERT INTO subathon_valuation_snapshots SELECT " + text(other) +
                               ",format_ref,document FROM subathon_valuation_snapshots");
                cells[cell] = SqlRow{QByteArray("9.00"),      QByteArray("GBP"), other, 0, 1,
                                     identical ? name : other}[cell];
                const bool flag = cell == 3 || cell == 4;
                store.rows("UPDATE subathon_plan_revisions SET " + columns[cell] + "=" +
                           (flag ? cells[cell].toString() : text(cells[cell].toByteArray())) +
                           plan);
                QCOMPARE(stored(), SqlRows{cells});
            }
            const auto image = c.p.c.r.image();
            Host host(c.p.c);
            QCOMPARE(host.host.load({"I", "rule-intake:1"}),
                     cell < 0 ? rs::ChainRefusal::none : rs::ChainRefusal::history_unavailable);
            earned(c.p.c);
            QCOMPARE(c.p.c.r.image(), image);
        });
    }
    // #1957: T45 to T63 of the contract (T55 is a case of T41, T61 of T43). A tip in EUR, the
    // currency of the file, is compared with an amount in another currency through the rates of its
    // receipt.
    void T45_compared_data() {
        for (const auto *column : {"amount", "unit", "setup"})
            QTest::addColumn<QByteArray>(column);
        QTest::addColumn<qint64>("utc");
        QTest::addColumn<int>("answer");
        const auto add = [](const char *name, const QByteArray &amount, const QByteArray &unit,
                            const QByteArray &setup, qint64 utc, RuleAnswer answer) {
            QTest::newRow(name) << amount << unit << setup << utc << int(answer);
        };
        const auto day = tip_rates::on(1, 13);
        // 3.499999999999999999 x 1.20 = 4.1999999999999999988
        add("T45-shortfall", "3.499999999999999999", "USD", "F", day,
            RuleAnswer::condition_no_match);
        add("T46-missing-pair", "4.20", "CAD", "F", day, RuleAnswer::condition_unknown);
        add("T47-no-quotes", "4.20", "USD", "", day, RuleAnswer::condition_unknown);
        add("T48-old-rates", "4.20", "USD", "F", tip_rates::on(5) + 1, RuleAnswer::selected);
    }
    void T45_compared() {
        QFETCH(QByteArray, amount);
        QFETCH(QByteArray, unit);
        QFETCH(QByteArray, setup);
        QFETCH(qint64, utc);
        QFETCH(int, answer);
        row([&] {
            Converting c(fileIn("EUR", "4.20", unit), setup, utc);
            const auto head = c.rates.head();
            QCOMPARE(head.data().sources.empty() && head.data().components.empty(),
                     setup.isEmpty());
            QVERIFY(c.sends("EUR", amount.toStdString()));
            auto kept = eurTip;
            kept.money.original_decimal = amount.toStdString();
            c.compared(kept, setup.isEmpty() ? Table{} : Table{head}, RuleAnswer(answer));
        });
    }
    void T49_damaged_rates_data() {
        QTest::addColumn<bool>("either");
        QTest::newRow("T49-foreign-amount") << false;
        QTest::newRow("T50-or-the-file-currency") << true;
    }
    void T49_damaged_rates() {
        QFETCH(bool, either);
        row([&] {
            Converting c(either ? eitherAmount() : fileIn("EUR", "4.20", "USD"));
            c.damage();
            QVERIFY(c.sends("EUR", "4.20"));
            c.compared(eurTip, {}, either ? RuleAnswer::selected : RuleAnswer::condition_unknown);
        });
    }
    // F gives 5.04 USD and G would give 5.88.
    void T51_miss_before_a_sync() {
        row([] {
            Converting c(fileIn("EUR", "5.50", "USD"), "F", tip_rates::on(1, 13));
            const auto kept = c.rates.head();
            stopAfter(c.p, 0, paid());
            QCOMPARE(phase(c.p.c), 0);
            c.rates.publish(tip_rates::G);
            c.p.relaunch();
            QVERIFY(c.p.activate());
            c.compared(eurTip, kept, RuleAnswer::condition_no_match);
        });
    }
    void T52_restart_after_the_plan() {
        row([] {
            Converting c(fileIn("EUR", "4.20", "USD"), "F", tip_rates::on(1, 13));
            c.resumes(2, [&c] { c.rates.publish(tip_rates::G); }, true);
            c.p.detach();
            Host host(c.p.c);
            QCOMPARE(host.host.load({"I", "rule-intake:1"}), rs::ChainRefusal::none);
        });
    }
    void T53_repeated_tip() {
        row([] {
            Converting c(fileIn("EUR", "4.20", "USD"), "F", tip_rates::on(1, 13));
            const auto kept = c.rates.head();
            QVERIFY(c.sends("EUR", "4.20"));
            c.compared(eurTip, kept, RuleAnswer::selected);
            c.rates.publish(tip_rates::G);
            QVERIFY(c.p.reconnect() && c.p.final(paid(), 2, Verdict::retry));
            QVERIFY(c.p.c.r.count("subathon_receipts") == 1 &&
                    c.p.c.r.count("subathon_contributions") == 1);
            c.compared(eurTip, kept, RuleAnswer::selected);
        });
    }
    // A receipt without a table has the same bytes as one from before #1957. Later rates, with
    // which it would reach the amount, do not change it.
    void T54_receipt_without_rates() {
        row([] {
            Converting c(fileIn("EUR", "4.20", "USD"), "", tip_rates::on(1, 7));
            auto &p = c.p;
            stopAfter(p, 0, paid());
            QCOMPARE(phase(p.c), 0);
            c.keeps(eurTip, {}, {});
            const auto entry = p.c.r.inspect("SELECT provenance FROM subathon_intake_entries");
            c.rates.publish(tip_rates::F);
            p.relaunch();
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::retry));
            QCOMPARE(p.c.r.inspect("SELECT provenance FROM subathon_intake_entries"), entry);
            c.compared(eurTip, {}, RuleAnswer::condition_unknown);
            p.detach();
            Host host(p.c);
            QCOMPARE(host.host.load({"I", "rule-intake:1"}), rs::ChainRefusal::none);
        });
    }
    // The receipt still names F, but its stored plan has the value of a tip without a table.
    void T56_changed_plan() {
        row([] {
            Converting c(fileIn("EUR", "4.20", "USD"));
            auto &p = c.p;
            const auto kept = c.rates.head();
            stopAfter(p, 2, paid());
            QCOMPARE(phase(p.c), 2);
            c.keeps(eurTip, kept, {"rule-intake:1/plan"});
            account_sessions_fixture::Observer(p.c.r.db).rows(
                "UPDATE subathon_plan_revisions SET snapshot_ref=CAST('" +
                QString::fromStdString(c.policy) + "' AS BLOB)");
            p.c.work([&](auto &s) {
                require(SqliteApplicationPlanStore(s)
                                .find_revision("rule-intake:1/plan", 1)
                                .value()
                                .revision.captured.valuation == c.identity(eurTip, {}),
                        "a readable plan without a table");
            });
            p.relaunch();
            conflicted(p);
            QVERIFY(p.ack() && p.tipOpens == 1 && !p.tipCloses);
        });
    }
    void T57_paused_at_the_receipt() {
        row([] {
            const auto utc = tip_rates::on(1, 13);
            Converting c(fileIn("EUR", "4.20", "USD"), "F", utc);
            auto &p = c.p;
            const auto kept = c.rates.head();
            p.c.manual(true);
            QVERIFY(c.sends("EUR", "4.20"));
            p.c.manual(false);
            p.drive();
            c.rates.publish(tip_rates::G);
            QCOMPARE(phase(p.c), 3);
            waits(p.c, {Blocker::review_pending});
            unpaid(p.c, 0);
            c.keeps(eurTip, kept, {"rule-intake:1/plan"});
            Reviewing review(p);
            review.lists({tipRow(firstTip, "paused", "4.20", "EUR", utc)});
            review.ready(firstTip, "", suppressed());
            unpaid(p.c, 0);
        });
    }
    // F alone would give 5.04 USD.
    void T58_pin_at_production_limits() {
        row([] {
            Converting c(fileIn("EUR", "6.30", "USD"), "FP");
            c.production();
            const auto kept = c.rates.head();
            QVERIFY(c.sends("EUR", "4.20"));
            c.compared({{"4.20", "EUR"}, "EUR", "1", "1", {tip_rates::F}, true}, kept,
                       RuleAnswer::selected);
            const auto sizes = c.p.c.r.inspect(
                "SELECT length(document),(SELECT length(document) FROM subathon_retained_contexts "
                "WHERE substr(reference,1,7)=CAST('tip-fx:' AS BLOB)) FROM "
                "subathon_rule_chain_captures");
            qInfo("F and a pin: table %lld bytes, root capture %lld bytes",
                  sizes.at(0)[1].toLongLong(), sizes[0][0].toLongLong());
        });
    }
    // The table of the first tip breaks before its credit. That stops only this tip: another one is
    // credited with its own snapshot.
    void T59_broken_table_data() {
        QTest::addColumn<bool>("renamed");
        QTest::newRow("T59-deleted") << false;
        QTest::newRow("T60-renamed") << true;
    }
    void T59_broken_table() {
        QFETCH(bool, renamed);
        row([&] {
            Converting c(fileIn("EUR", "4.20", "USD"));
            auto &p = c.p;
            const auto kept = c.rates.head();
            stopAfter(p, 2, paid());
            QCOMPARE(phase(p.c), 2);
            c.keeps(eurTip, kept, {"rule-intake:1/plan"});
            const auto table = " FROM subathon_retained_contexts WHERE reference=CAST('" +
                               QString::fromStdString(Converting::key(kept)) + "' AS BLOB)";
            const auto stored = p.c.r.inspect("SELECT document" + table);
            QCOMPARE(stored.size(), 1);
            QString change = "DELETE" + table;
            if (renamed) {
                auto document = stored[0][0].toByteArray(); // RSV1, a length, then the name
                const auto name = kept.data().snapshot_ref;
                QCOMPARE(document.mid(8, qsizetype(name.size())), QByteArray::fromStdString(name));
                document[8] = name[0] == 'x' ? 'y' : 'x';
                const auto decoded = core::decode_valuation_snapshot(
                    core::valuation_snapshot_format_ref, document.toStdString());
                QCOMPARE(decoded.data().snapshot_ref, document[8] + name.substr(1));
                quoted(decoded.data(), eurTip);
                change = "UPDATE subathon_retained_contexts SET document=X'" +
                         QString::fromLatin1(document.toHex()) + "'" +
                         table.sliced(table.indexOf(" WHERE"));
            }
            account_sessions_fixture::Observer(p.c.r.db).rows(change);
            QVERIFY(p.c.r.inspect("SELECT document" + table) != stored);
            p.relaunch();
            conflicted(p);
            QVERIFY(p.ack() && p.tipOpens == 1 && !p.tipCloses);
            QVERIFY(p.final(paid("two", "success", "USD", "5.04"), 1, Verdict::admitted));
            earned(p.c, 2);
            stopped(p);
        });
    }
    // T62: the receipt names its table with another first byte before the plan exists, so receipt
    // and plan agree. T63: the plan is one without a table and the table is gone, so only the
    // receipt still names it. Either stops only this tip.
    void T62_broken_evidence_data() {
        QTest::addColumn<bool>("planned");
        QTest::newRow("T62-pending") << false;
        QTest::newRow("T63") << true;
    }
    void T62_broken_evidence() {
        QFETCH(bool, planned);
        row([&] {
            Converting c(fileIn("EUR", "4.20", "USD"));
            auto &p = c.p;
            const auto kept = c.rates.head();
            stopAfter(p, planned ? 2 : 0, paid());
            QCOMPARE(phase(p.c), planned ? 2 : 0);
            c.keeps(eurTip, kept,
                    planned ? QByteArrayList{"rule-intake:1/plan"} : QByteArrayList{});
            auto receipt = c.identity(eurTip, kept), plan = c.identity(eurTip, {});
            if (planned) {
                account_sessions_fixture::Observer observer(p.c.r.db);
                observer.rows("UPDATE subathon_plan_revisions SET snapshot_ref=CAST('" +
                              QString::fromStdString(c.policy) + "' AS BLOB)");
                observer.rows("DELETE FROM subathon_retained_contexts WHERE reference=CAST('" +
                              QString::fromStdString(Converting::key(kept)) + "' AS BLOB)");
                QCOMPARE(p.c.r.count("subathon_retained_contexts WHERE substr(reference,1,7)="
                                     "CAST('tip-fx:' AS BLOB)"),
                         0);
                QVERIFY(c.planned() == plan);
            } else {
                receipt = plan = c.misnamed(kept);
            }
            QVERIFY(c.received() == receipt);
            p.relaunch();
            conflicted(p);
            QVERIFY(c.received() == receipt && c.planned() == plan);
            QVERIFY(p.ack() && p.tipOpens == 1 && !p.tipCloses);
            QVERIFY(p.final(paid("two", "success", "USD", "5.04"), 1, Verdict::admitted));
            earned(p.c, 2);
            stopped(p);
        });
    }
    // As T62-pending, but paused at the receipt, so the review reads the tip.
    void T62_held_broken_receipt() {
        row([] {
            Converting c(fileIn("EUR", "4.20", "USD"));
            auto &p = c.p;
            const auto kept = c.rates.head();
            p.c.manual(true);
            stopAfter(p, 0, paid());
            QCOMPARE(phase(p.c), 0);
            c.keeps(eurTip, kept, {});
            const auto damaged = c.misnamed(kept);
            p.relaunch();
            QVERIFY(p.activate() && p.ack() && p.intake->idle_rules());
            waits(p.c, {Blocker::review_pending});
            QVERIFY(phase(p.c) == 3 && c.received() == damaged && c.planned() == damaged);
            Reviewing review(p);
            review.refuses(rv::ListRequest{}, 503, "unavailable");
            review.refuses(rv::PreviewRequest{firstTip, reject}, 503, "unavailable");
            review.refuses(rejecting(firstTip), 503, "unavailable");
            unpaid(p.c, 0);
        });
    }
    // T64: the receipt names another evidence policy than its own identity value, and the plan
    // repeats that value. T64a never had a table. In T64b receipt and plan no longer name theirs.
    void T64_changed_policy_data() {
        QTest::addColumn<bool>("lost");
        QTest::newRow("T64a-no-rates") << false;
        QTest::newRow("T64b-lost-rates") << true;
    }
    void T64_changed_policy() {
        QFETCH(bool, lost);
        row([&] {
            using account_sessions_fixture::Observer;
            Converting c(lost ? fileIn("EUR", "4.20", "USD") : eitherAmount());
            auto &p = c.p;
            const auto rates = c.rates.head();
            const auto was = p.c.r.inspect("SELECT decision_format FROM subathon_rate_decisions");
            QCOMPARE(was.size(), 1);
            const auto hex = [](const QByteArray &v) { return "X'" + QString(v.toHex()) + "'"; };
            if (!lost)
                c.damage();
            stopAfter(p, 2, paid());
            QCOMPARE(phase(p.c), 2);
            c.keeps(eurTip, lost ? Table{rates} : Table{}, {"rule-intake:1/plan"});
            Observer(p.c.r.db).rows(lost ? "UPDATE subathon_plan_revisions SET snapshot_ref=" +
                                               hex(QByteArray::fromStdString(c.policy))
                                         : "UPDATE subathon_rate_decisions SET decision_format=" +
                                               hex(was[0][0].toByteArray()));
            QVERIFY(c.key(c.rates.head()) == c.key(rates));
            const auto receipt = [&] {
                return p.c.r.inspect("SELECT provenance FROM subathon_intake_entries")[0][0]
                    .toByteArray();
            };
            const auto before = receipt();
            auto kept = ci::owner::decode_capture(before).value();
            auto &policy = kept.support.conditions.evidence_admission.policy_ref;
            QVERIFY(!policy.empty() && policy == c.policy);
            policy[0] = policy[0] == 'x' ? 'y' : 'x';
            kept.support.valuation.historical->snapshot_ref = c.policy;
            const auto after = ci::owner::encode_capture(kept);
            Observer(p.c.r.db).rows("UPDATE subathon_intake_entries SET provenance=" + hex(after));
            QVERIFY(ci::owner::decode_capture(receipt()).value().support.conditions ==
                    kept.support.conditions);
            QVERIFY(c.received() == c.identity(eurTip, {}) && c.planned() == c.received());
            int bytes = 0;
            for (qsizetype i = 0; !lost && i < before.size(); ++i)
                bytes += before[i] != after[i];
            QVERIFY(lost || (after.size() == before.size() && bytes == 1));
            p.opening = [&] {
                qInfo() << "first Open: phase" << phase(p.c) << "passes"
                        << p.c.r.count("subathon_app_operations") << "components"
                        << components(p.c, 1);
            };
            p.relaunch();
            conflicted(p);
            QVERIFY(p.ack() && p.tipOpens == 1 && !p.tipCloses);
            QVERIFY(p.final(paid("two", "success", "USD", "5.04"), 1, Verdict::admitted));
            earned(p.c, 2);
            stopped(p);
            QVERIFY(p.tipOpens == 1 && !p.tipCloses);
        });
    }
    // #1847: K01 to K15 of http-api-contribution-review-v1.md section 7.
    void K01_review_list() {
        row([] {
            Providers p(tipFile(true, "require_settlement_review"), 2);
            QVERIFY(p.welcome() && p.ack());
            p.c.manual(true);
            p.event(
                ws::Text{1, notification("channel.cheer", R"("is_anonymous":false,"bits":250)")});
            p.drive();
            QCOMPARE(phase(p.c), 3);
            p.c.manual(false);
            QVERIFY(p.final(paid(), 1, Verdict::admitted));
            QCOMPARE(phase(p.c, 2), 3);
            waits(p.c, {Blocker::settlement_review_required}, 2);
            SqliteReader reader;
            require(reader.open(p.c.r.db) == StorageError::none, "milestone reader");
            rv::Service service({*p.c.r.writer, p.c.r.session_clock, reader, [] { return true; },
                                 [&] { return p.intake->idle_rules(); }});
            const auto answer = service.list(StartRig::lookup('A'));
            const auto *page = std::get_if<rv::Page>(&answer);
            QVERIFY(page && page->items.size() == 2 && !page->next);
            const auto &only = page->items.front();
            QVERIFY(only.subject.receipt == core::ReceiptId{1} &&
                    only.subject.cid == core::ContributionId{0} && only.kind == rv::Kind::cheer &&
                    only.amount == 250u);
            auto cheer = rowOf({{0}, {1}}, "cheer");
            cheer["amount"] = "250";
            Reviewing(p).lists({cheer, tipRow(secondTip, "settlement_review_required")});
            QVERIFY(phase(p.c) == 3 && phase(p.c, 2) == 3);
            unpaid(p.c, 0);
        });
    }
    void K02_one_reason() {
        row([] {
            Providers p(tipFile(false, "require_settlement_review"));
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            Reviewing review(p);
            review.lists({tipRow(firstTip, "settlement_review_required")});
            review.ready(firstTip, "settlement");
            QCOMPARE(p.c.r.inspect("SELECT review FROM subathon_contributions"), (SqlRows{{1}}));
            unpaid(p.c, 0);
        });
    }
    void K03_every_reason() {
        row([] {
            Providers p(tipFile(false, "record_only"));
            QVERIFY(p.activate() && p.ack());
            p.c.manual(true);
            QVERIFY(p.final(altered(paid("one", "success", "USD"), R"("status":"success",)", ""), 1,
                            Verdict::admitted));
            p.c.manual(false);
            p.drive();
            Reviewing review(p);
            review.lists({tipRow(firstTip,
                                 "evidence_review_required settlement_review_required "
                                 "settlement_record_only missing_rate paused",
                                 "4.20", "USD", 1000, "unclassified")});
            review.ready(firstTip, "evidence valuation settlement");
            unpaid(p.c, 0);
        });
    }
    void K04_damaged_rates() {
        row([] {
            Converting c(fileIn("EUR"));
            account_sessions_fixture::Observer(c.p.c.r.db)
                .rows("UPDATE subathon_rate_decisions SET decision_format=CAST("
                      "substr(decision_format,1,length(decision_format)-1)||'x' AS BLOB)");
            QVERIFY(c.sends("USD", "5.04"));
            Reviewing review(c.p);
            review.lists(
                {tipRow(firstTip, "valuation_unresolved", "5.04", "USD", tip_rates::on(2, 9))});
            review.ready(firstTip, "valuation");
            unpaid(c.p.c, 0);
        });
    }
    void K05_repeated_payment() {
        row([] {
            Providers p(tipFile());
            const auto hold = ci::HoldReason::repeated_payment_reference;
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::admitted));
            QVERIFY(p.final(tip("two"), 2, Verdict::held, hold) &&
                    p.final(tip("two"), 3, Verdict::retry, hold));
            Reviewing review(p);
            review.lists({tipRow(secondTip, "repeated_payment_reference")});
            review.previews(secondTip, reject, "held", names("repeated_payment"));
            review.reads(rejecting(secondTip), Reviewing::undecided(secondTip, reject, "held",
                                                                    names("repeated_payment")));
            QCOMPARE(phase(p.c, 2), 3);
            earned(p.c);
        });
    }
    void K06_recorded_before() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate());
            QCOMPARE(Owner(p).record(tip()), Verdict::recorded);
            const QString old = " FROM subathon_intake_entries WHERE receipt_id=" + blob(1);
            const auto entry = p.c.r.inspect("SELECT *" + old);
            p.relaunch();
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::retry));
            p.c.manual(true);
            QVERIFY(p.final(tip("two"), 2, Verdict::admitted));
            Reviewing(p).lists({tipRow({{0}, {2}}, "paused")});
            const auto kept = p.c.r.inspect("SELECT disposition,provenance" + old);
            const auto capture = ci::owner::decode_capture(kept.at(0)[1].toByteArray());
            QVERIFY(p.c.r.inspect("SELECT *" + old) == entry && kept[0][0] == 3 && capture &&
                    capture->item.disjointness_proof.isEmpty() && phase(p.c) == -1);
            QVERIFY(phase(p.c, 2) == 3 && !p.c.r.count("subathon_intake_holds"));
            unpaid(p.c, 0);
        });
    }
    void K07_overflow() {
        row([] {
            Providers p(tipFile(false, "require_settlement_review"));
            const auto huge = tip("large", "success", "EUR", "1" + std::string(599, '0'));
            QVERIFY(p.activate() && p.ack() &&
                    p.final(huge, 1, Verdict::held, ci::HoldReason::numeric_overflow) &&
                    p.final(paid(), 2, Verdict::admitted));
            Reviewing(p).lists({tipRow(firstTip, "settlement_review_required")});
            QCOMPARE(p.c.r.count("subathon_intake_holds WHERE reason=1 AND amount_length=600"), 1);
            QCOMPARE(p.c.r.count("subathon_receipts"), 1);
            unpaid(p.c, 0);
        });
    }
    void K08_another_account() {
        row([] {
            Providers p(tipFile(false, "require_settlement_review"));
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            Reviewing review(p);
            review.account = 'B';
            std::vector<rv::Request> requests{rv::ListRequest{}};
            for (const auto &pair : {firstTip, Pair{{9}, {9}}}) {
                requests.push_back(rv::PreviewRequest{pair, reject});
                requests.push_back(rejecting(pair));
                requests.push_back(rv::ResumeRequest{pair, "U1", "r"});
            }
            for (const auto &request : requests)
                review.refuses(request, 403, "not_authorized");
            review.account = 'A';
            review.lists({tipRow(firstTip, "settlement_review_required")});
            unpaid(p.c, 0);
        });
    }
    void K09_reject_and_restart() {
        row([] {
            Providers p(tipFile(false, "require_settlement_review"));
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            rv::DecisionRequest consent;
            {
                Reviewing review(p);
                consent = rejecting(firstTip, review.ready(firstTip, "settlement"));
                QCOMPARE(parsed(review.post(consent)), rejected());
                review.reads(consent, rejected());
            }
            p.relaunch();
            QVERIFY(p.activate() && p.ack());
            Reviewing review(p);
            review.reads(consent, rejected());
            const auto one = [&p](const char *sql) { return p.c.r.inspect(sql); };
            QCOMPARE(one("SELECT next_ordinal FROM subathon_review_work"), (SqlRows{{2}}));
            QCOMPARE(one("SELECT status,decision_kind FROM subathon_review_entries"),
                     (SqlRows{{2, 2}}));
            QCOMPARE(one("SELECT review,application FROM subathon_contributions"),
                     (SqlRows{{3, 0}}));
            QCOMPARE(phase(p.c), 3);
            review.lists({});
            auto other = consent;
            other.reason = "late";
            review.refuses(other, 409, "conflict");
            other = consent;
            other.operation_id = "s";
            review.refuses(other, 409, "conflict");
            const auto image = p.c.r.image();
            QVERIFY(p.final(paid(), 1, Verdict::retry) && p.c.r.image() == image);
            review.lists({});
            unpaid(p.c, 0);
        });
    }
    void K10_stale_preview() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            p.c.manual(true);
            QVERIFY(p.final(paid(), 1, Verdict::admitted));
            Reviewing review(p);
            const auto old = review.ready(firstTip, "", suppressed());
            p.c.manual(false);
            p.drive();
            review.refuses(rejecting(firstTip, old), 409, "conflict");
            review.lists({tipRow(firstTip, "paused")});
            const auto fresh = review.ready(firstTip, "", suppressed());
            QVERIFY(fresh != old);
            const auto consent = rejecting(firstTip, fresh);
            QCOMPARE(parsed(review.post(consent)), rejected());
            review.reads(consent, rejected());
            QCOMPARE(p.c.r.count("subathon_review_entries"), 1);
            unpaid(p.c, 0);
        });
    }
    // At the writer limits of the server program, as in T39, with the rates of T37.
    void K11_two_pages() {
        row([] {
            Converting c(fileIn("EUR"), "");
            auto &p = c.p;
            c.rates.publish(everyCurrency());
            p.detach();
            p.c.rules.reset();
            p.c.r.stop();
            p.c.launch(production_profile.writer);
            QVERIFY(production_chain_limits(*p.c.r.writer));
            p.opens = 0;
            p.attach();
            QVERIFY(p.activate() && p.ack());
            p.c.manual(true);
            QJsonArray first;
            for (std::uint64_t n = 1; n <= 17; ++n) {
                QVERIFY(p.final(paid("t" + std::to_string(n), "success", "USD", "5.04"), n,
                                Verdict::admitted));
                first.append(tipRow({{n - 1}, {n}}, "paused", "5.04", "USD", tip_rates::on(2, 9)));
            }
            c.rates.publish(tip_rates::G);
            const QJsonArray second{first.takeAt(16)};
            Reviewing review(p);
            review.lists(first, {}, "16");
            review.lists(second, 16);
            review.ready({{16}, {17}}, "", suppressed());
            unpaid(p.c, 0);
        });
    }
    void K12_no_accept() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            p.c.manual(true);
            QVERIFY(p.final(paid(), 1, Verdict::admitted));
            Reviewing review(p);
            auto consent = rejecting(firstTip, review.ready(firstTip, "", suppressed()));
            consent.intent = accept;
            const auto null = QJsonValue::Null;
            review.previews(firstTip, accept, "unsupported", null);
            review.reads(consent, Reviewing::undecided(firstTip, accept, "unsupported", null));
            review.refuses(rv::ResumeRequest{firstTip, "U1", "r"}, 409, "conflict");
            review.lists({tipRow(firstTip, "paused")});
            unpaid(p.c, 0);
        });
    }
    void K13_lost_registration() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            p.c.manual(true);
            QVERIFY(p.final(paid(), 1, Verdict::admitted));
            Reviewing(p).lists({tipRow(firstTip, "paused")});
            p.relaunch({"DELETE FROM subathon_intake_payment_keys WHERE receipt_id=" + blob(1)});
            QCOMPARE(p.c.r.count("subathon_intake_payment_keys"), 0);
            QVERIFY(p.activate() && p.ack() && p.intake->idle_rules());
            Reviewing review(p);
            review.refuses(rv::ListRequest{}, 503, "unavailable");
            review.refuses(rv::PreviewRequest{firstTip, reject}, 503, "unavailable");
            review.refuses(rejecting(firstTip), 503, "unavailable");
            unpaid(p.c, 0);
        });
    }
    // One value of a held tip disagrees with its receipt. In the last case an earlier, credited
    // tip is registered with the transaction of a later one.
    void K14_damaged_history_data() {
        QTest::addColumn<QString>("table");
        QTest::addColumn<QString>("change");
        QTest::addColumn<bool>("later");
        QTest::newRow("evidence") << "contribution_observations" << "evidence=0" << false;
        QTest::newRow("amount") << "receipt_attempts"
                                << "money_original_decimal=CAST('9.00' AS BLOB)" << false;
        QTest::newRow("disposition") << "receipt_attempts" << "disposition=2" << false;
        QTest::newRow("transaction") << "intake_payment_keys"
                                     << "payment_opaque_id=CAST('paid-two' AS BLOB)" << true;
        QTest::newRow("B34-support") << "contribution_observations" << "support_review=0" << false;
        QTest::newRow("B35-activity") << "intake_entries"
                                      << "activity_namespace=X'61',activity_id=X'61',"
                                         "verification_ref=X'61'"
                                      << false;
    }
    void K14_damaged_history() {
        QFETCH(QString, table);
        QFETCH(QString, change);
        QFETCH(bool, later);
        row([&] {
            Providers p(later ? tipFile() : tipFile(false, "require_settlement_review"));
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            Reviewing(p).lists(later ? QJsonArray{}
                                     : QJsonArray{tipRow(firstTip, "settlement_review_required")});
            const auto damaged =
                "subathon_" + table + " WHERE " + QString(change).replace(",", " AND ");
            QCOMPARE(p.c.r.count(damaged), 0);
            p.relaunch(
                {"UPDATE subathon_" + table + " SET " + change + " WHERE receipt_id=" + blob(1)});
            QCOMPARE(p.c.r.count(damaged + " AND receipt_id=" + blob(1)), 1);
            QVERIFY(p.activate() && p.ack());
            if (later)
                QVERIFY(p.final(paid("two"), 1, Verdict::held,
                                ci::HoldReason::repeated_payment_reference));
            QVERIFY(p.intake->idle_rules());
            Reviewing review(p);
            const auto &pair = later ? secondTip : firstTip;
            review.refuses(rv::ListRequest{}, 503, "unavailable");
            review.refuses(rv::PreviewRequest{pair, reject}, 503, "unavailable");
            review.refuses(rejecting(pair), 503, "unavailable");
            if (later)
                earned(p.c);
            else
                unpaid(p.c, 0);
        });
    }
    void K15_repeats_an_overflow() {
        row([] {
            Providers p(tipFile());
            const auto huge = tip("large", "success", "EUR", "1" + std::string(599, '0'));
            QVERIFY(p.activate() && p.ack() &&
                    p.final(huge, 1, Verdict::held, ci::HoldReason::numeric_overflow) &&
                    p.final(tip(), 2, Verdict::held, ci::HoldReason::repeated_payment_reference));
            Reviewing review(p);
            review.lists({tipRow(firstTip, "repeated_payment_reference")});
            review.previews(firstTip, reject, "held", names("repeated_payment"));
            unpaid(p.c, 0);
        });
    }
    // #1877: a saved receipt of a backup is credited once after Continue, and never before.
    void B05_restored_cheer() {
        row([] {
            Providers p(providerFile(true, false));
            QVERIFY(p.activate());
            const auto lane = p.intake->status().lanes->twitch.value();
            bool drained = false;
            p.intake->receive(lane.active, cheer(),
                              {1000, "connection", lane.configuration, lane.modifier_context},
                              [&](auto) { p.intake->stop([&] { drained = true; }); });
            QVERIFY(QTest::qWaitFor([&] { return drained; }, 10000));
            p.intake.reset();
            continueRestored(p);
            const auto once = [&p] {
                return p.c.follows(85000) && p.c.r.count("subathon_receipts") == 1 &&
                       p.c.r.count("subathon_contributions") == 1 &&
                       p.c.r.count("subathon_app_effects") == 1;
            };
            QVERIFY(once());
            const auto before = p.c.r.image();
            const auto again = receive(p, p.intake->status().lanes->twitch->active, cheer());
            QVERIFY(again.intake && again.intake->result);
            QCOMPARE(again.intake->result->status, ci::IntakeStatus::exact_replay);
            p.drive();
            QVERIFY(p.c.r.image() == before && once());
        });
    }
    void B06_restored_tip() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            stopAfter(p, 0);
            continueRestored(p);
            earned(p.c);
            QVERIFY(p.ack());
            const auto before = p.c.r.image();
            QVERIFY(p.final(paid(), 1, Verdict::retry));
            QVERIFY(p.c.r.image() == before);
            earned(p.c);
            QCOMPARE(p.c.r.count("subathon_receipts"), 1);
            QCOMPARE(p.c.r.count("subathon_contributions"), 1);
        });
    }
    // #1944 part 2, sqlite-setup-sections-v1.md §5: L25 to L38 change the rules of the running
    // event around a receipt. The save is queued between the live check of the Cheer and its
    // receipt.
    void L25_cheer_behind_a_save() {
        row([] {
            IntakeHooks hooks;
            Providers p(true, false);
            p.detach();
            const auto x = live_arrival::more_time(p.c);
            QStringList order;
            bool armed = false;
            std::shared_ptr<live_rules::Save> save;
            const auto none = [&p] { return !p.c.r.count("subathon_receipts"); };
            hooks.live_passed = [&] {
                if (!armed)
                    return;
                order += none() ? "check" : "late";
                if (order.size() != 2) // The second check is the read before the receipt.
                    return;
                auto ask = live_arrival::asking(p.c, x);
                ask.stored = [&](const QString &) { order += none() ? "save" : "late"; };
                save = live_rules::queue(p.c.r, ask);
            };
            p.policy.hooks = &hooks;
            p.attach();
            QVERIFY(p.welcome());
            armed = true;
            p.event(ws::Text{
                1, notification("channel.cheer", R"("is_anonymous":false,"bits":250)", "m1")});
            p.drive();
            armed = false;
            QVERIFY(save);
            live_rules::ends(save, "staged committed", 1);
            live_arrival::in_force(p.c, x);
            QCOMPARE(order, (QStringList{"check", "check", "save", "check"}));
            QCOMPARE(p.opens, 1);
            live_arrival::arrived(p.c, x, {"eventsub-1"});
            QVERIFY(oneCheer(p.c, 87000));
            // The notice of a gift to one viewer only gets its receipt.
            p.event(ws::Text{
                1, notification("channel.subscribe", R"("tier":"1000","is_gift":true)", "m2")});
            p.drive();
            live_arrival::arrived(p.c, x, {"eventsub-1"}, 2);
            QVERIFY(p.c.r.count("subathon_receipts") == 2 && oneCheer(p.c, 87000));
        });
    }
    // The new rule asks for USD 4.20, which EUR 3.50 meets exactly at 1.20.
    void L26_changed_comparison() {
        row([] {
            Converting c(fileIn("EUR", "3.00"));
            auto &p = c.p;
            const auto x = live_arrival::saves(
                p.c, live_arrival::less(p.c.r.bytes, {{R"("amount":"3.00","currency":"EUR")",
                                                       R"("amount":"4.20","currency":"USD")"}}));
            QVERIFY(c.sends("EUR", "3.50"));
            live_arrival::arrived(p.c, x, astroSource(p, tip_rates::on(2, 9)));
            earnedLess(p.c);
            const auto table = c.rates.head();
            c.keeps({{"3.50", "EUR"}, "EUR", "1", "1"}, table,
                    {"rule-intake:1/plan", "rule-chain.plan:" + unitOperation(1, 1)});
            (void)c.root(table);
        });
    }
    // The save is queued behind the delivery and before its turn. The repeat keeps the first rules.
    void L27_overflow_behind_a_save() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            const auto huge = tip("large", "success", "EUR", digits.toStdString());
            const auto x = live_arrival::less(p.c.r.bytes);
            p.astroSink(ws::Text{p.connection, huge});
            auto ask = live_arrival::asking(p.c, x);
            bool before = false;
            ask.stored = [&](const QString &) { before = !p.c.r.count("subathon_intake_holds"); };
            live_rules::ends(live_rules::queue(p.c.r, ask), "staged committed", 1);
            live_arrival::in_force(p.c, x);
            QVERIFY(before);
            const auto lane = p.drive().astro.value();
            QVERIFY(lane.completions == 1 && lane.terminal->verdict == Verdict::held &&
                    lane.terminal->intake.result->hold == ci::HoldReason::numeric_overflow);
            live_arrival::overflowed(p.c, x, astroSource(p), digits);
            live_arrival::saves(p.c, live_rules::live(p.c.r.bytes, 2));
            QVERIFY(p.final(huge, 2, Verdict::retry, ci::HoldReason::numeric_overflow));
            live_arrival::overflowed(p.c, x, astroSource(p), digits);
        });
    }
    // The branch for an Item, which the parser of Astro never uses for such an amount.
    void L28_item_overflow() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            const auto x = live_arrival::saves(p.c, live_arrival::less(p.c.r.bytes));
            auto item = se::live_item(Forward{}.parse(paid()));
            item.facts.money->original_decimal = digits.toStdString();
            Owner owner(p);
            owner.binds = true;
            auto context = owner.lanes.astro.value();
            context.arrival.server_timestamp_utc_ms = 1000;
            context.arrival.connection_ref = "astro-1";
            bool sampled = false;
            const auto out = owner.run<ci::IntakeOutcome>(
                [&](const ci::Item &one) {
                    return std::get<std::optional<ci::CapturedSupport>>(
                               p.intake->capture(context, one))
                        .value();
                },
                [&](auto &service, auto done) {
                    const auto cut = [&](const auto &) -> std::optional<rule_intake::Cut> {
                        sampled = true;
                        return {};
                    };
                    require(rule_intake::receive(service, context.source, item, cut, done) ==
                                StorageError::none,
                            "queued");
                });
            QVERIFY(out.result && out.result->status == ci::IntakeStatus::held &&
                    out.result->hold == ci::HoldReason::numeric_overflow && !sampled);
            live_arrival::overflowed(p.c, x, {"astro-1"}, digits);
        });
    }
    // The same key keeps its one attempt. Another key of the same Cheer adds a second attempt.
    void L29_replay_and_retry() {
        row([] {
            Providers p(true, false);
            QVERIFY(p.activate());
            const auto lane = p.intake->status().lanes->twitch->active;
            const live_arrival::Source source{"connection"};
            const auto start = live_arrival::at_start(p.c);
            auto item = cheer();
            const auto sends = [&] { return receive(p, lane, item).intake->result->status; };
            const auto attempts = [&p] { return p.c.r.count("subathon_receipt_attempts"); };
            QCOMPARE(sends(), ci::IntakeStatus::committed);
            p.drive();
            live_arrival::arrived(p.c, start, source);
            QVERIFY(oneCheer(p.c, 85000));
            const auto x = live_arrival::saves(p.c, live_arrival::more_time(p.c));
            QCOMPARE(sends(), ci::IntakeStatus::exact_replay);
            QCOMPARE(attempts(), 1);
            item.key += "-again";
            QCOMPARE(sends(), ci::IntakeStatus::committed);
            p.drive();
            QCOMPARE(attempts(), 2);
            live_arrival::arrived(p.c, start, source);
            QVERIFY(p.c.r.count("subathon_receipts") == 1 && oneCheer(p.c, 85000));
            live_arrival::arrived(p.c, x, source, 1, 2);
        });
    }
    void L30_repeated_payment() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::admitted));
            const auto start = live_arrival::at_start(p.c);
            const auto x = live_arrival::saves(p.c, live_arrival::less(p.c.r.bytes));
            QVERIFY(
                p.final(tip("two"), 2, Verdict::held, ci::HoldReason::repeated_payment_reference));
            QCOMPARE(phase(p.c, 2), 3);
            waits(p.c, {Blocker::review_pending}, 2);
            QCOMPARE(p.c.r.inspect("SELECT reason,receipt_id FROM subathon_intake_holds"),
                     (SqlRows{{0, encode_receipt_uint64(2)}}));
            earned(p.c);
            live_arrival::arrived(p.c, start, astroSource(p));
            live_arrival::arrived(p.c, x, astroSource(p), 2);
        });
    }
    void L38_converted_tip() {
        row([] {
            constexpr auto utc = tip_rates::on(1, 13);
            Converting c(fileIn("EUR"), "F", utc);
            auto &p = c.p;
            const auto rates = c.rates.head();
            const auto x = live_arrival::saves(p.c, live_arrival::less(p.c.r.bytes));
            QVERIFY(c.sends("USD", "5.04"));
            const auto entry = p.c.r.inspect("SELECT provenance FROM subathon_intake_entries");
            QVERIFY(entry.size() == 1 && entry[0][0].toByteArray().startsWith("AIC1\4"));
            live_arrival::arrived(p.c, x, astroSource(p, utc));
            earnedLess(p.c);
            converted(p.c, usdTip, rates);
        });
    }
    // #1847: B01 to B41 of the same section. The owner accepts a held tip.
    void B01_accepts_data() {
        QTest::addColumn<bool>("open"); // the settlement needs the owner
        QTest::addColumn<int>("pause");
        QTest::addColumn<QByteArray>("reasons");
        QTest::addColumn<std::string>("settle");
        QTest::newRow("B01-pause") << false << int(Pause::stays) << QByteArray("paused")
                                   << std::string(R"([ "\u0070aused" ])");
        QTest::newRow("B02-completion")
            << true << int(Pause::no) << QByteArray(reviewed) << std::string(onlyLabel);
        QTest::newRow("B03-both") << true << int(Pause::ended)
                                  << QByteArray("settlement_review_required paused")
                                  << std::string(bothChoices);
    }
    void B01_accepts() {
        QFETCH(bool, open);
        QFETCH(int, pause);
        QFETCH(QByteArray, reasons);
        QFETCH(std::string, settle);
        row([&] {
            Providers p(open ? reviewFile() : tipFile());
            Tip tip(p, Pause(pause), tipRow(firstTip, reasons));
            QCOMPARE(p.c.r.inspect("SELECT review FROM subathon_contributions"),
                     (SqlRows{{pause ? 0 : 1}}));
            const auto consent = tip.offers({settle});
            tip.applies(consent);
            counted(p.c, 1, open ? 0 : 1, open);
            QCOMPARE(p.c.r.call(Route::state).find(R"("pause_reasons":["manual"])") !=
                         std::string::npos,
                     Pause(pause) == Pause::stays);
            tip.repeats(consent);
            auto more = consent;
            more.settle = bothChoices;
            if (!open)
                tip.conflicts(more); // B21, one choice too many
        });
    }
    // #1944: the review keeps the rules of the receipt and the basis of its preview.
    void L33_review_of_a_held_tip() {
        row([] {
            Providers p(tipFile());
            Tip tip(p, Pause::stays, tipRow(firstTip, "paused"));
            const auto start = live_arrival::at_start(p.c);
            const auto consent = tip.offers({onlyPause});
            live_arrival::saves(p.c, live_arrival::less(p.c.r.bytes));
            tip.applies(consent);
            tip.repeats(consent);
            counted(p.c, 1, 1, false);
            live_arrival::arrived(p.c, start, astroSource(p));
            QVERIFY(p.c.r.call(Route::state).find(R"("pause_reasons":["manual"])") !=
                    std::string::npos);
        });
    }
    void B04_other_choices_data() {
        QTest::addColumn<bool>("open");
        QTest::addColumn<int>("pause");
        QTest::addColumn<std::string>("right");
        QTest::addColumn<std::string>("given");
        QTest::addColumn<bool>("held");
        const auto add = [](const char *name, bool open, Pause pause, const char *right,
                            const char *given, bool held) {
            QTest::newRow(name) << open << int(pause) << std::string(right) << std::string(given)
                                << held;
        };
        add("B04-no-completion", true, Pause::ended, bothChoices, onlyPause, true);
        add("B05-no-pause", true, Pause::ended, bothChoices, onlyLabel, false);
        add("B06-nothing", true, Pause::no, onlyLabel, "", true);
        add("B07-too-much", false, Pause::stays, onlyPause, bothChoices, false);
    }
    void B04_other_choices() {
        QFETCH(bool, open);
        QFETCH(int, pause);
        QFETCH(std::string, right);
        QFETCH(std::string, given);
        QFETCH(bool, held);
        row([&] {
            Providers p(open ? reviewFile() : tipFile());
            Tip tip(p, Pause(pause),
                    !open   ? tipRow(firstTip, "paused")
                    : pause ? bothRow()
                            : tipRow(firstTip, reviewed));
            const auto refused = [&](const Consent &c) {
                held ? tip.answers(c, "held", names("settlement")) : tip.unsupported(c);
            };
            refused({given});
            refused(Consent{given}.with(tip.offers({right}).revision));
            attempted(p.c, {});
        });
    }
    void B08_invalid_choices_data() {
        QTest::addColumn<std::string>("settle");
        QTest::addColumn<std::string>("intent");
        const auto add = [](const char *name, const char *settle, const char *intent = "accept") {
            QTest::newRow(name) << std::string(settle) << std::string(intent);
        };
        add("B08-unknown", R"(["pause"])");
        add("B09-twice", R"(["paused","paused"])");
        add("B10-reversed", R"(["accept_labelled_completion","paused"])");
        add("B11-empty", "[]");
        add("B12-scalar", R"("paused")");
        add("B13-third", R"(["paused","accept_labelled_completion","paused"])");
        add("B14-reject", onlyPause, "reject");
    }
    void B08_invalid_choices() {
        QFETCH(std::string, settle);
        QFETCH(std::string, intent);
        row([&] {
            for (const auto route : {rv::Route::preview, rv::Route::decision}) {
                (void)Consent{onlyPause}.request(route); // the same request with a valid list
                rv::Request none;
                QVERIFY((Consent{settle, firstTip, intent}.refused(route, none) ==
                         auth_body::BodyCause::invalid_primitive));
                QVERIFY(!std::get<rv::ListRequest>(none).after);
            }
        });
    }
    // Reasons that no choice settles. The rows a and b accept the settlement by the server file.
    void B15_stays_held_data() {
        QTest::addColumn<int>("kind");
        QTest::addColumn<bool>("paused");
        QTest::addColumn<bool>("open");
        QTest::addColumn<QByteArray>("reasons");
        QTest::addColumn<QStringList>("settles");
        QTest::addColumn<QByteArray>("blockers");
        const auto add = [](const char *name, Kind kind, bool paused, bool open,
                            const QByteArray &reasons, const QStringList &settles,
                            const char *blockers) {
            QTest::newRow(name) << int(kind) << paused << open << reasons << settles
                                << QByteArray(blockers);
        };
        const QByteArray label = QByteArray(reviewed) + ' ';
        for (const auto &[kind, name, reason] :
             std::vector<std::tuple<Kind, QByteArray, QByteArray>>{
                 {rate, "B15", "missing_rate"}, {resolution, "B16", "valuation_unresolved"}}) {
            add(name + "a", kind, false, false, reason, {""}, "valuation");
            add(name + "b", kind, true, false, reason + " paused", {onlyPause}, "valuation");
            add(name + "c", kind, false, true, label + reason, {onlyLabel}, "valuation");
            add(name + "d", kind, true, true, label + reason + " paused", {bothChoices},
                "valuation");
        }
        const auto record = label + "settlement_record_only";
        add("B17a", recorded, false, false, record, {"", onlyLabel}, "settlement");
        add("B17b", recorded, true, false, record + " paused", {onlyPause, bothChoices},
            "settlement");
        const QByteArray again = "repeated_payment_reference";
        add("B18a", repeated, false, false, again, {""}, "repeated_payment");
        add("B18b", repeated, true, false, "paused " + again, {onlyPause}, "repeated_payment");
        add("B18c", repeated, false, true, label + again, {onlyLabel}, "repeated_payment");
        add("B18d", repeated, true, true, label + "paused " + again, {bothChoices},
            "repeated_payment");
        const auto status = "evidence_review_required " + QByteArray(reviewed);
        add("B19a", unknown, false, false, status, {"", onlyLabel}, "evidence settlement");
        add("B19b", unknown, true, false, status + " paused", {onlyPause, bothChoices},
            "evidence settlement");
        add("B20", absent, true, false, status + " settlement_record_only missing_rate paused",
            {bothChoices}, "evidence valuation settlement");
    }
    void B15_stays_held() {
        QFETCH(int, kind);
        QFETCH(bool, paused);
        QFETCH(bool, open);
        QFETCH(QByteArray, reasons);
        QFETCH(QStringList, settles);
        QFETCH(QByteArray, blockers);
        row([&] {
            const bool foreign = kind == rate || kind == resolution || kind == absent,
                       reported = kind != unknown && kind != absent, again = kind == repeated,
                       later = again && !open;
            const std::string amount = kind == resolution ? "5.04" : "4.20",
                              currency = foreign ? "USD" : "EUR";
            Converting c(edit(fileIn("EUR"), "accept_provider_settlement",
                              open                                 ? "require_settlement_review"
                              : kind == recorded || kind == absent ? "record_only"
                                                                   : "accept_provider_settlement"),
                         kind == resolution ? "F" : "");
            auto &p = c.p;
            if (kind == resolution)
                account_sessions_fixture::Observer(p.c.r.db).rows(
                    "UPDATE subathon_rate_decisions SET decision_format=CAST("
                    "substr(decision_format,1,length(decision_format)-1)||'x' AS BLOB)");
            if (later)
                QVERIFY(p.final(tip(), 1, Verdict::admitted));
            else if (again)
                QVERIFY(p.final(tip("large", "success", "EUR", "1" + std::string(599, '0')), 1,
                                Verdict::held, ci::HoldReason::numeric_overflow));
            auto frame = again ? tip(later ? "two" : "one")
                               : paid("one", reported || kind == absent ? "success" : "unknown",
                                      currency, amount);
            if (kind == absent)
                frame = altered(frame, R"("status":"success",)", "");
            const auto pair = later ? secondTip : firstTip;
            Tip held(p, paused ? Pause::stays : Pause::no,
                     tipRow(pair, reasons, amount.c_str(), currency.c_str(), tip_rates::on(2, 9),
                            reported ? "refund_coverage_unverified" : "unclassified"),
                     frame, again ? 2 : 1,
                     again ? std::optional(ci::HoldReason::repeated_payment_reference)
                           : std::nullopt);
            for (const auto &settle : settles)
                held.answers({settle.toStdString(), pair}, "held", names(blockers));
            if (again) {
                const auto all = names((open ? "settlement " : "") + blockers);
                held.review->previews(pair, reject, "held", all);
                held.review->reads(rejecting(pair),
                                   Reviewing::undecided(pair, reject, "held", all));
            }
            QCOMPARE(p.c.r.count("subathon_intake_holds WHERE reason=0"), again);
            QCOMPARE(p.c.r.inspect("SELECT payment_evidence,original_decimal,currency,missing_rate,"
                                   "resolution_ref IS NULL,settlement FROM subathon_contributions "
                                   "WHERE original_receipt_id=" +
                                   blob(int(pair.receipt.value))),
                     (SqlRows{{reported ? 2 : 0, QByteArray::fromStdString(amount),
                               QByteArray::fromStdString(currency),
                               int(foreign && kind != resolution), int(foreign), 0}}));
            if (later) {
                QCOMPARE(phase(p.c, 2), 3);
                return earned(p.c);
            }
            attempted(p.c, {});
            if (kind != unknown)
                return;
            const auto no = rejecting(pair, held.review->ready(pair, blockers));
            QCOMPARE(parsed(held.review->post(no)), rejected());
            held.review->reads(no, rejected());
            held.review->lists({});
            unpaid(p.c, 0);
        });
    }
    // The stored request holds the revision and none of the choices.
    void B21_repeats() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::ended, bothRow());
            const auto consent = tip.offers({bothChoices});
            (void)tip.review->post(consent.decision()); // the client never reads this reply
            std::vector<Consent> others(3, consent);
            others[0].settle = onlyPause;
            others[1].reason = "late";
            others[2].revision = QByteArray(64, '0');
            for (int launch = 0; launch < 2; ++launch) {
                if (launch)
                    tip.restart();
                tip.repeats(consent);
                for (const auto &other : others)
                    tip.conflicts(other);
            }
            using decision::field, decision::num;
            const auto owner = field("A");
            QCOMPARE(p.c.r.inspect("SELECT manifest FROM subathon_review_work"),
                     (SqlRows{{"SRW1" + field("I") + field("review") + field("reviewed-credit:61") +
                               num(0, 1) + owner + owner + num(1, 4) + num(0) + num(1) + num(0, 1) +
                               field("SRP1" + QByteArray::fromHex(consent.revision)) +
                               QByteArray(10, '\0') + field("61") + field("checked")}}));
            counted(p.c);
        });
    }
    void B22_two_clients() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::no, tipRow(firstTip, reviewed));
            const auto first = tip.offers({onlyLabel});
            auto second = tip.offers({onlyLabel});
            second.operation = "62";
            tip.applies(first);
            tip.conflicts(second);
            counted(p.c);
        });
    }
    void B23_delivered_again() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::no, tipRow(firstTip, reviewed));
            tip.applies(tip.offers({onlyLabel}));
            tip.restart();
            const auto image = p.c.r.image();
            QVERIFY(p.final(paid(), 1, Verdict::retry) &&
                    p.final(paid("one", "success", "EUR", "4.2"), 2, Verdict::conflict));
            QVERIFY(p.c.r.image() == image);
            counted(p.c);
        });
    }
    void B24_closes_an_attempt() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::ended, bothRow());
            const auto old = tip.offers({bothChoices});
            tip.cut(old, dies({Step::attempted}));
            attempted(p.c, {openUnit});
            tip.restart();
            auto row = bothRow();
            row["needs_resume"] = true;
            row["resume_unit"] = "U1";
            tip.review->lists({row});
            tip.answers(old, "needs_resume", QJsonValue::Null);
            const auto refuses = [&](const char *unit, const char *operation, int status,
                                     const char *code) {
                tip.review->refuses(rv::ResumeRequest{firstTip, unit, operation}, status, code);
            };
            refuses("U2", "r", 409, "conflict");
            tip.resumes();
            tip.restart();
            tip.resumes();
            attempted(p.c, {resumedUnit});
            refuses("U1", "s", 409, "conflict");
            tip.conflicts(old);
            tip.review->lists({bothRow()});
            const auto fresh = tip.offers({bothChoices});
            QVERIFY(fresh.revision != old.revision);
            tip.applies(fresh);
            counted(p.c, 2);
            refuses("U1", "r", 503, "unavailable");
        });
    }
    void B25_rolled_back() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::ended, bothRow());
            const auto consent = tip.offers({bothChoices});
            tip.cut(consent, dies({Step::credited, Step::closed}));
            attempted(p.c, {rolledBack});
            tip.restart();
            tip.review->lists({bothRow()});
            tip.applies(consent);
            counted(p.c, 2);
        });
    }
    void B26_reply_lost() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::no, tipRow(firstTip, reviewed));
            const auto consent = tip.offers({onlyLabel});
            tip.cut(consent, dies({Step::published}));
            tip.restart();
            counted(p.c);
            tip.repeats(consent);
        });
    }
    void B27_unknown_commit() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::ended, bothRow());
            const auto consent = tip.offers({bothChoices});
            tip.cut(
                consent,
                [&p](Step step) {
                    if (step == Step::between)
                        require(subathon::server::testing::SqliteWriterWorkAccess::
                                        inject_next_control_ack_loss(
                                            *p.c.r.writer, decision::Fault::lose_next_commit_ack) ==
                                    StorageError::none,
                                "the next COMMIT stays unknown");
                },
                "outcome_unknown");
            tip.reopen(limits, true);
            tip.repeats(consent);
            counted(p.c);
        });
    }
    void B28_rates_of_the_receipt() {
        row([] {
            Converting c(fileIn("EUR"));
            const auto kept = c.rates.head();
            Tip tip(c.p, Pause::stays,
                    tipRow(firstTip, "paused", "5.04", "USD", tip_rates::on(2, 9)),
                    paid("one", "success", "USD", "5.04"));
            const auto consent = tip.offers({onlyPause});
            c.rates.publish(tip_rates::G);
            QCOMPARE(tip.offers({onlyPause}).revision, consent.revision);
            tip.applies(consent);
            const auto root = c.p.c.r.inspect("SELECT document FROM subathon_rule_chain_captures");
            QVERIFY(root.size() == 1 && root[0][0].toByteArray().startsWith("RCC2"));
            const auto rates = rs::codec::decode_capture(root[0][0].toByteArray()).arrival_rates;
            QVERIFY(rates && core::encode_valuation_snapshot(*rates).document ==
                                 core::encode_valuation_snapshot(kept).document);
            tip.restart();
            tip.repeats(consent);
            counted(c.p.c, 1, 1, false);
            converted(c.p.c, usdTip, kept);
        });
    }
    void B29_another_account() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::ended, bothRow());
            const auto denied = [&](Consent c) {
                tip.review->account = 'B';
                for (const auto &pair : {firstTip, Pair{{9}, {9}}}) {
                    c.pair = pair;
                    for (const auto &request : std::vector<rv::Request>{
                             c.preview(), c.decision(), rv::ResumeRequest{pair, "U1", "r"}})
                        tip.review->refuses(request, 403, "not_authorized");
                }
                tip.review->account = 'A';
            };
            auto consent = tip.offers({bothChoices});
            denied(consent);
            tip.cut(consent, dies({Step::attempted}));
            tip.restart();
            denied(consent);
            tip.resumes();
            consent = tip.offers({bothChoices});
            tip.applies(consent);
            denied(consent);
            counted(p.c, 2);
        });
    }
    void B30_twitch_has_no_choice() {
        row([] {
            Providers p(tipFile(true, "require_settlement_review"), 2);
            QVERIFY(p.welcome() && p.ack());
            p.c.manual(true);
            p.event(
                ws::Text{1, notification("channel.cheer", R"("is_anonymous":false,"bits":250)")});
            p.drive();
            Tip cheer(p);
            auto row = rowOf(firstTip, "cheer");
            row["amount"] = "250";
            cheer.review->lists({row});
            cheer.unsupported({onlyPause});
            const auto consent = cheer.offers(
                {""}, parsed(R"({"main_added_ms":"0","debt_repaid_ms":"0","cap_loss_ms":"0",
"micro_points":"0","track_ref":"747261636b","crossings":[]})"));
            cheer.applies(consent, "0 0 0 0");
            QCOMPARE(phase(p.c), 4);
            unpaid(p.c, 1);
        });
    }
    void B31_old_revision() {
        row([] {
            Providers p(tipFile());
            Tip tip(p, Pause::stays, tipRow(firstTip, "paused"));
            const auto rejects = tip.review->ready(firstTip, "", suppressed());
            tip.conflicts(Consent{onlyPause}.with(
                QByteArray(reinterpret_cast<const char *>(rejects.data()), 32).toHex()));
            const auto old = tip.offers({onlyPause});
            p.c.manual(false);
            p.drive();
            tip.conflicts(old);
            attempted(p.c, {});
            const auto fresh = tip.offers({onlyPause});
            QVERIFY(fresh.revision != old.revision);
            tip.applies(fresh);
            counted(p.c, 1, 1, false);
        });
    }
    void B32_largest() {
        row([] {
            Converting c(largestFile(), "");
            auto &p = c.p;
            c.rates.publish(everyCurrency());
            Tip(p).reopen(production_profile.writer);
            QVERIFY(production_chain_limits(*p.c.r.writer));
            Tip tip(p, Pause::stays,
                    tipRow(firstTip, "settlement_review_required paused", "5.04", "USD",
                           tip_rates::on(2, 9)),
                    paid("one", "success", "USD", "5.04"));
            auto award = parsed(R"({"main_added_ms":"31","debt_repaid_ms":"0","cap_loss_ms":"0",
"micro_points":"64000000","track_ref":"747261636b"})");
            QJsonArray crossings;
            Targets targets;
            for (int i = 1; i <= 64; ++i) {
                targets.push_back(i * point);
                crossings.append(
                    QJsonObject{{"milestone_ref", QString(("m" + QByteArray::number(i)).toHex())},
                                {"target_micro_points", QString::number(targets.back())}});
            }
            award["crossings"] = crossings;
            Consent largest{bothChoices};
            largest.operation = QByteArray(113, 'a').toHex().toStdString();
            largest.reason = std::string(256, 'r');
            const auto cut = tip.offers(largest, award);
            tip.cut(cut, dies({Step::attempted}));
            tip.reopen(production_profile.writer);
            tip.resumes();
            attempted(p.c, {resumedUnit});
            const auto consent = tip.offers(largest, award);
            tip.applies(consent, "31 0 0 64000000");
            tip.reopen(production_profile.writer);
            tip.review->reads(consent.decision(), consent.applied("31 0 0 64000000"));
            QVERIFY(p.c.follows(80031, 64 * point));
            awards(p.c, 1, 32);
            reached(p.c, targets, {{1, 64 * point, 64, 2}});
        });
    }
    void B33_other_actor() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::no, tipRow(firstTip, reviewed));
            const auto consent = tip.offers({onlyLabel});
            tip.applies(consent);
            counted(p.c);
            const QString table = "subathon_contribution_settlements";
            tip.restart({"UPDATE " + table + " SET decision_actor_ref=X'42'"});
            QCOMPARE(p.c.r.count(table + " WHERE decision_actor_ref=X'42'"), 1);
            QVERIFY(p.intake->idle_rules());
            tip.review->refuses(consent.decision(), 503, "unavailable");
            tip.restart({"UPDATE " + table + " SET decision_choice=NULL,decision_ref=NULL," +
                         "decision_actor_ref=NULL"});
            QCOMPARE(p.c.r.count(table + " WHERE policy=0 AND decision_choice IS NULL"), 1);
            QVERIFY(p.intake->idle_rules());
            tip.review->refuses(consent.decision(), 503, "unavailable");
            earned(p.c);
        });
    }
    void B36_other_origin() {
        row([] {
            Providers p(tipFile());
            const auto huge = tip("large", "success", "EUR", "1" + std::string(599, '0'));
            QVERIFY(p.activate() && p.ack() &&
                    p.final(huge, 1, Verdict::held, ci::HoldReason::numeric_overflow));
            Tip held(p, Pause::no, tipRow(firstTip, "repeated_payment_reference"), tip(), 2,
                     ci::HoldReason::repeated_payment_reference);
            const QString hold = " WHERE reason=1 AND receipt_id IS NULL AND intake_ref=(SELECT "
                                 "intake_ref FROM subathon_intake_holds WHERE reason=1)",
                          other = "origin_account=CAST('room-2' AS BLOB)";
            held.restart({"UPDATE subathon_intake_holds SET " + other + hold});
            QCOMPARE(p.c.r.count("subathon_intake_holds" + hold + " AND " + other), 1);
            QVERIFY(p.intake->idle_rules());
            for (const auto &request : std::vector<rv::Request>{
                     rv::ListRequest{}, rv::PreviewRequest{firstTip, reject}, rejecting(firstTip)})
                held.review->refuses(request, 503, "unavailable");
            unpaid(p.c, 0);
        });
    }
    void B37_changed_pause() {
        row([] {
            Providers p(reviewFile());
            Tip tip(p, Pause::ended, bothRow());
            const auto consent = tip.offers({bothChoices});
            tip.applies(consent);
            counted(p.c);
            const QString table = "subathon_retained_contexts",
                          arrival = " WHERE reference=CAST('rule-intake:1/arrival' AS BLOB)";
            const auto read = [&] {
                return p.c.r.inspect("SELECT document FROM " + table + arrival)[0][0].toByteArray();
            };
            auto bytes = read();
            QVERIFY(bytes.startsWith(QByteArray("RI1\1", 4)));
            bytes[3] = 0;
            auto other = consent;
            other.settle = onlyLabel;
            tip.contradicts("UPDATE " + table + " SET document=X'" + bytes.toHex() + "'" + arrival,
                            {consent, other});
            QCOMPARE(read(), bytes);
        });
    }
    void B38_changed_settlement_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("B38-other-form")
            << "policy=1,decision_choice=NULL,decision_ref=NULL,decision_actor_ref=NULL";
        QTest::newRow("B38-reference") << "policy_ref=CAST('other' AS BLOB)";
    }
    void B38_changed_settlement() {
        QFETCH(QString, change);
        row([&] {
            Providers p(reviewFile());
            Tip tip(p, Pause::no, tipRow(firstTip, reviewed));
            const auto consent = tip.offers({onlyLabel});
            tip.applies(consent);
            counted(p.c);
            auto other = consent;
            other.settle.clear();
            const QString table = "subathon_contribution_settlements";
            tip.contradicts("UPDATE " + table + " SET " + change, {consent, other});
            QCOMPARE(p.c.r.count(table + " WHERE " +
                                 (change.startsWith("policy=")
                                      ? QString("policy=1 AND decision_choice IS NULL")
                                      : change)),
                     1);
        });
    }
    void B39_long_rules() {
        row([] {
            Providers p(longRules(reviewFile()));
            storedLong(p.c);
            Tip tip(p, Pause::no, tipRow(firstTip, reviewed));
            const auto consent = tip.offers({onlyLabel});
            tip.applies(consent);
            counted(p.c);
            tip.restart();
            tip.repeats(consent);
            counted(p.c);
        });
    }
    // The same rules without a review.
    void B40_credits_with_long_rules_data() {
        QTest::addColumn<bool>("twitch");
        QTest::newRow("B40-cheer") << true;
        QTest::newRow("B40-tip") << false;
    }
    void B40_credits_with_long_rules() {
        QFETCH(bool, twitch);
        row([&] {
            Providers p(longRules(twitch ? providerFile(true, false) : tipFile()));
            storedLong(p.c);
            if (twitch) {
                QVERIFY(p.welcome());
                p.event(ws::Text{
                    1, notification("channel.cheer", R"("is_anonymous":false,"bits":250)")});
                p.drive();
            } else {
                QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            }
            for (int launch = 0; launch < 2; ++launch) {
                if (launch) {
                    p.relaunch();
                    QVERIFY(p.activate());
                }
                // The phase of the receipt, the credits and whether the rule host runs.
                QCOMPARE((SqlRow{phase(p.c), int(p.c.r.count("subathon_app_operations")),
                                 p.intake->idle_rules() != nullptr}),
                         (SqlRow{4, 1, true}));
                if (!twitch) {
                    earned(p.c);
                    continue;
                }
                awards(p.c, 1, 1);
                QVERIFY(p.c.follows(85000));
            }
        });
    }
    // T57 accepted. The later rates give 3.78 USD, so with them the rule would not match.
    void B41_compared_with_the_receipt() {
        row([] {
            const auto utc = tip_rates::on(1, 13);
            Converting c(fileIn("EUR", "4.20", "USD"), "F", utc);
            const auto kept = c.rates.head();
            Tip tip(c.p, Pause::ended, tipRow(firstTip, "paused", "4.20", "EUR", utc));
            const tip_rates::Reply later{tip_rates::on(2, 8), "2026-12-02", {{"USD", "0.90"}}};
            c.rates.publish(later);
            const auto now = c.rates.head();
            quoted(now.data(), {eurTip.money, "EUR", "1", "1", {later, tip_rates::F}});
            const auto units = [&now](const std::string &currency) {
                const auto &all = now.data().components.at(0).members;
                const auto at = std::ranges::find(all, currency, &core::RatePotential::currency);
                require(at != all.end(), "a rate in force");
                return at->weight;
            };
            QVERIFY(units("USD") * 10 == units("EUR") * 9);
            const auto consent = tip.offers({onlyPause});
            tip.applies(consent);
            for (int launch = 0; launch < 2; ++launch) {
                if (launch)
                    tip.restart();
                tip.repeats(consent);
                counted(c.p.c, 1, 1, false);
                c.compared(eurTip, kept, RuleAnswer::selected);
            }
        });
    }
    // #1677: several previews in one read.
    void B42_several_rates() {
        row([] {
            Unvalued c;
            QVERIFY(c.p.final(paid("two", "success", "USD", "5.04"), 2, Verdict::admitted));
            waits(c.p.c, {Blocker::missing_rate}, 2);
            Reported reported(c.p);
            Posted posted{reported};
            posted.previews(
                {accepting(secondTip, {{"manual_inverse_rate", "1.2000"}}), accepting(firstTip)},
                {rowFor(firstTip, QJsonValue::Null),
                 rowFor(secondTip, suppressed(), byHand.shown())});
            c.publish(tip_rates::F);
            const QJsonObject recorded{{"settle", QJsonArray{"use_recorded_rate"}}};
            const auto shown = conversion("5/6", "21/5");
            posted.previews(
                {accepting(secondTip, recorded), accepting(firstTip, recorded)},
                {rowFor(firstTip, suppressed(), shown), rowFor(secondTip, secondAward(), shown)});
            for (const int receipt : {1, 2})
                waits(c.p.c, {Blocker::missing_rate}, receipt);
            attempted(c.p.c, {});
        });
    }
    void B43_several_or_nothing() {
        const QJsonObject label{{"settle", QJsonArray{"accept_labelled_completion"}}};
        row([&] {
            Providers p(reviewFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            Reported reported(p);
            Posted posted{reported};
            const QJsonArray items{accepting(firstTip, label), accepting(secondTip, label)},
                rows{rowFor(firstTip, suppressed()), rowFor(secondTip, secondAward())};
            const auto revisions = posted.previews(items, rows);
            // The entry, admission, authorization and disclosure of each row, and the end.
            QCOMPARE(reported.list->checks, 1 + 2 * 3 + 1);
            reported.list->expires = 8;
            const auto image = p.c.r.image();
            const auto reply = posted.sends(severalPreviews, {{"items", items}});
            QCOMPARE(int(reply.status), 401);
            QCOMPARE(parsed(reply.body), failed("not_authorized"));
            QCOMPARE(reported.list->checks, 8);
            QVERIFY(p.c.r.image() == image);
            reported.list->expires = 0;
            QVERIFY(posted.previews(items, rows) == revisions);
        });
        row([] {
            Unvalued c({.blockers = {Blocker::valuation_unresolved},
                        .reasons = "valuation_unresolved",
                        .damaged = true});
            QVERIFY(c.p.final(paid("two", "success", "USD", "5.04"), 2, Verdict::admitted));
            Reported reported(c.p);
            Posted posted{reported};
            const auto first = accepting(firstTip, {{"manual_inverse_rate", "1.2000"}});
            const QJsonObject recorded{{"settle", QJsonArray{"use_recorded_rate"}}};
            posted.refuses(severalPreviews,
                           {{"items", QJsonArray{first, accepting(secondTip, recorded)}}}, 503,
                           "unavailable");
            posted.previews(QJsonArray{first}, {rowFor(firstTip, suppressed(), byHand.shown())});
        });
    }
    // The time that runs between the preview and the decisions changes neither.
    void B44_several_while_it_runs() {
        row([] {
            Providers p(
                edit(reviewFile(), R"("maximum_main_ms": 82000)", R"("maximum_main_ms": null)"));
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            Reported reported(p);
            Posted posted{reported};
            const QJsonObject label{{"settle", QJsonArray{"accept_labelled_completion"}}},
                whole{{"main_added_ms", "5000"}, {"cap_loss_ms", "0"}};
            const auto revisions =
                posted.previews({accepting(firstTip, label), accepting(secondTip, label)},
                                {rowFor(firstTip, with(suppressed(), whole)),
                                 rowFor(secondTip, with(secondAward(), whole))});
            Reviewing review(p);
            for (const int i : {0, 1}) {
                p.now = 1000 * (i + 1);
                p.c.r.now = {p.now, 1000 + p.now};
                const auto consent =
                    Consent{onlyLabel, i ? secondTip : firstTip, "accept", i ? "62" : "61"}.with(
                        revisions.at(std::size_t(i)));
                QCOMPARE(parsed(review.post(consent.decision())),
                         consent.applied("5000 0 0 2500000"));
                QVERIFY(p.c.follows(84000 + 4000 * i, 2500000 * (i + 1)));
            }
            reached(p.c, tipTargets, {{1, 2500000, 2}, {2, 5000000, 1}});
            QCOMPARE(p.c.r.count("subathon_review_entries JOIN subathon_app_operations ON "
                                 "operation_scope=application_scope AND "
                                 "operation_ref=application_ref WHERE decision_kind=1"),
                     2);
        });
    }
    // #2123: the clock runs on after the preview. The first Accept fills the cap.
    void B45_several_at_the_cap() {
        row([] {
            Unvalued c;
            QVERIFY(c.p.final(paid("two", "success", "USD", "5.04"), 2, Verdict::admitted));
            c.publish(tip_rates::F);
            Reported reported(c.p);
            Posted posted{reported};
            const auto revisions =
                posted.previews({accepting(firstTip, {{"settle", QJsonArray{"use_recorded_rate"}}}),
                                 accepting(secondTip, {{"manual_inverse_rate", "1.2000"}})},
                                {rowFor(firstTip, suppressed(), conversion("5/6", "21/5")),
                                 rowFor(secondTip, secondAward(), byHand.shown())});
            Reviewing review(c.p);
            const auto first = Consent{onlyRate}.with(revisions.at(0));
            QCOMPARE(parsed(review.post(first.decision())), first.applied());
            QVERIFY(c.p.c.follows(82000, 2500000));
            auto second = byHand.with().with(revisions.at(1));
            second.pair = secondTip;
            second.operation = "62";
            c.p.c.r.now = {1000, 2000};
            auto other = second;
            other.manual = Entered{.decimal = "1.20", .inverse = true}.json();
            review.refuses(other.decision(), 409, "conflict");
            const auto applied = second.applied("1000 0 4000 2500000");
            QCOMPARE(parsed(review.post(second.decision())), applied);
            QVERIFY(c.p.c.follows(82000, 5000000));
            reached(c.p.c, tipTargets, {{1, 2500000, 2}, {2, 5000000, 1}});
            QCOMPARE(c.p.c.r.count("subathon_review_entries JOIN subathon_app_operations ON "
                                   "operation_scope=application_scope AND "
                                   "operation_ref=application_ref WHERE decision_kind=1"),
                     2);
            c.p.c.r.now = {2000, 3000};
            review.reads(second.decision(), applied);
        });
    }
    // A full refund restores time and points but not the milestones, so the crossings change.
    void B46_other_crossings() {
        row([] {
            Providers p(reviewFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            Reported reported(p);
            Posted posted{reported};
            const QJsonArray items{
                accepting(secondTip, {{"settle", QJsonArray{"accept_labelled_completion"}}})};
            const auto old = posted.previews(items, {rowFor(secondTip, suppressed())});
            Reviewing review(p);
            const Consent first{onlyLabel};
            const auto shown = review.revision(
                first.preview(), Reviewing::undecided(firstTip, accept, "ready", QJsonArray{}),
                suppressed());
            QCOMPARE(parsed(review.post(first.with(shown).decision())), first.applied());
            const auto all = tenths(0, 10);
            const auto ask = reported.previews({.money = "4.20"}, all, determined({2000}));
            QVERIFY(reported.refund(ask).value ==
                    Report(3, "A", "checked", 1000, 1, core::ReceiptMoney{"4.20", "EUR"},
                           Policy::StopAtZero, all.time, all.units, projects({2000}).timer, 0));
            QVERIFY(p.c.follows(80000));
            reached(p.c, tipTargets, {{1, 2500000, 2}});
            p.c.r.now = {1000, 2000};
            review.refuses(Consent{onlyLabel, secondTip, "accept", "62"}.with(old.at(0)).decision(),
                           409, "conflict");
            posted.previews(items,
                            {rowFor(secondTip, with(suppressed(), {{"main_added_ms", "3000"},
                                                                   {"cap_loss_ms", "2000"},
                                                                   {"crossings", QJsonArray{}}}))});
        });
    }
    // A Cheer that earns nothing. Repaid debt changes its consent, more time alone does not.
    void B47_other_debt() {
        row([] {
            correction::Case k(fileFor(100));
            const correction::Timer owing{0, 120000, 50, 1}, paid{0, 120000, 0, 1};
            k.accept({-150, "one", correction::carry}, {100}, owing, "00020001",
                     {-150, -100, 0, 50, 0, 0});
            Cheer lane(k.c, true);
            preview::Review review(k.c);
            review.held(lane, 249);
            k.c.manual(false);
            const auto before = review.first();
            QVERIFY(before.status == preview::S::ready && before.basis);
            k.accept({50, "two"}, owing, paid, "0000", {50, 0, 50, 0, 0, 0});
            k.c.r.now = {1000, 2000};
            review.expect(preview::S::stale);
            review.q.previous.reset();
            const auto award = review.award();
            QVERIFY(award.requests.empty() && award.actuals.empty() && !award.main_added_ms &&
                    !award.debt_repaid_ms && !award.cap_loss_ms && !award.micro_points);
            const auto fresh = review.q.previous;
            k.accept({5000, "three"}, {0, 119000, 0, 1}, {5000, 119000}, "0000",
                     {5000, 5000, 0, 0, 0, 0}, {{1000, 2000, false}});
            QVERIFY(review.expect(preview::S::ready).basis == fresh);
        });
    }
    // The same rate of another day. Then only time passes.
    void B48_other_day() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto old = c.offers({onlyRate}, conversion("5/6", "21/5"));
            c.publish({tip_rates::on(2, 8), "2026-12-02", {{"USD", "1.20"}}});
            c.p.c.r.now = {1000, 2000};
            c.tip->conflicts(old);
            const auto fresh =
                c.offers({onlyRate}, conversion("5/6", "21/5", "2026-12-02"),
                         with(suppressed(), {{"main_added_ms", "3000"}, {"cap_loss_ms", "2000"}}));
            QVERIFY(fresh.revision != old.revision);
            c.p.c.r.now = {2000, 3000};
            c.tip->applies(fresh, "4000 0 1000 2500000");
            QVERIFY(c.p.c.follows(82000, 2500000));
        });
    }
    // #1576: the owner accepts a tip at the recorded rate in force.
    void R01_restarts() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            c.tip->restart();
            c.waiting();
            const auto shown = conversion("5/6", "21/5");
            const auto consent = c.offers({onlyRate}, shown);
            c.tip->restart();
            c.waiting();
            QCOMPARE(c.offers({onlyRate}, shown).revision, consent.revision);
            c.tip->applies(consent);
            for (int launch = 0; launch < 2; ++launch) {
                if (launch)
                    c.tip->restart();
                c.tip->repeats(consent);
                c.counted(consent);
            }
        });
    }
    void R02_without_the_choice() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            c.tip->restart();
            c.tip->answers({""}, "held", names("valuation"));
            c.waiting();
            const auto no = rejecting(firstTip, c.tip->review->ready(firstTip, "valuation"));
            QCOMPARE(parsed(c.tip->review->post(no)), rejected());
            c.tip->review->reads(no, rejected());
            c.tip->review->lists({});
            QCOMPARE(c.p.c.r.count("subathon_review_entries"), 1);
            unpaid(c.p.c, 0);
        });
    }
    void R03_no_such_rate() {
        row([] {
            Unvalued c({.currency = "CAD"});
            for (const bool published : {false, true}) {
                if (published)
                    c.publish(tip_rates::F);
                c.tip->answers({onlyRate}, "held", names("valuation"));
                c.waiting();
            }
        });
    }
    void R04_damaged_rates() {
        row([] {
            Unvalued c({.blockers = {Blocker::valuation_unresolved},
                        .reasons = "valuation_unresolved",
                        .damaged = true});
            for (const auto route : {rv::Route::preview, rv::Route::decision})
                c.tip->review->refuses(Consent{onlyRate}.request(route), 503, "unavailable");
            c.waiting();
        });
    }
    void R05_readable_again() {
        row([] {
            Unvalued c({.blockers = {Blocker::valuation_unresolved},
                        .reasons = "valuation_unresolved",
                        .damaged = true});
            account_sessions_fixture::Observer(c.p.c.r.db)
                .rows("UPDATE subathon_rate_decisions SET decision_format=X'" +
                      QString::fromLatin1(c.format.toHex()) + "'");
            c.used = c.rates.head();
            quoted(c.used->data(), usdTip);
            c.waiting();
            const auto consent = c.offers({onlyRate}, conversion("5/6", "21/5"));
            c.tip->applies(consent);
            c.counted(consent);
        });
    }
    void R06_other_reasons_stay() {
        row([] {
            Unvalued c(
                {.file = edit(fileIn("EUR"), "accept_provider_settlement", "record_only"),
                 .amount = "4.20",
                 .pause = Pause::ended,
                 .blockers = {Blocker::evidence_review_required,
                              Blocker::settlement_review_required, Blocker::settlement_record_only,
                              Blocker::missing_rate, Blocker::review_pending},
                 .reasons = "evidence_review_required settlement_review_required "
                            "settlement_record_only missing_rate paused",
                 .frame = altered(paid("one", "success", "USD"), R"("status":"success",)", ""),
                 .settlement = "unclassified"});
            c.publish(tip_rates::F);
            c.tip->answers({pauseRate}, "held", names("evidence settlement"));
            c.waiting();
        });
    }
    void R07_with_the_other_choices() {
        row([] {
            Unvalued c({.file = edit(fileIn("EUR"), "accept_provider_settlement",
                                     "require_settlement_review"),
                        .pause = Pause::ended,
                        .blockers = {Blocker::settlement_review_required, Blocker::missing_rate,
                                     Blocker::review_pending},
                        .reasons = "settlement_review_required missing_rate paused"});
            c.publish(tip_rates::F);
            c.tip->answers({pauseRate}, "held", names("settlement"));
            c.tip->unsupported({labelRate});
            c.waiting();
            const auto consent = c.offers({allChoices}, conversion("5/6", "21/5"));
            c.tip->applies(consent);
            c.counted(consent, usdTip, 1, true);
        });
    }
    void R08_rate_of_the_receipt() {
        row([] {
            Converting c(fileIn("EUR"));
            const auto kept = c.rates.head();
            Tip tip(c.p, Pause::stays,
                    tipRow(firstTip, "paused", "5.04", "USD", tip_rates::on(2, 9)),
                    paid("one", "success", "USD", "5.04"));
            tip.unsupported({pauseRate});
            c.rates.publish(tip_rates::G);
            const auto consent = tip.offers({onlyPause});
            tip.applies(consent);
            counted(c.p.c, 1, 1, false);
            converted(c.p.c, usdTip, kept);
        });
    }
    void R09_newer_rate() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto old = c.offers({onlyRate}, conversion("5/6", "21/5"));
            c.publish(tip_rates::G);
            c.tip->conflicts(old);
            c.waiting();
            const auto fresh =
                c.offers({onlyRate}, conversion("5/7", "18/5", "2026-12-02"), nothingEarned());
            QVERIFY(fresh.revision != old.revision);
            c.tip->applies(fresh, "0 0 0 0");
            QCOMPARE(phase(c.p.c), 4);
            unpaid(c.p.c, 1);
            c.valued(fresh, {{"5.04", "USD"}, "EUR", "5", "7", {tip_rates::G, tip_rates::F}});
        });
    }
    void R10_newer_day() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto old = c.offers({onlyRate}, conversion("5/6", "21/5"));
            const tip_rates::Reply same{tip_rates::on(2, 8), "2026-12-02", {{"USD", "1.20"}}};
            c.publish(same);
            c.tip->conflicts(old);
            c.waiting();
            const auto fresh = c.offers({onlyRate}, conversion("5/6", "21/5", "2026-12-02"));
            QVERIFY(fresh.revision != old.revision);
            c.tip->applies(fresh);
            c.counted(fresh, {{"5.04", "USD"}, "EUR", "5", "6", {same, tip_rates::F}});
        });
    }
    // The pin has no source day, and the preview says so.
    void R11_pin() {
        row([] {
            Unvalued c({.file = fileIn("GBP"), .amount = "7.875"});
            c.rates.pin();
            c.publish(tip_rates::F);
            const auto consent =
                c.offers({onlyRate}, conversion("8/15", "21/5", "2026-12-01", "GBP", true));
            c.tip->applies(consent);
            c.counted(consent, {{"7.875", "USD"}, "GBP", "8", "15", {tip_rates::F}, true});
        });
    }
    void R12_another_account() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto denied = [&](Consent asked) {
                c.tip->review->account = 'B';
                for (const auto &pair : {firstTip, Pair{{9}, {9}}}) {
                    asked.pair = pair;
                    for (const auto &request : {asked.preview(), asked.decision()})
                        c.tip->review->refuses(request, 403, "not_authorized");
                }
                c.tip->review->account = 'A';
            };
            const auto consent = c.offers({onlyRate}, conversion("5/6", "21/5"));
            denied(consent);
            c.waiting();
            c.tip->applies(consent);
            denied(consent);
            c.counted(consent);
        });
    }
    void R13_reply_lost() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto shown = conversion("5/6", "21/5");
            const auto consent = c.offers({onlyRate}, shown);
            std::vector<Consent> others(3, c.offers({onlyRate}, shown));
            others[0].operation = "62";
            others[1].reason = "late";
            others[2].settle.clear();
            c.tip->cut(consent, dies({Step::published}));
            c.tip->restart();
            c.rates.publish(tip_rates::G);
            c.tip->repeats(consent);
            for (const auto &other : others)
                c.tip->conflicts(other);
            c.tip->review->refuses(consent.preview(), 503, "unavailable");
            QVERIFY(c.p.final(paid("one", "success", "USD", "5.04"), 1, Verdict::retry));
            c.tip->repeats(consent);
            c.counted(consent);
        });
    }
    void R14_rolled_back() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto consent = c.offers({onlyRate}, conversion("5/6", "21/5"));
            c.tip->cut(consent, dies({Step::credited, Step::closed}));
            c.tip->restart();
            c.waiting({rolledBack});
            c.tip->applies(consent);
            c.counted(consent, usdTip, 2);
        });
    }
    void R15_closes_an_attempt() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto shown = conversion("5/6", "21/5");
            const auto old = c.offers({onlyRate}, shown);
            c.tip->cut(old, dies({Step::attempted}));
            c.tip->restart();
            auto open = c.row;
            open["needs_resume"] = true;
            open["resume_unit"] = "U1";
            c.tip->review->lists({open});
            c.tip->answers(old, "needs_resume", QJsonValue::Null);
            c.tip->review->refuses(rv::ResumeRequest{firstTip, "U2", "r"}, 409, "conflict");
            c.tip->resumes();
            c.tip->restart();
            c.tip->resumes();
            c.waiting({resumedUnit});
            c.tip->conflicts(old);
            const auto fresh = c.offers({onlyRate}, shown);
            QVERIFY(fresh.revision != old.revision);
            c.tip->applies(fresh);
            c.counted(fresh, usdTip, 2);
        });
    }
    void R17_other_actor() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto consent = c.offers({onlyRate}, conversion("5/6", "21/5"));
            c.tip->applies(consent);
            c.counted(consent);
            auto other = consent;
            other.settle.clear();
            const QString plan = "subathon_plan_revisions";
            c.tip->contradicts("UPDATE " + plan +
                                   " SET override_actor_ref=X'42' WHERE revision=" + blob(2),
                               {consent, other});
            QCOMPARE(c.p.c.r.count(plan + " WHERE override_actor_ref=X'42'"), 1);
        });
    }
    // 0.80 / 1.20 = 2/3 is another pair of the same rates.
    void R18_other_value() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto consent = c.offers({onlyRate}, conversion("5/6", "21/5"));
            c.tip->applies(consent);
            c.counted(consent);
            const auto pair = [](const char *currency, const char *top, const char *bottom) {
                return decision::field(currency) + decision::field(top) + decision::field(bottom);
            };
            const QString second = " WHERE revision=" + blob(2);
            auto document =
                c.p.c.r.inspect("SELECT exact_document FROM subathon_plan_revisions" + second)
                    .at(0)[0]
                    .toByteArray();
            QCOMPARE(document.count(pair("EUR", "5", "6")), 1);
            document.replace(pair("EUR", "5", "6"), pair("GBP", "2", "3"));
            auto rival = consent;
            rival.operation = "62";
            c.tip->contradicts("UPDATE subathon_plan_revisions SET exact_document=X'" +
                                   QString::fromLatin1(document.toHex()) + "'" + second,
                               {consent, rival});
            c.p.c.work([&](auto &s) {
                carries(SqliteApplicationPlanStore(s)
                            .find_revision("rule-intake:1/plan", 2)
                            .value()
                            .revision,
                        {{"5.04", "USD"}, "GBP", "2", "3"}, *c.used);
            });
        });
    }
    void R19_refund() {
        row([] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto consent = c.offers({onlyRate}, conversion("5/6", "21/5"));
            c.tip->applies(consent);
            c.counted(consent);
            c.rates.publish(tip_rates::G);
            c.tip->restart();
            auto &credit = c.p.c;
            QCOMPARE(credit.r.inspect("SELECT component_kind,request_ordinal FROM "
                                      "subathon_app_components WHERE component_kind IN (0,2) "
                                      "ORDER BY component_kind"),
                     (SqlRows{{0, 2}, {2, 1}}));
            TipRefund refund(c.p);
            credit.work([&](auto &s) {
                for (const auto &[kind, ordinal] :
                     {std::pair{fin::CK::main_delta, 2}, std::pair{fin::CK::score, 1}}) {
                    const auto read = SqliteApplicationBundleStore(s).read_reversal_basis(
                        {refund.credit, ordinal, kind});
                    require(read.disposition == SqliteBundleBasisDisposition::ready && read.basis,
                            "the basis of the credit");
                    carries(read.basis->selected_plan, usdTip, *c.used);
                }
            });
            std::string token;
            for (const auto expected :
                 {FinancialDisposition::applied, FinancialDisposition::existing}) {
                const auto record = refund.run(expected);
                const auto &all = record.entitlement;
                QVERIFY(record.payment_position == 1 && !record.hold && all.full &&
                        all.fraction == 1 && all.time && all.time->residual == 0 && record.timer &&
                        record.timer->actual == (RefundTimerActual{2000, 0, 0, 0, 0}) &&
                        all.components.size() == 1 &&
                        all.components[0].requested_increment == -2500000 &&
                        all.components[0].rounding_residual == 0);
                QVERIFY(credit.follows(80000, 0) && !credit.head().time_debt_ms);
                reached(credit, tipTargets, {{1, 2500000, 2, 1}});
                QCOMPARE(credit.r.count("subathon_financial_refunds"), 1);
                token = credit.head().token;
                QCOMPARE(record.application.after.token, token);
            }
            c.tip->repeats(consent);
            QCOMPARE(credit.head().token, token);
        });
    }
    void R20_largest() {
        row([] {
            Converting c(largestFile(), "", tip_rates::on(1, 7));
            auto &p = c.p;
            Tip(p).reopen(production_profile.writer);
            QVERIFY(production_chain_limits(*p.c.r.writer));
            const auto held = tipRow(firstTip, "settlement_review_required missing_rate paused",
                                     "5.04", "USD", tip_rates::on(1, 7));
            Tip tip(p, Pause::stays, held, paid("one", "success", "USD", "5.04"));
            waits(p.c, {Blocker::settlement_review_required, Blocker::missing_rate,
                        Blocker::review_pending});
            attempted(p.c, {});
            c.rates.publish(everyCurrency());
            const auto rates = c.rates.head();
            auto award = parsed(R"({"main_added_ms":"31","debt_repaid_ms":"0","cap_loss_ms":"0",
"micro_points":"64000000","track_ref":"747261636b"})");
            QJsonArray crossings;
            Targets targets;
            for (int i = 1; i <= 64; ++i) {
                targets.push_back(i * point);
                crossings.append(
                    QJsonObject{{"milestone_ref", QString(("m" + QByteArray::number(i)).toHex())},
                                {"target_micro_points", QString::number(targets.back())}});
            }
            award["crossings"] = crossings;
            Consent largest{allChoices};
            largest.operation = QByteArray(113, 'a').toHex().toStdString();
            largest.reason = std::string(256, 'r');
            const auto consent = tip.offers(largest, award, conversion("5/6", "21/5"));
            tip.applies(consent, "31 0 0 64000000");
            for (int launch = 0; launch < 2; ++launch) {
                if (launch)
                    tip.reopen(production_profile.writer);
                tip.review->reads(consent.decision(), consent.applied("31 0 0 64000000"));
                QVERIFY(p.c.follows(80031, 64 * point) && !p.c.head().time_debt_ms);
                awards(p.c, 1, 32);
                reached(p.c, targets, {{1, 64 * point, 64, 1}});
            }
            p.c.work([&](auto &s) {
                const auto second = SqliteApplicationPlanStore(s)
                                        .find_revision("rule-intake:1/plan", 2)
                                        .value()
                                        .revision;
                carries(second, {{"5.04", "USD"}, "EUR", "5", "6", {everyCurrency()}}, rates);
                require(second.override_decision ==
                            core::PlanOverrideDecision{core::OverrideAuthority::authorized, "A",
                                                       largest.reason, largest.operation},
                        "the whole audit");
            });
        });
    }
    void R21_invalid_choices() {
        row([] {
            const std::vector<Consent> invalid{{R"(["use_recorded_rate","use_recorded_rate"])"},
                                               {R"(["use_recorded_rate","paused"])"},
                                               {onlyRate, firstTip, "reject"}};
            for (const auto route : {rv::Route::preview, rv::Route::decision}) {
                (void)Consent{onlyPause}.request(route); // the same request with a valid list
                for (const auto &consent : invalid) {
                    rv::Request none;
                    QVERIFY(
                        (consent.refused(route, none) == auth_body::BodyCause::invalid_primitive));
                    QVERIFY(!std::get<rv::ListRequest>(none).after);
                }
            }
        });
    }
    void R22_repeated_payment() {
        row([] {
            Unvalued c({.blockers = {Blocker::missing_rate, Blocker::review_pending},
                        .reasons = "missing_rate repeated_payment_reference",
                        .frame = tip("one", "success", "USD", "5.04"),
                        .hold = ci::HoldReason::repeated_payment_reference});
            c.publish(tip_rates::F);
            c.tip->answers({onlyRate}, "held", names("repeated_payment"));
            c.waiting();
            QCOMPARE(c.p.c.r.count("subathon_receipts"), 1);
            QCOMPARE(c.p.c.r.inspect("SELECT reason FROM subathon_intake_holds ORDER BY reason"),
                     (SqlRows{{0}, {1}}));
        });
    }
    // One part in 10^18 is missing.
    void R23_shortfall() {
        row([] {
            Unvalued c({.amount = "5.039999999999999999"});
            c.publish(tip_rates::F);
            const auto consent =
                c.offers({onlyRate}, conversion("5/6", "5039999999999999999/1200000000000000000"),
                         nothingEarned());
            c.tip->applies(consent, "0 0 0 0");
            QCOMPARE(phase(c.p.c), 4);
            unpaid(c.p.c, 1);
            c.valued(consent, {{"5.039999999999999999", "USD"}, "EUR", "5", "6"});
        });
    }
    // Plan 1 contradicts its receipt, or the contribution contradicts the credit.
    void R24_changed_history_data() {
        QTest::addColumn<bool>("parent");
        QTest::newRow("R24-changed-parent") << true;
        QTest::newRow("R25-not-monetary") << false;
    }
    void R24_changed_history() {
        QFETCH(bool, parent);
        row([&] {
            Unvalued c;
            c.publish(tip_rates::F);
            const auto consent = c.offers({onlyRate}, conversion("5/6", "21/5"));
            c.tip->applies(consent);
            c.counted(consent);
            auto rival = consent;
            rival.operation = "62";
            const QString plan =
                " WHERE plan_ref=CAST('rule-intake:1/plan' AS BLOB) AND revision=" + blob(1);
            if (parent)
                c.tip->contradicts("UPDATE subathon_plan_revisions SET missing_rate=0" + plan,
                                   {consent, rival});
            else
                c.tip->contradicts("UPDATE subathon_contributions SET monetary=0",
                                   {rival, consent});
            QCOMPARE(c.p.c.r.count("subathon_plan_revisions" + plan + " AND missing_rate=0"),
                     int(parent));
            QCOMPARE(c.p.c.r.count("subathon_contributions WHERE monetary=0"), int(!parent));
        });
    }
    // #1967: the owner accepts a tip at a rate entered by hand for this tip alone.
    void M01_restarts() {
        row([] {
            ByHand c;
            c.tip->restart();
            c.waiting();
            const auto consent = c.offers(byHand);
            c.tip->restart();
            c.waiting();
            QCOMPARE(c.offers(byHand).revision, consent.revision);
            c.applies(consent);
            for (int launch = 0; launch < 2; ++launch) {
                if (launch)
                    c.tip->restart();
                c.tip->repeats(consent);
                c.counted(consent);
            }
            // The rate was for the first tip alone.
            QVERIFY(c.p.final(paid("two", "success", "USD", "5.04"), 1, Verdict::admitted));
            waits(c.p.c, {Blocker::missing_rate}, 2);
            QCOMPARE(phase(c.p.c, 2), 3);
            c.tip->repeats(consent);
            c.tip->review.reset();
            c.p.detach();
            Host host(c.p.c);
            QCOMPARE(host.host.load({"I", "rule-intake:1"}), rs::ChainRefusal::none);
        });
    }
    void M02_instead_of_the_recorded_rate() {
        row([] {
            ByHand c;
            c.publish(tip_rates::F);
            const Entered direct{"0.75", "3/4", "189/50"};
            const auto consent = c.offers(direct, "", nothingEarned());
            c.publish(tip_rates::G);
            QCOMPARE(c.offers(direct, "", nothingEarned()).revision, consent.revision);
            c.applies(consent, "0 0 0 0");
            c.matchless(consent, direct);
            quoted(c.rates.head().data(),
                   {usdTip.money, "EUR", "5", "7", {tip_rates::G, tip_rates::F}});
        });
    }
    void M03_damaged_rates() {
        row([] {
            ByHand c(damagedRates);
            for (const auto route : {rv::Route::preview, rv::Route::decision})
                c.tip->review->refuses(Consent{onlyRate}.request(route), 503, "unavailable");
            c.waiting();
            const auto consent = c.offers(byHand);
            c.applies(consent);
            c.counted(consent);
            QVERIFY(std::holds_alternative<RateStoreRefusal>(c.rates.read()));
        });
    }
    void M04_readable_again() {
        row([] {
            ByHand c(damagedRates);
            account_sessions_fixture::Observer(c.p.c.r.db)
                .rows("UPDATE subathon_rate_decisions SET decision_format=X'" +
                      QString::fromLatin1(c.format.toHex()) + "'");
            quoted(c.rates.head().data(), usdTip);
            c.waiting();
            const auto recorded = c.offers({onlyRate}, conversion("5/6", "21/5"));
            const Entered one{"1"};
            const auto consent = c.offers(one);
            QVERIFY(consent.revision != recorded.revision);
            c.applies(consent);
            c.counted(consent, one);
        });
    }
    void M05_with_the_other_choices() {
        row([] {
            ByHand c({.file = edit(fileIn("EUR"), "accept_provider_settlement",
                                   "require_settlement_review"),
                      .pause = Pause::ended,
                      .blockers = {Blocker::settlement_review_required, Blocker::missing_rate,
                                   Blocker::review_pending},
                      .reasons = "settlement_review_required missing_rate paused"});
            c.tip->answers(byHand.with(onlyPause), "held", names("settlement"));
            c.tip->unsupported(byHand.with(onlyLabel));
            c.waiting();
            const auto consent = c.offers(byHand, bothChoices);
            c.applies(consent);
            c.counted(consent, byHand, 1, true);
        });
    }
    // The tip is in the file currency already.
    void M06_surplus_rate() {
        row([] {
            const auto utc = tip_rates::on(1, 13);
            Converting c(fileIn("EUR", "4.20", "USD"), "F", utc);
            const auto kept = c.rates.head();
            const auto row = tipRow(firstTip, "paused", "4.20", "EUR", utc);
            Tip tip(c.p, Pause::ended, row);
            const auto before = stored(c.p.c);
            tip.unsupported(Entered{"1"}.with(onlyPause));
            waits(c.p.c, {Blocker::review_pending});
            attempted(c.p.c, {});
            c.keeps(eurTip, kept, {"rule-intake:1/plan"});
            QVERIFY(stored(c.p.c) == before);
            tip.review->lists({row});
        });
    }
    // The rule asks for GBP 3.36, which the recorded rates would give.
    void M07_no_third_currency() {
        row([] {
            ByHand c({.file = fileIn("EUR", "3.36", "GBP")});
            c.publish(tip_rates::F);
            const auto consent = c.offers(byHand, "", nothingEarned());
            c.applies(consent, "0 0 0 0");
            for (int launch = 0; launch < 2; ++launch) {
                if (launch)
                    c.tip->restart();
                c.tip->review->reads(consent.decision(), consent.applied("0 0 0 0"));
                c.matchless(consent, byHand);
            }
        });
    }
    void M08_another_entry() {
        row([] {
            ByHand c;
            const Entered one{"1.00"};
            const auto consent = c.offers(one);
            for (const auto &other :
                 {Entered{"1"}, Entered{.decimal = "1.00", .inverse = true}, Entered{"1.01"}})
                c.tip->conflicts(other.with().with(consent.revision));
            c.waiting();
            c.applies(consent);
            c.counted(consent, one);
        });
    }
    void M09_another_account() {
        row([] {
            ByHand c;
            const auto denied = [&](Consent asked) {
                c.tip->review->account = 'B';
                for (const auto &pair : {firstTip, Pair{{9}, {9}}}) {
                    asked.pair = pair;
                    for (const auto &request : {asked.preview(), asked.decision()})
                        c.tip->review->refuses(request, 403, "not_authorized");
                }
                c.tip->review->account = 'A';
            };
            const auto consent = c.offers(byHand);
            denied(consent);
            c.waiting();
            c.applies(consent);
            denied(consent);
            c.counted(consent);
        });
    }
    void M10_reply_lost() {
        row([] {
            ByHand c;
            const auto consent = c.offers(byHand);
            std::vector<Consent> others(5, consent);
            others[0].operation = "62";
            others[1].reason = "late";
            others[2].manual = Entered{.decimal = "1.20", .inverse = true}.json();
            others[3].manual = Entered{"1"}.json();
            others[4].manual.clear();
            others[4].settle = onlyRate;
            c.tip->cut(consent, dies({Step::published}));
            c.tip->restart();
            c.publish(tip_rates::F);
            c.tip->repeats(consent);
            for (const auto &other : others)
                c.tip->conflicts(other);
            c.tip->review->refuses(consent.preview(), 503, "unavailable");
            QVERIFY(c.p.final(paid("one", "success", "USD", "5.04"), 1, Verdict::retry));
            c.tip->repeats(consent);
            c.counted(consent);
        });
    }
    void M11_rolled_back() {
        row([] {
            ByHand c;
            const auto consent = c.offers(byHand);
            c.tip->cut(consent, dies({Step::credited, Step::closed}));
            c.tip->restart();
            c.waiting({rolledBack});
            c.applies(consent);
            c.counted(consent, byHand, 2);
        });
    }
    void M12_closes_an_attempt() {
        row([] {
            ByHand c;
            const auto old = c.offers(byHand);
            c.tip->cut(old, dies({Step::attempted}));
            c.tip->restart();
            auto open = c.row;
            open["needs_resume"] = true;
            open["resume_unit"] = "U1";
            c.tip->review->lists({open});
            c.tip->answers(old, "needs_resume", QJsonValue::Null);
            c.tip->review->refuses(rv::ResumeRequest{firstTip, "U2", "r"}, 409, "conflict");
            c.tip->resumes();
            c.tip->restart();
            c.tip->resumes();
            c.waiting({resumedUnit});
            c.tip->conflicts(old);
            const auto fresh = c.offers(byHand);
            QVERIFY(fresh.revision != old.revision);
            c.applies(fresh);
            c.counted(fresh, byHand, 2);
        });
    }
    void M13_other_spelling_of_the_tip() {
        row([] {
            ByHand c;
            const auto consent = c.offers(byHand);
            c.applies(consent);
            c.counted(consent);
            auto rival = consent;
            rival.operation = "62";
            c.tip->contradicts(c.respelling("rule-intake:1/plan", 2), {consent, rival});
            c.respelled(consent, "rule-intake:1/plan", 2);
        });
    }
    // The host also refuses a second plan of the tip with another amount beside the same document.
    void M14_other_spelling_of_the_credit() {
        row([] {
            ByHand c;
            const auto consent = c.offers(byHand);
            c.applies(consent);
            c.counted(consent);
            c.tip->review.reset();
            c.p.detach();
            const auto chain = "rule-chain.plan:" + unitOperation(1, 1);
            const auto documents = [&] {
                return c.p.c.r.inspect("SELECT exact_document FROM subathon_plan_revisions WHERE "
                                       "exact_document IS NOT NULL ORDER BY plan_ref");
            };
            const auto sound = documents();
            account_sessions_fixture::Observer(c.p.c.r.db).rows(c.respelling(chain, 1));
            c.respelled(consent, chain, 1);
            const auto image = c.p.c.r.image();
            Host host(c.p.c);
            QCOMPARE(host.host.load({"I", "rule-intake:1"}), rs::ChainRefusal::history_unavailable);
            earned(c.p.c);
            QCOMPARE(c.p.c.r.image(), image);

            const auto load = [&] { return Host(c.p.c).host.load({"I", "rule-intake:1"}); };
            const auto set = [&](const QString &change) {
                account_sessions_fixture::Observer(c.p.c.r.db)
                    .rows("UPDATE subathon_plan_revisions SET " + change);
            };
            set("exact_document=X'" + QString::fromLatin1(sound.at(0)[0].toByteArray().toHex()) +
                "' WHERE plan_ref=CAST('" + QString::fromLatin1(chain) + "' AS BLOB)");
            QCOMPARE(documents(), sound);
            QCOMPARE(load(), rs::ChainRefusal::none);
            const QString second =
                " WHERE plan_ref=CAST('rule-intake:1/plan' AS BLOB) AND revision=" + blob(2);
            const auto amount = [&] {
                return c.p.c.r.inspect("SELECT original_decimal FROM subathon_plan_revisions" +
                                       second);
            };
            QCOMPARE(amount(), (SqlRows{{QByteArray("5.04")}}));
            set("original_decimal=CAST('9.00' AS BLOB)" + second);
            QCOMPARE(amount(), (SqlRows{{QByteArray("9.00")}}));
            QCOMPARE(documents(), sound);
            const auto changed = c.p.c.r.image();
            QCOMPARE(load(), rs::ChainRefusal::history_unavailable);
            earned(c.p.c);
            QCOMPARE(c.p.c.r.image(), changed);
        });
    }
    void M15_refund() {
        row([] {
            ByHand c;
            const auto consent = c.offers(byHand);
            c.applies(consent);
            c.counted(consent);
            c.publish(tip_rates::F);
            c.rates.pin();
            c.tip->restart();
            auto &credit = c.p.c;
            QCOMPARE(credit.r.inspect("SELECT component_kind,request_ordinal FROM "
                                      "subathon_app_components WHERE component_kind IN (0,2) "
                                      "ORDER BY component_kind"),
                     (SqlRows{{0, 2}, {2, 1}}));
            TipRefund refund(c.p);
            credit.work([&](auto &s) {
                for (const auto &[kind, ordinal] :
                     {std::pair{fin::CK::main_delta, 2}, std::pair{fin::CK::score, 1}}) {
                    const auto read = SqliteApplicationBundleStore(s).read_reversal_basis(
                        {refund.credit, ordinal, kind});
                    require(read.disposition == SqliteBundleBasisDisposition::ready && read.basis,
                            "the basis of the credit");
                    const auto &selected = read.basis->selected_plan;
                    require(selected.revision == 1 &&
                                selected.captured.valuation == c.value(consent, byHand),
                            "the value by hand in the plan of the pass");
                }
            });
            std::string token;
            for (const auto expected :
                 {FinancialDisposition::applied, FinancialDisposition::existing}) {
                const auto record = refund.run(expected);
                const auto &all = record.entitlement;
                QVERIFY(record.payment_position == 1 && !record.hold && all.full &&
                        all.fraction == 1 && all.time && all.time->residual == 0 && record.timer &&
                        record.timer->actual == (RefundTimerActual{2000, 0, 0, 0, 0}) &&
                        all.components.size() == 1 &&
                        all.components[0].requested_increment == -2500000 &&
                        all.components[0].rounding_residual == 0);
                QVERIFY(credit.follows(80000, 0) && !credit.head().time_debt_ms);
                reached(credit, tipTargets, {{1, 2500000, 2, 1}});
                QCOMPARE(credit.r.count("subathon_financial_refunds"), 1);
                token = credit.head().token;
                QCOMPARE(record.application.after.token, token);
            }
            c.tip->repeats(consent);
            QCOMPARE(credit.head().token, token);
        });
    }
    void M16_invalid_entries() {
        row([] {
            const auto refused = [](rv::Route route, const Consent &consent) {
                rv::Request none;
                require(consent.refused(route, none) == auth_body::BodyCause::invalid_primitive &&
                            !std::get<rv::ListRequest>(none).after,
                        "refused without a request: " + consent.manual);
            };
            for (const auto route : {rv::Route::preview, rv::Route::decision}) {
                (void)Consent{}.request(route); // the same request without a rate
                auto both = byHand.with();
                both.manual += "," + Entered{"1"}.json();
                refused(route, both);
                for (const bool inverse : {false, true}) {
                    const Entered valid{.decimal = "1.2000", .inverse = inverse};
                    refused(route, valid.with(onlyRate));
                    auto rejects = valid.with();
                    rejects.intent = "reject";
                    refused(route, rejects);
                    auto number = valid.with();
                    number.manual = "\"" + std::string(valid.member()) + "\":1.2000";
                    refused(route, number);
                    for (const auto &decimal :
                         std::vector<std::string>{"0", "-1", "01", std::string(257, '1'), "1e257"})
                        refused(route, Entered{.decimal = decimal, .inverse = inverse}.with());
                }
            }
        });
    }
    // The longest rate, the longest decision and the most actions and targets.
    void M17_largest() {
        row([] {
            ByHand c({.file = largestFile(),
                      .pause = Pause::stays,
                      .blockers = {Blocker::settlement_review_required, Blocker::missing_rate,
                                   Blocker::review_pending},
                      .reasons = "settlement_review_required missing_rate paused"});
            auto &p = c.p;
            c.tip->reopen(production_profile.writer);
            QVERIFY(production_chain_limits(*p.c.r.writer));
            c.waiting();
            auto award = suppressed();
            award["main_added_ms"] = "31";
            award["cap_loss_ms"] = "0";
            award["micro_points"] = "64000000";
            QJsonArray crossings;
            Targets targets;
            for (int i = 1; i <= 64; ++i) {
                targets.push_back(i * point);
                crossings.append(
                    QJsonObject{{"milestone_ref", QString(("m" + QByteArray::number(i)).toHex())},
                                {"target_micro_points", QString::number(targets.back())}});
            }
            award["crossings"] = crossings;
            const Entered one{"1e" + std::string(510, '0')};
            auto largest = one.with(bothChoices);
            largest.operation = QByteArray(113, 'a').toHex().toStdString();
            largest.reason = std::string(256, 'r');
            auto longer = largest;
            longer.manual = Entered{one.decimal + '0'}.json();
            for (const auto route : {rv::Route::preview, rv::Route::decision}) {
                rv::Request none;
                QVERIFY((longer.refused(route, none) == auth_body::BodyCause::resource_limit));
            }
            const auto consent = c.tip->offers(largest, award, one.shown());
            c.applies(consent, "31 0 0 64000000");
            for (int launch = 0; launch < 2; ++launch) {
                if (launch)
                    c.tip->reopen(production_profile.writer);
                c.tip->review->reads(consent.decision(), consent.applied("31 0 0 64000000"));
                QVERIFY(p.c.follows(80031, 64 * point) && !p.c.head().time_debt_ms);
                QCOMPARE(phase(p.c), 4);
                awards(p.c, 1, 32);
                reached(p.c, targets, {{1, 64 * point, 64, 1}});
                c.valued(consent, one);
            }
        });
    }
    // One part in 10^18 is missing.
    void M18_shortfall() {
        row([] {
            ByHand c({.amount = "5.039999999999999999"});
            auto less = byHand;
            less.value = "5039999999999999999/1200000000000000000";
            const auto consent = c.offers(less, "", nothingEarned());
            c.applies(consent, "0 0 0 0");
            c.matchless(consent, less);
        });
    }
    // 256 ones give (14 * 10^256 - 14) / 25, and 10^256 gives 504 * 10^254.
    void M19_longest_numbers() {
        row([] {
            ByHand c;
            const std::string ones(256, '1');
            for (const auto &[decimal, rate, value] :
                 {std::tuple{ones, ones + "/1", "13" + std::string(254, '9') + "86/25"},
                  std::tuple{std::string("1e256"), "1" + std::string(256, '0') + "/1",
                             "504" + std::string(254, '0') + "/1"}})
                (void)c.offers(Entered{decimal, rate.c_str(), value.c_str()});
            c.waiting();
        });
    }
    // #1944: the server ends after the receipt of a tip, and the next one directly after the COMMIT
    // of a save. The waiting tip keeps the rules of its receipt. The next one has the saved rules,
    // and its 1,000 ms do not fit any more.
    void L34_restart_with_a_waiting_tip() {
        const auto x = live_arrival::less(tipFile());
        if (qEnvironmentVariableIsSet(live_rules::child_folder))
            return row([&] {
                const auto start = live_rules::version_of(tipFile()).toStdString();
                live_rules::child(live_rules::after_commit, tipFile(), {x, start});
            });
        row([&] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            const auto start = live_arrival::at_start(p.c);
            const auto first = astroSource(p);
            stopAfter(p, 0);
            QCOMPARE(phase(p.c), 0);
            p.c.rules.reset();
            p.c.r.stop();
            const auto old = live_rules::records(p.c.r.db);
            QCOMPARE(live_rules::exit_of_child(p.c.r.dir.path()), int(live_rules::after_commit));
            const auto kept = live_rules::records(p.c.r.db);
            QCOMPARE(kept.rows.size(), 1);
            QCOMPARE(kept.rows[0][3].toByteArray(), x.rules);
            QCOMPARE(kept.configurations.value(x.file_key), x.file);
            QCOMPARE(kept.contexts.value(x.context), (QByteArrayList{x.text, x.link}));
            QCOMPARE(kept.configurations.size(), old.configurations.size() + 2);
            p.c.launch();
            live_arrival::in_force(p.c, x);
            p.opens = p.tipOpens = p.tipCloses = 0;
            int before = -1;
            p.opening = [&] { before = phase(p.c); };
            p.attach();
            QVERIFY(p.activate());
            QCOMPARE(before, 4);
            QVERIFY(p.ack());
            earned(p.c);
            live_arrival::arrived(p.c, start, first);
            QVERIFY(p.final(paid("two"), 1, Verdict::admitted));
            live_arrival::arrived(p.c, x, astroSource(p), 2);
            QVERIFY(phase(p.c, 2) == 4 && p.c.follows(82000, 3500000));
            awards(p.c, 2, 4);
            QCOMPARE(components(p.c, 2), (SqlRows{{0, 0}, {1, 0}, {2, 1000000}, {5, 1000}}));
            reached(p.c, tipTargets, {{1, 2500000, 2}});
        });
    }
    // #1944: the open credit of a Cheer goes on with the rules of its receipt.
    void L37_interrupted_cheer() {
        row([] {
            Providers p(true, false);
            QVERIFY(p.activate());
            const auto lane = p.intake->status().lanes->twitch.value();
            const auto start = live_arrival::at_start(p.c);
            bool open = false;
            p.intake->receive(lane.active, cheer(),
                              {1000, "connection", lane.configuration, lane.modifier_context},
                              [&](auto) {
                                  open = p.c.r.writer->enqueue_work(
                                             [](SqliteWorkContext context) -> QVariant {
                                                 const auto s = context.begin();
                                                 writeAttempt(s, 1);
                                                 s.commit();
                                                 return true;
                                             },
                                             [](auto) {}) == StorageError::none;
                              });
            QVERIFY(QTest::qWaitFor([&] { return open; }, 5000));
            p.drive();
            cutOff(p.c);
            live_arrival::saves(p.c, live_arrival::more_time(p.c));
            cutOff(p.c);
            p.relaunch();
            QVERIFY(p.activate());
            Reviewing review(p);
            auto row = automatic(rowOf(firstTip, "cheer"));
            row["amount"] = "250";
            listed(review, {row});
            resumes(review);
            credited(p, {resumedUnit});
            QVERIFY(oneCheer(p.c, 85000));
            listed(review, {});
            live_arrival::arrived(p.c, start, {"connection"});
        });
    }
    // #1847, part C: C01 to C19. The owner resumes an interrupted automatic credit.
    void C01_interrupted_cheer() {
        row([] {
            Providers p(providerFile(true, false));
            QVERIFY(p.activate());
            const auto lane = p.intake->status().lanes->twitch.value();
            bool open = false;
            p.intake->receive(lane.active, cheer(),
                              {1000, "connection", lane.configuration, lane.modifier_context},
                              [&](auto) {
                                  open = p.c.r.writer->enqueue_work(
                                             [](SqliteWorkContext context) -> QVariant {
                                                 const auto s = context.begin();
                                                 writeAttempt(s, 1);
                                                 s.commit();
                                                 return true;
                                             },
                                             [](auto) {}) == StorageError::none;
                              });
            QVERIFY(QTest::qWaitFor([&] { return open; }, 5000));
            p.drive();
            cutOff(p.c);
            const auto repeated = [&p] {
                return receive(p, p.intake->status().lanes->twitch->active, cheer())
                           .intake->result->status == ci::IntakeStatus::exact_replay;
            };
            const auto stands = [&p] {
                credited(p, {resumedUnit});
                QVERIFY(p.c.follows(85000));
                awards(p.c, 1, 1);
                QCOMPARE(p.c.r.count("subathon_milestone_groups"), 0);
            };
            p.relaunch();
            QVERIFY(p.activate());
            {
                Reviewing review(p);
                auto row = automatic(rowOf(firstTip, "cheer"));
                row["amount"] = "250";
                listed(review, {row});
                QVERIFY(repeated());
                p.drive();
                cutOff(p.c);
                listed(review, {row});
                resumes(review);
                stands();
                listed(review, {});
            }
            p.relaunch();
            QVERIFY(p.activate() && repeated());
            p.drive();
            stands();
            Reviewing review(p);
            listed(review, {});
            review.refuses(resuming(), 503, "unavailable");
        });
    }
    void C02_interrupted_tip() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            cutTips(p);
            tip.restart();
            tip.restart();
            p.c.manual(true);
            p.drive();
            p.c.manual(false);
            p.drive();
            cutOff(p.c);
            unpaid(p.c, 0);
            listed(*tip.review, {automaticTip()});
            resumes(*tip.review);
            once(tip, {resumedUnit});
            settled(p.c, 2, 1, false);
            QVERIFY(p.final(paid(), 1, Verdict::retry));
            QCOMPARE(p.c.r.count("subathon_receipts"), 1);
            once(tip, {resumedUnit});
        });
    }
    void C03_unknown_attempt() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            stopAfter(p, 2);
            {
                Host host(p.c);
                tip.loses();
                QCOMPARE(host.host.step().outcome, Outcome::stopped);
            }
            tip.reopen(limits, true);
            cutOff(p.c);
            unpaid(p.c, 0);
            listed(*tip.review, {automaticTip()});
            resumes(*tip.review);
            once(tip, {resumedUnit});
        });
    }
    void C04_unknown_pass() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            stopAfter(p, 2);
            {
                Host host(p.c);
                QCOMPARE(rs::testing::ChainStoreAccess::arm_unit_fault(
                             host.host, decision::Fault::lose_next_commit_ack),
                         rs::ChainRefusal::none);
                QCOMPARE(host.host.step().outcome, Outcome::stopped);
            }
            tip.reopen(limits, true);
            once(tip, {});
        });
    }
    // One changed column of the open U1. C18 names receipt 2, C19 a root that no receipt has.
    void C05_damaged_history_data() {
        QTest::addColumn<QString>("column");
        QTest::addColumn<int>("index");
        QTest::addColumn<QByteArray>("value");
        QTest::newRow("C05") << "unit_ref" << 2 << QByteArray("U2");
        QTest::newRow("C18-receipt") << "receipt_id" << 5 << encode_receipt_uint64(2);
        QTest::newRow("C19-root") << "root_ref" << 1 << QByteArray("rule-intake:99");
    }
    void C05_damaged_history() {
        QFETCH(QString, column);
        QFETCH(int, index);
        QFETCH(QByteArray, value);
        row([&] {
            Providers p(tipFile());
            Tip tip(p);
            cutTips(p);
            if (column == "receipt_id") { // The other receipt is of a tip that a pause holds.
                tip.restart();
                p.c.manual(true);
                QVERIFY(p.final(paid("two"), 1, Verdict::admitted));
                p.c.manual(false);
                p.drive();
                QCOMPARE(phase(p.c, 2), 3);
                p.detach();
            }
            // The writer of the server accepts the change, and it is the only one.
            const QString attempts = "SELECT * FROM subathon_rule_chain_attempts";
            const auto was = p.c.r.inspect(attempts);
            auto stored = p.c.r.image();
            QCOMPARE(was.size(), 1);
            p.c.work([&](auto &s) {
                (void)s.execute(
                    {"UPDATE subathon_rule_chain_attempts SET " + column + "=?", {value}});
            });
            auto damaged = was;
            damaged[0][index] = value;
            QVERIFY(damaged != was);
            std::ranges::replace(stored, was, damaged);
            QVERIFY(p.c.r.image() == stored);
            tip.restart();
            if (column == "unit_ref") // C05 checks this directly after the restart as well.
                QVERIFY(p.intake->idle_rules());
            p.drive();
            QVERIFY(p.intake->idle_rules());
            QCOMPARE(p.c.r
                         .inspect("SELECT ifnull(group_concat(hex(receipt_id)||' '||"
                                  "CAST(unit_ref AS TEXT)),'') FROM subathon_rule_chain_units")
                         .front()
                         .front()
                         .toString(),
                     QString());
            QCOMPARE(credits(p.c, 1), (SqlRow{0, 0, 0, 0, 0, 0}));
            QCOMPARE(phase(p.c), 2);
            tip.review->refuses(sent(rv::Route::list, {{"after_receipt_id", QJsonValue::Null}}),
                                503, "unavailable");
            for (const char *unit : {"U2", "U1"})
                tip.review->refuses(resuming(closing(firstTip, unit)), 503, "unavailable");
            QCOMPARE(p.c.r.inspect(attempts), damaged);
            QVERIFY(!p.c.r.count("subathon_rule_chain_closures"));
            unpaid(p.c, 0);
        });
    }
    void C06_two_operations() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            cutTips(p);
            tip.restart();
            p.intake->drive([](auto) {});
            tip.review->refuses(resuming(), 503, "unavailable"); // The port is busy.
            p.drive();
            resumes(*tip.review);
            tip.review->refuses(resuming(closing(firstTip, "U1", "73")), 409, "conflict");
            auto same = closing();
            same["status"] = "resumed";
            tip.review->reads(resuming(), same);
            cutOff(p.c, {resumedUnit});
            once(tip, {resumedUnit});
        });
    }
    void C07_closure_data() {
        QTest::addColumn<bool>("stored");
        QTest::newRow("C07-unknown") << true;
        QTest::newRow("C08-rolled-back") << false;
    }
    void C07_closure() {
        QFETCH(bool, stored);
        row([&] {
            Providers p(tipFile());
            Tip tip(p);
            cutTips(p);
            tip.restart();
            if (stored) {
                tip.loses();
                QCOMPARE(parsed(tip.review->post(resuming(), 503)),
                         (QJsonObject{{"code", "outcome_unknown"},
                                      {"correlation_id", QJsonValue::Null}}));
                tip.review->refuses(resuming(), 503, "unavailable");
                tip.reopen(limits, true);
            } else {
                listed(*tip.review, {automaticTip()});
                auto &facts = ReviewFixture::facts(*p.intake->idle_rules());
                int met = 0;
                facts.at = [&met](Step step, const auto *) {
                    met += step == Step::resume;
                    dies({Step::resume})(step);
                };
                tip.review->refuses(resuming(), 503, "unavailable");
                facts.at = {};
                QVERIFY(met);
                cutOff(p.c);
                tip.restart();
                listed(*tip.review, {automaticTip()});
                resumes(*tip.review);
            }
            once(tip, {resumedUnit});
        });
    }
    void C09_other_requests() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            cutTips(p);
            tip.restart();
            auto &review = *tip.review;
            const Pair missing{{9}, {9}};
            // Every field that these requests decode to.
            const auto first = sent(rv::Route::list, {{"after_receipt_id", QJsonValue::Null}});
            QVERIFY(!std::get<rv::ListRequest>(first).after &&
                    !std::get<rv::ListRequest>(first).stopped);
            for (const auto &pair : {firstTip, missing}) {
                const auto names = [&pair](const Pair &subject) {
                    return subject.cid == pair.cid && subject.receipt == pair.receipt;
                };
                for (const char *unit : {"U1", "U2"}) {
                    const auto r = std::get<rv::ResumeRequest>(resuming(closing(pair, unit)));
                    QVERIFY(names(r.subject) && r.unit == unit && r.operation_id == "r");
                }
                for (const auto intent : {accept, reject}) {
                    const Consent c{"", pair, intent == accept ? "accept" : "reject"};
                    const auto v = std::get<rv::PreviewRequest>(c.preview());
                    const auto d = std::get<rv::DecisionRequest>(c.decision());
                    QVERIFY(names(v.subject) && v.intent == intent && v.settle == d.settle);
                    QVERIFY(names(d.subject) && d.intent == intent && d.operation_id == "a" &&
                            d.expected_revision == rv::credit::Basis{} && d.reason == "checked" &&
                            d.settle == rv::credit::Settle{});
                }
            }
            review.refuses(resuming(closing(firstTip, "U2")), 409, "conflict");
            review.refuses(resuming(closing(missing)), 503, "unavailable");
            for (const auto &pair : {firstTip, missing})
                for (const char *intent : {"accept", "reject"})
                    for (const auto route : {rv::Route::preview, rv::Route::decision})
                        review.refuses(Consent{"", pair, intent}.request(route), 503,
                                       "unavailable");
            const auto denied = [&] {
                review.account = 'B';
                review.refuses(rv::ListRequest{}, 403, "not_authorized");
                for (const auto &pair : {firstTip, missing})
                    review.refuses(resuming(closing(pair)), 403, "not_authorized");
                review.account = 'A';
            };
            denied();
            listed(review, {automaticTip()});
            cutOff(p.c);
            resumes(review);
            credited(p, {resumedUnit});
            denied();
            once(tip, {resumedUnit});
        });
    }
    void C13_beside_a_held_tip() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            cutTips(p);
            tip.restart();
            p.c.manual(true);
            QVERIFY(p.final(paid("two"), 1, Verdict::admitted));
            p.c.manual(false);
            p.drive();
            cutTips(p, {paid("three")}, 3);
            tip.restart();
            const Pair third{{2}, {3}};
            QJsonArray rows{automaticTip(), tipRow(secondTip, "paused"),
                            automatic(tipRow(third, ""))};
            unpaid(p.c, 0);
            listed(*tip.review, rows);
            resumes(*tip.review, closing(third));
            rows.removeLast();
            once(tip, {resumedUnit}, rows, closing(third));
            cutOff(p.c, {openUnit}, 1, 82000);
            QCOMPARE(phase(p.c, 2), 3);
        });
    }
    // At the writer limits of the server program, with the rates of T37.
    void C15_two_pages() {
        row([] {
            Converting c(fileIn("EUR"), "");
            c.rates.publish(everyCurrency());
            Tip tip(c.p);
            tip.reopen(production_profile.writer);
            std::vector<std::string> frames;
            QJsonArray first;
            for (std::uint64_t n = 1; n <= 17; ++n) {
                frames.push_back(paid("t" + std::to_string(n), "success", "USD", "5.04"));
                first.append(
                    automatic(tipRow({{n - 1}, {n}}, "", "5.04", "USD", tip_rates::on(2, 9))));
            }
            cutTips(c.p, frames);
            tip.reopen(production_profile.writer);
            const QJsonArray last{first.takeAt(16)};
            listed(*tip.review, first, {}, "16");
            listed(*tip.review, last, "16");
            const auto operation = QByteArray(113, 'r').toHex();
            const auto body = closing({{16}, {17}}, "U1", operation);
            resumes(*tip.review, body);
            once(tip, {{1, operation}}, first, body, production_profile.writer);
        });
    }
    void C17_known_stop() {
        row([] {
            Converting c(fileIn("EUR"));
            auto &p = c.p;
            stopAfter(p, 2, paid("one", "success", "USD", "5.04"));
            // As in T40: the plan names GBP at 2/3 instead of EUR at 5/6.
            auto plan = p.c.r.inspect("SELECT exact_document FROM subathon_plan_revisions")[0][0]
                            .toByteArray();
            const QByteArray size(3, '\0'), one = size + '\1', three = size + '\3';
            const auto was = three + "EUR" + one + '5' + one + '6';
            QCOMPARE(plan.count(was), 1);
            plan.replace(was, three + "GBP" + one + '2' + one + '3');
            p.relaunch(
                {"UPDATE subathon_plan_revisions SET exact_document=X'" + plan.toHex() + "'"});
            conflicted(p);
            history(p.c, {rolledBack});
            Tip tip(p);
            p.ack();
            listed(*tip.review, {});
            tip.review->refuses(resuming(), 503, "unavailable");
            history(p.c, {rolledBack});
            conflicted(p);
        });
    }
    // #1986: the owner reads support whose first automatic credit stopped.
    void N01_cheer_without_author() {
        row([] {
            Planned o(true, 0);
            for (const bool restart : {false, true}) {
                if (restart)
                    o.restart();
                o.turns({Outcome::idle});
                o.shows("no_root_capture", 0);
            }
        });
    }
    void N02_tip_without_author() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack());
            Owner owner(p);
            QCOMPARE(owner.record(paid(), [](const auto &) { return rule_intake::Cut{false, {}}; }),
                     Verdict::admitted);
            p.detach();
            owner.advance();
            owner.advance();
            QCOMPARE(p.c.r.inspect("SELECT receipt_id FROM subathon_intake_payment_keys"),
                     (SqlRows{{encode_receipt_uint64(1)}}));
            p.c.enter();
            QVERIFY(p.c.turn(Outcome::idle));
            stops(p, "streamelements", "no_root_capture", 0);
        });
    }
    void N03_no_room_data() { lanes(); }
    void N03_no_room() {
        QFETCH(bool, twitch);
        row([&] {
            Planned o(twitch);
            rs::ChainStoreLimits chain;
            chain.profile.owned_bytes = 1;
            o.host(chain);
            o.turns({Outcome::held, Outcome::idle});
            o.shows("capacity", 0);
            o.restart();
            o.recovers(0);
        });
    }
    // The writer rolls back the attempt itself, so no unit is stored.
    void N04_attempt_rolled_back_data() { lanes(); }
    void N04_attempt_rolled_back() {
        QFETCH(bool, twitch);
        row([&] {
            Planned o(twitch);
            // Only on the connection of this writer, while it is the only one.
            const auto run = [](const char *sql) {
                const auto open = QSqlDatabase::connectionNames();
                QSqlQuery query(QSqlDatabase::database(open.value(0), false));
                require(open.size() == 1 && query.exec(sql), "one statement of the fixture");
                return query.next() ? query.value(0).toInt() : -1;
            };
            const char *const left = "SELECT count(*) FROM temp.sqlite_schema WHERE name='lose'";
            run("CREATE TEMP TRIGGER lose BEFORE INSERT ON main.subathon_rule_chain_attempts "
                "BEGIN SELECT RAISE(ABORT,'N04'); END");
            QCOMPARE(run(left), 1);
            o.turns({Outcome::rolled_back});
            const std::string text = R"({"stopped_after_receipt_id":null})";
            rv::Request request;
            std::string early; // Asserted after the second rollback.
            if (!rv::decode(rv::Route::list, std::as_bytes(std::span(text)), request))
                early = Reviewing(o.p).post(request);
            o.turns({Outcome::rolled_back, Outcome::idle});
            o.shows("writer_rollback", 0);
            QCOMPARE(parsed(early), stopPage());
            run("DROP TRIGGER temp.lose");
            QCOMPARE(run(left), 0);
            o.restart();
            o.recovers(0);
        });
    }
    void N05_conflict_data() { lanes(); }
    void N05_conflict() {
        QFETCH(bool, twitch);
        row([&] {
            if (twitch) {
                Planned o(true);
                rs::ChainStoreLimits chain;
                chain.capture_bytes = 1;
                o.host(chain);
                o.turns({Outcome::conflict, Outcome::idle});
                return o.shows("conflict", 1);
            }
            Converting c(fileIn("EUR"));
            stopAfter(c.p, 2, paid("one", "success", "USD", "5.04"));
            // The change of C17: its plan names GBP at 2/3 instead of EUR at 5/6.
            const auto part = [](const char *currency, char top, char bottom) {
                return QByteArray("\0\0\0\3", 4) + currency + QByteArray("\0\0\0\1", 4) + top +
                       QByteArray("\0\0\0\1", 4) + bottom;
            };
            auto document =
                c.p.c.r.inspect("SELECT exact_document FROM subathon_plan_revisions")[0][0]
                    .toByteArray();
            QCOMPARE(document.count(part("EUR", '5', '6')), 1);
            document.replace(part("EUR", '5', '6'), part("GBP", '2', '3'));
            c.p.relaunch(
                {"UPDATE subathon_plan_revisions SET exact_document=X'" + document.toHex() + "'"});
            conflicted(c.p);
            stops(c.p, "streamelements", "conflict", 1);
        });
    }
    void N06_paused_data() { lanes(); }
    void N06_paused() {
        QFETCH(bool, twitch);
        row([&] {
            Planned o(twitch);
            o.p.c.manual(true);
            o.turns({Outcome::rolled_back, Outcome::rolled_back, Outcome::idle});
            o.shows("paused", 2);
            o.p.c.manual(false);
            o.recovers(2);
        });
    }
    // #1885: damaged data of a receipt never credit it, and the review list of the host has it.
    void PA1_changed_review_of_a_cheer() {
        row([] {
            Providers p(providerFile(true, false));
            QVERIFY(p.activate());
            p.c.manual(true);
            const auto lane = p.intake->status().lanes->twitch.value();
            IntakeResult got;
            bool drained = false;
            p.intake->receive(lane.active, cheer(),
                              {1000, "connection", lane.configuration, lane.modifier_context},
                              [&](auto result) {
                                  got = std::move(result);
                                  p.intake->stop([&] { drained = true; });
                              });
            QVERIFY(QTest::qWaitFor([&] { return drained; }, 10000));
            p.intake.reset();
            QVERIFY(got.intake && got.intake->result &&
                    got.intake->result->status == ci::IntakeStatus::committed);
            QVERIFY(phase(p.c) == 0 && p.c.r.count("subathon_receipts") == 1 &&
                    !p.c.r.count("subathon_contributions"));
            const auto context = arrivalContext(p.c);
            QVERIFY(context.startsWith(QByteArray("RI1\1", 4)));
            const QString provenance = "SELECT provenance FROM subathon_intake_entries";
            const auto entry = p.c.r.inspect(provenance);
            QCOMPARE(entry.size(), 1);
            auto kept = ci::owner::decode_capture(entry[0][0].toByteArray()).value();
            auto &review = kept.support.conditions.review;
            QCOMPARE(review, core::ContributionReview::pending);
            review = core::ContributionReview::not_required;
            const auto changed = ci::owner::encode_capture(kept);
            p.c.manual(false);
            p.relaunch({"UPDATE subathon_intake_entries SET provenance=X'" +
                        QString::fromLatin1(changed.toHex()) + "' WHERE receipt_id=" + blob(1)});
            QVERIFY(p.activate());
            p.drive();
            QCOMPARE(p.c.head().timer.main_remaining_ms, std::int64_t{80000});
            QCOMPARE(p.c.r.inspect("SELECT contribution_id,r.phase FROM subathon_intake_entries "
                                   "JOIN subathon_rule_intake r USING(receipt_id,contribution_id)"),
                     (SqlRows{{encode_contribution_id({0}), 2}}));
            QCOMPARE(intakePlans(p.c),
                     (SqlRows{{QByteArray("rule-intake:1/plan"), encode_receipt_uint64(1)}}));
            QCOMPARE(p.c.r.inspect(provenance), (SqlRows{{changed}}));
            QCOMPARE(arrivalContext(p.c), context);
            contradicted(p, 1);
            cutOff(p.c, {});
            awards(p.c, 0, 0);
            QVERIFY(p.c.follows(80000) && !p.c.r.count("subathon_milestone_groups"));
            Reviewing(p).reads(asking(),
                               stopPage({stopRow(firstTip, "twitch", "no_root_capture")}));
        });
    }
    void PA2_lost_registration_after_a_pause() {
        row([] {
            Planned o(false);
            auto &p = o.p;
            const QString keys = "SELECT receipt_id FROM subathon_intake_payment_keys";
            QCOMPARE(phase(p.c), 2);
            QCOMPARE(p.c.r.inspect(keys), (SqlRows{{encode_receipt_uint64(1)}}));
            QVERIFY(arrivalContext(p.c).startsWith(QByteArray("RI1\0", 4)));
            p.c.manual(true);
            o.turns({Outcome::rolled_back, Outcome::rolled_back, Outcome::idle});
            o.shows("paused", 2);
            p.c.manual(false);
            // Intact, its next attempt is due after a restart, and so the list does not have it.
            o.restart();
            QVERIFY(p.c.rules->held().held.value().empty());
            p.relaunch({"DELETE FROM subathon_intake_payment_keys WHERE receipt_id=" + blob(1)});
            QVERIFY(p.activate() && p.ack() && p.c.r.inspect(keys).empty());
            cutOff(p.c, {rolledBack, rolledBack});
            unpaid(p.c, 0);
            Reviewing review(p);
            listed(review, {});
            review.reads(asking(),
                         stopPage({stopRow(firstTip, "streamelements", "no_root_capture")}));
            // The drive is `committed` (4) without an item of the host, and `held` (5) with one.
            QCOMPARE(int(p.drive().state), int(IntakeState::held));
            contradicted(p, 1);
        });
    }
    void N07_overflow() {
        row([] {
            Planned o(true, 1, limits, // 2^63 ms
                      edit(providerFile(true, false), R"("5000")", R"("9223372036854775808")"));
            o.turns({Outcome::rolled_back, Outcome::rolled_back, Outcome::idle});
            o.shows("writer_rollback", 2);
            o.p.c.manual(true);
            o.p.c.manual(false);
            o.turns({Outcome::idle});
            o.shows("writer_rollback", 2);
        });
    }
    // N08 and N11 are at the writer limits of the server program.
    void N08_beside_other_tips() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            tip.reopen(production_profile.writer);
            std::vector<std::string> frames;
            QJsonArray open;
            for (std::uint64_t n = 1; n <= 16; ++n) {
                frames.push_back(paid("t" + std::to_string(n)));
                open.append(automatic(tipRow({{n - 1}, {n}}, "")));
            }
            cutTips(p, frames);
            tip.reopen(production_profile.writer);
            stopAfter(p, 2, paid("t17"), 17);
            p.c.manual(true);
            p.opens = 0;
            p.attach();
            tip.connect();
            QVERIFY(p.final(paid("t18"), 1, Verdict::admitted));
            halted(p, "paused", 2, 17);
            auto &review = *tip.review;
            listed(review, open, {}, "16");
            listed(review, {tipRow({{17}, {18}}, "paused")}, "16");
            review.reads(asking(), stopPage({}, "16"));
            review.reads(asking("16"),
                         stopPage({stopRow({{16}, {17}}, "streamelements", "paused")}));
            review.account = 'B';
            review.refuses(asking(), 403, "not_authorized");
        });
    }
    void N09_invalid_cursors() {
        row([] {
            for (const std::string text :
                 {R"({"after_receipt_id":null,"stopped_after_receipt_id":null})",
                  R"({"after_receipt_id":"16","stopped_after_receipt_id":"16"})", "{}",
                  R"({"stopped_after_receipt_id":16})", R"({"stopped_after_receipt_id":"0"})",
                  R"({"stopped_after_receipt_id":"01"})",
                  R"({"stopped_after_receipt_id":null,"limit":"1"})"}) {
                const auto body = std::as_bytes(std::span(text));
                rv::Request out;
                const auto cause = rv::decode(rv::Route::list, body, out);
                const auto *fresh = std::get_if<rv::ListRequest>(&out);
                require(cause == auth_body::BodyCause::invalid_primitive &&
                            rv::routes()[std::size_t(rv::Route::list)].check(body) == cause &&
                            fresh && !fresh->after && !fresh->stopped,
                        "refused by both checks: " + text);
            }
        });
    }
    void N10_damaged_history() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            cutTips(p);
            p.c.work([](auto &s) {
                (void)s.execute({"UPDATE subathon_rule_chain_attempts SET unit_ref=X'5532'", {}});
            });
            tip.restart();
            QCOMPARE(p.c.r.inspect("SELECT unit_ref FROM subathon_rule_chain_attempts"),
                     (SqlRows{{QByteArray("U2")}}));
            unpaid(p.c, 0);
            tip.review->refuses(rv::ListRequest{}, 503, "unavailable");
            tip.review->refuses(asking(), 503, "unavailable");
        });
    }
    void N11_full_page() {
        row([] {
            Planned o(true, 17, production_profile.writer);
            o.p.c.manual(true);
            for (int turn = 0; turn < 34; ++turn)
                o.turns({Outcome::rolled_back});
            o.turns({Outcome::idle});
            QJsonArray rows;
            for (std::uint64_t n = 1; n <= 17; ++n) {
                halted(o.p, "paused", 2, int(n));
                rows.append(stopRow({{n - 1}, {n}}, "twitch", "paused"));
            }
            const QJsonArray last{rows.takeAt(16)};
            Reviewing review(o.p);
            listed(review, {});
            review.reads(asking(), stopPage(rows, "16"));
            review.reads(asking("16"), stopPage(last));
        });
    }
    // A tip that waits for the owner is no automatic credit, whatever its phase says.
    void N12_held_as_automatic() {
        row([] {
            Providers p(tipFile());
            Tip tip(p, Pause::stays, tipRow(firstTip, "paused"));
            tip.review->reads(asking(), stopPage());
            QCOMPARE(phase(p.c), 3);
            alters(p, "rule_intake", "phase=2");
            QCOMPARE(phase(p.c), 2);
            tip.review->refuses(asking(), 503, "unavailable");
        });
    }
    void N13_entry_of_another_time() {
        row([] {
            Planned o(true, 0);
            o.turns({Outcome::idle});
            o.shows("no_root_capture", 0);
            const auto arrival = [&] {
                return o.p.c.r.inspect("SELECT arrival_ms FROM subathon_intake_entries");
            };
            const auto was = arrival();
            alters(o.p, "intake_entries", "arrival_ms=arrival_ms+1");
            QCOMPARE(arrival(), (SqlRows{{was[0][0].toLongLong() + 1}}));
            Reviewing(o.p).refuses(asking(), 503, "unavailable");
        });
    }
    // #2029 part B: the list of credited support with what is left to refund.
    void refund_B01_automatic_tip() {
        row([] {
            {
                Converting c(fileIn("EUR"));
                QVERIFY(c.sends("USD", "5.04"));
                earned(c.p.c);
                c.rates.publish(tip_rates::G);
                const auto all = fin::fraction(126, 25);
                Credits(c.p).shows({{firstTip,
                                     rv::Kind::tip,
                                     {},
                                     tipTotals,
                                     true,
                                     Credited::Money{{"5.04", "USD"},
                                                     fin::fraction(21, 5),
                                                     left(0, 0, all, 2000, 0, 0,
                                                          core::ReceiptMoney{"504e-2", "USD"})},
                                     tip_rates::on(2, 9)}});
            }
            // 1,000 ms are left for a refund of 2,000.
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            earned(p.c);
            p.now = 81000;
            p.c.r.now = {81000, 82000};
            const auto either = [](const RefundTimerActual &actual, std::int64_t debt) {
                return FinancialTimerProjection{{RefundTimerDisposition::applied, actual}, debt};
            };
            auto short_of = untouched();
            short_of.money->left->all = {FinancialPreviewStatus::choice_required,
                                         {},
                                         either({1000, 0, 0, 1000, 0}, 0),
                                         either({1000, 0, 1000, 0, 0}, 1000)};
            Credits(p).shows({short_of});
        });
    }
    void refund_B02_reviewed_then_refunded() {
        row([] {
            ByHand c;
            const auto consent = c.offers(byHand);
            c.applies(consent);
            c.counted(consent);
            c.publish(tip_rates::F);
            c.rates.pin();
            c.tip->restart();
            Credits credits(c.p);
            const auto all = fin::fraction(126, 25);
            Credited tip{
                firstTip,
                rv::Kind::tip,
                {},
                tipTotals,
                true,
                Credited::Money{{"5.04", "USD"},
                                fin::fraction(21, 5),
                                left(0, 0, all, 2000, 0, 0, core::ReceiptMoney{"504e-2", "USD"})},
                tip_rates::on(1, 7)};
            credits.shows({tip});
            tip.money->left =
                left(1, all, 0, 2000, 2000, 2500000, FinancialQuoteRefusal::exhausted);
            TipRefund refund(c.p);
            for (const auto expected :
                 {FinancialDisposition::applied, FinancialDisposition::existing}) {
                (void)refund.run(expected);
                credits.shows({tip});
            }
        });
    }
    void refund_B03_nine_refunds() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            tip.reopen(production_profile.writer);
            QVERIFY(p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            QVERIFY(p.c.follows(82000, 5000000));
            Credits credits(p);
            auto first = untouched();
            const auto second = untouched(secondTip, {0, 0, 5000, 2500000});
            for (int j = 1; j <= 9; ++j) {
                const auto paidBack = fin::fraction(42 * j, 100);
                TipRefund step(p, "refund-" + std::to_string(j), core::ReceiptMoney{"0.42", "EUR"},
                               j - 1);
                const auto record =
                    step.run(FinancialDisposition::applied,
                             {fin::fraction(42 * (j - 1), 100),
                              paidBack,
                              fin::fraction(j, 10),
                              false,
                              fin::time(j - 1, {200 * (j - 1), 0}, {200 * j, 0}, 200 * j, -200, 0),
                              {fin::link(fin::CK::score, 2, 1, j - 1, 250000 * (j - 1), 250000 * j,
                                         fin::fraction(j, 10), 250000 * j, false)}});
                require(record.payment_position == j &&
                            record.entitlement.accepted_money == paidBack && !record.hold &&
                            record.timer->actual == RefundTimerActual{200},
                        "one tenth more is refunded");
                if (j != 1)
                    continue;
                first.money->left = left(1, paidBack, fin::fraction(189, 50), 2000, 200, 250000,
                                         core::ReceiptMoney{"378e-2", "EUR"});
                credits.shows({first, second});
            }
            QVERIFY(p.c.follows(80200, 2750000));
            first.money->left.reset(); // more refunds than one read may take
            credits.shows({first, second});
        });
    }
    void refund_B04_twitch() {
        row([] {
            Providers p(true, false);
            QVERIFY(p.welcome());
            const auto send = [&](const char *type, const char *fields, const char *id) {
                p.event(ws::Text{1, notification(type, fields, id)});
                p.drive();
            };
            send("channel.cheer", R"("is_anonymous":false,"bits":250)", "m1");
            send("channel.subscription.gift", R"("tier":"1000","total":3,"is_anonymous":false)",
                 "m2");
            send("channel.subscribe", R"("tier":"1000","is_gift":false)", "m3");
            send("channel.subscription.message", R"("tier":"2000","cumulative_months":7)", "m4");
            send("channel.subscribe", R"("tier":"1000","is_gift":true)", "m5");
            QVERIFY(p.c.r.count("subathon_receipts") == 5 && phase(p.c, 4) == 4 &&
                    phase(p.c, 5) == -1 && p.c.follows(85000));
            using enum rv::Kind;
            Credits(p).shows({{firstTip, cheer, 250, {5000, 0, 0, 0}},
                              {secondTip, gift_bundle, 3, {}, false},
                              {{{2}, {3}}, new_subscription, {}, {}, false},
                              {{{3}, {4}}, reported_resub, {}, {}, false}});
        });
    }
    void refund_B05_repaid_debt() {
        row([] {
            correction::Case k(fileFor(100));
            k.accept({-150, "one", correction::carry}, {100}, {0, 120000, 50, 1}, "00020001",
                     {-150, -100, 0, 50, 0, 0});
            Cheer(k.c, true).ready();
            k.c.enter();
            QVERIFY(k.c.turn(Outcome::committed) && k.c.follows(4950));
            Credits(k.c, [&k] {
                return k.c.rules.get();
            }).shows({{firstTip, rv::Kind::cheer, 250, {4950, 50, 0, 0}}});
        });
    }
    void refund_B06_pages() {
        row([] {
            Providers p(tipFile());
            Tip tip(p);
            tip.reopen(production_profile.writer);
            const core::ReceiptMoney money{"4.199999999999999999", "EUR"};
            const auto all = core::parse_decimal(money.original_decimal).value();
            const auto send = [&](std::uint64_t n, int stored) {
                const auto frame =
                    paid("t" + std::to_string(n), "success", "EUR", money.original_decimal);
                QVERIFY(p.final(frame, n, Verdict::admitted));
                QCOMPARE(phase(p.c, int(n)), stored);
            };
            const core::ReceiptMoney text{"4199999999999999999e-18", "EUR"};
            const Credited::Left nothing{{0, 0, all, {}, {}, {}, false},       {},  {}, {},
                                         {FinancialPreviewStatus::determined}, text};
            std::vector<Credited> rows;
            for (std::uint64_t n = 1; n <= 17; ++n) {
                send(n, 4);
                rows.push_back({{{n - 1}, {n}},
                                rv::Kind::tip,
                                {},
                                {},
                                false,
                                Credited::Money{money, all, nothing}});
            }
            Credits credits(p);
            const auto pages = credits.shows(rows);
            qInfo("the first page has %d of 17 rows", int(pages.front()));
            QVERIFY(pages.front() < 16); // the work ends the page
            p.c.manual(true);
            send(18, 3);
            QVERIFY(credits.shows(rows) == pages);
        });
    }
    void refund_B07_entry_of_another_time() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            QVERIFY(p.c.follows(82000, 5000000));
            Credits credits(p);
            const auto second = " WHERE receipt_id=" + blob(2);
            alters(p, "intake_entries", "arrival_ms=arrival_ms+1" + second);
            credits.fails(rv::Failure::unavailable);
            alters(p, "intake_entries", "arrival_ms=arrival_ms-1" + second);
            credits.shows({untouched(), untouched(secondTip, {0, 0, 5000, 2500000})});
        });
    }
    void refund_B08_access() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            earned(p.c);
            using enum rv::Failure;
            Credits credits(p);
            credits.fails(invalid, 0);
            credits.account = 'B';
            credits.fails(denied);
            credits.account = 'A';
            credits.expires = 2;
            credits.fails(unauthorized);
            QCOMPARE(credits.checks, 2);
            credits.expires = 0;
            const auto host = std::exchange(credits.host, [] { return nullptr; });
            credits.fails(unavailable);
            credits.host = host;
            credits.pinned = false;
            credits.fails(unavailable);
        });
    }
    void refund_B09_rest_beyond_a_receipt() {
        row([] {
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted));
            earned(p.c);
            const auto x = core::parse_decimal("1e-256").value();
            const core::Exact part = x / fin::fraction(21, 5);
            TipRefund tiny(p, "tiny", core::ReceiptMoney{"1e-256", "EUR"});
            const auto record =
                tiny.run(FinancialDisposition::applied,
                         {0,
                          x,
                          part,
                          false,
                          fin::time(0, {}, {}, 2000 * part, 0, 0),
                          {fin::link(fin::CK::score, 2, 1, 0, 0, 0, part, 2500000 * part, false)}});
            QVERIFY(record.payment_position == 1 && p.c.follows(82000, 2500000));
            auto tip = untouched();
            tip.money->left = left(1, x, fin::fraction(21, 5) - x, 2000, 0, 0,
                                   FinancialQuoteRefusal::resource_limit);
            Credits(p).shows({tip});
        });
    }
    // 2029.7: each time addition costs the read of a history as much as a score.
    void refund_B10_many_time_additions() {
        row([] {
            // File M with 150 additions of 10 ms after the points, instead of one of 5,000.
            auto root = QJsonDocument::fromJson(tipFile()).object();
            auto rules = root["rules"].toObject();
            auto rule = rules["definitions"].toArray().first().toObject();
            QJsonArray actions{rule["actions"].toArray().first()};
            std::vector<std::int64_t> later;
            for (int i = 2; i <= 151; ++i) {
                actions.append(QJsonObject{{"action_ref", QString("add-%1").arg(i)},
                                           {"version_ref", "1"},
                                           {"delta", QJsonObject{{"unit", "milliseconds"},
                                                                 {"target_ref", "main"},
                                                                 {"fixed", "10"}}}});
                if (i > 2)
                    later.push_back(i);
            }
            rule["actions"] = actions;
            rules["definitions"] = QJsonArray{rule};
            root["rules"] = rules;
            Providers p(QJsonDocument(root).toJson());
            Tip tip(p);
            tip.reopen(production_profile.writer);
            // 80,000 + 1,500 ms, then only 500 more up to the cap.
            QVERIFY(p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            QVERIFY(p.c.follows(82000, 5000000));
            for (int j = 1; j <= 8; ++j) {
                TipRefund step(p, "refund-" + std::to_string(j), core::ReceiptMoney{"0.42", "EUR"},
                               j - 1);
                auto time = fin::time(j - 1, {150 * (j - 1), 0}, {150 * j, 0}, 150 * j, -150, 0);
                time.additional_ordinals = later;
                const auto record =
                    step.run(FinancialDisposition::applied,
                             {fin::fraction(42 * (j - 1), 100),
                              fin::fraction(42 * j, 100),
                              fin::fraction(j, 10),
                              false,
                              time,
                              {fin::link(fin::CK::score, 2, 1, j - 1, 250000 * (j - 1), 250000 * j,
                                         fin::fraction(j, 10), 250000 * j, false)}});
                require(record.payment_position == j && !record.hold, "one tenth more is refunded");
            }
            QVERIFY(p.c.follows(80800, 3000000));
            auto first = untouched(firstTip, {1500, 0, 0, 2500000});
            first.money->left.reset();
            Credits(p).shows({first, untouched(secondTip, {500, 0, 1000, 2500000})});
        });
    }
    // R2029B-1: two time additions of 9,223,372,036,854,775,807 and 2,001 ms. Together they lose
    // more to the cap than 64 bits can hold.
    void refund_B11_wide_cap_loss() {
        row([] {
            const QByteArray points = R"("fixed":"2500000"}},)";
            auto file = edit(tipFile(), R"("5000")", R"("2001")");
            file = edit(file, points, points + R"({"action_ref":"huge","version_ref":"1","delta":{
"unit":"milliseconds","target_ref":"main","fixed":"9223372036854775807"}},)");
            Providers p(file);
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            QVERIFY(phase(p.c) == 4 && phase(p.c, 2) == 4 && p.c.follows(82000, 5000000));
            auto first = untouched(firstTip, {2000, 0, 0, 2500000}),
                 second = untouched(secondTip, {0, 0, 0, 2500000});
            first.loss = core::Exact("9223372036854775808");
            second.loss = core::Exact("9223372036854777808"); // it adds nothing of the 2,000
            Credits(p).shows({first, second});
        });
    }
    // #2029 part C: the list over HTTP. The two tips of B11, then 1,000 ms before the end.
    void refund_C01_wide_cap_loss() {
        row([] {
            const QByteArray points = R"("fixed":"2500000"}},)";
            auto file = edit(tipFile(), R"("5000")", R"("2001")");
            file = edit(file, points, points + R"({"action_ref":"huge","version_ref":"1","delta":{
"unit":"milliseconds","target_ref":"main","fixed":"9223372036854775807"}},)");
            Providers p(file);
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            QVERIFY(phase(p.c) == 4 && phase(p.c, 2) == 4 && p.c.follows(82000, 5000000));
            auto all = nothingBack("2000");
            const auto second =
                creditedTip(secondTip, "0", "9223372036854777808", nothingBack("0"));
            Credits credits(p);
            credits.replies({creditedTip(firstTip, "2000", "9223372036854775808", all), second});
            p.now = 81000;
            p.c.r.now = {81000, 82000};
            all["status"] = "choice_required";
            all["outcome"] = QJsonValue::Null;
            all["stop"] = projected(taken("1000", "0", "1000"));
            all["carry"] = projected(taken("1000", "1000"), "1000");
            credits.replies({creditedTip(firstTip, "2000", "9223372036854775808", all), second});
        });
    }
    // The tips of B03 with one and with nine refunds of a tenth, then a session that ends during
    // the read, and the damage of B07.
    void refund_C02_refunds_and_failures() {
        row([] {
            {
                Providers p(tipFile());
                Tip tip(p);
                tip.reopen(production_profile.writer);
                QVERIFY(p.final(paid(), 1, Verdict::admitted) &&
                        p.final(paid("two"), 2, Verdict::admitted));
                QVERIFY(p.c.follows(82000, 5000000));
                Credits credits(p);
                const auto second = creditedTip(secondTip, "0", "5000", nothingBack("0"));
                for (int j = 1; j <= 9; ++j) {
                    TipRefund step(p, "refund-" + std::to_string(j),
                                   core::ReceiptMoney{"0.42", "EUR"}, j - 1);
                    const auto record = step.run(
                        FinancialDisposition::applied,
                        {fin::fraction(42 * (j - 1), 100),
                         fin::fraction(42 * j, 100),
                         fin::fraction(j, 10),
                         false,
                         fin::time(j - 1, {200 * (j - 1), 0}, {200 * j, 0}, 200 * j, -200, 0),
                         {fin::link(fin::CK::score, 2, 1, j - 1, 250000 * (j - 1), 250000 * j,
                                    fin::fraction(j, 10), 250000 * j, false)}});
                    require(record.payment_position == j && !record.hold,
                            "one tenth more is refunded");
                    if (j != 1)
                        continue;
                    auto rest = nothingBack("1800");
                    rest["position"] = "1";
                    rest["accepted_money"] = ratio("21/50");
                    rest["remaining_money"] = ratio("189/50");
                    rest["time"] = QJsonObject{{"main_ms", "200"},
                                               {"restoration_ms", "0"},
                                               {"unused_main_ms", "1800"},
                                               {"unused_restoration_ms", "0"}};
                    rest["units"] = QJsonArray{QJsonObject{{"request_ordinal", "1"},
                                                           {"kind", "score"},
                                                           {"cumulative", "250000"},
                                                           {"unused", "2250000"}}};
                    rest["timer"] = taken("200");
                    rest["offer"] = "378e-2";
                    credits.replies({creditedTip(firstTip, "2000", "3000", rest), second});
                }
                credits.replies({creditedTip(firstTip, "2000", "3000", {}), second});
                credits.replies({second}, "1");
                credits.expires = 2;
                credits.refuses(401, "not_authorized");
                QCOMPARE(credits.checks, 2);
            }
            Providers p(tipFile());
            QVERIFY(p.activate() && p.ack() && p.final(paid(), 1, Verdict::admitted) &&
                    p.final(paid("two"), 2, Verdict::admitted));
            alters(p, "intake_entries", "arrival_ms=arrival_ms+1 WHERE receipt_id=" + blob(2));
            Credits(p).refuses(503, "unavailable");
        });
    }
    // The tip of M18. No rule matched, so it has neither time nor points.
    void refund_C03_reviewed_at_an_inverse_rate() {
        row([] {
            ByHand c({.amount = "5.039999999999999999"});
            auto less = byHand;
            less.value = "5039999999999999999/1200000000000000000";
            c.applies(c.offers(less, "", nothingEarned()), "0 0 0 0");
            auto all = nothingBack("0");
            all["remaining_money"] = ratio("5039999999999999999/1000000000000000000");
            all["time"] = QJsonValue::Null;
            all["units"] = QJsonArray{};
            all["outcome"] = QJsonValue::Null;
            all["offer"] = "5039999999999999999e-18";
            auto row = creditedTip(firstTip, "0", "0", all);
            row["arrival_utc_ms"] = QString::number(tip_rates::on(1, 7));
            row["timed"] = false;
            row["actual"] = QJsonObject{{"main_added_ms", "0"},
                                        {"debt_repaid_ms", "0"},
                                        {"cap_loss_ms", "0"},
                                        {"micro_points", "0"}};
            auto tip = row["tip"].toObject();
            tip["amount"] = "5.039999999999999999";
            tip["currency"] = "USD";
            tip["comparison_money"] = ratio(less.value);
            row["tip"] = tip;
            Credits(c.p).replies({row});
        });
    }
    // #2066: the largest tip whose first refund is offered, and the next one.
    void refund_M02_last_first_offer() {
        row([] {
            ManyCredits t(81, 1);
            t.offers(0, "42e-1");
            t.leavesRoom(1);
            t.repeats();
        });
    }
    void refund_M03_first_offer_withheld() {
        row([] { ManyCredits(82, 1).offers(0, nullptr); });
    }
    // Here the refund itself would fail, too.
    void refund_M04_far_above_the_limit() {
        row([] {
            ManyCredits t(150, 1);
            t.offers(0, nullptr);
            t.refuses(t.step(1), 1, Storage::resource_limit);
        });
    }
    // The same for the second refund.
    void refund_M05_last_second_offer() {
        row([] {
            ManyCredits t(51, 1);
            t.records(1);
            t.offers(1, "378e-2");
            t.leavesRoom(2);
            t.repeats();
        });
    }
    void refund_M06_second_offer_withheld() {
        row([] {
            ManyCredits t(52, 1);
            t.records(1);
            t.offers(1, nullptr);
        });
    }
    void refund_M08_many_time_additions() {
        row([] {
            ManyCredits t(1, 227);
            t.records(1);
            Credits(t.p).shows({t.shown({})}); // too long for the list
            t.leavesRoom(2);
            t.records(3);
            t.repeats();
        });
    }
    // Two copies of one store get the same refunds and have the same cells after each.
    void refund_M09_small_credit() {
        row([] {
            ManyCredits t(2, 1);
            const auto closed = t.p.c.r.db;
            std::vector<std::vector<SqlRows>> first;
            for (int copy = 0; copy < 2; ++copy) {
                t.restart(closed);
                t.steps.clear();
                for (int position = 1; position <= 3; ++position) {
                    t.records(position);
                    const auto cells = t.cells();
                    if (copy)
                        QVERIFY(cells == first.at(std::size_t(position - 1)));
                    else
                        first.push_back(cells);
                }
                t.repeats();
            }
        });
    }
    // One stored value contradicts the rest. The refund stops before it looks at the clock.
    void refund_M10_damaged_facts() {
        row([] {
            ManyCredits t(2, 1);
            auto closed = t.p.c.r.db;
            const auto of = [&](const char *column, const char *prefix = "") {
                return QString(" WHERE %1=CAST('%2' AS BLOB)")
                    .arg(column, prefix + QString::fromStdString(t.credit));
            };
            const auto damaged = [&](int position, const QString &table, const QString &change) {
                auto &refund = t.step(position);
                alters(t.p, table, change);
                t.refuses(refund, position, Storage::invalid_stored_data);
                require(!refund.observed, table.toStdString() + ": refused before the observation");
            };
            const auto operation = of("operation_ref"), after = of("token", "rule-chain.state:");
            for (const auto &[table, change] : std::vector<std::pair<QString, QString>>{
                     {"app_results", "component_count=component_count-1" + operation},
                     {"app_effects",
                      "requested_units=requested_units+1" + operation + " AND request_ordinal=2"},
                     {"app_components", "units=units+1" + operation + " AND request_ordinal=2"},
                     {"plan_requests", "target_ref=CAST('other' AS BLOB)" +
                                           of("plan_ref", "rule-chain.plan:") + " AND ordinal=2"},
                     {"app_balances", "target_ref=CAST('other' AS BLOB)" + after},
                     {"app_balances", "units=units+1" + after}}) {
                t.restart(closed);
                damaged(1, table, change);
            }
            t.restart(closed);
            t.steps.clear();
            t.records(1);
            closed = t.p.c.r.db;
            t.restart(closed);
            damaged(2, "app_reversal_heads",
                    "cumulative=cumulative+1 WHERE original_request_ordinal=2");

            // The journal says 1/11 instead of 1/10.
            t.restart(closed);
            const auto exact = [](const QByteArray &denominator) {
                return QByteArray(7, 0) +
                       "\1"
                       "1" +
                       QByteArray(7, 0) + "\2" + denominator;
            };
            auto journal = t.p.c.r.inspect("SELECT document FROM subathon_financial_refunds")
                               .at(0)[0]
                               .toByteArray();
            require(journal.count(exact("10")) == 1, "one fraction");
            journal.replace(exact("10"), exact("11"));
            damaged(2, "financial_refunds",
                    "document=X'" + QString::fromLatin1(journal.toHex()) + "'");
            const auto image = t.p.c.r.image();
            const auto read = tries(t.p, [&](const auto &s) {
                const auto &payment = t.steps.back().command.correlation->payment;
                return bool(SqliteFinancialRefundStore(s).history(payment, 8));
            });
            t.refuses(read, Storage::invalid_stored_data, image);

            // The head of the time names the first refund at the position of the second.
            t.restart(closed);
            t.records(2);
            damaged(3, "financial_bases", "operation_ref=CAST('refund-1' AS BLOB) WHERE kind=0");
        });
    }
    // The full refund takes back all 64 milestones that the tip has reached. Calculating and
    // recording it does not fit into one work, so the list must not offer it.
    void refund_M11_many_milestones() {
        row([] {
            ManyCredits t(81, 1, pointsUpTo(64));
            t.whole = true;
            auto &refund = t.step(1);
            const auto all = t.asks(1);
            const auto image = t.p.c.r.image();
            t.refuses(tries(t.p,
                            [&](const auto &s) {
                                (void)t.quote(s, t.amount());
                                return stage_live_financial_refund(s, refund.command, all, refund,
                                                                   refund);
                            }),
                      Storage::resource_limit, image);
            t.offers(0, nullptr);
        });
    }
    // The largest tip with 64 milestones whose first refund is offered.
    void refund_M12_last_offer_with_milestones() {
        row([] {
            ManyCredits t(63, 1, pointsUpTo(64));
            t.whole = true;
            t.offers(0, "42e-1");
            t.leavesRoom(1);
            t.repeats();
        });
    }
    // #2029 part E: the owner reports a refund. The first answer counts as lost.
    void refund_E01_two_reports() {
        row([] {
            OneTip t;
            auto &p = t.p;
            auto &r = t.r;
            const auto one = r.tenth();
            p.c.r.now = {0, 5000}; // later than the tip
            const auto first = r.records(one);
            RefundAsk two{"378e-2", "EUR", "two", "checked", Policy::CarryTimeDebt, 1};
            two = r.previews(two, tenths(1, 10), determined({1800}));
            const auto second = r.records(two, tenths(1, 10), projects({1800}).timer, {80000, 0});
            auto spent = untouched();
            spent.money->left = left(2, fin::fraction(21, 5), 0, 2000, 2000, 2500000,
                                     FinancialQuoteRefusal::exhausted);
            r.reopens([&] { t.tip.restart(); });
            // The two reports are no work of the intake, and the provider's tip is still a repeat.
            const auto image = p.c.r.image();
            const auto idle = p.drive();
            QVERIFY(idle.review && idle.review->held && idle.review->held->empty() &&
                    p.c.r.count("subathon_intake_entries") == 1 &&
                    p.c.r.count("subathon_rule_intake") == 1);
            t.tip.review->reads(asking(), stopPage());
            QVERIFY(p.final(paid(), 1, Verdict::retry) && p.c.r.image() == image);
            r.repeats(one, first);
            r.repeats(two, second);
            r.list->shows({spent});
        });
    }
    // #1944: a tenth of the tip takes back a tenth of what it earned, not of the saved rules.
    void refund_L36_rules_of_the_receipt() {
        row([] {
            OneTip t;
            const auto start = live_arrival::at_start(t.p.c);
            live_arrival::saves(t.p.c, live_arrival::less(t.p.c.r.bytes));
            const auto one = t.r.tenth();
            t.p.c.r.now = {0, 5000}; // later than the tip
            t.r.records(one);
            live_arrival::arrived(t.p.c, start, astroSource(t.p));
        });
    }
    // A tip at a rate by hand, and one below the limit of the rule, which earned nothing.
    void refund_E02_foreign_currency() {
        row([] {
            {
                ByHand c;
                const auto consent = c.offers(byHand);
                c.applies(consent);
                c.counted(consent);
                c.publish(tip_rates::F);
                c.rates.pin();
                c.tip->restart();
                Reported r(c.p);
                const auto all = tenths(0, 10, 1, fin::fraction(126, 25));
                r.records(
                    r.previews({.money = "504e-2", .currency = "USD"}, all, determined({2000})),
                    all, projects({2000}).timer, {80000, 0});
            }
            ByHand c({.amount = "5.039999999999999999"});
            auto less = byHand;
            less.value = "5039999999999999999/1200000000000000000";
            c.applies(c.offers(less, "", nothingEarned()), "0 0 0 0");
            Reported r(c.p);
            r.earned.clear();
            const auto total = core::parse_decimal("5.039999999999999999").value();
            const Taking all{0, total, total};
            r.records(r.previews({.money = "5039999999999999999e-18", .currency = "USD"}, all,
                                 {FinancialPreviewStatus::determined}),
                      all, {}, {80000, 0});
        });
    }
    // The timer runs between the preview and the confirmation, on an equal store for each policy.
    void refund_E03_running_timer() {
        row([] {
            const auto all = tenths(0, 10);
            for (const std::int64_t left : {1000, 500})
                for (const auto policy : {Policy::StopAtZero, Policy::CarryTimeDebt}) {
                    OneTip t;
                    auto &r = t.r;
                    RefundAsk ask{.money = "42e-1", .policy = policy};
                    const auto early = r.previews(ask, all, determined({2000}));
                    t.at(81000);
                    r.fails(early, rv::Failure::conflict); // it was enough time then
                    ask = r.previews(ask, all,
                                     {FinancialPreviewStatus::choice_required,
                                      {},
                                      projects({1000, 0, 0, 1000, 0}),
                                      projects({1000, 0, 1000, 0, 0}, 1000)});
                    t.at(82000 - left);
                    const auto rest = 2000 - left;
                    const bool stop = policy == Policy::StopAtZero;
                    r.records(ask, all,
                              projects({left, 0, stop ? 0 : rest, stop ? rest : 0, 0}).timer,
                              {0, 0, stop ? 0 : rest});
                }
        });
    }
    void refund_E04_two_sessions() {
        row([] {
            OneTip t;
            auto &r = t.r;
            auto session = epoch::record('A');
            session.session_ref = "second";
            session.digest.fill(std::uint8_t('2'));
            t.p.c.work([&](auto &s) {
                (void)s.execute({"INSERT INTO main.subathon_account_sessions "
                                 "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",
                                 epoch::session_row(session)});
            });
            const auto one = r.tenth();
            r.other = epoch::lookup(session);
            auto rival = r.tenth();
            QVERIFY(rival.revision == one.revision);
            rival.operation = "two";
            r.other.reset();
            const auto first = r.records(one);
            r.other = epoch::lookup(session);
            r.fails(rival, rv::Failure::conflict);
            using Change = std::function<void(RefundAsk &)>;
            for (const auto &change : {Change([](auto &a) { a.money = "0.420"; }),
                                       Change([](auto &a) { a.policy = Policy::CarryTimeDebt; }),
                                       Change([](auto &a) { a.reason = "other"; }),
                                       Change([](auto &a) { a.position = 1; }),
                                       Change([](auto &a) { a.revision[0] ^= 1; }),
                                       Change([](auto &a) { a.pair = secondTip; })}) {
                auto other = one;
                change(other);
                r.fails(other, rv::Failure::conflict);
            }
            r.repeats(one, first);
            auto rest = untouched();
            rest.money->left = left(1, fin::fraction(21, 50), fin::fraction(189, 50), 2000, 200,
                                    250000, core::ReceiptMoney{"378e-2", "EUR"});
            r.list->shows({rest});
        });
    }
    void refund_E05_access_and_input() {
        row([] {
            using enum rv::Failure;
            OneTip t;
            auto &r = t.r;
            auto &list = *r.list;
            const auto one = r.tenth();
            list.account = 'B';
            r.fails(one, denied);
            r.unseen(one, denied);
            list.account = 'A';
            list.expires = 4; // after everything is written
            r.fails(one, unauthorized);
            QCOMPARE(list.checks, 4);
            list.expires = 0;
            list.pinned = false;
            r.fails(one, unavailable);
            list.pinned = true;
            const auto host = std::exchange(list.host, [] { return nullptr; });
            r.fails(one, unavailable);
            list.host = host;
            using Change = std::function<void(RefundAsk &)>;
            for (const auto &[change, shown] : // `shown`: the preview has this fact, too
                 {std::pair{Change([](auto &a) { a.policy.reset(); }), false},
                  {[](auto &a) { a.policy = Policy::RequireReview; }, false},
                  {[](auto &a) { a.reason.clear(); }, false},
                  {[](auto &a) { a.reason = "\xc3"; }, false},
                  {[](auto &a) { a.operation = std::string(114, 'o'); }, false},
                  {[](auto &a) { a.position = -1; }, false},
                  {[](auto &a) { a.pair.receipt = {0}; }, true},
                  {[](auto &a) { a.money = "0"; }, true},
                  {[](auto &a) { a.money = "1e999"; }, true},
                  {[](auto &a) { a.currency = "eur"; }, true}}) {
                auto other = one;
                change(other);
                r.fails(other, invalid);
                if (shown)
                    r.unseen(other, invalid);
            }
            r.records(one);
            list.expires = 1;
            r.fails(one, unauthorized);
        });
    }
    void refund_E06_refused_amounts() {
        row([] {
            using enum FinancialQuoteRefusal;
            const auto x = core::parse_decimal("1e-256").value();
            {
                OneTip t;
                auto &r = t.r;
                (void)r.tenth();
                for (const auto &[ask, refusal] :
                     {std::pair{RefundAsk{.money = "0.42", .currency = "USD"}, wrong_currency},
                      {RefundAsk{.money = "4.21"}, exceeds_remaining}})
                    r.fails(r.previews(ask, {}, noPreview, refusal), rv::Failure::conflict);
                auto tiny = tenths(0, 0);
                tiny.after = x;
                r.records(r.previews({.money = "1e-256"}, tiny, determined({})), tiny,
                          projects({}).timer, {82000, 2500000});
                auto tip = untouched();
                tip.money->left = left(1, x, fin::fraction(21, 5) - x, 2000, 0, 0, resource_limit);
                r.list->shows({tip});
            }
            {
                Providers p(true, false);
                QVERIFY(p.welcome());
                p.event(ws::Text{
                    1, notification("channel.cheer", R"("is_anonymous":false,"bits":250)")});
                p.drive();
                Reported r(p);
                r.list->shows({{firstTip, rv::Kind::cheer, 250, {5000, 0, 0, 0}}});
                r.unseen({.money = "0.42"}, rv::Failure::unavailable);
                r.fails({.money = "0.42"}, rv::Failure::unavailable);
            }
            ManyCredits t(82, 1);
            Reported r(t);
            r.fails(r.previews({.money = "0.42"}, {}, noPreview, resource_limit),
                    rv::Failure::conflict);
        });
    }
    void refund_E07_storage_failures() {
        row([] {
            {
                OneTip t;
                t.tip.review.reset();
                QStringList open;
                // Only on the connection of this writer, while it is the only one.
                t.r.reopens([&] {
                    open = QSqlDatabase::connectionNames();
                    require(open.size() == 1, "one connection");
                    correction::run(open[0], "CREATE TEMP TRIGGER lose BEFORE INSERT ON "
                                             "main.subathon_financial_refunds "
                                             "BEGIN SELECT RAISE(ABORT,'E07'); END");
                });
                const auto one = t.r.tenth();
                t.r.fails(one, rv::Failure::unavailable);
                correction::run(open[0], "DROP TRIGGER temp.lose");
                t.r.records(one);
                QCOMPARE(t.p.c.r.count("subathon_financial_refunds"), 1);
            }
            OneTip t;
            const auto one = t.r.tenth();
            alters(t.p, "app_components", "units=units+1 WHERE component_kind=2");
            t.r.fails(one, rv::Failure::unavailable);
        });
    }
    // The next process runs on a copy, as in T17.
    void refund_E08_unknown_ends() {
        row([] {
            using subathon::server::testing::SqliteWriterWorkAccess;
            for (const bool stale : {false, true}) {
                OneTip t;
                auto &r = t.r;
                auto one = r.tenth();
                const auto first = r.report(one, tenths(0, 1), projects({200}).timer);
                one.position = stale;
                if (stale)
                    QCOMPARE(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                                 *t.p.c.r.writer, decision::Fault::lose_next_rollback_ack),
                             StorageError::none);
                else
                    t.tip.loses();
                r.answers(one, rv::Failure::outcome_unknown);
                r.answers(one, rv::Failure::unavailable);
                r.reopens([&] { t.tip.reopen(limits, true); });
                QCOMPARE(t.p.c.r.count("subathon_financial_refunds"), stale ? 0 : 1);
                if (stale) {
                    earned(t.p.c);
                    continue;
                }
                r.kept(one, tenths(0, 1), projects({200}).timer, {81800, 2250000});
                r.repeats(one, first);
            }
        });
    }
    void refund_E09_finished_timer() {
        row([] {
            OneTip t(edit(tipFile(), R"("end_mode": "grace")", R"("end_mode": "immediate")"));
            auto &r = t.r;
            (void)r.tenth();
            t.at(82000);
            const auto finished = [&](RefundAsk ask, const Taking &part, std::int64_t ms,
                                      std::int64_t score) {
                const auto idle = projects({0, 0, 0, ms, 0}, 0, RefundTimerDisposition::finished);
                r.records(r.previews(ask, part, {FinancialPreviewStatus::determined, idle}), part,
                          idle.timer, {0, score});
                QVERIFY(t.p.c.head().timer.lifecycle == core::TimerLifecycle::Finished);
            };
            finished({.money = "0.42"}, tenths(0, 1), 200, 2250000);
            finished({"378e-2", "EUR", "two", "next", Policy::StopAtZero, 1}, tenths(1, 10), 1800,
                     0);
        });
    }
    // The largest credits whose refund is offered, and the longest texts of a request.
    void refund_E10_many_scores() {
        row([] {
            {
                ManyCredits t(81, 1);
                refunds(t, true);
            }
            {
                ManyCredits t(51, 1);
                refunds(t, false);
            }
            OneTip t(longRules(tipFile()));
            storedLong(t.p.c);
            RefundAsk ask{.money = "4.20", .operation = std::string(113, 'o'), .reason = {}};
            while (ask.reason.size() < 256)
                ask.reason += "\u00e4";
            const auto all = tenths(0, 10);
            ask = t.r.previews(ask, all, determined({2000}));
            const auto first = t.r.records(ask, all, projects({2000}).timer, {80000, 0});
            t.r.reopens([&] { t.tip.restart(); });
            t.r.repeats(ask, first);
        });
    }
    // 2,090 ms, of which the cap loses 90. The list cannot show the second refund any more.
    void refund_E11_many_times() {
        row([] {
            QCOMPARE(farGoals().size(), 64u);
            ManyCredits t(10, 209, farGoals());
            refunds(t, false);
        });
    }
    // The dearest offered refund: the rest of the credit of E11, which takes back its three
    // milestones, beside further accounts in the permission graph. Each one costs the first check
    // of the owner two rows of the 549 that it may take.
    void refund_E13_large_graph() {
        row([] {
            ManyCredits t(10, 209, farGoals());
            Reported r(t);
            r.records(r.previews({.money = "0.42"}, tenths(0, 1, 10), determined({200})),
                      tenths(0, 1, 10), projects({200}).timer, {81800, 22500000});
            const auto joins = [&](int first, int last) {
                t.p.c.work([&](auto &s) {
                    for (int i = first; i <= last; ++i)
                        (void)s.execute({"INSERT INTO main.subathon_accounts "
                                         "VALUES(X'49',?,1,X'43',X'4b')",
                                         {"more-" + QByteArray::number(i)}});
                });
            };
            const auto leaves = [&] {
                t.p.c.work([](auto &s) {
                    (void)s.execute({"DELETE FROM main.subathon_accounts "
                                     "WHERE account_ref=CAST('more-268' AS BLOB)",
                                     {}});
                });
            };
            joins(1, 268);
            RefundAsk ask{.money = "378e-2", .operation = "two", .position = 1};
            const Taking nothing{fin::fraction(21, 50), {}};
            r.fails(r.previews(ask, nothing, noPreview, FinancialQuoteRefusal::resource_limit),
                    rv::Failure::conflict);
            leaves();
            ask = r.previews(ask, tenths(1, 10, 10), determined({1800}));
            joins(268, 268); // without another revision of the graph
            r.fails(ask, rv::Failure::conflict);
            leaves();
            r.records(ask, tenths(1, 10, 10), projects({1800}).timer, {80000, 0});
        });
    }
    // After a restore the tip of another payment can take the place of the old one.
    void refund_E14_other_payment() {
        row([] {
            const auto old = OneTip().r.tenth();
            {
                OneTip same;
                QVERIFY(same.r.tenth().revision == old.revision);
                same.r.records(old);
            }
            OneTip other(tipFile(), altered(tip("one"), "shared", "paid-other"));
            (void)other.r.tenth();
            other.r.fails(old, rv::Failure::conflict);
        });
    }
    void refund_E12_many_milestones() {
        row([] {
            {
                ManyCredits t(63, 1, pointsUpTo(64));
                refunds(t, true);
            }
            ManyCredits t(81, 1, pointsUpTo(64));
            Reported r(t);
            for (const char *money : {"1e-256", "0.42", "42e-1"})
                (void)r.previews({.money = money}, {}, noPreview,
                                 FinancialQuoteRefusal::resource_limit);
        });
    }
    // #2029 part F1: one recorded refund with its details, read again.
    void refund_H01_first_and_latest() {
        row([] {
            OneTip t;
            auto &r = t.r;
            r.tells(0, std::optional<Report>{});
            const auto ask = r.previews({.money = "0.420", .reason = "returned"}, tenths(0, 1),
                                        determined({200}));
            t.p.c.r.now = {0, 5000}; // later than the tip
            r.records(ask);
            for (const bool restarted : {false, true}) {
                if (restarted)
                    r.reopens([&] { t.tip.restart(); });
                for (const int at : {0, 1})
                    r.tells(at, tenthBack(1, 5000, "0.420", "returned"));
            }
            // The receipt and its attempt get one wrong time. The stored clock has the right one.
            for (const auto *table : {"receipts", "receipt_attempts"})
                alters(t.p, table, "server_timestamp_utc_ms=6000 WHERE receipt_id=" + blob(2));
            for (const int at : {0, 1})
                r.tells(at, rv::Failure::unavailable);
        });
    }
    // More refunds than the list may read, at the production writer limits.
    void refund_H02_nine_reports() {
        row([] {
            using enum rv::Failure;
            Providers p(tipFile());
            Tip tip(p);
            tip.reopen(production_profile.writer);
            QVERIFY(p.final(paid(), 1, Verdict::admitted));
            earned(p.c);
            Reported r(p);
            for (int j = 0; j < 9; ++j) {
                const auto part = tenths(j, j + 1);
                const RefundAsk ask{.money = "0.42", .operation = std::to_string(j), .position = j};
                r.records(r.previews(ask, part, determined({200})), part, projects({200}).timer,
                          {81800 - 200 * j, 2250000 - 250000 * j});
            }
            QVERIFY(p.c.follows(80200, 250000));
            auto first = untouched();
            first.money->left.reset();
            r.list->shows({first});
            for (int at = 0; at <= 9; ++at)
                r.tells(at, tenthBack(at ? at : 9));
            r.tells(10, unavailable);
            r.tells(1, unavailable, {{1}, {1}});
            r.list->account = 'B';
            r.tells(1, denied);
            r.list->account = 'A';
            r.list->expires = 2; // after the entry is read
            r.tells(1, unauthorized);
            QCOMPARE(r.list->checks, 2);
            r.list->expires = 0;
            // The journal of the first refund says 1/11 instead of 1/10, as in M10.
            const QByteArray zeros(7, 0), tenth = zeros + "\1" + "1" + zeros + "\2" + "1";
            const auto at = QString(" WHERE position=1");
            auto journal = p.c.r.inspect("SELECT document FROM subathon_financial_refunds" + at)
                               .at(0)[0]
                               .toByteArray();
            QCOMPARE(journal.count(tenth + "0"), 1);
            journal.replace(tenth + "0", tenth + "1");
            alters(p, "financial_refunds",
                   "document=X'" + QString::fromLatin1(journal.toHex()) + "'" + at);
            r.tells(1, unavailable);
        });
    }
    // The refund of B02 is no report of the owner, although it names an account.
    void refund_H03_unknown_origin() {
        row([] {
            ByHand c;
            const auto consent = c.offers(byHand);
            c.applies(consent);
            c.counted(consent);
            c.publish(tip_rates::F);
            c.rates.pin();
            c.tip->restart();
            Reported r(c.p);
            (void)TipRefund(c.p).run(FinancialDisposition::applied);
            r.tells(1, Report(2, "", "", tip_rates::on(1, 7), 1, core::ReceiptMoney{"5.04", "USD"},
                              Policy::RequireReview, RefundTimeAllocation{2000, 0},
                              Taken{{1, int(fin::CK::score), 2500000}}, projects({2000}).timer, 0));
        });
    }
    // The tip of E02 that earned nothing, so its refund takes neither time nor points.
    void refund_H04_without_time() {
        row([] {
            ByHand c({.amount = "5.039999999999999999"});
            auto less = byHand;
            less.value = "5039999999999999999/1200000000000000000";
            c.applies(c.offers(less, "", nothingEarned()), "0 0 0 0");
            Reported r(c.p);
            r.earned.clear();
            const core::ReceiptMoney money{"5039999999999999999e-18", "USD"};
            const auto total = core::parse_decimal(money.original_decimal).value();
            const Taking all{0, total, total};
            const auto policy = Policy::CarryTimeDebt;
            const auto utc = c.p.c.r.now.utc_ms;
            r.records(
                r.previews({.money = money.original_decimal, .currency = "USD", .policy = policy},
                           all, {FinancialPreviewStatus::determined}),
                all, {}, {80000, 0});
            r.tells(0, Report(2, "you", "checked", utc, 1, money, policy, {}, {}, {}, 0));
        });
    }
    // A damaged report is refused and never shown as one of unknown origin.
    void refund_H05_damaged_report() {
        row([] {
            OneTip t;
            auto &r = t.r;
            r.records(r.tenth());
            r.tells(1, tenthBack(1));
            const QString frame = " WHERE format_ref=CAST('support-refund.request.v1' AS BLOB)";
            QCOMPARE(t.p.c.r.count("subathon_app_audit" + frame), 1);
            alters(t.p, "app_audit", "document=substr(document,1,length(document)-1)" + frame);
            auto rest = untouched(); // the older checks still accept this store
            rest.money->left = left(1, fin::fraction(21, 50), fin::fraction(189, 50), 2000, 200,
                                    250000, core::ReceiptMoney{"378e-2", "EUR"});
            r.list->shows({rest});
            for (const int at : {1, 0})
                r.tells(at, rv::Failure::unavailable);
        });
    }
    // #2029 part F2: F01 to F07 preview, record and read a reported refund over its routes.
    void refund_F01_repeats() {
        row([] {
            OneTip t;
            Posted over{t.r};
            over.tells("0", QJsonValue::Null);
            const auto asked = takesBack("200", "250000"), ask = refunding("0.42");
            const QJsonObject spoken{{"reason", "said \"returned\"\non the phone"}};
            const auto one = with(over.offers(ask, asked, "200"), spoken);
            t.p.c.r.now = {0, 5000};           // later than the tip
            (void)over.sends(refundPath, one); // the reply is lost
            for (const auto &other :
                 {with(one, {{"operation_id", "02"}}), with(one, {{"amount", "0.420"}})})
                over.refuses(refundPath, other, 409, "conflict");
            t.r.reopens([&] { t.tip.restart(); });
            const auto entry =
                refundEntry(ask, asked, taken("200"), with(spoken, {{"recorded_utc_ms", "5000"}}));
            over.repeats(one, entry);
            over.tells("0", entry);
            over.tells("1", entry);
            QCOMPARE(refundCount(t.p), 1);
            QVERIFY(t.p.c.follows(81800, 2250000));
        });
    }
    void refund_F02_running_timer() {
        row([] {
            const auto asked = takesBack("2000", "2500000"), ask = refunding("42e-1");
            for (const bool stop : {true, false}) {
                OneTip t;
                Posted over{t.r};
                const QJsonObject policy{{"policy", stop ? "stop_at_zero" : "carry_time_debt"}};
                const auto early = with(over.offers(ask, asked, "2000"), policy);
                t.at(81000);
                over.refuses(refundPath, early, 409, "conflict"); // it was enough time then
                const auto late =
                    with(over.previews(ask, {{"asked", asked},
                                             {"status", "choice_required"},
                                             {"stop", projected(taken("1000", "0", "1000"))},
                                             {"carry", projected(taken("1000", "1000"), "1000")}}),
                         policy);
                t.at(81500);
                over.records(late,
                             refundEntry(ask, asked,
                                         stop ? taken("500", "0", "1500") : taken("500", "1500"),
                                         with(policy, {{"recorded_utc_ms", "82500"},
                                                       {"time_debt_ms", stop ? "0" : "1500"}})));
                QVERIFY(t.p.c.follows(0, 0, stop ? 0 : 1500));
            }
        });
    }
    // The reports of E01, recorded over the service.
    void refund_F03_numbered_reports() {
        row([] {
            OneTip t;
            auto &r = t.r;
            const auto one = r.tenth();
            t.p.c.r.now = {0, 5000};
            r.records(one);
            const RefundAsk two{"378e-2", "EUR", "two", "checked", Policy::CarryTimeDebt, 1};
            r.records(r.previews(two, tenths(1, 10), determined({1800})), tenths(1, 10),
                      projects({1800}).timer, {80000, 0});
            Posted over{r};
            over.tells("0",
                       refundEntry(refunding("378e-2"), takesBack("1800", "2250000"), taken("1800"),
                                   {{"position", "2"},
                                    {"refund_receipt_id", "3"},
                                    {"recorded_utc_ms", "5000"},
                                    {"policy", "carry_time_debt"}}));
            over.tells("1", refundEntry(refunding("0.42"), takesBack("200", "250000"), taken("200"),
                                        {{"recorded_utc_ms", "5000"}}));
            over.refuses(refundHistory, with(about(firstTip), {{"position", "3"}}), 503,
                         "unavailable");
        });
    }
    void refund_F04_refused_amounts() {
        row([] {
            OneTip t;
            Posted over{t.r};
            over.previews(refunding("0.42", "USD"), {{"refusal", "wrong_currency"}});
            over.previews(refunding("4.21"), {{"refusal", "exceeds_remaining"}});
            t.p.c.work([](auto &s) { // one account more than E13 has room for
                for (int i = 1; i <= 268; ++i)
                    (void)s.execute({"INSERT INTO main.subathon_accounts "
                                     "VALUES(X'49',?,1,X'43',X'4b')",
                                     {"more-" + QByteArray::number(i)}});
            });
            over.previews(refunding("0.01"), {{"refusal", "resource_limit"}});
            t.r.list->shows({untouched()});
        });
    }
    // The next tip and its whole refund count, although the damage is still there.
    void refund_F05_damaged_result() {
        row([] {
            Damaged t;
            auto &[p, tip, r, over, confirmed] = t;
            over.refuses(refundPath, confirmed, 503, "unavailable");
            QCOMPARE(refundCount(p), 0);
            QVERIFY(p.c.follows(80000) && p.final(paid("two"), 2, Verdict::admitted) &&
                    p.c.follows(82000, 2500000));
            const auto asked = takesBack("2000", "2500000"),
                       ask = refunding("42e-1", "EUR", secondTip);
            const auto entry = refundEntry(ask, asked, taken("2000"), {{"refund_receipt_id", "3"}});
            over.records(over.offers(ask, asked, "2000"), entry);
            (void)p.drive();
            QVERIFY(p.c.follows(80000) && refundCount(p) == 1);
            over.tells("0", entry, secondTip);
        });
    }
    // The next process runs on a copy, as in E08.
    void refund_F06_unknown_ends() {
        row([] {
            using subathon::server::testing::SqliteWriterWorkAccess;
            const auto ends = [](Posted &over, const QJsonObject &body, Tip &tip, int reports) {
                for (const char *code : {"outcome_unknown", "unavailable"})
                    require(over.answers(refundPath, body, 503) == failed(code), code);
                over.r.reopens([&] { tip.reopen(limits, true); });
                QCOMPARE(refundCount(tip.p), reports);
            };
            {
                Damaged t;
                QCOMPARE(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                             *t.p.c.r.writer, decision::Fault::lose_next_rollback_ack),
                         StorageError::none);
                ends(t.over, t.confirmed, t.tip, 0);
            }
            OneTip u;
            Posted over{u.r};
            const auto asked = takesBack("200", "250000"), ask = refunding("0.42");
            const auto one = over.offers(ask, asked, "200");
            u.tip.loses();
            ends(over, one, u.tip, 1);
            over.repeats(one, refundEntry(ask, asked, taken("200")));
            QCOMPARE(u.p.c.r.count("subathon_receipts"), 2); // the tip and the report
            QVERIFY(u.p.c.follows(81800, 2250000));
        });
    }
    // The tip of E02 that earned nothing, and the older refund of B02, which is no report.
    void refund_F07_without_time_or_origin() {
        row([] {
            {
                ByHand c({.amount = "5.039999999999999999"});
                auto less = byHand;
                less.value = "5039999999999999999/1200000000000000000";
                c.applies(c.offers(less, "", nothingEarned()), "0 0 0 0");
                Reported r(c.p);
                Posted over{r};
                const QJsonObject carry{{"policy", "carry_time_debt"}};
                const auto ask = refunding("5039999999999999999e-18", "USD");
                const auto all =
                    with(over.previews(ask, {{"remaining_money",
                                              ratio("5039999999999999999/1000000000000000000")},
                                             {"asked", takesNothing},
                                             {"status", "determined"}}),
                         carry);
                const auto entry = refundEntry(
                    ask, takesNothing, QJsonValue::Null,
                    with(carry, {{"recorded_utc_ms", QString::number(c.p.c.r.now.utc_ms)},
                                 {"disposition", QJsonValue::Null}}));
                over.records(all, entry);
                over.tells("0", entry);
            }
            ByHand c;
            const auto consent = c.offers(byHand);
            c.applies(consent);
            c.counted(consent);
            c.publish(tip_rates::F);
            c.rates.pin();
            c.tip->restart();
            Reported r(c.p);
            (void)TipRefund(c.p).run(FinancialDisposition::applied);
            Posted{r}.tells("1",
                            refundEntry(refunding("5.04", "USD"), takesBack("2000", "2500000"),
                                        taken("2000"),
                                        {{"recorded_utc_ms", QString::number(tip_rates::on(1, 7))},
                                         {"source", "unknown"},
                                         {"actor", QJsonValue::Null},
                                         {"reason", QJsonValue::Null},
                                         {"policy", QJsonValue::Null}}));
        });
    }
    // #1924: J01 to J22. Twitch joins an event that runs with StreamElements alone.
    void J01_joins() {
        row([] {
            Joining j;
            j.p.detach();
            j.commits();
            QCOMPARE(j.p.opens.load(), 1);
            QVERIFY(!j.p.c.r.count("subathon_receipts") && !j.p.c.r.count("subathon_app_effects"));
        });
    }
    void J02_repeats() {
        row([] {
            Joining j;
            j.p.detach();
            j.commits();
            const auto image = j.p.c.r.image();
            j.answers(j.join(), ci::IntakeStatus::exact_replay);
            QVERIFY(j.p.c.r.image() == image);
        });
    }
    void J03_rolls_back() {
        row([] {
            Joining j;
            j.p.detach();
            const auto image = j.p.c.r.image();
            int reached = 0;
            ci::StartupFaults faults;
            faults.before_commit = [&] { return ++reached > 1; };
            const auto out = j.join(faults);
            j.answers(out, {});
            QVERIFY(out.work && out.work->transaction == Tx::rolled_back);
            QCOMPARE(reached, 1);
            QVERIFY(j.p.c.r.image() == image);
            j.commits();
        });
    }
    // The next start runs on a copy, as in T17.
    void J04_unknown_commit() {
        row([] {
            Joining j;
            auto &p = j.p;
            p.detach();
            const auto kept = j.stored();
            ci::StartupFaults faults;
            faults.lose_commit_ack = true;
            const auto out = j.join(faults);
            j.answers(out, {});
            QVERIFY(out.work && out.work->transaction == Tx::outcome_unknown);
            QCOMPARE(p.opens.load(), 1);
            p.c.rules.reset();
            p.c.r.stop();
            const auto copy = p.c.r.dir.filePath("copy");
            QVERIFY(QFile::copy(p.c.r.db, copy));
            for (const auto *side : {"-wal", "-shm"})
                if (QFile::exists(p.c.r.db + side))
                    QVERIFY(QFile::copy(p.c.r.db + side, copy + side));
            p.c.r.db = copy;
            p.c.launch();
            j.joined(kept);
            p.selected = 2;
            p.opens = p.creates = 0;
            p.attach();
            j.connects();
            j.joined(kept);
        });
    }
    void J05_waits_for_the_grant() {
        row([] {
            Joining j;
            auto &p = j.p;
            p.detach();
            const auto kept = j.stored();
            j.commits();
            j.relaunch();
            j.connects();
            p.broadcaster.reset();
            std::atomic<int> early{};
            p.opening = [&] { early += j.stored() != j.after(); };
            j.relaunch();
            const auto alone = p.drive();
            QCOMPARE(alone.state, IntakeState::committed);
            QVERIFY(alone.lanes && alone.lanes->configuration.lanes.size() == 2 && p.opens == 1);
            QVERIFY(p.ack() && p.final(paid(), 1, Verdict::admitted));
            onlyTip(p);
            p.broadcaster = "1001";
            QVERIFY(p.welcome() && p.opens == 2 && p.final(paid(), 2, Verdict::retry));
            onlyTip(p);
            QCOMPARE(early.load(), 0);
            j.joined(kept);
        });
    }
    void J06_stops_before_the_join() {
        row([] {
            Joining j;
            j.p.detach();
            const auto kept = j.stored();
            j.relaunch(1);
            QVERIFY(j.p.activate() && j.stored() == kept);
            j.p.detach();
            j.commits();
        });
    }
    void J07_stops_after_the_commit() {
        row([] {
            Joining j;
            j.p.detach();
            const auto kept = j.stored();
            int fired = 0;
            ci::StartupFaults faults;
            faults.after_commit = [&] { ++fired; };
            j.answers(j.join(faults), ci::IntakeStatus::committed);
            QVERIFY(fired == 1 && j.p.opens == 1);
            j.relaunch();
            j.connects();
            j.joined(kept);
        });
    }
    void J08_keeps_a_credited_tip() {
        row([] {
            Joining j;
            QVERIFY(j.p.final(paid(), 1, Verdict::admitted));
            j.credited();
            const QString capture = "SELECT * FROM subathon_intake_entries";
            const auto first = j.p.c.r.inspect(capture);
            const QString plans =
                "SELECT * FROM subathon_plan_revisions ORDER BY plan_ref,revision";
            const auto planned = j.p.c.r.inspect(plans);
            j.p.detach();
            j.commits();
            j.relaunch();
            j.connects();
            QVERIFY(j.p.final(paid(), 1, Verdict::retry));
            j.credited();
            QVERIFY(j.p.c.r.inspect(capture) == first && j.p.c.r.inspect(plans) == planned);
            // A new tip still counts on the moved source, with the totals of T11.
            auto &c = j.p.c;
            QVERIFY(j.p.final(paid("two"), 2, Verdict::admitted));
            QVERIFY(phase(c) == 4 && phase(c, 2) == 4 && c.follows(82000, 5000000));
            awards(c, 2, 4);
            QCOMPARE(components(c, 1), (SqlRows{{0, 2000}, {1, 0}, {2, 2500000}, {5, 3000}}));
            QCOMPARE(components(c, 2), (SqlRows{{0, 0}, {1, 0}, {2, 2500000}, {5, 5000}}));
            reached(c, tipTargets, {{1, 2500000, 2}, {2, 5000000, 1}});
            QVERIFY(c.r.count("subathon_receipts") == 2 &&
                    c.r.count("subathon_contributions") == 2);
        });
    }
    void J09_busy_after_the_receipt() {
        row([] { Joining().busy(0); });
    }
    void J10_busy_after_the_evidence() {
        row([] { Joining().busy(1); });
    }
    void J11_recovers_a_captured_tip() {
        row([] {
            Joining j;
            j.interrupted(2);
            const auto plan = j.plan();
            j.commits();
            std::atomic<int> early{};
            j.p.opening = [&] { early += phase(j.p.c) != 4; };
            j.relaunch();
            j.connects();
            QVERIFY(!early && j.plan() == plan);
            j.credited();
        });
    }
    void J12_keeps_a_repeated_payment() {
        row([] {
            Joining j;
            const auto hold = ci::HoldReason::repeated_payment_reference;
            QVERIFY(j.p.final(tip(), 1, Verdict::admitted) &&
                    j.p.final(tip("two"), 2, Verdict::held, hold));
            j.p.detach();
            j.commits();
            j.relaunch();
            j.connects();
            QVERIFY(j.p.final(tip("two"), 1, Verdict::retry, hold));
            QCOMPARE(phase(j.p.c, 2), 3);
            waits(j.p.c, {Blocker::review_pending}, 2);
            QCOMPARE(j.p.c.r.count("subathon_intake_holds WHERE reason=0"), 1);
            QCOMPARE(j.p.c.r.count("subathon_contributions"), 2);
            earned(j.p.c);
        });
    }
    void J14_counts_from_the_first_receipt() {
        row([] {
            Joining j(providerFile(false, true));
            auto &p = j.p;
            const ws::Text cheer{
                1, notification("channel.cheer", R"("is_anonymous":false,"bits":250)")};
            p.event(cheer);
            p.drive();
            QVERIFY(!p.twitchSink && p.requests.empty() && !p.c.r.count("subathon_receipts") &&
                    p.c.follows(80000));
            p.detach();
            j.commits();
            j.relaunch();
            j.connects();
            const std::string url = "https://api.twitch.tv/helix/eventsub/subscriptions";
            QVERIFY(p.requests == std::vector<std::string>(4, url));
            for (int i = 0; i < 2; ++i) {
                p.event(cheer);
                p.drive();
                QVERIFY(p.c.follows(85000) && p.c.r.count("subathon_receipts") == 1 &&
                        p.c.r.count("subathon_app_effects") == 1);
            }
            QCOMPARE(p.requests.size(), 4u);
        });
    }
    void J15_refuses_a_set_with_twitch() {
        row([] {
            Joining j(tipFile(), true);
            j.p.detach();
            const auto kept = j.stored();
            QVERIFY(kept.policies.size() == 2 && kept.members.size() == 4 &&
                    kept.sources ==
                        (Rows{j.source(astroScope, 2, 2), j.source(twitchScope, 2, 2)}) &&
                    kept.operations.size() == 2);
            j.refuses(ci::IntakeStatus::conflict);
        });
    }
    void J16_needs_no_migration() {
        row([] {
            Joining j;
            const auto schema = [&] {
                return std::pair{
                    j.p.c.r.inspect("SELECT type,name,tbl_name,sql FROM sqlite_schema "
                                    "ORDER BY type,name"),
                    j.p.c.r.inspect("SELECT * FROM subathon_migration_history ORDER BY version")};
            };
            const auto first = schema();
            QCOMPARE(first.second.last().first(), QVariant(1));
            j.p.detach();
            const auto kept = j.stored();
            j.commits();
            QVERIFY(schema() == first);
            j.relaunch();
            j.connects();
            j.joined(kept);
            QVERIFY(schema() == first);
        });
    }
    void J17_refuses_another_grant() {
        row([] {
            Joining j;
            j.p.detach();
            const auto kept = j.stored();
            ci::StartupFaults faults;
            faults.on_prepared = [&](auto resume) {
                require(j.p.c.r.writer->enqueue_work(
                            [&](SqliteWorkContext context) -> QVariant {
                                const auto s = context.begin();
                                j.link(s, 2);
                                s.commit();
                                return true;
                            },
                            [resume](SqliteWorkResult) { resume(); }) == StorageError::none,
                        "the new grant is queued");
            };
            j.answers(j.join(faults), ci::IntakeStatus::stale);
            QVERIFY(j.stored() == kept);
            j.answers(j.join({}, 2), ci::IntakeStatus::committed);
            j.joined(kept);
        });
    }
    void J18_refuses_a_damaged_join() {
        row([] {
            Joining j;
            auto &p = j.p;
            p.detach();
            j.commits();
            p.selected = 2;
            p.relaunch({"UPDATE subathon_intake_operations SET intent=CAST(substr(intent,1,"
                        "length(intent)-1)||'2' AS BLOB) WHERE operation_ref="
                        "CAST('twitch.eventsub.join' AS BLOB)"});
            const auto damaged = j.stored();
            QVERIFY(damaged != j.after() && damaged.policies.size() == 3);
            const auto refused = p.drive();
            QVERIFY(refused.state == IntakeState::refused && !refused.lanes && !refused.astro &&
                    !p.opens);
            p.detach();
            j.refuses(ci::IntakeStatus::unavailable);
            QVERIFY(j.stored() == damaged);
        });
    }
    void J19_refuses_a_damaged_registration() {
        row([] {
            Joining j;
            const auto damaged = j.loseRegistration(1);
            QVERIFY(damaged.policies.size() == 2 && j.p.activate());
            j.p.detach();
            j.refuses(ci::IntakeStatus::unavailable);
            QVERIFY(j.p.opens == 1 && j.stored() == damaged);
        });
    }
    void J20_refuses_a_joined_store_without_its_registration() {
        row([] {
            Joining j;
            j.p.detach();
            j.commits();
            const auto damaged = j.loseRegistration(2);
            const auto refused = j.p.drive();
            QVERIFY(refused.state == IntakeState::refused && !refused.lanes && !refused.astro &&
                    !j.p.opens);
            j.p.detach();
            j.refuses(ci::IntakeStatus::unavailable);
            QVERIFY(j.stored() == damaged && damaged.policies.size() == 3);
        });
    }
    void J21_denies_a_repeat_without_the_user() {
        row([] {
            Joining j;
            j.p.detach();
            j.commits();
            j.denies({});
        });
    }
    void J22_denies_a_repeat_with_another_user() {
        row([] {
            Joining j;
            j.p.detach();
            j.commits();
            j.denies("1002");
        });
    }
};
#ifdef WRITER_PROFILE_889
namespace {
// #889 QP is code-derived, not measured. Exercise the real handoff on an independently
// pinned writer, including a second launch on the same started store.
constexpr StorageLimits opening{136, 4096, 65536, 33554432, 8192, 33554432};

void launchAt(Credit &c, StorageLimits writer) {
    c.rules.reset();
    c.r.stop();
    require(c.r.launch(writer).status == Status::ready, "profile writer ready");
}
void qualified(Providers &p) {
    p.policy.limits = production_chain_limits(*p.c.r.writer);
    p.attach();
}
} // namespace

class ProfileIntakeTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void I2_lanes_data() {
        QTest::addColumn<bool>("tw");
        QTest::addColumn<bool>("seLane");
        QTest::newRow("twitch") << true << false;
        QTest::newRow("astro") << false << true;
        QTest::newRow("both") << true << true;
    }
    void I2_lanes() {
        QFETCH(bool, tw);
        QFETCH(bool, seLane);
        row([&] {
            Providers p(tw, seLane, Providers::BeforeStart{});
            launchAt(p.c, opening);
            if (tw)
                p.broadcaster.reset();
            qualified(p);
            auto before = p.drive();
            QVERIFY(before.state == IntakeState::waiting && !p.opens && !p.creates &&
                    !p.c.r.count("subathon_intake_sources"));
            p.c.begin();
            if (tw) {
                auto waiting = p.drive();
                QVERIFY(waiting.state == IntakeState::waiting &&
                        waiting.reason == IntakeReason::missing_identity && !p.opens &&
                        !p.c.r.count("subathon_intake_sources"));
                p.broadcaster = "1001";
            }
            QVERIFY(p.activate());
            if (seLane)
                QVERIFY(p.ack() && p.final(tip(), 1, Verdict::admitted) && unrewarded(p, 1, 1));
            if (!tw)
                return;
            const auto source = p.intake->status().lanes->twitch->active;
            auto first = receive(p, source, cheer());
            QVERIFY(first.intake && first.intake->result &&
                    first.intake->result->status == ci::IntakeStatus::committed);
            p.drive();
            auto once = [&] {
                return p.c.follows(85000) && p.c.r.count("subathon_receipts") == 1 + int(seLane) &&
                       p.c.r.count("subathon_contributions") == 1 + int(seLane) &&
                       p.c.r.count("subathon_app_effects") == 1;
            };
            QVERIFY(once());
            const auto effect = p.c.r.inspect("SELECT * FROM subathon_app_effects");
            auto replay = receive(p, source, cheer());
            QVERIFY(replay.intake && replay.intake->result &&
                    replay.intake->result->status == ci::IntakeStatus::exact_replay);
            p.drive();
            QVERIFY(once() && p.c.r.inspect("SELECT * FROM subathon_app_effects") == effect);
            p.detach();
            launchAt(p.c, opening);
            p.opens = 0;
            qualified(p);
            QVERIFY(p.activate() && once() &&
                    p.c.r.inspect("SELECT * FROM subathon_app_effects") == effect);
        });
    }

    void I2_authority_data() {
        QTest::addColumn<bool>("changed");
        QTest::newRow("changed-cohort") << true;
        QTest::newRow("disabled-owner") << false;
    }
    void I2_authority() {
        QFETCH(bool, changed);
        row([&] {
            Providers p(changed ? tipFile(true) : providerFile(true, true), 2,
                        Providers::BeforeStart{});
            launchAt(p.c, opening);
            p.c.begin();
            qualified(p);
            QVERIFY(p.activate());
            const auto old = p.intake->status().lanes->twitch->active;
            if (changed) {
                QVERIFY(p.ack());
                p.broadcaster = "1002";
            } else
                p.c.work([](auto &s) {
                    (void)s.execute({"UPDATE subathon_accounts SET application_access_enabled=0 "
                                     "WHERE account_ref=X'41'",
                                     {}});
                });
            auto result = p.drive();
            QCOMPARE(result.state, changed ? IntakeState::committed : IntakeState::refused);
            if (changed)
                QCOMPARE(receive(p, old, cheer()).state, IntakeState::refused);
            else
                QCOMPARE(result.reason, IntakeReason::authority);
            QVERIFY(!p.c.r.count("subathon_receipts") && p.c.follows(80000));
            if (changed) {
                QVERIFY(p.final(paid(), 1, Verdict::admitted) &&
                        p.final(paid(), 2, Verdict::retry));
                onlyTip(p);
            }
        });
    }

    // #1678: the owner edits the file between the provisioning and the first Start.
    void I3_edited_file() {
        row([] {
            Providers p(true, false, Providers::BeforeStart{});
            p.c.r.bytes = edit(p.c.r.bytes, "80000", "90000");
            launchAt(p.c, opening);
            p.c.begin();
            qualified(p);
            const auto active = p.drive();
            const auto name = [](const IntakeResult &r) {
                return QString(r.state == IntakeState::refused     ? "refused"
                               : r.state == IntakeState::committed ? "committed"
                                                                   : "another state") +
                       (r.reason == IntakeReason::authority ? " authority"
                        : r.reason == IntakeReason::none    ? " none"
                                                            : " another reason");
            };
            QCOMPARE(name(active), QString("committed none"));
            QVERIFY(p.activate());
            auto credit = receive(p, p.intake->status().lanes->twitch->active, cheer());
            QVERIFY(credit.intake && credit.intake->result &&
                    credit.intake->result->status == ci::IntakeStatus::committed);
            p.drive();
            QCOMPARE(p.c.head().timer.main_remaining_ms, 95000);
            QCOMPARE(p.c.r.count("subathon_app_effects"), qint64(1));
        });
    }

    void I3_restart_data() {
        QTest::addColumn<bool>("held");
        QTest::addColumn<bool>("undersized");
        QTest::newRow("receipt") << false << false;
        QTest::newRow("hold") << true << false;
        QTest::newRow("short-before-rules") << false << true;
    }
    void I3_restart() {
        QFETCH(bool, held);
        QFETCH(bool, undersized);
        row([&] {
            std::optional<bool> settledAtConnect;
            Providers p(true, false, Providers::BeforeStart{});
            p.c.begin();
            {
                Cheer lane(p.c);
                p.policy.enrollment =
                    IntakePolicy::Enrollment{lane.cfg, lane.reg.registry_revision, "activation"};
                if (held)
                    missingAuthor(lane);
                else
                    QCOMPARE(lane.receive(), ci::IntakeStatus::committed);
            }
            auto phase = [&] { return p.c.r.inspect("SELECT phase FROM subathon_rule_intake"); };
            const SqlRows pending{{held ? 2 : 0}};
            QCOMPARE(phase(), pending);
            auto writer = opening;
            if (undersized)
                --writer.statements_per_batch;
            launchAt(p.c, writer);
            QVERIFY(p.c.r.program->providers().is_open() && p.c.follows(80000));
            const auto before = p.c.r.image();
            // This handoff runs on Qt before creating the Twitch driver. Observe only
            // committed state through a separate reader, before the first connection.
            p.policy.on_authorization_thread = [&](auto start) {
                if (!settledAtConnect)
                    settledAtConnect = phase() == SqlRows{{held ? 2 : 4}} &&
                                       p.c.r.count("subathon_app_effects") == (held ? 0 : 1);
                p.authorize(std::move(start));
            };
            if (undersized)
                p.attach(); // Supply the chain directly to exercise Intake's own guard.
            else
                qualified(p);
            auto result = p.drive();
            if (undersized) {
                QVERIFY(result.state == IntakeState::refused &&
                        result.reason == IntakeReason::limits && !result.lanes && !result.review &&
                        !settledAtConnect && !p.opens && p.c.r.image() == before);
                return;
            }
            QCOMPARE(result.state, held ? IntakeState::held : IntakeState::committed);
            QVERIFY(settledAtConnect.value_or(false) &&
                    QTest::qWaitFor([&] { return p.opens == 1; }, 5000));
            for (int pass = 0; pass < 2; ++pass) {
                QVERIFY(result.review && result.review->held);
                const auto &holds = *result.review->held;
                if (held) {
                    QVERIFY(holds.size() == 1 && holds.front().receipt == core::ReceiptId{1} &&
                            holds.front().reason == rs::HoldReason::no_root_capture &&
                            phase() == pending && p.c.follows(80000) &&
                            !p.c.r.count("subathon_app_operations"));
                } else {
                    QVERIFY(holds.empty() && phase() == SqlRows{{4}} && p.c.follows(85000) &&
                            p.c.r.count("subathon_receipts") == 1 &&
                            p.c.r.count("subathon_contributions") == 1 &&
                            p.c.r.count("subathon_app_effects") == 1);
                }
                if (!pass)
                    result = p.drive();
            }
        });
    }
};
QTEST_GUILESS_MAIN(ProfileIntakeTests)
#else
// INTAKE_PART runs one part of the rows, in their order here: `refund` those that begin with
// refund_ (#2066), `first` the others up to the last row before B01_accepts, `review` the others
// from there up to the last one before M01_restarts, `last` the others from there on (#2029).
// Without it the program runs every row (#1967).
int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    IntakeTests tests;
    QTEST_SET_MAIN_SOURCE_PATH
    auto arguments = app.arguments();
    if (qEnvironmentVariableIsSet("INTAKE_PART")) {
        const auto part = qgetenv("INTAKE_PART");
        if (part != "first" && part != "review" && part != "last" && part != "refund")
            qFatal("INTAKE_PART is first, review, last or refund");
        const auto before = arguments.size();
        const auto *rows = tests.metaObject();
        const char *half = "first";
        for (int i = rows->methodOffset(); i < rows->methodCount(); ++i) {
            const auto row = rows->method(i);
            const auto name = row.name();
            half = name == "B01_accepts" ? "review" : name == "M01_restarts" ? "last" : half;
            if (row.methodType() == QMetaMethod::Slot && row.access() == QMetaMethod::Private &&
                !row.parameterCount() && !name.endsWith("_data") && name != "init" &&
                part == (name.startsWith("refund_") ? "refund" : half))
                arguments += QString::fromLatin1(name);
        }
        if (arguments.size() == before)
            qFatal("INTAKE_PART names no row");
    }
    return QTest::qExec(&tests, arguments);
}
#endif
#include "intake_tests.moc"
