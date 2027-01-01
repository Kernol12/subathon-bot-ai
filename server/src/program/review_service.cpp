// SPDX-License-Identifier: GPL-3.0-or-later
#include "review_service.hpp"

#include "clock_head_move_p.hpp"
#include "contribution_review_wire.hpp"
#include "json_text.hpp"
#include "review_bounds.hpp"
#include "rule_intake_p.hpp"
#include "setup_status.hpp"
#include "sqlite_financial_values.hpp"
#include "sqlite_receipt_read.hpp"
#include "tip_comparison_rates.hpp"
#include <QCryptographicHash>
#include <sodium.h>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/financial_refund_application.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

namespace subathon::server::program::review {
namespace {
using credit::Access;
using review_detail::require;
constexpr std::size_t page_rows = 16, page_bytes = 65536;

std::string hex(std::string_view text) { return review_detail::bytes(text).toHex().toStdString(); }

// The signed-in owner of one call. Every check reads the session and the account again on the
// borrowed session, and the permission graph or, in the same work, its revision. The owner may see
// and decide every held contribution (board.315 A1), so the facts of a check change nothing.
class Owner final : public credit::Reviewer {
  public:
    Owner(const Ports &ports, const SessionLookupRequest &proof) : ports_(ports), proof_(proof) {}
    // `again` after a permitted check of the same work: the session is read again, and of the
    // permission graph only its revision. It is one transaction of the only writer, so the graph
    // cannot change after the first check, and its whole read can grow.
    credit::Decision now(const SqliteWorkSession &s, bool again = false) {
        refused = Failure::unavailable;
        AccountSessionReadScope scope;
        randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
        SqliteAccountSessionUnit accounts(s, scope);
        std::string revision;
        const auto access = milestone::authorize(
            ports_.current(), proof_, accounts, ports_.clock,
            [&](const ResolvedAccountSession &actor) {
                if (again)
                    return unchanged(s, actor) ? milestone::Access::permit
                                               : milestone::Access::unavailable;
                const auto trust = combined_permission_graph_trust();
                const auto read =
                    SqlitePermissionGraphUnit(s, actor.installation_ref, trust).load();
                const auto *graph = std::get_if<StoredPermissionGraph>(&read);
                const auto owner = setup::owner(graph, actor.account_ref);
                if (owner == milestone::Access::permit) {
                    who = {ApplicationPrincipalKind::account, actor.installation_ref,
                           actor.account_ref};
                    revision = rights = std::to_string(graph->revision);
                }
                return owner;
            });
        if (access == milestone::Access::permit)
            return {Access::permit, revision};
        if (access == milestone::Access::unavailable)
            return {};
        refused = access == milestone::Access::denied ? Failure::denied : Failure::unauthorized;
        return {Access::denied, {}};
    }
    bool is(const ApplicationPrincipalBinding &other) const {
        return other.kind == who.kind && other.installation_ref == who.installation_ref &&
               other.principal_ref == who.principal_ref;
    }
    bool still(const SqliteWorkSession &s) { return now(s, true).access == Access::permit; }
    // One read, only for an answer that this owner may have, ended by its rollback. Else `refused`.
    // `again` is that of now(), for the check after the body.
    bool read(const std::function<void(const SqliteWorkSession &)> &body, bool again = false) {
        bool answered = false;
        const auto work = ports_.writer.run_idle_owner_work([&](const auto &context) -> QVariant {
            const auto s = context.begin();
            try {
                if (now(s).access == Access::permit) {
                    body(s);
                    answered = now(s, again).access == Access::permit;
                }
            } catch (...) {
                answered = false; // Unreadable or damaged.
            }
            (void)s.cleanup();
            return {};
        });
        return answered && work.transaction == TransactionOutcome::rolled_back &&
               work.error == WorkError::not_committed;
    }
    credit::Decision check(const SqliteWorkSession &s, credit::Check,
                           const ApplicationPrincipalBinding &asked, const SessionLookupRequest &,
                           const credit::Details *) override {
        return same(s, asked);
    }
    credit::Decision check_stored(const SqliteWorkSession &s, credit::Check,
                                  const ApplicationPrincipalBinding &asked,
                                  const SessionLookupRequest &,
                                  const credit::StoredDecision &) override {
        return same(s, asked);
    }
    credit::Decision check_resume(const SqliteWorkSession &s, credit::Check,
                                  const ApplicationPrincipalBinding &asked,
                                  const SessionLookupRequest &,
                                  const credit::AttemptFacts *) override {
        return same(s, asked);
    }
    ApplicationPrincipalBinding who;       // of the last permitted check
    std::string rights;                    // and the revision of its permission graph
    Failure refused{Failure::unavailable}; // of the last check, unavailable after a permit

