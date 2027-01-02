// SPDX-License-Identifier: GPL-3.0-or-later
#include "contribution_review_wire.hpp"
#include "rule_intake_p.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_receipt_read.hpp"
#include "tip_comparison_rates.hpp"

#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>
#include <subathon/server/twitch_eventsub.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

#include <algorithm>

namespace subathon::server::rule_intake {
namespace {
[[noreturn]] void invalid() { throw RetentionFailure(RetentionError::invalid_stored_data); }

// The entry, receipt and context are immutable. Read their exact keys only. The store checks both
// lengths before it copies. Its one limit is that of the linked rules, so the smaller limit of the
// context itself is checked here, after the read.
Cut read_cut(const SqliteWorkSession &s, const core::ReceiptRecord &record) {
    const auto kept = SqliteRetainedContextStore(s, {4096, rule_configuration_document_limit()})
                          .find({RetainedKind::arrival_context, context(record.id)});
    if (!kept || !kept->configuration ||
        kept->configuration->reference != record.original_arrival.configuration_ref ||
        !kept->document.startsWith("RI1") || kept->document.size() < 4 ||
        kept->document.size() > 4100)
        invalid();
    const auto &bytes = kept->document;
    if (bytes[3] != 0 && bytes[3] != 1)
        invalid();
    Cut cut{bytes[3] != 0, {}};
    if (bytes.size() > 4)
        cut.author = bytes.sliced(4).toStdString();
    return cut;
}

bool matches(const core::ReceiptFacts &source, const twitch_eventsub::RuleInput &input) {
    if (source.schema_version != 1)
        return false;
    if (input.kind == core::RuleTriggerKind::cheer)
        return source.event_type == "twitch.channel.cheer";
    if (input.kind == core::RuleTriggerKind::gift_bundle)
        return source.event_type == "twitch.channel.subscription.gift";
    if (input.kind == core::RuleTriggerKind::subscription) {
        for (const auto &fact : input.facts) {
            const auto *text = std::get_if<core::RuleText>(&fact);
            if (text && text->field == core::RuleTextField::subscription_classification)
                return (text->value == "new" && source.event_type == "twitch.channel.subscribe") ||
                       (text->value == "resub" &&
                        source.event_type == "twitch.channel.subscription.message");
        }
    }
    return false;
}

using Input = twitch_eventsub::RuleInput;

Input twitch_input(const core::ReceiptRecord &receipt, const QByteArray &bytes) {
    auto decoded = twitch_eventsub::rule_input(bytes.toStdString());
    auto *input = std::get_if<Input>(&decoded);
    if (!input || !matches(receipt.original_facts, *input))
        invalid();
    return std::move(*input);
}

// #1587, streamelements-live-tips-v1.md section 5. `entry` is that of read_arrival. The stored item
// must still have the whole live shape and agree with the receipt and the captured support.
struct Tip {
    Input input;
    core::ContributionState state; // as captured, before the check for a repeated payment
    core::PlanValuation valuation;
    // Of a converted tip (#1577), or frozen for the comparison of another one (#1957).
    std::optional<core::EffectiveRateSnapshot> rates = {};
};
Tip tip_input(const SqliteWorkSession &s, const core::ReceiptRecord &receipt, const SqlRow &entry) {
    namespace tips = streamelements_intake;
    review_detail::Encode identity;
    identity.b(tips::stream);
    identity.b(tips::item_role);
    identity.b(tips::identifier_namespace);
    const auto bytes = [](std::string_view v) { return QByteArray(v.data(), qsizetype(v.size())); };
    const auto &origin = receipt.identity.origin;
    const auto kept = intake::owner::load_capture(
        s, entry[1].toByteArray(), &receipt.original_facts, &receipt.original_arrival);
    if (!kept || entry[3].toByteArray() != bytes(origin.provider) ||
        entry[4].toByteArray() != bytes(origin.source_account) ||
        entry[5].toByteArray() != bytes(tips::stream) || entry[6].toInt() != 0 ||
        receipt.identity.identifier_namespace != identity.data.toStdString())
        invalid();
    const auto &item = kept->item;
    const auto &support = kept->support;
    const auto &facts = receipt.original_facts;
    const intake::Item stored{entry[2].toByteArray(),
                              bytes(tips::item_role),
                              bytes(tips::identifier_namespace),
                              QByteArray::fromStdString(receipt.identity.opaque_id),
                              facts,
                              item.position,
                              item.membership_proof,
                              item.disjointness_proof,
                              {},
                              item.source_time,
                              item.evidence,
                              item.kind,
                              item.award_class,
                              item.aggregate_metric,
                              entry[0].toByteArray()};
    const auto &value = support.conditions.valuation;
    if (!tips::live_shape(stored) || support.arrival != receipt.original_arrival ||
        !value.monetary || value.original_money != facts.money ||
        (support.conditions.settlement_admission.reason ==
             core::UnresolvedSettlementReason::refund_coverage_unverified &&
         item.evidence != core::PaymentEvidence::confirmed))
        invalid();
    Tip tip{{core::RuleTriggerKind::payment_received,
             {core::RuleText{core::RuleTextField::payment_kind, "tip"},
              core::RuleMoney{core::RuleMoneyField::source_amount, *facts.money}}},
            {item.evidence, support.conditions},
            support.valuation};
    // Only a held tip can have unknown evidence. For a rule that is an absent fact.
    if (item.evidence != core::PaymentEvidence::unknown)
        tip.input.facts.insert(tip.input.facts.begin() + 1, item.evidence);
    if (const auto &exact = support.valuation.exact)
        if (const auto *basis = std::get_if<core::SnapshotValuationBasis>(&exact->data().basis))
            tip.rates = basis->snapshot;
    // Broken evidence leaves the rates out. The host then stops only this tip.
    if (detail::comparison_required(support.valuation, support.conditions) &&
        detail::comparison_identity(support.valuation, support.conditions))
        tip.rates = detail::comparison_rates(s, support.valuation.historical->snapshot_ref);
    return tip;
}

QByteArray blob(std::string_view text) { return {text.data(), qsizetype(text.size())}; }

// The registration of the transaction of this receipt: its receipt, or the entry of an overflow.
SqlRows registration(const SqliteWorkSession &s, const core::ReceiptRecord &record) {
    const auto &origin = record.identity.origin;
    const auto &payment = record.original_facts.payment_reference.value();
    return s.execute({"SELECT receipt_id,installation,provider,account,stream,intake_ref FROM "
                      "main.subathon_intake_payment_keys WHERE origin_provider=? AND "
                      "origin_account=? AND payment_namespace=? AND payment_opaque_id=?",
                      {blob(origin.provider), blob(origin.source_account),
                       blob(payment.identifier_namespace), blob(payment.opaque_id)}});
}

// #1587, section 5: a ready tip was not paused at its receipt and owns the registered payment. If
// its readable data contradict that, resolve() holds only this tip (C27).
// The receipt pause check also applies to Twitch.
bool creditable_tip(const SqliteWorkSession &s, const core::ReceiptRecord &record, const Cut &cut) {
    if (cut.paused || !record.original_facts.payment_reference)
        return false;
    const auto owner = registration(s, record);
    return owner.size() == 1 && owner[0][0] == encode_receipt_uint64(record.id.value);
}

// #1847: whether the transaction of a held tip is a repeated one. Else the tip owns the
// registration. A repeated one has its own hold and an earlier owner, a receipt or an overflow.
// That owner has the same origin and transaction, but its receipt can come from any intake path.
bool repeated_payment(const SqliteWorkSession &s, const core::ReceiptRecord &record,
                      const QByteArray &installation, const SqlRow &entry) {
    const auto owner = registration(s, record);
    const auto holds = s.execute({"SELECT reason,installation,provider,account,stream,intake_ref "
                                  "FROM main.subathon_intake_holds WHERE receipt_id=? LIMIT 2",
                                  {encode_receipt_uint64(record.id.value)}});
    if (owner.size() != 1)
        invalid();
    const auto &by = owner[0];
    if (by[0] == encode_receipt_uint64(record.id.value) && holds.empty())
        return false;
    if (holds != SqlRows{{0, installation, entry[3], entry[4], entry[5], entry[2]}})
        invalid();
    const auto &origin = record.identity.origin;
    const auto &payment = *record.original_facts.payment_reference;
    if (!by[0].isNull()) {
        const core::ReceiptId id{decode_receipt_uint64(by[0].toByteArray())};
        if (id.value >= record.id.value)
            invalid();
        const auto earlier = read_receipt(s, id);
        if (!earlier || earlier->identity.origin != origin ||
            earlier->original_facts.payment_reference != payment)
            invalid();
        return true;
    }
    if (s.execute({"SELECT 1 FROM main.subathon_intake_holds WHERE installation=? AND provider=? "
                   "AND account=? AND stream=? AND intake_ref=? AND reason=1 AND "
                   "payment_namespace=? AND payment_opaque_id=? AND origin_provider=? AND "
                   "origin_account=? LIMIT 2",
                   {by[1], by[2], by[3], by[4], by[5], blob(payment.identifier_namespace),
                    blob(payment.opaque_id), blob(origin.provider), blob(origin.source_account)}})
            .size() != 1)
        invalid();
    return true;
}

// #1847: compares the current state, the support observation and plan 1 of a held tip with what its
// receipt captured, and names every reason that holds it. Review is open only for a pause or a
// repeated transaction.
std::vector<Arrivals::TipReason> held_reasons(const Tip &tip, bool paused, bool repeated,
                                              const ApplicationBundleInputs &inputs) {
    using enum core::ContributionBlocker;
    using Reason = Arrivals::TipReason;
    using Review = core::ContributionReview;
    const auto &captured = inputs.selected_plan.captured;
    const auto &observed = inputs.current_contribution->support_anchor.observation;
    auto expected = tip.state;
    if (expected.conditions.review != (paused ? Review::pending : Review::not_required))
        invalid();
    if (repeated)
        expected.conditions.review = Review::pending;
    if (inputs.current_contribution->contribution.state != expected ||
        observed.evidence != expected.payment_evidence ||
        observed.support_conditions != expected.conditions ||
        captured.contribution_state != expected || captured.valuation != tip.valuation)
        invalid();
    std::vector<Reason> reasons;
    for (const auto blocker : core::assess_contribution_eligibility(expected).blockers) {
        if (blocker == evidence_review_required)
            reasons.push_back(Reason::evidence_review_required);
        else if (blocker == settlement_review_required)
            reasons.push_back(Reason::settlement_review_required);
        else if (blocker == settlement_record_only)
            reasons.push_back(Reason::settlement_record_only);
        else if (blocker == missing_rate)
            reasons.push_back(Reason::missing_rate);
        else if (blocker == valuation_unresolved)
            reasons.push_back(Reason::valuation_unresolved);
        else if (blocker != review_pending)
            invalid();
    }
    if (paused)
        reasons.push_back(Reason::paused);
    if (repeated)
        reasons.push_back(Reason::repeated_payment_reference);
    std::ranges::sort(reasons);
    return reasons;
}

rules::Arrival normalize(const core::ReceiptRecord &receipt, const Cut &cut, Input input);
rules::Arrival normalize(const core::ReceiptRecord &receipt, const Cut &cut, Tip tip) {
    auto arrival = normalize(receipt, cut, std::move(tip.input));
    arrival.arrival_rates = std::move(tip.rates);
    return arrival;
}

rules::Arrival read_arrival(const SqliteWorkSession &s, core::ReceiptId id,
                            const QByteArray &installation) {
    const auto record = read_receipt(s, id);
    const auto entry = s.execute(
        {"SELECT e.input,e.provenance,e.intake_ref,e.provider,e.account,e.stream,e.disposition "
         "FROM main.subathon_rule_intake r JOIN main.subathon_intake_entries e "
         "USING(receipt_id,attempt_ordinal,installation,contribution_id) "
         "WHERE r.receipt_id=? AND r.installation=? AND r.phase=2 AND r.capture_ref=? "
         "AND e.phase=3 AND length(e.input) BETWEEN 1 AND 32768",
         {encode_receipt_uint64(id.value), installation, QByteArray::fromStdString(context(id))}});
    if (!record || entry.size() != 1)
        invalid();
    const auto cut = read_cut(s, *record);
    return record->identity.origin.provider == streamelements_intake::provider
               ? normalize(*record, cut, tip_input(s, *record, entry.front()))
               : normalize(*record, cut, twitch_input(*record, entry.front()[0].toByteArray()));
}

rules::Arrival normalize(const core::ReceiptRecord &receipt, const Cut &cut, Input input) {
    const auto id = receipt.id;
    const auto &source = receipt.original_facts;
    const auto &origin = receipt.identity.origin;
    const auto &arrival = receipt.original_arrival;
    auto &facts = input.facts;
    facts.emplace_back(core::RuleText{core::RuleTextField::provider, origin.provider});
    facts.emplace_back(core::RuleText{core::RuleTextField::source_account, origin.source_account});
    facts.emplace_back(core::RuleText{core::RuleTextField::connection_ref, arrival.connection_ref});
    if (source.actor_id)
        facts.emplace_back(core::RuleActor{origin, *source.actor_id});
    if (source.actor_display_name)
        facts.emplace_back(
            core::RuleText{core::RuleTextField::actor_display_name, *source.actor_display_name});
    if (source.source_timestamp_utc_ms)
        facts.emplace_back(core::RuleInteger{core::RuleIntegerField::source_utc_ms,
                                             *source.source_timestamp_utc_ms});
    facts.emplace_back(
        core::RuleInteger{core::RuleIntegerField::arrival_utc_ms, arrival.server_timestamp_utc_ms});
    facts.emplace_back(core::RuleFlag{core::RuleFlagField::paused, cut.paused});
    return {id, root(id), root(id), input.kind, std::move(facts)};
}
} // namespace

Arrivals::Arrivals(std::string installation, Current current, std::size_t page_size)
    : installation_(QByteArray::fromStdString(installation)), current_(std::move(current)),
      page_size_(page_size) {
    if (installation.empty() || installation.size() > 4096 || !current_ || !page_size ||
        page_size > 64)
        throw std::invalid_argument("invalid rule intake page");
}
Arrivals::Arrivals(std::string installation, const rules::RootCapture &current,
                   std::size_t page_size)
    : Arrivals(std::move(installation), [&current] { return current; }, page_size) {}
std::vector<rules::Arrival> Arrivals::pending(const SqliteWorkSession &s) {
    return page_after(s, {0});
}

std::vector<rules::Arrival> Arrivals::page_after(const SqliteWorkSession &s,
                                                 core::ReceiptId after) {
    if (!detail::CatalogWriterAccess::verified_release(s) &&
        !detail::CatalogWriterAccess::verified_v30(s) &&
        !detail::CatalogWriterAccess::verified_v31(s) &&
        !detail::CatalogWriterAccess::verified_v32(s) &&
        !detail::CatalogWriterAccess::verified_v33(s) &&
        !detail::CatalogWriterAccess::verified_v34(s) &&
        !detail::CatalogWriterAccess::verified_v35(s) &&
        !detail::CatalogWriterAccess::verified_v36(s) &&
        !detail::CatalogWriterAccess::verified_v37(s) &&
        !detail::CatalogWriterAccess::verified_v38(s))
        invalid();
    const auto keys = s.execute(
        {"SELECT receipt_id FROM main.subathon_rule_intake INDEXED BY subathon_rule_intake_work "
         "WHERE installation=? AND phase=2 AND receipt_id>? ORDER BY receipt_id LIMIT ?",
         {installation_, encode_receipt_uint64(after.value), qint64(page_size_ + 1)}});
    std::vector<rules::Arrival> page;
    for (const auto &row : keys) {
        if (page.size() == page_size_)
            break;
        const core::ReceiptId id{decode_receipt_uint64(row[0].toByteArray())};
        if (id.value <= after.value)
            invalid();
        page.push_back(read_arrival(s, id, installation_));
        after = id;
    }
    return page;
}

rules::Resolved Arrivals::resolve(const SqliteWorkSession &s, core::ReceiptId id) {
    if (!detail::CatalogWriterAccess::verified_release(s) &&
        !detail::CatalogWriterAccess::verified_v30(s) &&
        !detail::CatalogWriterAccess::verified_v31(s) &&
        !detail::CatalogWriterAccess::verified_v32(s) &&
        !detail::CatalogWriterAccess::verified_v33(s) &&
        !detail::CatalogWriterAccess::verified_v34(s) &&
        !detail::CatalogWriterAccess::verified_v35(s) &&
        !detail::CatalogWriterAccess::verified_v36(s) &&
        !detail::CatalogWriterAccess::verified_v37(s) &&
        !detail::CatalogWriterAccess::verified_v38(s))
        invalid();
    auto original = resolve_arrival_rule_configuration(s, id);
    if (original.status == ArrivalRuleConfigurationStatus::missing_receipt)
        return {rules::Resolution::missing_receipt, {}};
    if (!original.configuration ||
        s.execute({"SELECT 1 FROM main.subathon_rule_intake WHERE installation=? "
                   "AND phase=2 AND receipt_id=? AND capture_ref=?",
                   {installation_, encode_receipt_uint64(id.value),
                    QByteArray::fromStdString(context(id))}})
            .empty())
        return {rules::Resolution::none_resolves, {}};
    const auto record = read_receipt(s, id);
    if (!record)
        invalid();
    const auto cut = read_cut(s, *record);
    if (!cut.author || cut.paused ||
        (record->identity.origin.provider == streamelements_intake::provider &&
         !creditable_tip(s, *record, cut)))
        return {rules::Resolution::none_resolves, {}};
    return {rules::Resolution::resolved,
            rules::RootCapture{*original.configuration,
                               std::vector<std::string>(original.configuration->data().rules.size(),
                                                        *cut.author)}};
}

Arrivals::Paused Arrivals::reviewed(const SqliteWorkSession &s, std::string_view installation,
                                    core::ContributionId cid, core::ReceiptId id) const {
    return original(s, installation, cid, id, false);
}
Arrivals::Paused Arrivals::automatic(const SqliteWorkSession &s, std::string_view installation,
                                     core::ContributionId cid, core::ReceiptId id) const {
    return original(s, installation, cid, id, true);
}
Arrivals::Paused Arrivals::original(const SqliteWorkSession &s, std::string_view installation,
                                    core::ContributionId cid, core::ReceiptId id,
                                    bool automatic) const {
    if (!id.value || installation != installation_.toStdString())
        invalid();
    const auto record = read_receipt(s, id);
    if (!record)
        invalid();
    const bool is_tip = record->identity.origin.provider == streamelements_intake::provider;
    const std::string_view stream = is_tip ? streamelements_intake::stream : twitch_intake::stream;
    // #288 stores the stream, role and provider namespace as three framed fields. Those of a tip
    // are in tip_input.
    review_detail::Encode identity;
    identity.b(twitch_intake::stream);
    identity.b(twitch_intake::item_role);
    identity.b(twitch_intake::identifier_namespace);
    if (!is_tip && (record->identity.origin.provider != twitch_intake::provider ||
                    record->identity.identifier_namespace != identity.data.toStdString()))
        invalid();
    const auto cut = read_cut(s, *record);
    const auto &arrival = record->original_arrival;
    const auto entry = s.execute(
        {"SELECT e.input,e.provenance,e.intake_ref,e.provider,e.account,e.stream,e.disposition,"
         "e.activity_namespace IS NULL AND e.activity_id IS NULL AND e.verification_ref IS NULL "
         "AND e.operation_ref IS NULL AND e.page_ordinal IS NULL AND e.item_ordinal IS NULL "
         "FROM main.subathon_rule_intake r "
         "JOIN main.subathon_intake_entries e "
         "USING(receipt_id,attempt_ordinal,installation,contribution_id) "
         "WHERE r.receipt_id=? AND r.installation=? AND r.contribution_id=? AND r.capture_ref=? "
         "AND r.phase=? AND r.attempt_ordinal=1 AND e.phase=3 AND e.disposition=0 "
         "AND e.provider=? AND e.account=? AND e.stream=? "
         "AND e.configuration_ref=? AND e.modifier_context_ref=? "
         "AND e.arrival_ms=? AND typeof(e.input)='blob' AND length(e.input) BETWEEN 1 AND 32768 "
         "LIMIT 2",
         {encode_receipt_uint64(id.value), installation_, encode_contribution_id(cid),
          QByteArray::fromStdString(context(id)), automatic ? 2 : 3,
          QByteArray::fromStdString(record->identity.origin.provider),
          QByteArray::fromStdString(record->identity.origin.source_account), blob(stream),
          QByteArray::fromStdString(arrival.configuration_ref),
          QByteArray::fromStdString(arrival.modifier_context_ref),
          qint64(arrival.server_timestamp_utc_ms)}});
    if (entry.size() != 1 || !s.execute({"SELECT 1 FROM main.subathon_review_entries WHERE "
                                         "contribution_id=? AND decision_kind IS NOT NULL LIMIT 1",
                                         {encode_contribution_id(cid)}})
                                  .empty())
        invalid();
    const auto modifiers =
        SqliteRetainedContextStore(s, {4096, rule_configuration_document_limit()})
            .find({RetainedKind::arrival_context, arrival.modifier_context_ref});
    if (!modifiers || modifiers->document != "empty.v1")
        invalid();
    auto original = resolve_arrival_rule_configuration(s, id);
    if ((automatic ? cut.paused : !is_tip && !cut.paused) || !cut.author ||
        !original.configuration || !modifiers->configuration ||
        modifiers->configuration->reference != arrival.configuration_ref)
        invalid();
    const SqliteApplicationBundleStore bundles(s);
    using Kind = ApplicationSubjectKind;
    auto selected = bundles.read_inputs({plan(id), 1}, Kind::contribution);
    if (!selected.inputs || !selected.inputs->current_contribution ||
        bundles.lookup_original_claim({Kind::contribution, id, cid}) ||
        bundles.lookup_original_claim({Kind::receipt, id, {}}))
        invalid();
    const auto &current = selected.inputs->current_contribution->contribution;
    const auto &conditions = current.state.conditions;
    const auto &revision = selected.inputs->selected_plan;
    const auto &event = revision.captured.event;
    const auto review =
        automatic ? core::ContributionReview::not_required : core::ContributionReview::pending;
    if (current.id != cid || current.original_receipt_id != id ||
        (!is_tip && conditions.review != review) ||
        conditions.application != core::ContributionApplication::not_applied ||
        conditions.reversal != core::ContributionReversal::none || event.receipt_id != id ||
        event.contribution_id != cid || event.identity != record->identity ||
        event.facts != record->original_facts || event.arrival != arrival ||
        current.original_facts != event.facts || current.original_arrival != arrival ||
        !revision.captured.requested_effects.empty() || !revision.modifiers.empty() ||
        !revision.rules.empty() || revision.override_decision || revision.parent_revision ||
        (!is_tip &&
         (revision.captured.valuation.state != core::PlanValuationState::not_applicable ||
          revision.captured.contribution_state.conditions.review != review)))
        invalid();
    const core::ReceiptAttempt created{arrival, record->original_facts,
                                       core::ReceiptDisposition::created};
    // The server credits only an original without a blocker, and a tip only as completed by its
    // provider under automatic acceptance.
    if (automatic) {
        const auto &observed = selected.inputs->current_contribution->support_anchor.observation;
        const auto &settlement = conditions.settlement_admission;
        if (record->attempts.front() != created ||
            revision.captured.contribution_state != current.state ||
            observed.evidence != current.state.payment_evidence ||
            observed.support_conditions != conditions ||
            !core::assess_contribution_eligibility(current.state).blockers.empty() ||
            (is_tip &&
             (current.state.payment_evidence != core::PaymentEvidence::confirmed ||
              conditions.settlement != core::SettlementGate::unresolved ||
              settlement.policy != core::SettlementPolicy::accept_provider_settlement ||
              settlement.reason != core::UnresolvedSettlementReason::refund_coverage_unverified)))
            invalid();
    }
    std::vector<std::string> authors(original.configuration->data().rules.size(), *cut.author);
    rules::RootCapture capture{std::move(*original.configuration), std::move(authors)};
    if (!is_tip)
        return {normalize(*record, cut, twitch_input(*record, entry.front()[0].toByteArray())),
                std::move(capture), *cut.author, std::move(*selected.inputs)};
    // A tip is its own original, as its first attempt created it, live and without an activity.
    if (record->attempts.front() != created || !entry.front()[7].toBool() ||
        current.activity_identity ||
        s.execute({"SELECT 1 FROM main.subathon_contribution_observations WHERE receipt_id=? AND "
                   "contribution_id=? AND kind=0 AND activity_provider IS NULL",
                   {encode_receipt_uint64(id.value), encode_contribution_id(cid)}})
                .size() != 1)
        invalid();
    auto tip = tip_input(s, *record, entry.front());
    if (detail::comparison_required(tip.valuation, tip.state.conditions) && !tip.rates)
        invalid();
    auto reasons =
        held_reasons(tip, cut.paused, repeated_payment(s, *record, installation_, entry.front()),
                     *selected.inputs);
    if (reasons.empty() != automatic)
        invalid();
    return {normalize(*record, cut, std::move(tip)), std::move(capture), *cut.author,
            std::move(*selected.inputs), std::move(reasons)};
}

std::optional<rules::RootCapture> Arrivals::in_force(const SqliteWorkSession &) {
    return current_();
}
} // namespace subathon::server::rule_intake
