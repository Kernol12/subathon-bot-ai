// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "contribution_review_journal.hpp"
#include "rule_chain_codec.hpp"
#include "rule_chain_keys.hpp"
#include "rule_intake_p.hpp"
#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/reviewed_credit.hpp>
#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>

// #1610, #1611, #1619. The requests and the stored record of reviewed_credit.hpp: pure #197 codecs
// and one bounded reader. Everything here throws on data that the format does not allow and
// repairs nothing.
namespace subathon::server::reviewed_credit {
namespace rd = review_detail;

inline ApplicationOperationKey record_key(const DecisionRequest &q) {
    return {"review", "reviewed-credit:" + q.work_ref};
}
inline QList<QVariant> record_args(const DecisionRequest &q) {
    return rd::key_args(q.account, record_key(q));
}

// One text of a decision or a Resume, before it is copied: first its size, then its characters.
inline bool complete(std::string_view text, std::size_t limit = 4096) {
    return !text.empty() && text.size() <= limit && rd::utf8(text);
}
inline bool complete(const ApplicationPrincipalBinding &who) {
    return complete(who.installation_ref) && complete(who.principal_ref);
}
// Every text of a decision. request_document then checks the exact sums.
inline bool complete(const DecisionRequest &q) {
    return complete(q.account) && complete(q.work_ref, 226) && complete(q.decision_ref) &&
           complete(q.reason, rd::entry_limit);
}

// SRW1. The canonical bytes of a request, also its equality except for `settle`, which it leaves
// out: the choices of a stored Accept follow from stored facts (see chosen).
inline QByteArray request_document(const DecisionRequest &q) {
    rd::require(!q.work_ref.empty() && q.account.kind == ApplicationPrincipalKind::account &&
                (q.intent == Intent::accept || q.intent == Intent::reject));
    ReviewCommand command{record_key(q), q.account, q.account.principal_ref, {}};
    auto &entry = command.entries.emplace_back();
    entry.intent.selector = {q.subject.cid, q.subject.receipt};
    entry.intent.verb = q.intent == Intent::accept ? ReviewVerb::accept : ReviewVerb::reject;
    entry.basis =
        "SRP1" + QByteArray(reinterpret_cast<const char *>(q.basis.data()), q.basis.size());
    entry.decision_ref = q.decision_ref;
    entry.reason = q.reason;
    return rd::manifest(command);
}

// The facts that both final records share. `live` is the head token before the decision.
inline rd::StoredOutcome outcome(const DecisionRequest &q, ReviewStatus status,
                                 const std::string &live) {
    rd::StoredOutcome out;
    out.outcome = {status, ReviewOutcomeFacts{}};
    out.outcome.facts->verified = {q.subject.cid, q.subject.receipt};
    out.decision_ref = q.decision_ref;
    out.plan = rule_intake::plan(q.subject.receipt);
    out.original_revision = out.selected_revision = 1;
    out.live = live;
    return out;
}
// SRO1 of an Accept that was credited as `unit`. The link names the same operation. `rate`: with a
// rate choice, recorded or by hand, so the plan that it selected is revision 2 (#1576, #1967).
inline ApplicationOperationKey credit_key(const DecisionRequest &q, const std::string &unit) {
    return {q.account.installation_ref,
            rule_chain_state::keys::operation(rule_intake::root(q.subject.receipt), unit)};
}
inline QByteArray applied_document(const DecisionRequest &q, const std::string &live,
                                   const std::string &unit, bool rate) {
    auto out = outcome(q, ReviewStatus::applied, live);
    out.selected_revision = rate ? 2 : 1;
    out.outcome.facts->bundle = credit_key(q, unit);
    auto document = rd::outcome_doc(out);
    rd::require(document.size() <= rd::entry_limit);
    return document;
}
// SRO1 of a Reject. `blockers` ascend and leave out the review itself.
inline QByteArray rejected_document(const DecisionRequest &q, const std::string &live,
                                    std::vector<core::ContributionBlocker> blockers,
                                    std::vector<ApplicationHoldVersionLocator> holds) {
    using enum core::ContributionBlocker;
    for (auto blocker : blockers)
        rd::require(blocker < review_pending || blocker > already_applied);
    auto out = outcome(q, ReviewStatus::rejected, live);
    out.outcome.facts->blockers = std::move(blockers);
    out.active = std::move(holds);
    return rd::outcome_doc(out);
}

struct Record {
    QByteArray request;
    StoredDecision decision;
    Settle settle; // Of an Applied.
};

// Whether the pass keeps exactly these effects: the same count and order, and in each action what
// ServerFileRuleActions observed when it made the effect.
inline bool matches(const rule_chain_state::codec::PassDocument &document,
                    const RecordedApplicationBundle &record) {
    std::size_t n = 0;
    auto main = record.advanced_before.timer.main_remaining_ms;
    for (const auto &rule : document.pass.rules)
        for (const auto &accepted : rule.accepted) {
            const auto *seen = std::get_if<core::RuleEffectObservation>(&accepted.observed);
            if (!seen || n == record.effects.size())
                return false;
            const auto &effect = record.effects[n++];
            const auto &parts = effect.components;
            if (seen->effect_ref != accepted.key.action_ref + "#" + std::to_string(n) ||
                effect.request_ordinal != std::int64_t(n))
                return false;
            if (const auto *time = std::get_if<core::RuleTimeObservation>(&seen->change)) {
                if (effect.unit != core::RequestedUnit::milliseconds || parts.size() != 3 ||
                    __builtin_add_overflow(main, parts[0].units, &main) ||
                    *time != core::RuleTimeObservation{effect.requested_units, parts[0].units,
                                                       parts[1].units, parts[2].units, main})
                    return false;
                continue;
            }
            const auto *points = std::get_if<core::RuleQuantityObservation>(&seen->change);
            const auto &exact = effect.exact_requested_units;
            if (!points || effect.unit != core::RequestedUnit::micro_points || parts.size() != 1 ||
                points->unit != "micro_points" ||
                points->requested.numerator != boost::multiprecision::numerator(exact).str() ||
                points->requested.denominator != boost::multiprecision::denominator(exact).str() ||
                points->actual.numerator != std::to_string(parts[0].units) ||
                points->actual.denominator != "1")
                return false;
        }
    return document.suppressions.empty() && n == record.effects.size();
}

// The stored credit of an Applied, after its whole history: contribution, custody, original plan,
// root, capture, event, attempts, unit, claim, operation, chain plan, audit and pass. The bundle
// store may end the transaction on a contradiction. The query also bounds every document of the
// chain, because the caller then lets the rule host replay it (stored_answer). `rate` gets whether
// the record names revision 2 of the original plan.
inline RecordedApplicationBundle credited(const SqliteWorkSession &s, const DecisionRequest &q,
                                          const ApplicationOperationKey &link,
                                          const QByteArray &stored, bool &rate) {
    const auto id = q.subject.receipt;
    const auto &installation = q.account.installation_ref;
    const auto root = rule_intake::root(id);
    const rule_chain_state::ChainStoreLimits limits;
    const auto rows = s.execute(
        {"SELECT CASE WHEN length(u.unit_ref)<=11 THEN u.unit_ref END,"
         "(SELECT count(*) FROM main.subathon_rule_chain_attempts x "
         "WHERE x.installation_ref=h.installation_ref AND x.root_ref=h.root_ref),"
         "(SELECT count(*) FROM main.subathon_rule_chain_closures x "
         "WHERE x.installation_ref=h.installation_ref AND x.root_ref=h.root_ref "
         "AND x.kind IN (0,1)),"
         "CASE WHEN typeof(u.pass_document)='blob' AND length(u.pass_document)<=? "
         "THEN u.pass_document END FROM main.subathon_contributions c "
         "JOIN main.subathon_rule_intake r "
         "ON r.contribution_id=c.contribution_id AND r.receipt_id=c.original_receipt_id "
         "JOIN main.subathon_intake_entries e "
         "USING(receipt_id,attempt_ordinal,installation,contribution_id) "
         "JOIN main.subathon_plan_headers p "
         "ON p.receipt_id=r.receipt_id AND p.contribution_id=c.contribution_id "
         "JOIN main.subathon_plan_revisions v ON v.plan_ref=p.plan_ref "
         "AND v.revision=X'0000000000000001' AND v.parent_revision IS NULL "
         "JOIN main.subathon_rule_chain_roots h ON h.installation_ref=r.installation "
         "AND h.root_ref=? AND h.normalized_occurrence_ref=h.root_ref AND h.admission_ref=? "
         "JOIN main.subathon_rule_chain_events n USING(installation_ref,root_ref) "
         "JOIN main.subathon_rule_chain_captures k ON k.installation_ref=n.installation_ref "
         "AND k.root_ref=n.root_ref AND k.capture_ref=n.capture_ref "
         "JOIN main.subathon_rule_chain_configurations g "
         "ON g.installation_ref=k.installation_ref AND g.configuration_ref=k.configuration_ref "
         "JOIN main.subathon_rule_chain_units u USING(installation_ref,root_ref,unit_ref) "
         "JOIN main.subathon_rule_chain_attempts a USING(installation_ref,root_ref,unit_ref) "
         "WHERE c.contribution_id=? AND c.original_receipt_id=? AND c.review=2 "
         "AND c.application=1 AND r.installation=? AND r.phase=4 AND e.phase=3 AND p.plan_ref=? "
         "AND h.first_unit_ref=u.unit_ref AND n.event_ref=h.root_ref AND n.ordinal=0 "
         "AND n.depth=0 AND n.parent_ref IS NULL AND n.cause_kind IS NULL "
         "AND n.receipt_id=r.receipt_id AND k.capture_ref=? AND u.sequence=0 AND u.purpose=0 "
         "AND u.anchor_ref=h.root_ref AND u.receipt_id=r.receipt_id AND u.pass_format=? "
         "AND typeof(k.document)='blob' AND length(k.document)<=? "
         "AND typeof(g.document)='blob' AND length(g.document)<=? "
         "AND (SELECT count(*) FROM main.subathon_rule_chain_captures x "
         "WHERE x.installation_ref=h.installation_ref AND x.root_ref=h.root_ref)=1 "
         "AND (SELECT count(*) FROM main.subathon_rule_chain_units x "
         "WHERE x.installation_ref=h.installation_ref AND x.root_ref=h.root_ref)=1 "
         "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_attempts x "
         "WHERE x.installation_ref=h.installation_ref AND x.root_ref=h.root_ref "
         "AND (x.purpose IS NOT 0 OR x.anchor_ref IS NOT h.root_ref OR x.receipt_id IS NOT "
         "r.receipt_id OR x.normalized_occurrence_ref IS NOT h.root_ref)) "
         "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_closures x "
         "LEFT JOIN main.subathon_rule_chain_attempts y USING(installation_ref,root_ref,unit_ref) "
         "WHERE x.installation_ref=h.installation_ref AND x.root_ref=h.root_ref "
         "AND y.unit_ref IS NULL) "
         "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_closures x WHERE "
         "x.installation_ref=h.installation_ref "
         "AND x.root_ref=h.root_ref AND x.unit_ref=u.unit_ref) AND (SELECT count(*) FROM "
         "main.subathon_rule_chain_events x WHERE x.installation_ref=h.installation_ref "
         "AND x.root_ref=h.root_ref)=1 AND (SELECT count(*) FROM main.subathon_app_operations o "
         "WHERE o.operation_kind=0 AND o.receipt_id=r.receipt_id)=1 AND (SELECT count(*) FROM "
         "main.subathon_app_claims m WHERE (m.subject_kind,m.subject_id) IN "
         "(VALUES(0,c.contribution_id),(1,c.original_receipt_id)))=1 LIMIT 2",
         {qint64(limits.pass_bytes), rd::bytes(root),
          rd::bytes("rule-chain.admission:" + std::to_string(id.value)),
          rd::id(q.subject.cid.value), rd::id(id.value), rd::bytes(installation),
          rd::bytes(rule_intake::plan(id)), QByteArray("C:root"),
          qint64(rule_chain_state::codec::pass_format), qint64(limits.capture_bytes),
          qint64(limits.configuration_bytes)}});
    rd::require(rows.size() == 1 && !rows[0][3].isNull());
    const auto unit = "U" + std::to_string(rows[0][1].toLongLong());
    using connector_intake::owner::Credit;
    const auto claim = SqliteApplicationBundleStore(s).lookup_original_claim(
        {ApplicationSubjectKind::contribution, id, q.subject.cid});
    rd::require(
        rows[0][0] == rd::bytes(unit) && rows[0][2].toLongLong() == rows[0][1].toLongLong() - 1 &&
        rd::same(credit_key(q, unit), link) && claim &&
        rd::same(claim->existing.intent.operation, link) &&
        claim->existing.intent.plan.revision == 1 &&
        connector_intake::owner::credit_for(s, id, rd::bytes(installation)) == Credit::committed);
    const auto &record = claim->existing;
    const auto &audit = record.audit;
    const auto &live = record.intent.expected_state_token;
    rate = applied_document(q, live, unit, true) == stored;
    rd::require(!audit.actor_ref && !audit.decision_ref && !audit.reason &&
                audit.envelope.format_ref == "rule-chain.unit-audit.v1" &&
                audit.envelope.document.isEmpty() &&
                (rate || applied_document(q, live, unit, false) == stored) &&
                matches(rule_chain_state::codec::decode_pass(rows[0][3].toByteArray()), record));
    return record;
}

// #1576: gives `state` the value of an Accept with a rate choice. Damaged unless plan 2 is plan 1
// with the value of the credit and the audit of this decision, unless plan 1 waited for a rate as
// the receipt observed it, and unless the contribution and the credited capture have the same value
// and rates. #1967: for a rate entered by hand, unless its evidence names this decision and the
// capture says so. Gives that rate as it was entered, or none for the recorded one.
inline std::optional<Entered> revalued(const SqliteWorkSession &s, const DecisionRequest &q,
                                       const RecordedApplicationBundle &credit,
                                       const core::CapturedPlanRevision &first,
                                       const rule_chain_state::codec::CaptureDocument &root,
                                       core::ContributionState &state) {
    const SqliteApplicationPlanStore plans(s);
    const auto ref = rule_intake::plan(q.subject.receipt);
    const auto second = plans.find_revision(ref, 2),
               chain = plans.find_revision(credit.intent.plan.plan_ref, 1);
    rd::require(second && chain);
    const auto &value = chain->revision.captured.valuation;
    const auto expected = rule_intake::valued(
        first, value,
        {core::OverrideAuthority::authorized, q.account.principal_ref, q.reason, q.decision_ref});
    rd::require(expected && second->revision == *expected && rule_intake::resolve(state, value));
    const auto &exact = value.exact->data();
    const auto *basis = std::get_if<core::SnapshotValuationBasis>(&exact.basis);
    const auto *manual = std::get_if<core::ManualValuationBasis>(&exact.basis);
    const auto &rates = root.arrival_rates;
    rd::require(manual ? root.by_hand && !rates && manual->decision_ref == q.decision_ref &&
                             manual->actor_ref == q.account.principal_ref &&
                             manual->reason == q.reason && !manual->recorded_at_utc_ms &&
                             exact.resolution_ref == rule_intake::manual(q.subject.receipt)
                       : basis && rates && !root.by_hand &&
                             core::encode_valuation_snapshot(basis->snapshot).document ==
                                 core::encode_valuation_snapshot(*rates).document);
    rd::require(
        s.execute(
            {"SELECT c.monetary=1 AND c.missing_rate=0 AND c.original_decimal=? AND c.currency=? "
             "AND c.resolution_ref=? AND h.head_revision=X'0000000000000002' AND "
             "o.support_monetary=1 AND o.support_missing_rate=? AND "
             "o.support_original_decimal=c.original_decimal AND o.support_currency=c.currency AND "
             "o.support_resolution_ref IS NULL FROM main.subathon_contributions c "
             "JOIN main.subathon_contribution_observations o ON o.receipt_id=c.original_receipt_id "
             "AND o.contribution_id=c.contribution_id "
             "JOIN main.subathon_plan_headers h ON h.plan_ref=? WHERE c.contribution_id=?",
             {rd::bytes(exact.original_money.original_decimal),
              rd::bytes(exact.original_money.currency), rd::bytes(exact.resolution_ref),
              int(first.captured.contribution_state.conditions.valuation.missing_rate),
              rd::bytes(ref), rd::id(q.subject.cid.value)}}) == SqlRows{{1}});
    if (!manual)
        return {};
    return Entered{manual->entered_from_currency == exact.comparison_currency,
                   manual->original_decimal};
}

// The choices that the Accept of a credited original had, from plan 1 of its receipt. Damaged
// unless the credit, the current settlement, the retained arrival and the credited capture agree
// with them. `rate` is from its record.
inline Settle chosen(const SqliteWorkSession &s, const DecisionRequest &q,
                     const RecordedApplicationBundle &credit, bool rate) {
    const auto id = q.subject.receipt;
    const auto original = SqliteApplicationPlanStore(s).find_revision(rule_intake::plan(id), 1);
    rd::require(original && credit.contribution);
    const auto &captured = original->revision.captured;
    const bool tip = captured.event.identity.origin.provider == streamelements_intake::provider;
    auto state = captured.contribution_state;
    auto &review = state.conditions.review;
    auto &gate = state.conditions.settlement_admission;
    const auto rows = s.execute(
        {"SELECT e.provider=?,c.settlement,t.policy,t.reason,CASE WHEN t.decision_choice IS NULL "
         "AND t.decision_ref IS NULL AND t.decision_actor_ref IS NULL THEN 0 WHEN "
         "t.decision_choice=1 AND t.decision_ref=? AND t.decision_actor_ref=? THEN 1 END,"
         "t.policy_ref=?,(SELECT k.document FROM main.subathon_rule_chain_captures k WHERE "
         "k.installation_ref=? AND k.root_ref=? AND length(k.document)<=?) "
         "FROM main.subathon_contributions c JOIN main.subathon_intake_entries e "
         "ON e.contribution_id=c.contribution_id AND e.receipt_id=c.original_receipt_id "
         "LEFT JOIN main.subathon_contribution_settlements t "
         "ON t.contribution_id=c.contribution_id WHERE c.contribution_id=? LIMIT 2",
         {rd::bytes(std::string(streamelements_intake::provider)), rd::bytes(q.decision_ref),
          rd::bytes(q.account.principal_ref), rd::bytes(gate.policy_ref),
          rd::bytes(q.account.installation_ref), rd::bytes(rule_intake::root(id)),
          qint64(rule_chain_state::ChainStoreLimits{}.capture_bytes),
          rd::id(q.subject.cid.value)}});
    rd::require(rows.size() == 1 && rows[0][0] == int(tip));
    if (!tip) {
        rd::require(rows[0][4] == 0 && !rate);
        return {};
    }
    const auto root = rule_chain_state::codec::decode_capture(rows[0][6].toByteArray());
    std::optional<Entered> manual;
    if (rate)
        manual = revalued(s, q, credit, original->revision, root, state);
    const bool paused = review == core::ContributionReview::pending,
               completion = gate.policy == core::SettlementPolicy::require_settlement_review;
    rd::require((paused || review == core::ContributionReview::not_required) &&
                !gate.review_decision);
    review = core::ContributionReview::accepted;
    if (completion)
        gate.review_decision = {core::SettlementReviewChoice::accept_labelled_completion,
                                q.decision_ref, q.account.principal_ref};
    rd::require(core::assess_contribution_eligibility(state).blockers.empty() &&
                credit.contribution->before == state &&
                rows[0].first(6) == SqlRow{1, int(state.conditions.settlement), int(gate.policy),
                                           int(gate.reason), int(completion), 1});
    // The one limit of the store is that of the linked rules, as in rule_intake_handover.cpp.
    const auto kept = SqliteRetainedContextStore(s, {4096, rule_configuration_document_limit()})
                          .find({RetainedKind::arrival_context, rule_intake::context(id)});
    rd::require(kept && kept->document.size() >= 4 && kept->document.size() <= 4100 &&
                kept->document.startsWith("RI1") && kept->document[3] == char(paused));
    rd::require(std::ranges::any_of(root.facts, [&](const auto &fact) {
        const auto *flag = std::get_if<core::RuleFlag>(&fact);
        return flag && flag->field == core::RuleFlagField::paused && flag->value == paused;
    }));
    return {paused, completion, rate && !manual, manual};
}

// The record of the asked key. Empty only when the key is free. SQLite copies no cell above
// its limit. Both documents must equal the bytes that this format writes for their own facts.
inline std::optional<Record> find_record(const SqliteWorkSession &s, const DecisionRequest &asked) {
    const auto rows = s.execute(
        {QString("SELECT w.entry_count,w.next_ordinal,e.ordinal,e.status,e.decision_kind,"
                 "e.application_scope IS NULL AND e.application_ref IS NULL,e.contribution_id,"
                 "e.receipt_id,CASE WHEN typeof(w.manifest)='blob' AND length(w.manifest)<=65536 "
                 "THEN w.manifest END,CASE WHEN typeof(e.outcome)='blob' AND "
                 "length(e.outcome)<=61440 THEN e.outcome END,"
                 "CASE WHEN length(e.application_scope)<=4096 THEN e.application_scope END,"
                 "CASE WHEN length(e.application_ref)=64 THEN e.application_ref END "
                 "FROM main.subathon_review_work w "
                 "LEFT JOIN main.subathon_review_entries e "
                 "USING(installation_ref,work_scope,work_ref) WHERE ") +
             rd::key_where + " LIMIT 2",
         record_args(asked)});
    if (rows.empty())
        return {};
    rd::require(rows.size() == 1);
    const bool applied = rows[0].first(6) == SqlRow{1, 2, 1, 1, 1, 0};
    rd::require(applied || rows[0].first(6) == SqlRow{1, 2, 1, 2, 2, 1});
    const auto document = rows[0][8].toByteArray(), stored = rows[0][9].toByteArray();
    const auto command = rd::decode_manifest(document);
    const auto &entry = command.entries.front();
    DecisionRequest q{command.principal,
                      {entry.intent.selector.cid, entry.intent.selector.receipt},
                      applied ? Intent::accept : Intent::reject,
                      {},
                      asked.work_ref,
                      entry.decision_ref,
                      entry.reason};
    rd::require(std::size_t(entry.basis.size()) == 4 + q.basis.size());
    std::copy(entry.basis.begin() + 4, entry.basis.end(), q.basis.begin());
    rd::require(request_document(q) == document &&
                q.account.installation_ref == asked.account.installation_ref);

    const auto cid = rd::id(q.subject.cid.value), receipt = rd::id(q.subject.receipt.value);
    // The unique index of each decision kind does not exclude the opposite decision. Two entries
    // with a decision are enough to refuse, so no more are counted.
    rd::require(rows[0][6] == cid && rows[0][7] == receipt &&
                s.execute({"SELECT count(*) FROM (SELECT 1 FROM main.subathon_review_entries "
                           "WHERE contribution_id=? AND decision_kind IS NOT NULL LIMIT 2)",
                           {cid}}) == SqlRows{{1}});
    Record record{
        document, {q.subject, q.intent, q.account.principal_ref, q.decision_ref, q.reason, {}}, {}};
    if (applied) {
        rd::require(complete(q.account) && complete(q.decision_ref) &&
                    complete(q.reason, rd::entry_limit));
        bool rate = false;
        auto credit = credited(
            s, q,
            {rows[0][10].toByteArray().toStdString(), rows[0][11].toByteArray().toStdString()},
            stored, rate);
        record.settle = chosen(s, q, credit, rate);
        record.decision.effects = std::move(credit.effects);
        return record;
    }
    const auto outcome = rd::parse_outcome(stored);
    rd::require(rejected_document(q, outcome.live, outcome.outcome.facts->blockers,
                                  outcome.active) == stored);
    // Keyed reads only. The bundle store would end this transaction on a contradictory claim.
    const auto pair = s.execute(
        {"SELECT 1 FROM main.subathon_contributions c JOIN main.subathon_rule_intake r "
         "ON r.contribution_id=c.contribution_id AND r.receipt_id=c.original_receipt_id "
         "JOIN main.subathon_intake_entries e "
         "USING(receipt_id,attempt_ordinal,installation,contribution_id) "
         "JOIN main.subathon_plan_headers p "
         "ON p.receipt_id=r.receipt_id AND p.contribution_id=c.contribution_id "
         "JOIN main.subathon_plan_revisions v ON v.plan_ref=p.plan_ref "
         "AND v.revision=X'0000000000000001' AND v.parent_revision IS NULL "
         "WHERE c.contribution_id=? AND c.original_receipt_id=? AND c.review=3 "
         "AND c.application=0 AND c.reversal=0 AND r.installation=? AND r.phase=3 AND e.phase=3 "
         "AND p.plan_ref=? AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u "
         "WHERE u.receipt_id=c.original_receipt_id) AND NOT EXISTS(SELECT 1 FROM "
         "main.subathon_app_operations o WHERE o.operation_kind IN (0,1) "
         "AND o.receipt_id=c.original_receipt_id) AND NOT EXISTS(SELECT 1 FROM "
         "main.subathon_app_claims m WHERE (m.subject_kind,m.subject_id) IN "
         "(VALUES(0,c.contribution_id),(1,c.original_receipt_id)))",
         {cid, receipt, rd::bytes(q.account.installation_ref),
          rd::bytes(rule_intake::plan(q.subject.receipt))}});
    rd::require(pair.size() == 1);
    return record;
}
} // namespace subathon::server::reviewed_credit