  private:
    bool unchanged(const SqliteWorkSession &s, const ResolvedAccountSession &actor) const {
        return actor.installation_ref == who.installation_ref &&
               actor.account_ref == who.principal_ref &&
               s.execute({"SELECT revision FROM main.subathon_permission_head "
                          "WHERE installation_ref=?",
                          {review_detail::bytes(who.installation_ref)}}) ==
                   SqlRows{{encode_plan_revision_uint64(std::stoull(rights))}};
    }
    credit::Decision same(const SqliteWorkSession &s, const ApplicationPrincipalBinding &asked) {
        const auto decision = now(s);
        return is(asked) ? decision : credit::Decision{};
    }
    const Ports &ports_;
    const SessionLookupRequest &proof_;
};

RulePorts *host(const Ports &ports) {
    auto *rules = ports.current() ? ports.rules() : nullptr;
    return rules && !rules->stopped() ? rules : nullptr;
}

std::string number(auto value) { return quote(std::to_string(value)); }

// The kind of an original that the program credits.
Kind kind_of(const std::string &event_type) {
    if (event_type == "streamelements.tip.completed")
        return Kind::tip;
    if (event_type == "twitch.channel.cheer")
        return Kind::cheer;
    if (event_type == "twitch.channel.subscription.gift")
        return Kind::gift_bundle;
    if (event_type == "twitch.channel.subscribe")
        return Kind::new_subscription;
    require(event_type == "twitch.channel.subscription.message");
    return Kind::reported_resub;
}
// The count of Bits or gifts. No other kind has one.
std::optional<std::uint64_t> count_of(Kind kind, const auto &facts) {
    std::optional<std::uint64_t> amount;
    for (const auto &fact : facts)
        if (const auto *count = std::get_if<core::RuleCount>(&fact))
            amount = count->value;
    require(amount.has_value() == (kind == Kind::cheer || kind == Kind::gift_bundle));
    return amount;
}

Row shown(const RulePorts::Held &held) {
    const auto &original = held.original.inputs.current_contribution->contribution;
    const auto &facts = original.original_facts;
    Row row{{original.id, original.original_receipt_id},
            {},
            {},
            original.original_arrival.server_timestamp_utc_ms,
            facts.actor_display_name,
            {},
            {}};
    // The lookup has compared the type with the normalized input.
    row.kind = kind_of(facts.event_type);
    if (row.kind == Kind::tip)
        row.tip = Tip{facts.money.value(), original.state.conditions.settlement_admission.reason,
                      held.original.reasons};
    row.amount = count_of(row.kind, held.original.arrival.facts);
    require(!row.supporter_name || review_detail::utf8(*row.supporter_name));
    if (held.attempts.open)
        row.resume_unit = "U" + std::to_string(held.attempts.count);
    row.automatic = held.automatic;
    require(!row.automatic || row.resume_unit);
    return row;
}

Page held(const SqliteWorkSession &s, const RulePorts &rules, const std::string &installation,
          std::uint64_t after) {
    auto keys = s.execute(
        {"SELECT r.contribution_id,r.receipt_id FROM main.subathon_rule_intake r "
         "INDEXED BY subathon_rule_intake_work "
         "WHERE r.installation=? AND r.phase=3 AND r.receipt_id>? "
         // Not a rejected one, if the contribution and its only decision agree.
         "AND NOT(EXISTS(SELECT 1 FROM main.subathon_contributions c "
         "WHERE c.contribution_id=r.contribution_id AND c.original_receipt_id=r.receipt_id "
         "AND c.review=3 AND c.application=0) "
         "AND EXISTS(SELECT 1 FROM main.subathon_review_entries e "
         "WHERE e.contribution_id=r.contribution_id AND e.decision_kind=2 AND e.status=2 "
         "AND e.installation_ref=r.installation AND e.receipt_id=r.receipt_id "
         "AND e.application_scope IS NULL AND e.application_ref IS NULL) "
         "AND (SELECT count(*) FROM (SELECT 1 FROM main.subathon_review_entries e "
         "WHERE e.contribution_id=r.contribution_id AND e.decision_kind IS NOT NULL LIMIT 2))=1) "
         // Not one of another provider, if the receipt and its entry agree.
         "AND NOT EXISTS(SELECT 1 FROM main.subathon_receipts o "
         "JOIN main.subathon_intake_entries e USING(receipt_id,provider) "
         "WHERE o.receipt_id=r.receipt_id AND e.attempt_ordinal=r.attempt_ordinal "
         "AND e.installation=r.installation AND o.provider NOT IN (?,?)) "
         "ORDER BY r.receipt_id LIMIT ?",
         {review_detail::bytes(installation), encode_receipt_uint64(after),
          review_detail::bytes(twitch_intake::provider),
          review_detail::bytes(streamelements_intake::provider), qint64(page_rows + 1)}});
    // Automatic credits with an open attempt. The root of a receipt is its capture reference
    // without "/arrival", so the primary key finds the attempts. One that names the receipt under
    // another root is damage, which the full check below refuses. No index finds it, so this second
    // search reads all attempts of the installation, once for a page and only when a waiting row
    // has no open attempt under its own root.
    keys += s.execute({"SELECT r.contribution_id,r.receipt_id FROM main.subathon_rule_intake r "
                       "INDEXED BY subathon_rule_intake_work "
                       "WHERE r.installation=? AND r.phase=2 AND r.receipt_id>? "
                       "AND (EXISTS(SELECT 1 FROM main.subathon_rule_chain_attempts a "
                       "WHERE a.installation_ref=r.installation "
                       "AND a.root_ref=substr(r.capture_ref,1,length(r.capture_ref)-8) "
                       "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u "
                       "WHERE u.installation_ref=a.installation_ref AND u.root_ref=a.root_ref "
                       "AND u.unit_ref=a.unit_ref) "
                       "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_closures c "
                       "WHERE c.installation_ref=a.installation_ref AND c.root_ref=a.root_ref "
                       "AND c.unit_ref=a.unit_ref)) "
                       "OR r.receipt_id IN(SELECT a.receipt_id "
                       "FROM main.subathon_rule_chain_attempts a "
                       "WHERE a.installation_ref=? AND a.receipt_id IS NOT NULL "
                       "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u "
                       "WHERE u.installation_ref=a.installation_ref AND u.root_ref=a.root_ref "
                       "AND u.unit_ref=a.unit_ref) "
                       "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_closures c "
                       "WHERE c.installation_ref=a.installation_ref AND c.root_ref=a.root_ref "
                       "AND c.unit_ref=a.unit_ref))) "
                       "ORDER BY r.receipt_id LIMIT ?",
                       {review_detail::bytes(installation), encode_receipt_uint64(after),
                        review_detail::bytes(installation), qint64(page_rows + 1)}});
    std::ranges::sort(keys, {},
                      [](const auto &key) { return decode_receipt_uint64(key[1].toByteArray()); });
    Page page;
    for (std::size_t i = 0; i < std::min<std::size_t>(keys.size(), page_rows); ++i) {
        const credit::Selector subject{decode_contribution_id(keys[i][0].toByteArray()),
                                       {decode_receipt_uint64(keys[i][1].toByteArray())}};
        auto longer = page;
        longer.items.push_back(shown(rules.owned_original(s, installation, subject)));
        longer.next.reset();
        if (i + 1 < std::size_t(keys.size()))
            longer.next = subject.receipt.value;
        if (body(longer).size() > page_bytes) {
            require(i != 0);
            break;
        }
        page = std::move(longer);
    }
    return page;
}

template <class T> std::optional<T> totals(const std::vector<ApplicationEffect> &effects) {
    T sum;
    bool valid = true;
    const auto add = [&](auto &total, std::int64_t units) {
        if constexpr (std::is_same_v<decltype(total), core::Exact &>)
            total += units;
        else
            valid = valid && !__builtin_add_overflow(total, units, &total);
    };
    for (const auto &effect : effects)
        for (const auto &c : effect.components) {
            using enum ApplicationComponentKind;
            if (c.kind == main_delta)
                add(sum.main_added_ms, c.units);
            else if (c.kind == debt_delta)
                valid = valid &&
                        !__builtin_sub_overflow(sum.debt_repaid_ms, c.units, &sum.debt_repaid_ms);
            else if (c.kind == cap_limited_time)
                add(sum.cap_loss_ms, c.units);
            else if (c.kind == score)
                add(sum.micro_points, c.units);
            else
                valid = false;
        }
    return valid ? std::optional(sum) : std::nullopt;
}
Result<Decided> answer(const credit::DecisionReply &reply, Failure refused) {
    using enum credit::DecisionStatus;
    switch (reply.status) {
    case applied:
    case rejected:
    case repeated: {
        if (reply.stored.value().intent == credit::Intent::reject)
            return Decided{rejected, {}, {}};
        const auto actual = totals<Totals>(reply.stored->effects);
        return actual ? Result<Decided>(Decided{applied, actual, {}}) : Failure::unavailable;
    }
    case held:
    case finished:
        return Decided{reply.status,
                       {},
                       reply.details ? std::optional(reply.details->blockers) : std::nullopt};
    case needs_resume:
    case unsupported:
        return Decided{reply.status, {}, {}};
    case conflict:
    case stale:
        return Failure::conflict;
    case denied:
    case unavailable:
        return refused;
    case uncertain:
        return Failure::outcome_unknown;
    default:
        return Failure::unavailable;
    }
}

// ---- The list of credited support (#2029) ----

// The writer work of one page. No further row starts once the page has used a quarter of the
// production profile in any respect, or when less than that is free beside the closing check of the
// owner, which costs as much as the opening one.
struct PageWork {
    using Work = detail::IntakeRecoveryRemaining;
    static constexpr Work quarter{1024, 8 * 1024 * 1024, 2048, 8 * 1024 * 1024};
    const SqliteWorkSession &s;
    Work start = detail::IntakeRecoveryWriterAccess::remaining(s);
    bool another() const {
        const auto limits = detail::IntakeRecoveryWriterAccess::limits(s);
        const auto now = detail::IntakeRecoveryWriterAccess::remaining(s);
        const auto fits = [&](auto part, qsizetype limit) {
            const auto closing = limit - start.*part;
            return start.*part - now.*part < quarter.*part && now.*part - closing >= quarter.*part;
        };
        return fits(&Work::statements, limits.statements_per_batch) &&
               fits(&Work::bound_bytes, limits.bound_value_bytes) &&
               fits(&Work::result_rows, limits.result_rows) &&
               fits(&Work::result_bytes, limits.result_value_bytes);
    }
};

// Whether the history of a payment is read: `entries` refunds and resolutions of an original with
// so many credits, direct ones and time additions. After a full quarter of a page and the closing
// check at least 3,021 statements and 6,089 result rows are left, if the opening check takes at
// most 26 and 28 (measured: 13 and 14; it grows with the roles and accounts). The whole row at 90,
// measured before #2066, which reads less: 88 direct credits, one time addition and one refund took
// 2,381 and 3,745; 43, one and two refunds 1,779 and 2,799.
constexpr std::int64_t history_entries = 8, history_work = 90;
bool admitted(std::int64_t entries, std::int64_t credits) {
    return entries <= history_entries && entries * (credits + 1) <= history_work;
}

// The refunds and resolutions of this payment. The last position alone rules out a long history, so
// at most eight refunds are visited. The head and the journal have to agree, and no other payment
// or support may share the head.
std::int64_t recorded(const SqliteWorkSession &s, const FinancialPaymentKey &payment) {
    const auto key = financial_sql::payment_key(payment);
    const auto support = encode_receipt_uint64(payment.support_receipt.value);
    const auto heads = s.execute(
        {"SELECT payment,support_receipt,position FROM main.subathon_financial_payment_heads "
         "WHERE payment=? OR support_receipt=? LIMIT 2",
         {key, support}});
    const auto journal =
        s.execute({"SELECT position,CASE WHEN position<=? THEN (SELECT count(*) FROM "
                   "main.subathon_financial_refunds f JOIN main.subathon_financial_resolutions r "
                   "ON r.hold_ref=f.hold_ref WHERE f.payment=?) ELSE 0 END "
                   "FROM main.subathon_financial_refunds WHERE payment=? "
                   "ORDER BY position DESC LIMIT 1",
                   {qint64(history_entries), key, key}});
    require(heads.size() == journal.size());
    if (heads.empty())
        return 0;
    require(heads[0] == SqlRow{key, support, journal[0][0]});
    const auto refunds = financial_sql::integer(journal[0][0]);
    require(refunds > 0);
    return refunds + journal[0][1].toLongLong();
}

// The exact value of the money in the currency of the credited plan: at its retained rate, or at 1.
void value(CreditedTip &tip, const core::PlanValuation &valuation,
           const core::ContributionConditions &conditions) {
    require(valuation.state == core::PlanValuationState::resolved);
    core::Exact rate = 1;
    if (valuation.exact) {
        const auto &exact = valuation.exact->data();
        require(!valuation.historical && exact.original_money == tip.money);
        tip.comparison_currency = exact.comparison_currency;
        rate = {boost::multiprecision::cpp_int(exact.effective_numerator),
                boost::multiprecision::cpp_int(exact.effective_denominator)};
    } else {
        require(detail::comparison_identity(valuation, conditions));
        tip.comparison_currency = tip.money.currency;
    }
    tip.comparison_money = core::parse_decimal(tip.money.original_decimal).value() * rate;
}

// Whether the owner can confirm this preview: its only outcome, or one of the two choices.
bool possible(const FinancialRefundPreview &all) {
    using enum FinancialPreviewStatus;
    return all.status == determined || (all.status == choice_required && (all.stop || all.carry));
}
Refunds refunds(FinancialRefundQuote quote, const std::vector<ApplicationEffect> &effects,
                const CreditedTotals &actual, const std::optional<core::TimerState> &observed) {
    Refunds out;
    if (const auto &time = quote.balance.time) {
        out.unused_time = {actual.main_added_ms - time->main,
                           actual.debt_repaid_ms - time->restoration};
        require(out.unused_time->main >= 0 && out.unused_time->restoration >= 0);
    }
    for (const auto &units : quote.balance.units) {
        const auto effect =
            std::ranges::find(effects, units.request_ordinal, &ApplicationEffect::request_ordinal);
        require(effect != effects.end() && effect->components.size() == 1);
        out.unused_units.push_back(effect->components[0].units - units.cumulative);
        require(out.unused_units.back() >= 0);
    }
    if (const auto *refusal = std::get_if<FinancialQuoteRefusal>(&quote.proposal))
        out.refusal = *refusal;
    out.all = preview_financial_refund(quote, observed, {});
    if (possible(out.all))
        out.offer = std::move(quote.money);
    out.balance = std::move(quote.balance);
    return out;
}

// The verified first pass of a tip and its inputs, if this read already has them.
struct Known {
    FinancialPaymentKey payment;
    std::optional<RecordedApplicationBundle> pass{};
    std::optional<ApplicationBundleInputs> inputs{};
};
// One credited original. Everything that the store says about it has to agree. With `known` it
// reads neither the pass nor the refunds again, and the payment has to be that one.
CreditedRow credited(const SqliteWorkSession &s, const std::string &installation,
                     credit::Selector subject, const std::optional<core::TimerState> &observed,
                     const Known *known = nullptr) {
    using review_detail::bytes;
    const auto id = encode_receipt_uint64(subject.receipt.value);
    const auto cid = encode_contribution_id(subject.cid);
    const auto entry = s.execute(
        {"SELECT e.input FROM main.subathon_rule_intake r "
         "JOIN main.subathon_receipts o ON o.receipt_id=r.receipt_id "
         "JOIN main.subathon_intake_entries e ON e.receipt_id=r.receipt_id "
         "AND e.attempt_ordinal=r.attempt_ordinal AND e.installation=r.installation "
         "AND e.contribution_id=r.contribution_id AND e.phase=3 AND e.disposition=0 "
         "AND e.provider=o.provider AND e.account=o.source_account "
         "AND e.configuration_ref=o.configuration_ref "
         "AND e.modifier_context_ref=o.modifier_context_ref "
         "AND e.arrival_ms=o.server_timestamp_utc_ms "
         "AND ((e.provider=? AND e.stream=?) OR (e.provider=? AND e.stream=?)) "
         "AND typeof(e.input)='blob' AND length(e.input) BETWEEN 1 AND 32768 "
         "WHERE r.receipt_id=? AND r.installation=? AND r.contribution_id=? AND r.phase=4 "
         "AND r.attempt_ordinal=1 AND r.capture_ref=?",
         {bytes(twitch_intake::provider), bytes(twitch_intake::stream),
          bytes(streamelements_intake::provider), bytes(streamelements_intake::stream), id,
          bytes(installation), cid, bytes(rule_intake::context(subject.receipt))}});
    require(entry.size() == 1);

    // Its first pass, the plan of that pass and the contribution as it is now.
    using Subject = ApplicationSubjectKind;
    const SqliteApplicationBundleStore bundles(s);
    std::optional<ApplicationOriginalClaimMatch> claim;
    if (!known)
        claim =
            bundles.lookup_original_claim({Subject::contribution, subject.receipt, subject.cid});
    require(known || (claim && claim->kind == SqliteOriginalClaimKind::subject));
    const auto &pass = known ? known->pass.value() : claim->existing;
    const auto &operation = pass.intent.operation;
    require(pass.intent.receipt_id == subject.receipt &&
            operation.operation_scope == installation &&
            pass.intent.plan.plan_ref == "rule-chain.plan:" + operation.operation_ref);
    const auto inputs =
        known ? known->inputs : bundles.read_inputs(pass.intent.plan, Subject::contribution).inputs;
    require(inputs && inputs->current_contribution);
    const auto &[contribution, anchor] = *inputs->current_contribution;
    const auto &plan = inputs->selected_plan.captured;
    const auto &conditions = contribution.state.conditions;
    const auto &facts = contribution.original_facts;
    const auto &receipt = anchor.observation.receipt;
    require(contribution.id == subject.cid && contribution.original_receipt_id == subject.receipt &&
            receipt.id == subject.receipt && receipt.facts == facts &&
            receipt.arrival == contribution.original_arrival &&
            plan.event.receipt_id == subject.receipt && plan.event.contribution_id == subject.cid &&
            plan.event.identity == receipt.identity && plan.event.facts == facts &&
            plan.event.arrival == receipt.arrival);

    // Only the owner's Accept has a decision. It names this pass.
    using Review = core::ContributionReview;
    const bool accepted = conditions.review == Review::accepted;
    const auto decisions = s.execute(
        {"SELECT decision_kind=1 AND status=1 AND installation_ref=? AND receipt_id=? AND "
         "application_scope=? AND application_ref=? FROM main.subathon_review_entries "
         "WHERE contribution_id=? AND decision_kind IS NOT NULL LIMIT 2",
         {bytes(installation), id, bytes(operation.operation_scope), bytes(operation.operation_ref),
          cid}});
    require((accepted || conditions.review == Review::not_required) &&
            conditions.application == core::ContributionApplication::applied &&
            decisions == (accepted ? SqlRows{{1}} : SqlRows{}));

    CreditedRow row{subject, kind_of(facts.event_type)};
    row.arrival_utc_ms = receipt.arrival.server_timestamp_utc_ms;
    row.supporter_name = facts.actor_display_name;
    require(!row.supporter_name || review_detail::utf8(*row.supporter_name));
    row.timed = std::ranges::find(pass.effects, ApplicationArithmeticRole::time_addition,
                                  &ApplicationEffect::arithmetic_role) != pass.effects.end();
    const auto actual = totals<CreditedTotals>(pass.effects); // None for anything but credits.
    require(actual.has_value());
    row.actual = *actual;

    const auto input = entry[0][0].toByteArray();
    if (row.kind != Kind::tip) {
        using Trigger = core::RuleTriggerKind;
        const auto decoded = twitch_eventsub::rule_input(input.toStdString());
        const auto *normalized = std::get_if<twitch_eventsub::RuleInput>(&decoded);
        require(normalized && receipt.identity.origin.provider == twitch_intake::provider &&
                !facts.money && !conditions.valuation.monetary);
        const bool counted = row.kind == Kind::cheer || row.kind == Kind::gift_bundle;
        const auto *type = row.kind == Kind::new_subscription ? "new" : "resub";
        require(normalized->kind == (row.kind == Kind::cheer ? Trigger::cheer
                                     : counted               ? Trigger::gift_bundle
                                                             : Trigger::subscription) &&
                (counted || std::ranges::any_of(normalized->facts, [&](const auto &fact) {
                     const auto *text = std::get_if<core::RuleText>(&fact);
                     return text && text->value == type &&
                            text->field == core::RuleTextField::subscription_classification;
                 })));
        row.amount = count_of(row.kind, normalized->facts);
        return row;
    }

    // A tip that its provider confirmed, with its own registered payment.
    const auto &origin = receipt.identity.origin;
    require(input == bytes(streamelements_intake::live_tag) &&
            origin.provider == streamelements_intake::provider && facts.money &&
            facts.payment_reference && conditions.valuation.monetary &&
            conditions.valuation.original_money == facts.money &&
            contribution.state.payment_evidence == core::PaymentEvidence::confirmed &&
            settlement_met(conditions));
    const FinancialPaymentKey payment{origin, *facts.payment_reference, subject.receipt};
    require(s.execute({"SELECT receipt_id FROM main.subathon_intake_payment_keys WHERE "
                       "origin_provider=? AND origin_account=? AND payment_namespace=? AND "
                       "payment_opaque_id=?",
                       {bytes(origin.provider), bytes(origin.source_account),
                        bytes(payment.payment.identifier_namespace),
                        bytes(payment.payment.opaque_id)}}) == SqlRows{{id}});
    auto &tip = row.tip.emplace();
    tip.money = *facts.money;
    tip.settlement = conditions.settlement_admission.reason;
    value(tip, plan.valuation, conditions);
    require(!known || payment == known->payment);
    if (known)
        return row;
    using enum CreditedTip::History;
    if (!admitted(recorded(s, payment), std::ssize(pass.effects))) {
        tip.history = unavailable;
        return row;
    }
    auto quote = SqliteFinancialRefundStore(s).calculate(payment, subject.cid, tip.money,
                                                         history_entries, AllRemainingMoney{});
    if (quote) {
        tip.refunds = refunds(std::move(*quote), pass.effects, row.actual, observed);
        return row;
    }
    // Only an ordinary reversal of this pass explains that there is no balance.
    require(s.execute({"SELECT 1 FROM main.subathon_app_reversal_heads WHERE original_scope=? AND "
                       "original_operation=? LIMIT 1",
                       financial_sql::operation_values(operation)})
                .size() == 1);
    tip.history = reversed;
    return row;
}

// What a row can take of a page: its fixed members and all its texts and decimals.
std::size_t size(const CreditedRow &row) {
    std::size_t bytes = 2048 + row.supporter_name.value_or("").size();
    const auto exact = [&](const core::Exact &value) {
        bytes += boost::multiprecision::numerator(value).str().size() +
                 boost::multiprecision::denominator(value).str().size();
    };
    if (const auto &tip = row.tip) {
        bytes += tip->money.original_decimal.size();
        exact(tip->comparison_money);
        if (const auto &refunds = tip->refunds) {
            exact(refunds->balance.accepted_money);
            exact(refunds->balance.remaining_money);
            if (refunds->offer)
                bytes += refunds->offer->original_decimal.size();
        }
    }
    return bytes;
}

CreditedPage credited(const SqliteWorkSession &s, RulePorts &rules, const std::string &installation,
                      std::uint64_t after) {
    const PageWork work{s};
    const auto keys = s.execute({"SELECT contribution_id,receipt_id FROM main.subathon_rule_intake "
                                 "INDEXED BY subathon_rule_intake_work "
                                 "WHERE installation=? AND phase=4 AND receipt_id>? "
                                 "ORDER BY receipt_id LIMIT ?",
                                 {review_detail::bytes(installation), encode_receipt_uint64(after),
                                  qint64(page_rows + 1)}});
    CreditedPage page;
    if (keys.empty())
        return page;
    // One fresh observation for the page. Without a usable one no refund is offered.
    std::optional<core::TimerState> observed;
    if (const auto head = SqliteApplicationBundleStore(s).read_state()) {
        const auto answer = rules.credit_cut(s, *head);
        if (const auto *cut = std::get_if<std::optional<RuleCreditCut>>(&answer); cut && *cut)
            observed = (*cut)->advanced.timer;
    }
    std::size_t bytes = 256;
    for (std::size_t i = 0; i < std::min<std::size_t>(keys.size(), page_rows); ++i) {
        if (i && !work.another())
            break;
        const credit::Selector subject{decode_contribution_id(keys[i][0].toByteArray()),
                                       {decode_receipt_uint64(keys[i][1].toByteArray())}};
        auto row = credited(s, installation, subject, observed);
        bytes += size(row);
        if (bytes > page_bytes) {
            require(i != 0);
            break;
        }
        page.items.push_back(std::move(row));
        page.next.reset();
        if (i + 1 < std::size_t(keys.size()))
            page.next = subject.receipt.value;
    }
    return page;
}

// ---- One refund that the owner reports (#2029, part E) ----

using Policy = core::RefundDeficitPolicy;
constexpr qsizetype refund_entries = 30; // earlier refunds and resolutions, beyond those of a page

// Lossless frames, and their SHA-256.
struct Facts : review_detail::Encode {
    Facts() : Encode(1024 * 1024) {}
    void texts(std::initializer_list<std::string_view> all) {
        for (const auto text : all)
            b(text);
    }
    void numbers(std::initializer_list<std::int64_t> all) {
        for (const auto one : all)
            i64(one);
    }
    QByteArray digest() const { return QCryptographicHash::hash(data, QCryptographicHash::Sha256); }
};
// A reference of one report in its own namespace, the same for one operation of an installation.
std::string identity(std::string_view use, std::string_view installation, std::string_view of) {
    Facts w;
    w.texts({"SRI1", use, installation, of});
    return "support-refund." + std::string(use) + ":" + w.digest().toHex().toStdString();
}
// Everything that the owner confirms. It is stored with the audit, whose decision names its hash.
QByteArray request(const Refund &asked) {
    Facts w;
    const auto &revision = asked.expected_revision;
    w.texts({"SRQ1",
             asked.money.original_decimal,
             asked.money.currency,
             asked.operation_id,
             asked.reason,
             {reinterpret_cast<const char *>(revision.data()), revision.size()}});
    w.numbers({std::int64_t(asked.subject.cid.value), std::int64_t(asked.subject.receipt.value),
               asked.position, int(asked.policy.value())});
    return w.data;
}
// A positive amount of a receipt under the bounds of its decimals, in capital letters.
bool refundable(credit::Selector subject, const core::ReceiptMoney &money) {
    try {
        return subject.receipt.value && money.currency.size() == 3 &&
               std::ranges::all_of(money.currency, [](char c) { return c >= 'A' && c <= 'Z'; }) &&
               core::parse_decimal(money.original_decimal).value() > 0;
    } catch (const std::logic_error &) { // its syntax or its size
        return false;
    }
}
RefundRequest requested(const FinancialEntitlement &all) {
    RefundRequest out;
    if (all.time)
        out.time = {-all.time->main_request, all.time->restoration_request};
    for (const auto &link : all.components)
        out.units.push_back({link.original.request_ordinal, link.original.component_kind,
                             -link.requested_increment});
    return out;
}

// The verified credit of one tip, its calculated refund and the one cut that it is compared at.
struct Refundable : Known {
    std::optional<FinancialRefundQuote> quote{};
    std::optional<RulePorts::RefundCut> cut{}; // absent: the clock has no observation
    RefundPreview shown{};
};

// Binds the owner, the payment, the credit, the money, the progress, the requests, the score, the
// debt before, the settings, the pause and the branch of the timer with its possible choices. Never
// elapsed time, an observation, the Main balance, or the legs and the debt that differ only because
// time passed. The recording calculates those again.
credit::Basis revision(const Owner &owner, credit::Selector subject, const Refundable &x,
                       const core::ReceiptMoney &money) {
    const auto &all = std::get<FinancialEntitlement>(x.quote->proposal);
    const auto &balance = x.quote->balance;
    const auto &[facts, timer, pause] = *x.cut;
    const auto &[clock, config] = std::tie(facts.clock, facts.timer);
    const auto &[status, outcome, stop, carry] = x.shown.effects;
    const auto &paid = x.inputs->current_contribution->contribution.original_facts.money.value();
    Facts w;
    w.texts({"SRR1", x.payment.origin.provider, x.payment.origin.source_account,
             x.payment.payment.identifier_namespace, x.payment.payment.opaque_id,
             paid.original_decimal, paid.currency});
    w.texts({owner.who.installation_ref, owner.who.principal_ref, owner.rights,
             x.pass->intent.operation.operation_ref, x.pass->intent.plan.plan_ref,
             money.original_decimal, money.currency, clock.configuration_ref,
             clock.policy_revision_ref});
    w.exact(balance.accepted_money);
    w.numbers({std::int64_t(subject.cid.value), std::int64_t(subject.receipt.value),
               balance.position, balance.timer_open, x.quote->time_debt_ms, int(config.end_mode),
               config.grace_duration_ms, int(config.grace_reuse),
               config.hard_end_utc_ms.has_value(), config.hard_end_utc_ms.value_or(0),
               facts.main_cap_ms.has_value(), facts.main_cap_ms.value_or(0), int(status),
               outcome ? int(outcome->timer.disposition) : -1, stop.has_value(), carry.has_value(),
               std::ssize(pause), all.time.has_value(), std::ssize(all.components)});
    for (const auto reason : pause)
        w.numbers({int(reason)});
    if (const auto &time = all.time)
        w.numbers({time->previous.main, time->previous.restoration, time->cumulative.main,
                   time->cumulative.restoration});
    for (const auto &link : all.components)
        w.numbers({link.request_ordinal, link.original.request_ordinal,
                   link.expected_prior_cumulative, link.cumulative});
    for (const auto &score : x.inputs->current_state.balances) {
        w.texts({score.target_ref});
        w.numbers({int(score.kind), score.units});
    }
    credit::Basis out{};
    std::ranges::copy(w.digest(), out.begin());
    return out;
}

Refundable selected(const SqliteWorkSession &s, const RulePorts &rules, const Owner &owner,
                    credit::Selector subject, const core::ReceiptMoney &money) {
    const auto support = read_receipt(s, subject.receipt);
    require(support && support->original_facts.money && support->original_facts.payment_reference);
    Refundable x{
        {{support->identity.origin, *support->original_facts.payment_reference, subject.receipt}}};
    x.quote = SqliteFinancialRefundStore(s).calculate(
        x.payment, subject.cid, *support->original_facts.money, refund_entries, money,
        [&](const auto &credit, const auto &inputs) {
            x.pass = credit;
            x.inputs = inputs;
        });
    require(x.quote && x.pass);
    require(credited(s, owner.who.installation_ref, subject, {}, &x).tip.has_value());
    x.cut = rules.refund_cut(s, x.inputs->current_state, owner.who.installation_ref);
    const auto &balance = x.quote->balance;
    auto &shown = x.shown;
    shown = {balance.position, balance.accepted_money, balance.remaining_money};
    std::optional<core::TimerState> timer;
    if (x.cut)
        timer = x.cut->timer;
    shown.effects = preview_financial_refund(*x.quote, timer, {});
    if (const auto *refusal = std::get_if<FinancialQuoteRefusal>(&x.quote->proposal))
        shown.refusal = *refusal;
    else
        shown.asked = requested(std::get<FinancialEntitlement>(x.quote->proposal));
    if (possible(shown.effects))
        shown.expected_revision = revision(owner, subject, x, money);
    return x;
}

// Whether the command fits into the 480 statements and 593 rows that recordable() leaves it
// (sqlite_financial_refunds.cpp). So far this work has only read the owner with the permission
// graph. That can grow, also by an account that does not change its revision, so a new command asks
// again. The rest of the command takes at most 49 and 38. To take back the first three milestones
// costs 21 and 6 more, which recordable() leaves to this room.
bool commandable(const SqliteWorkSession &s) {
    const auto all = detail::IntakeRecoveryWriterAccess::limits(s);
    const auto left = detail::IntakeRecoveryWriterAccess::remaining(s);
    return all.statements_per_batch - left.statements <= 480 - 49 - 21 &&
           all.result_rows - left.result_rows <= 593 - 38 - 6;
}
// What a recording gets from its caller: both grants, for this operation and payment alone, and the
// cut that the refund was compared at, for exactly its head. A repeat asks for no cut.
struct Granted final : FinancialRefundAuthority, LiveFinancialRefundInputs {
    Owner &owner;
    const ApplicationOperationKey &operation;
    const FinancialPaymentKey &payment;
    std::optional<LiveFinancialRefundFacts> facts;
    Granted(Owner &o, const ApplicationOperationKey &key, const FinancialPaymentKey &paid,
            std::optional<LiveFinancialRefundFacts> cut = {})
        : owner(o), operation(key), payment(paid), facts(std::move(cut)) {}
    bool allows(const SqliteWorkSession &s, FinancialAuthorityUse use,
                const ApplicationPrincipalBinding &who, const ApplicationOperationKey &key,
                const FinancialPaymentKey &asked) override {
        using enum FinancialAuthorityUse;
        return (use == accept || use == disclose) && owner.is(who) && asked == payment &&
               key.operation_scope == operation.operation_scope &&
               key.operation_ref == operation.operation_ref && owner.still(s);
    }
    std::optional<LiveFinancialRefundFacts> select(const SqliteWorkSession &,
                                                   const ApplicationStateSnapshot &head) override {
        if (facts && facts->clock.checked_head_token != head.token)
            return {};
        return facts;
    }
};

// Service::refund in its one work, up to the COMMIT. Without a reply nothing may be committed, and
// `conflict` says that the request is out of date and that the owner may know it.
struct Recording {
    const SqliteWorkSession &s;
    const RulePorts &rules;
    Owner &owner;
    const Refund &asked;
    bool conflict{};
    const std::string installation = owner.who.installation_ref;
    const QByteArray document = request(asked);
    const ApplicationOperationKey operation{"support-refund.v1", named("operation")};

