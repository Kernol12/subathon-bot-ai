// SPDX-License-Identifier: GPL-3.0-or-later
#include "review_service.hpp"

#include "contribution_review_wire.hpp"
#include "json_text.hpp"
#include "review_bounds.hpp"
#include "rule_intake_p.hpp"
#include "setup_status.hpp"
#include "sqlite_financial_values.hpp"
#include "tip_comparison_rates.hpp"
#include <sodium.h>
#include <subathon/server/combined_permissions.hpp>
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

// The signed-in owner of one call. Every check reads session, account and permission graph again
// on the borrowed session. The owner may see and decide every held contribution (board.315 A1), so
// the facts of a check change nothing.
class Owner final : public credit::Reviewer {
  public:
    Owner(const Ports &ports, const SessionLookupRequest &proof) : ports_(ports), proof_(proof) {}
    credit::Decision now(const SqliteWorkSession &s) {
        refused = Failure::unavailable;
        AccountSessionReadScope scope;
        randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
        SqliteAccountSessionUnit accounts(s, scope);
        std::string revision;
        const auto access = milestone::authorize(
            ports_.current(), proof_, accounts, ports_.clock,
            [&](const ResolvedAccountSession &actor) {
                const auto trust = combined_permission_graph_trust();
                const auto read =
                    SqlitePermissionGraphUnit(s, actor.installation_ref, trust).load();
                const auto *graph = std::get_if<StoredPermissionGraph>(&read);
                const auto owner = setup::owner(graph, actor.account_ref);
                if (owner == milestone::Access::permit) {
                    who = {ApplicationPrincipalKind::account, actor.installation_ref,
                           actor.account_ref};
                    revision = std::to_string(graph->revision);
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
    // One read, only for an answer that this owner may have, ended by its rollback. Else `refused`.
    bool read(const std::function<void(const SqliteWorkSession &)> &body) {
        bool answered = false;
        const auto work = ports_.writer.run_idle_owner_work([&](const auto &context) -> QVariant {
            const auto s = context.begin();
            try {
                if (now(s).access == Access::permit) {
                    body(s);
                    answered = now(s).access == Access::permit;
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
    Failure refused{Failure::unavailable}; // of the last check, unavailable after a permit

  private:
    credit::Decision same(const SqliteWorkSession &s, const ApplicationPrincipalBinding &asked) {
        const auto decision = now(s);
        return asked.kind == who.kind && asked.installation_ref == who.installation_ref &&
                       asked.principal_ref == who.principal_ref
                   ? decision
                   : credit::Decision{};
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
    using enum FinancialPreviewStatus;
    if (out.all.status == determined ||
        (out.all.status == choice_required && (out.all.stop || out.all.carry)))
        out.offer = std::move(quote.money);
    out.balance = std::move(quote.balance);
    return out;
}

// One credited original. Everything that the store says about it has to agree.
CreditedRow credited(const SqliteWorkSession &s, const std::string &installation,
                     credit::Selector subject, const std::optional<core::TimerState> &observed) {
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
    const auto claim =
        bundles.lookup_original_claim({Subject::contribution, subject.receipt, subject.cid});
    require(claim && claim->kind == SqliteOriginalClaimKind::subject);
    const auto &pass = claim->existing;
    const auto &operation = pass.intent.operation;
    require(pass.intent.receipt_id == subject.receipt &&
            operation.operation_scope == installation &&
            pass.intent.plan.plan_ref == "rule-chain.plan:" + operation.operation_ref);
    const auto read = bundles.read_inputs(pass.intent.plan, Subject::contribution);
    require(read.inputs && read.inputs->current_contribution);
    const auto &[contribution, anchor] = *read.inputs->current_contribution;
    const auto &plan = read.inputs->selected_plan.captured;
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
