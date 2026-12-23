// SPDX-License-Identifier: GPL-3.0-or-later
#include "rule_intake_p.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_receipt_read.hpp"

#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <subathon/server/twitch_eventsub.hpp>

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

rules::Arrival read_arrival(const SqliteWorkSession &s, core::ReceiptId id,
                            const QByteArray &installation) {
    const auto record = read_receipt(s, id);
    const auto entry = s.execute(
        {"SELECT e.input FROM main.subathon_rule_intake r "
         "JOIN main.subathon_intake_entries e "
         "USING(receipt_id,attempt_ordinal,installation,contribution_id) "
         "WHERE r.receipt_id=? AND r.installation=? AND r.phase=2 AND r.capture_ref=? "
         "AND e.phase=3 AND length(e.input) BETWEEN 1 AND 32768",
         {encode_receipt_uint64(id.value), installation, QByteArray::fromStdString(context(id))}});
    if (!record || entry.size() != 1)
        invalid();
    const auto cut = read_cut(s, *record);
    auto decoded = twitch_eventsub::rule_input(entry.front()[0].toByteArray().toStdString());
    auto *input = std::get_if<twitch_eventsub::RuleInput>(&decoded);
    const auto &source = record->original_facts;
    if (!input || !matches(source, *input))
        invalid();
    const auto &origin = record->identity.origin;
    const auto &arrival = record->original_arrival;
    auto &facts = input->facts;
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
    return {id, root(id), root(id), input->kind, std::move(facts)};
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
        !detail::CatalogWriterAccess::verified_v33(s))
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
        !detail::CatalogWriterAccess::verified_v33(s))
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
    if (!cut.author)
        return {rules::Resolution::none_resolves, {}};
    return {rules::Resolution::resolved,
            rules::RootCapture{*original.configuration,
                               std::vector<std::string>(original.configuration->data().rules.size(),
                                                        *cut.author)}};
}

std::optional<rules::RootCapture> Arrivals::in_force(const SqliteWorkSession &) { return current_; }
} // namespace subathon::server::rule_intake