    std::string named(std::string_view use) const {
        return identity(use, installation, asked.operation_id);
    }
    // The stored report of this operation again, for the same request of the same owner.
    std::optional<FinancialWorkReply> repeat(const FinancialRefundRecord &old) {
        const auto &c = old.command;
        const auto &kept = c.audit.envelope.document;
        require(c.audit.decision_ref == identity("decision", installation, kept.toStdString()));
        if (kept != document || !owner.is(c.principal)) {
            conflict = owner.still(s);
            return {};
        }
        const auto &paid = c.correlation.value();
        require(old.refund_receipt.original_facts.money == asked.money &&
                old.refund_receipt.identity.opaque_id == named("delivery") &&
                c.audit.reason == asked.reason && c.audit.actor_ref == c.principal.principal_ref &&
                c.expected_payment_position == asked.position &&
                paid.contribution == asked.subject.cid &&
                paid.payment.support_receipt == asked.subject.receipt);
        Granted caller(owner, operation, paid.payment);
        auto reply = stage_live_financial_refund(s, c, old.entitlement, caller, caller);
        if (reply.disposition != FinancialDisposition::existing || !owner.still(s))
            return {};
        s.commit();
        return reply;
    }
    std::optional<FinancialWorkReply> record() {
        const auto x = selected(s, rules, owner, asked.subject, asked.money);
        const auto &[status, outcome, stop, carry] = x.shown.effects;
        const auto &expected = status != FinancialPreviewStatus::choice_required ? outcome
                               : asked.policy == Policy::StopAtZero              ? stop
                                                                                 : carry;
        const bool moved = x.shown.position != asked.position;
        if (moved || x.shown.expected_revision != asked.expected_revision ||
            expected.has_value() != x.shown.asked.time.has_value()) {
            conflict = (moved || x.cut) && owner.still(s); // no answer without the clock
            return {};
        }
        auto facts = x.cut->facts;
        facts.deficit_policy = asked.policy;
        const auto &support = x.inputs->current_contribution->contribution;
        auto arrival = support.original_arrival; // for its retained context
        arrival.server_timestamp_utc_ms = facts.clock.observed_utc_ms;
        arrival.connection_ref = "owner-report";
        const core::ReceiptInput input{
            {x.payment.origin, "support-refund.delivery.v1", named("delivery")},
            {"support.refund.owner-report", 1, {}, {}, {}, x.quote->money, x.payment.payment, {}},
            arrival};
        Granted caller(owner, operation, x.payment, facts);
        FinancialRefundCommand command{
            operation,
            {},
            VerifiedRefundCorrelation{x.payment,
                                      {"support-refund.report.v1", named("refund")},
                                      named("evidence"),
                                      asked.subject.cid,
                                      x.pass->intent.operation,
                                      x.pass->intent.plan},
            {named("plan"), 1},
            asked.position,
            x.inputs->current_state.token,
            support.state,
            owner.who,
            {owner.who.principal_ref,
             identity("decision", installation, document.toStdString()),
             asked.reason,
             {"support-refund.request.v1", document}}};
        const auto wanted = expected.value_or(FinancialTimerProjection{{}, x.quote->time_debt_ms});
        std::optional<FinancialWorkReply> reply;
        const auto written = write_managed_receipt(
            s, input, [](const auto &, const auto *prior) { return !prior; },
            [&](const auto &work, auto receipt, qint64 ordinal, auto disposition) {
                if (ordinal != 1 || disposition != core::ReceiptDisposition::created)
                    return false;
                command.receipt = receipt;
                reply = stage_live_financial_refund(
                    work, command, std::get<FinancialEntitlement>(x.quote->proposal), caller,
                    caller);
                const auto *made = std::get_if<FinancialRefundRecord>(&reply->record);
                return reply->disposition == FinancialDisposition::applied && made &&
                       made->timer.has_value() == expected.has_value() &&
                       made->timer.value_or(wanted.timer) == wanted.timer &&
                       made->application.after.time_debt_ms == wanted.time_debt_ms &&
                       owner.still(work);
            });
        if (written.status != ManagedReceiptStatus::committed)
            return {};
        return reply;
    }
};

RefundReport report(const FinancialRefundRecord &r, Policy policy) {
    const auto &receipt = r.refund_receipt;
    return {receipt.id,
            r.command.audit.actor_ref.value(),
            r.command.audit.reason.value(),
            receipt.original_arrival.server_timestamp_utc_ms,
            r.payment_position,
            receipt.original_facts.money.value(),
            policy,
            requested(r.entitlement),
            r.timer,
            r.application.after.time_debt_ms};
}

// ---- One recorded refund again (#2029, part F1) ----

// The owner's report in this refund. After any sign of one everything has to be as Recording writes
// it. Without a sign the origin is unknown, whatever account the refund names.
std::optional<RefundHistory::Report> reported(const Owner &owner, const FinancialRefundRecord &r) {
    const auto &c = r.command;
    const auto &audit = c.audit;
    const auto &frame = audit.envelope.document;
    const auto &paid = c.correlation.value();
    const auto &own = r.refund_receipt;
    const auto sign = [](const std::string &text) {
        return text.starts_with("support-refund.") || text.ends_with("owner-report");
    };
    if (!frame.startsWith(QByteArray("\0\0\0\4SRQ1", 8)) &&
        std::ranges::none_of(std::array{c.operation.operation_scope, c.operation.operation_ref,
                                        c.financial_plan.plan_ref, paid.refund.identifier_namespace,
                                        paid.refund.opaque_id, paid.evidence_ref,
                                        audit.envelope.format_ref, audit.decision_ref.value_or(""),
                                        own.identity.identifier_namespace, own.identity.opaque_id,
                                        own.original_facts.event_type,
                                        own.original_arrival.connection_ref},
                             sign))
        return {};
    // Only the frame has the operation ID, the revision and the policy. Everything else in it is
    // compared by writing the whole request again.
    review_detail::Decode in(frame);
    std::string text;
    QByteArray id, revision;
    std::int64_t policy{};
    for (int i = 0; i < 3; ++i) // the tag and the money
        in.text(text);
    in.blob(id);
    in.text(text); // the reason
    in.blob(revision);
    for (int i = 0; i < 4; ++i) // the pair, the position and the policy
        in.i64(policy);
    in.end();
    Refund asked{{},
                 {paid.contribution, paid.payment.support_receipt},
                 own.original_facts.money.value(),
                 c.expected_payment_position,
                 {},
                 Policy(policy),
                 id.toStdString(),
                 audit.reason.value()};
    require(revision.size() == std::ssize(asked.expected_revision));
    std::ranges::copy(revision, asked.expected_revision.begin());
    const auto &installation = owner.who.installation_ref;
    const auto named = [&](std::string_view use) {
        return identity(use, installation, asked.operation_id);
    };
    const core::ReceiptFacts facts{"support.refund.owner-report", 1, {}, {}, {}, asked.money,
                                   paid.payment.payment,          {}};
    auto arrival = r.support_receipt.original_arrival;
    arrival.server_timestamp_utc_ms = own.original_arrival.server_timestamp_utc_ms;
    arrival.connection_ref = "owner-report";
    // The state after the refund keeps the clock that gave the receipt its time.
    const auto state = detail::clock_head::decode_sas1(r.application.after.envelope.document);
    require(state && state->clock.observed_utc_ms == arrival.server_timestamp_utc_ms &&
            operation(asked.operation_id) && reasoned(asked.reason) &&
            (asked.policy == Policy::StopAtZero || asked.policy == Policy::CarryTimeDebt) &&
            request(asked) == frame && audit.envelope.format_ref == "support-refund.request.v1" &&
            audit.decision_ref == identity("decision", installation, frame.toStdString()) &&
            c.principal.kind == ApplicationPrincipalKind::account &&
            c.principal.installation_ref == installation &&
            audit.actor_ref == c.principal.principal_ref &&
            c.operation.operation_scope == "support-refund.v1" &&
            c.operation.operation_ref == named("operation") &&
            c.financial_plan.plan_ref == named("plan") && c.financial_plan.revision == 1 &&
            paid.refund ==
                core::ReceiptLinkReference{"support-refund.report.v1", named("refund")} &&
            paid.evidence_ref == named("evidence") &&
            own.identity == core::ReceiptIdentity{paid.payment.origin, "support-refund.delivery.v1",
                                                  named("delivery")} &&
            own.original_facts == facts && own.original_arrival == arrival &&
            own.attempts.size() == 1 &&
            own.attempts[0] ==
                core::ReceiptAttempt{arrival, facts, core::ReceiptDisposition::created} &&
            std::ranges::all_of(r.application.effects, [&](const auto &effect) {
                return !effect.deficit_policy || effect.deficit_policy == asked.policy;
            }));
    using enum RefundHistory::Report::Actor;
    return RefundHistory::Report{owner.is(c.principal) ? you : another_owner, asked.reason,
                                 *asked.policy};
}
// The operation of the first such row. A longer reference than any valid one is cut and refused.
std::optional<ApplicationOperationKey> operation_of(const SqliteWorkSession &s, const QString &row,
                                                    const QList<QVariant> &values) {
    const auto rows = s.execute(
        {"SELECT substr(operation_scope,1,4097),substr(operation_ref,1,4097) FROM main." + row,
         values});
    if (rows.empty())
        return {};
    return {{financial_sql::reference(rows[0][0]), financial_sql::reference(rows[0][1])}};
}
// Does not walk the history. The lookup of the selected entry still reads the earlier progress of
// this tip.
RefundHistory history(const SqliteWorkSession &s, const Owner &owner, credit::Selector subject,
                      std::int64_t position) {
    using financial_sql::operation_values;
    const auto support = read_receipt(s, subject.receipt).value();
    const SqliteApplicationBundleStore bundles(s);
    const auto kind = ApplicationSubjectKind::contribution;
    auto claim = bundles.lookup_original_claim({kind, subject.receipt, subject.cid}).value();
    require(claim.kind == SqliteOriginalClaimKind::subject);
    Known x{{support.identity.origin, support.original_facts.payment_reference.value(),
             subject.receipt},
            std::move(claim.existing)};
    const auto &[original, plan] = std::tie(x.pass->intent.operation, x.pass->intent.plan);
    x.inputs = bundles.read_inputs(plan, kind).inputs;
    require(credited(s, owner.who.installation_ref, subject, {}, &x).tip.has_value());
    RefundHistory out{subject};
    if (!recorded(s, x.payment)) { // and no reversal of this pass says anything else
        const auto &state = x.inputs->current_contribution->contribution.state;
        require(!position && state.conditions.reversal == core::ContributionReversal::none);
        for (const auto *table : {"app_reversal_heads", "app_reversals", "financial_bases"})
            require(s.execute({QString("SELECT 1 FROM main.subathon_%1 WHERE original_scope=? AND "
                                       "original_operation=? LIMIT 1")
                                   .arg(table),
                               operation_values(original)})
                        .empty());
        return out;
    }
    const SqliteFinancialRefundStore store(s);
    const auto payment = financial_sql::payment_key(x.payment);
    const auto operation = operation_of(
        s,
        QString("subathon_financial_refunds WHERE payment=? ") +
            (position ? "AND position=?" : "ORDER BY position DESC LIMIT 1"),
        position ? QList<QVariant>{payment, qint64(position)} : QList<QVariant>{payment});
    const auto r = store.lookup(operation.value()).value();
    const auto &paid = r.command.correlation.value();
    const auto &own = r.refund_receipt;
    require((!position || r.payment_position == position) && r.command.receipt == own.id &&
            paid.payment == x.payment && paid.contribution == subject.cid &&
            operation_values(paid.original) == operation_values(original) &&
            paid.original_plan.plan_ref == plan.plan_ref &&
            paid.original_plan.revision == plan.revision);
    out.entry = RefundHistory::Entry{own.id,
                                     r.payment_position,
                                     own.original_arrival.server_timestamp_utc_ms,
                                     own.original_facts.money.value(),
                                     requested(r.entitlement),
                                     r.timer,
                                     r.application.after.time_debt_ms,
                                     reported(owner, r)};
    if (!r.hold)
        return out;
    const auto &hold = r.hold->locator.hold_ref;
    if (const auto closing = operation_of(s, "subathon_financial_resolutions WHERE hold_ref=?",
                                          {financial_sql::blob(hold)})) {
        const auto closure = store.lookup_resolution(*closing).value();
        require(closure.held.locator.hold_ref == hold && closure.closed.locator.hold_ref == hold &&
                operation_values(closure.held.refund_operation) == operation_values(*operation));
        out.resolution = {closure.timer, closure.after.time_debt_ms};
    }
    return out;
}
} // namespace

std::string body(const Page &page) {
    const auto tip = [](const Tip &t) {
        static constexpr const char *names[]{
            "evidence_review_required",  "settlement_review_required",
            "settlement_record_only",    "missing_rate",
            "valuation_unresolved",      "paused",
            "repeated_payment_reference"};
        std::string reasons;
        for (const auto reason : t.reasons)
            reasons += (reasons.empty() ? "" : ",") + quote(names[int(reason)]);
        const bool reported =
            t.settlement == core::UnresolvedSettlementReason::refund_coverage_unverified;
        return R"(,"tip":{"amount":)" + quote(t.money.original_decimal) + R"(,"currency":)" +
               quote(t.money.currency) + R"(,"settlement_reason":)" +
               quote(reported ? "refund_coverage_unverified" : "unclassified") + R"(,"reasons":[)" +
               reasons + "]}";
    };
    std::string out = R"({"items":[)";
    for (const auto &row : page.items) {
        static constexpr const char *kinds[]{"cheer", "gift_bundle", "new_subscription",
                                             "reported_resub", "tip"};
        if (&row != &page.items.front())
            out += ',';
        out += R"({"contribution_id":)" + number(row.subject.cid.value) + R"(,"receipt_id":)" +
               number(row.subject.receipt.value) + R"(,"kind":)" + quote(kinds[int(row.kind)]) +
               R"(,"amount":)" + (row.amount ? number(*row.amount) : "null") +
               R"(,"arrival_utc_ms":)" + number(row.arrival_utc_ms) + R"(,"supporter_name":)" +
               (row.supporter_name ? quote(*row.supporter_name) : "null") + R"(,"needs_resume":)" +
               (row.resume_unit ? "true" : "false") + R"(,"resume_unit":)" +
               (row.resume_unit ? quote(*row.resume_unit) : "null") +
               (row.automatic ? R"(,"automatic":true)" : "") +
               (row.tip ? tip(*row.tip) : std::string()) + '}';
    }
    return out + R"(],"next_after_receipt_id":)" + (page.next ? number(*page.next) : "null") + '}';
}

Result<Page> Service::list(const SessionLookupRequest &session,
                           std::optional<std::uint64_t> after) {
    if (after == 0u)
        return Failure::invalid;
    const auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    Page page;
    if (!owner.read([&](const auto &s) {
            page = held(s, *rules, owner.who.installation_ref, after.value_or(0));
        }))
        return owner.refused;
    return page;
}

Result<StopPage> Service::stopped(const SessionLookupRequest &session,
                                  std::optional<std::uint64_t> after) {
    if (after == 0u)
        return Failure::invalid;
    const auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    StopPage page;
    if (!owner.read([&](const auto &s) {
            const auto keys =
                s.execute({"SELECT contribution_id,receipt_id FROM main.subathon_rule_intake "
                           "INDEXED BY subathon_rule_intake_work "
                           "WHERE installation=? AND phase=2 AND receipt_id>? "
                           "ORDER BY receipt_id LIMIT ?",
                           {review_detail::bytes(owner.who.installation_ref),
                            encode_receipt_uint64(after.value_or(0)), qint64(page_rows + 1)}});
            std::vector<credit::Selector> subjects;
            for (const auto &key : keys.first(std::min<qsizetype>(keys.size(), page_rows)))
                subjects.push_back({decode_contribution_id(key[0].toByteArray()),
                                    {decode_receipt_uint64(key[1].toByteArray())}});
            page.stopped = rules->known_stops(s, owner.who.installation_ref, subjects);
            if (std::size_t(keys.size()) > page_rows)
                page.next = subjects.back().receipt.value;
        }))
        return owner.refused;
    return page;
}

Result<CreditedPage> Service::credited(const SessionLookupRequest &session,
                                       std::optional<std::uint64_t> after) {
    if (after == 0u)
        return Failure::invalid;
    auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    CreditedPage page;
    if (!owner.read([&](const auto &s) {
            page = review::credited(s, *rules, owner.who.installation_ref, after.value_or(0));
        }))
        return owner.refused;
    return page;
}

Result<RefundPreview> Service::refund_preview(const SessionLookupRequest &session,
                                              credit::Selector subject,
                                              const core::ReceiptMoney &money) {
    if (!refundable(subject, money))
        return Failure::invalid;
    const auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    RefundPreview out;
    if (!owner.read([&](const auto &s) {
            const bool fits = commandable(s);
            out = selected(s, *rules, owner, subject, money).shown;
            if (!fits && !out.refusal)
                out = {out.position,
                       out.accepted_money,
                       out.remaining_money,
                       {},
                       FinancialQuoteRefusal::resource_limit};
        }))
        return owner.refused;
    return out;
}

Result<RefundReport> Service::refund(const Refund &asked) {
    if (!refundable(asked.subject, asked.money) || asked.position < 0 ||
        (asked.policy != Policy::StopAtZero && asked.policy != Policy::CarryTimeDebt) ||
        !operation(asked.operation_id) || !reasoned(asked.reason) ||
        !review_detail::utf8(asked.reason))
        return Failure::invalid;
    auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, asked.session);
    bool conflict = false;
    // No handler: every failure leaves this work, and only the writer's report decides the answer.
    const auto work = ports_.writer.run_idle_owner_work([&](const auto &context) -> QVariant {
        const auto s = context.begin();
        std::optional<FinancialWorkReply> reply;
        if (owner.now(s).access == Access::permit) {
            const bool fits = commandable(s);
            Recording one{s, *rules, owner, asked};
            if (const auto old = SqliteFinancialRefundStore(s).lookup(one.operation))
                reply = one.repeat(*old);
            else if (fits)
                reply = one.record();
            else
                one.conflict = owner.still(s); // the next preview says resource_limit
            conflict = one.conflict;
        }
        if (reply)
            return QVariant::fromValue(std::move(*reply));
        (void)s.cleanup();
        return {};
    });
    const auto broken = rules->broken(work);
    const auto reply = acknowledged_financial_reply(work);
    const bool repeated = reply && reply->disposition == FinancialDisposition::existing;
    if (work.transaction == TransactionOutcome::committed && !repeated &&
        !rules->reread(ports_.reader))
        return Failure::unavailable;
    if (broken == credit::DecisionStatus::uncertain)
        return Failure::outcome_unknown;
    if (!reply)
        return conflict ? Failure::conflict : owner.refused;
    return report(std::get<FinancialRefundRecord>(reply->record), *asked.policy);
}

