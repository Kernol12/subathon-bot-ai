// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "contribution_review_journal.hpp"
#include "rule_intake_p.hpp"
#include <subathon/server/reviewed_credit.hpp>

// #1610, #1611. The requests and the stored record of reviewed_credit.hpp: pure #197 codecs and
// one bounded reader. Everything here throws on data that the format does not allow and repairs
// nothing. Only a Reject is stored until #1619.
namespace subathon::server::reviewed_credit {
namespace rd = review_detail;

inline ApplicationOperationKey record_key(const DecisionRequest &q) {
    return {"review", "reviewed-credit:" + q.work_ref};
}
inline QList<QVariant> record_args(const DecisionRequest &q) {
    return rd::key_args(q.account, record_key(q));
}

// One text of an Accept or a Resume, before it is copied. The shared codec keeps a character
// that is cut off at the end (#1614), so the stateless decoder checks these texts itself.
inline bool complete(std::string_view text, std::size_t limit = 4096) {
    if (text.empty() || text.size() > limit)
        return false;
    QStringDecoder decode(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    (void)QString(decode(QByteArrayView(text.data(), qsizetype(text.size()))));
    return !decode.hasError();
}
inline bool complete(const ApplicationPrincipalBinding &who) {
    return complete(who.installation_ref) && complete(who.principal_ref);
}

// SRW1. The canonical bytes of a whole request, also its equality.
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

// SRO1 of a Reject. `blockers` ascend and leave out the review itself.
inline QByteArray rejected_document(const DecisionRequest &q, const std::string &live,
                                    std::vector<core::ContributionBlocker> blockers,
                                    std::vector<ApplicationHoldVersionLocator> holds) {
    using enum core::ContributionBlocker;
    for (auto blocker : blockers)
        rd::require(blocker < review_pending || blocker > already_applied);
    rd::StoredOutcome out;
    out.outcome = {ReviewStatus::rejected, ReviewOutcomeFacts{}};
    out.outcome.facts->verified = {q.subject.cid, q.subject.receipt};
    out.outcome.facts->blockers = std::move(blockers);
    out.decision_ref = q.decision_ref;
    out.plan = rule_intake::plan(q.subject.receipt);
    out.original_revision = out.selected_revision = 1;
    out.live = live;
    out.active = std::move(holds);
    return rd::outcome_doc(out);
}

struct Record {
    QByteArray request;
    StoredDecision decision;
};

// The record of the asked key. Empty only when the key is free. SQLite copies no cell above
// its limit. Both documents must equal the bytes that this format writes for their own facts.
inline std::optional<Record> find_record(const SqliteWorkSession &s, const DecisionRequest &asked) {
    const auto rows = s.execute(
        {QString("SELECT w.entry_count,w.next_ordinal,e.ordinal,e.status,e.decision_kind,"
                 "e.application_scope IS NULL AND e.application_ref IS NULL,e.contribution_id,"
                 "e.receipt_id,CASE WHEN typeof(w.manifest)='blob' AND length(w.manifest)<=65536 "
                 "THEN w.manifest END,CASE WHEN typeof(e.outcome)='blob' AND "
                 "length(e.outcome)<=61440 THEN e.outcome END FROM main.subathon_review_work w "
                 "LEFT JOIN main.subathon_review_entries e "
                 "USING(installation_ref,work_scope,work_ref) WHERE ") +
             rd::key_where + " LIMIT 2",
         record_args(asked)});
    if (rows.empty())
        return {};
    rd::require(rows.size() == 1 && rows[0].first(6) == SqlRow{1, 2, 1, 2, 2, 1});
    const auto document = rows[0][8].toByteArray(), stored = rows[0][9].toByteArray();
    const auto command = rd::decode_manifest(document);
    const auto &entry = command.entries.front();
    DecisionRequest q{command.principal, {entry.intent.selector.cid, entry.intent.selector.receipt},
                      Intent::reject,    {},
                      asked.work_ref,    entry.decision_ref,
                      entry.reason};
    rd::require(std::size_t(entry.basis.size()) == 4 + q.basis.size());
    std::copy(entry.basis.begin() + 4, entry.basis.end(), q.basis.begin());
    rd::require(request_document(q) == document &&
                q.account.installation_ref == asked.account.installation_ref);

    const auto cid = rd::id(q.subject.cid.value), receipt = rd::id(q.subject.receipt.value);
    const auto outcome = rd::parse_outcome(stored);
    rd::require(rows[0][6] == cid && rows[0][7] == receipt &&
                rejected_document(q, outcome.live, outcome.outcome.facts->blockers,
                                  outcome.active) == stored);

    // Keyed reads only. The bundle store would end this transaction on a contradictory claim.
    // The unique index of each decision kind does not exclude the opposite decision.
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
         "(VALUES(0,c.contribution_id),(1,c.original_receipt_id))) AND (SELECT count(*) FROM "
         "main.subathon_review_entries d WHERE d.contribution_id=c.contribution_id "
         "AND d.decision_kind IS NOT NULL)=1",
         {cid, receipt, rd::bytes(q.account.installation_ref),
          rd::bytes(rule_intake::plan(q.subject.receipt))}});
    rd::require(pair.size() == 1);
    return Record{document,
                  {q.subject, q.intent, q.account.principal_ref, q.decision_ref, q.reason, {}}};
}
} // namespace subathon::server::reviewed_credit
