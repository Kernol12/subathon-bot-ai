// SPDX-License-Identifier: GPL-3.0-or-later
#include "contribution_review_wire.hpp"
#include "rule_intake_p.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_receipt_read.hpp"

#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>
#include <subathon/server/twitch_eventsub.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

namespace subathon::server::rule_intake {
namespace {
[[noreturn]] void invalid() { throw RetentionFailure(RetentionError::invalid_stored_data); }

// The entry, receipt and context are immutable. Read their exact keys only. The
// retained store preflights document lengths before copying either payload.
Cut read_cut(const SqliteWorkSession &s, const core::ReceiptRecord &record) {
    const auto kept = SqliteRetainedContextStore(s, {4096, 4100})
                          .find({RetainedKind::arrival_context, context(record.id)});
    if (!kept || !kept->configuration ||
        kept->configuration->reference != record.original_arrival.configuration_ref ||
        !kept->document.startsWith("RI1") || kept->document.size() < 4)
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
// `rates` gets the snapshot of a converted tip (#1577).
Input tip_input(const SqliteWorkSession &s, const core::ReceiptRecord &receipt, const SqlRow &entry,
                std::optional<core::EffectiveRateSnapshot> &rates) {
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
    if (const auto &exact = support.valuation.exact)
        if (const auto *basis = std::get_if<core::SnapshotValuationBasis>(&exact->data().basis))
            rates = basis->snapshot;
    return {core::RuleTriggerKind::payment_received,
            {core::RuleText{core::RuleTextField::payment_kind, "tip"}, item.evidence,
             core::RuleMoney{core::RuleMoneyField::source_amount, *facts.money}}};
}

// #1587, section 5: a ready tip was not paused at its receipt and owns the registered payment. If
// its readable data contradict that, resolve() holds only this tip (C27).
bool creditable_tip(const SqliteWorkSession &s, const core::ReceiptRecord &record, const Cut &cut) {
    const auto &origin = record.identity.origin;
    const auto &payment = record.original_facts.payment_reference;
    if (cut.paused || !payment)
        return false;
    const auto text = [](const std::string &v) { return QByteArray::fromStdString(v); };
    const auto owner =
        s.execute({"SELECT receipt_id FROM main.subathon_intake_payment_keys WHERE "
                   "origin_provider=? AND origin_account=? AND payment_namespace=? AND "
                   "payment_opaque_id=?",
                   {text(origin.provider), text(origin.source_account),
                    text(payment->identifier_namespace), text(payment->opaque_id)}});
    return owner == SqlRows{{encode_receipt_uint64(record.id.value)}};
}

rules::Arrival normalize(const core::ReceiptRecord &receipt, const Cut &cut, Input input);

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
    const bool tip = record->identity.origin.provider == streamelements_intake::provider;
    std::optional<core::EffectiveRateSnapshot> rates;
    auto arrival = normalize(*record, read_cut(s, *record),
                             tip ? tip_input(s, *record, entry.front(), rates)
                                 : twitch_input(*record, entry.front()[0].toByteArray()));
    arrival.arrival_rates = std::move(rates);
    return arrival;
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

Arrivals::Arrivals(std::string installation, const rules::RootCapture &current,
                   std::size_t page_size)
    : installation_(QByteArray::fromStdString(installation)), current_(current),
      page_size_(page_size) {
    if (installation.empty() || installation.size() > 4096 || !page_size || page_size > 64)
        throw std::invalid_argument("invalid rule intake page");
}
std::vector<rules::Arrival> Arrivals::pending(const SqliteWorkSession &s) {
    return page_after(s, {0});
}

std::vector<rules::Arrival> Arrivals::page_after(const SqliteWorkSession &s,
                                                 core::ReceiptId after) {
    if (!detail::CatalogWriterAccess::verified_v30(s) &&
        !detail::CatalogWriterAccess::verified_v31(s) &&
        !detail::CatalogWriterAccess::verified_v32(s) &&
        !detail::CatalogWriterAccess::verified_v33(s) &&
        !detail::CatalogWriterAccess::verified_v34(s) &&
        !detail::CatalogWriterAccess::verified_v35(s) &&
        !detail::CatalogWriterAccess::verified_v36(s))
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
    if (!detail::CatalogWriterAccess::verified_v30(s) &&
        !detail::CatalogWriterAccess::verified_v31(s) &&
        !detail::CatalogWriterAccess::verified_v32(s) &&
        !detail::CatalogWriterAccess::verified_v33(s) &&
        !detail::CatalogWriterAccess::verified_v34(s) &&
        !detail::CatalogWriterAccess::verified_v35(s) &&
        !detail::CatalogWriterAccess::verified_v36(s))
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
    if (!cut.author || (record->identity.origin.provider == streamelements_intake::provider &&
                        !creditable_tip(s, *record, cut)))
        return {rules::Resolution::none_resolves, {}};
    return {rules::Resolution::resolved,
            rules::RootCapture{*original.configuration,
                               std::vector<std::string>(original.configuration->data().rules.size(),
                                                        *cut.author)}};
}

Arrivals::Paused Arrivals::reviewed(const SqliteWorkSession &s, std::string_view installation,
                                    core::ContributionId cid, core::ReceiptId id) const {
    if (!id.value || installation != installation_.toStdString())
        invalid();
    // #288 stores the stream, role and provider namespace as three framed fields.
    review_detail::Encode identity;
    identity.b(twitch_intake::stream);
    identity.b(twitch_intake::item_role);
    identity.b(twitch_intake::identifier_namespace);
    const auto record = read_receipt(s, id);
    if (!record || record->identity.origin.provider != twitch_intake::provider ||
        record->identity.identifier_namespace != identity.data.toStdString())
        invalid();
    const auto cut = read_cut(s, *record);
    const auto &arrival = record->original_arrival;
    const auto entry = s.execute(
        {"SELECT e.input FROM main.subathon_rule_intake r "
         "JOIN main.subathon_intake_entries e "
         "USING(receipt_id,attempt_ordinal,installation,contribution_id) "
         "WHERE r.receipt_id=? AND r.installation=? AND r.contribution_id=? AND r.capture_ref=? "
         "AND r.phase=3 AND r.attempt_ordinal=1 AND e.phase=3 AND e.disposition=0 "
         "AND e.provider=? AND e.account=? AND e.stream=? "
         "AND e.configuration_ref=? AND e.modifier_context_ref=? "
         "AND e.arrival_ms=? AND typeof(e.input)='blob' AND length(e.input) BETWEEN 1 AND 32768 "
         "LIMIT 2",
         {encode_receipt_uint64(id.value), installation_, encode_contribution_id(cid),
          QByteArray::fromStdString(context(id)),
          QByteArray::fromStdString(record->identity.origin.provider),
          QByteArray::fromStdString(record->identity.origin.source_account),
          QByteArray::fromStdString(std::string(twitch_intake::stream)),
          QByteArray::fromStdString(arrival.configuration_ref),
          QByteArray::fromStdString(arrival.modifier_context_ref),
          qint64(arrival.server_timestamp_utc_ms)}});
    if (entry.size() != 1 || !s.execute({"SELECT 1 FROM main.subathon_review_entries WHERE "
                                         "contribution_id=? AND decision_kind IS NOT NULL LIMIT 1",
                                         {encode_contribution_id(cid)}})
                                  .empty())
        invalid();
    const auto modifiers = SqliteRetainedContextStore(s, {4096, 4100})
                               .find({RetainedKind::arrival_context, arrival.modifier_context_ref});
    auto original = resolve_arrival_rule_configuration(s, id);
    if (!cut.paused || !cut.author || !original.configuration || !modifiers ||
        !modifiers->configuration ||
        modifiers->configuration->reference != arrival.configuration_ref ||
        modifiers->document != "empty.v1")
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
    if (current.id != cid || current.original_receipt_id != id ||
        conditions.review != core::ContributionReview::pending ||
        conditions.application != core::ContributionApplication::not_applied ||
        conditions.reversal != core::ContributionReversal::none || event.receipt_id != id ||
        event.contribution_id != cid || event.identity != record->identity ||
        event.facts != record->original_facts || event.arrival != arrival ||
        current.original_facts != event.facts || current.original_arrival != arrival ||
        !revision.captured.requested_effects.empty() || !revision.modifiers.empty() ||
        !revision.rules.empty() || revision.override_decision || revision.parent_revision ||
        revision.captured.valuation.state != core::PlanValuationState::not_applicable ||
        revision.captured.contribution_state.conditions.review != core::ContributionReview::pending)
        invalid();
    std::vector<std::string> authors(original.configuration->data().rules.size(), *cut.author);
    return {normalize(*record, cut, twitch_input(*record, entry.front()[0].toByteArray())),
            {std::move(*original.configuration), std::move(authors)},
            *cut.author,
            std::move(*selected.inputs)};
}

std::optional<rules::RootCapture> Arrivals::in_force(const SqliteWorkSession &) { return current_; }
} // namespace subathon::server::rule_intake