Result<RefundHistory> Service::refund_history(const SessionLookupRequest &session,
                                              credit::Selector subject, std::int64_t position) {
    if (!subject.receipt.value || position < 0)
        return Failure::invalid;
    if (!host(ports_))
        return Failure::unavailable;
    Owner owner(ports_, session);
    RefundHistory out{};
    if (!owner.read([&](const auto &s) { out = history(s, owner, subject, position); }))
        return owner.refused;
    return out;
}

Result<credit::Preview> Service::preview(const SessionLookupRequest &session,
                                         credit::Selector subject, credit::Intent intent,
                                         credit::Settle settle) {
    if (!subject.receipt.value || !chosen(intent, settle))
        return Failure::invalid;
    auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    if (!owner.read([](const auto &) {}))
        return owner.refused;
    auto view = rules->preview_review({owner.who, subject, intent, {}, settle}, session, &owner);
    using enum credit::Status;
    if (view.status == inert || view.status == denied || view.status == unavailable)
        return owner.refused;
    return view;
}

Result<std::vector<credit::Preview>> Service::previews(const SessionLookupRequest &session,
                                                       std::vector<credit::Request> asked) {
    bool valid = !asked.empty() && asked.size() <= 5;
    std::uint64_t last = 0;
    for (const auto &[account, subject, intent, previous, settle] : asked) {
        valid = valid && subject.receipt.value > last && chosen(intent, settle);
        last = subject.receipt.value;
    }
    if (!valid)
        return Failure::invalid;
    auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    std::vector<credit::Preview> views;
    const auto preview = [&](const SqliteWorkSession &s) {
        for (auto &one : asked)
            one.account = owner.who;
        views = rules->preview_reviews(s, asked, session, &owner);
    };
    if (!owner.read(preview, true))
        return owner.refused;
    return views;
}

void Service::decide(const Decide &asked, std::function<void(Result<Decided>)> done) {
    if (!done)
        done = [](const auto &) {};
    if (!asked.subject.receipt.value || !operation(asked.operation_id) || !reasoned(asked.reason) ||
        !review_detail::utf8(asked.reason) || !chosen(asked.intent, asked.settle))
        return done(Failure::invalid);
    auto *rules = host(ports_);
    if (!rules)
        return done(Failure::unavailable);
    Owner owner(ports_, asked.session);
    if (!owner.read([](const auto &) {}))
        return done(owner.refused);
    const auto id = hex(asked.operation_id);
    bool credited = false;
    const auto reply =
        rules->decide_review({owner.who, asked.subject, asked.intent, asked.expected_revision, id,
                              id, asked.reason, asked.settle},
                             asked.session, &owner, &credited);
    auto result = answer(reply, owner.refused);
    if (credited && !rules->reread(ports_.reader))
        result = Failure::unavailable;
    done(std::move(result));
}

Result<Resumed> Service::resume(const SessionLookupRequest &session, credit::Selector subject,
                                const std::string &unit, const std::string &operation_id) {
    if (!subject.receipt.value || !numbered(unit) || !operation(operation_id))
        return Failure::invalid;
    auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    if (!owner.read([](const auto &) {}))
        return owner.refused;
    const auto reply =
        rules->resume_owned({owner.who, subject, unit, hex(operation_id)}, session, &owner);
    using enum credit::ResumeStatus;
    switch (reply.status) {
    case resumed:
    case repeated:
        return Resumed{};
    case wrong_target:
        return Failure::conflict;
    case denied:
    case unavailable:
        return owner.refused;
    case uncertain:
        return Failure::outcome_unknown;
    default:
        return Failure::unavailable;
    }
}
} // namespace subathon::server::program::review
