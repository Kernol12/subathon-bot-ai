// SPDX-License-Identifier: GPL-3.0-or-later
#include "rule_chain_store.hpp"
#include "rule_chain_codec.hpp"
#include "rule_chain_keys.hpp"
#include "rule_intake_p.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <subathon/server/sqlite_application_plans.hpp>
#include <subathon/server/sqlite_receipts.hpp>

namespace subathon::server::rule_chain_state::store {
namespace {

[[noreturn]] void malformed() { throw std::runtime_error("Malformed rule-chain row"); }

QList<QVariant> key_values(const chain::ChainKey &key) {
    return {bytes(key.installation), bytes(key.root)};
}
std::uint32_t u32(const QVariant &cell) {
    if (cell.isNull())
        malformed();
    const auto value = cell.toLongLong();
    if (value < 0 || value > 0xffffffffLL)
        malformed();
    return std::uint32_t(value);
}
std::optional<std::string> optional_text(const QVariant &cell) {
    return cell.isNull() ? std::nullopt : std::optional{text(cell)};
}
core::ReceiptId receipt(const QVariant &cell) {
    if (cell.isNull())
        malformed();
    return {decode_receipt_uint64(cell.toByteArray())};
}
chain::UnitPurpose purpose(const QVariant &cell) {
    const auto value = u32(cell);
    if (value > 1)
        malformed();
    return value == 0 ? chain::UnitPurpose::event_pass : chain::UnitPurpose::released_occurrences;
}
SqlRows select(const SqliteWorkSession &session, const QString &sql, const chain::ChainKey &key) {
    return session.execute({sql, key_values(key)});
}
// #1967: the plan of the first credit of a root in RCC3, with the same bounds and without a
// snapshot. The audited revision 2 of the intake plan of this receipt must have the same value, in
// its document and in every column that repeats a part of it. IS also compares missing cells.
std::optional<StoredCredit> read_by_hand(const SqliteWorkSession &session, const std::string &plan,
                                         core::ReceiptId receipt) {
    const auto rows = session.execute(
        {"SELECT "
         "p.exact_format_ref,p.exact_document,p.original_decimal,p.currency,p.resolution_ref "
         "FROM main.subathon_plan_revisions p JOIN main.subathon_plan_headers h ON "
         "h.plan_ref=p.plan_ref JOIN main.subathon_plan_headers i ON i.receipt_id=h.receipt_id "
         "JOIN main.subathon_plan_revisions r ON r.plan_ref=i.plan_ref AND "
         "r.exact_format_ref=p.exact_format_ref AND r.exact_document=p.exact_document AND "
         "(r.monetary,r.missing_rate,r.original_decimal,r.currency,r.resolution_ref,"
         "r.valuation_state,r.valuation_format) IS (p.monetary,p.missing_rate,p.original_decimal,"
         "p.currency,p.resolution_ref,p.valuation_state,p.valuation_format) "
         "WHERE p.plan_ref=? AND p.revision=? AND h.receipt_id=? AND i.plan_ref=? AND r.revision=? "
         "AND p.valuation_state=2 AND p.valuation_format=1 AND p.monetary=1 AND p.missing_rate=0 "
         "AND p.exact_snapshot_ref IS NULL AND r.exact_snapshot_ref IS NULL AND "
         "typeof(p.original_decimal)='blob' AND length(p.original_decimal)<=512 AND "
         "typeof(p.currency)='blob' AND length(p.currency)<=64 AND "
         "typeof(p.resolution_ref)='blob' AND length(p.resolution_ref)<=256 AND "
         "typeof(p.exact_format_ref)='blob' AND length(p.exact_format_ref)<=256 AND "
         "typeof(p.exact_document)='blob' AND length(p.exact_document)<=65536",
         {bytes(plan), encode_plan_revision_uint64(1), encode_receipt_uint64(receipt.value),
          bytes(rule_intake::plan(receipt)), encode_plan_revision_uint64(2)}});
    if (rows.size() != 1)
        return std::nullopt;
    const auto &r = rows.front();
    return StoredCredit{{{text(r[0]), text(r[1])}, {}}, {text(r[2]), text(r[3])}, text(r[4]), {}};
}
// One statement and at most one row for a root in RCC2 or RCC3, none for any other. A missing cell,
// another type, a size over the bounds of exact-valuation-storage-v1 §4 or a valuation that is not
// monetary or misses its rate gives no value. The second branch is the identity valuation with
// frozen comparison rates (#1957): it repeats its money and its policy and has no other provenance.
std::optional<std::variant<StoredCredit, StoredComparison>>
read_credit(const SqliteWorkSession &session, const StoredChain &chain) {
    if (!chain.root || chain.events.empty())
        return std::nullopt;
    const auto &root = chain.events.front();
    const auto capture = chain.captures.find(root.event.binding.capture);
    if (capture == chain.captures.end())
        return std::nullopt;
    const auto &document = capture->second.document;
    const bool by_hand = document.startsWith(codec::by_hand_magic);
    if (!by_hand && !document.startsWith(codec::converted_magic))
        return std::nullopt;
    const auto plan = "rule-chain.plan:" + keys::operation(chain.key.root, chain.root->first_unit);
    if (by_hand)
        return read_by_hand(session, plan, root.receipt);
    const auto rows = session.execute(
        {"SELECT p.exact_format_ref,p.exact_document,v.format_ref,v.document,p.original_decimal,"
         "p.currency,p.resolution_ref,v.snapshot_ref FROM "
         "main.subathon_plan_revisions p JOIN main.subathon_plan_headers h ON "
         "h.plan_ref=p.plan_ref JOIN main.subathon_valuation_snapshots v ON "
         "v.snapshot_ref=p.exact_snapshot_ref WHERE p.plan_ref=? AND p.revision=? AND "
         "h.receipt_id=? AND p.valuation_state=2 AND p.valuation_format=1 AND "
         "p.monetary=1 AND p.missing_rate=0 AND "
         "typeof(p.original_decimal)='blob' AND length(p.original_decimal)<=512 AND "
         "typeof(p.currency)='blob' AND length(p.currency)<=64 AND "
         "typeof(p.resolution_ref)='blob' AND length(p.resolution_ref)<=256 AND "
         "typeof(v.snapshot_ref)='blob' AND length(v.snapshot_ref)<=256 AND "
         "typeof(p.exact_format_ref)='blob' AND length(p.exact_format_ref)<=256 AND "
         "typeof(p.exact_document)='blob' AND length(p.exact_document)<=65536 AND "
         "typeof(v.format_ref)='blob' AND length(v.format_ref)<=256 AND "
         "typeof(v.document)='blob' AND length(v.document)<=32768 "
         "UNION ALL SELECT NULL,NULL,NULL,c.document,p.original_decimal,p.currency,NULL,"
         "p.snapshot_ref FROM "
         "main.subathon_plan_revisions p JOIN main.subathon_plan_headers h ON "
         "h.plan_ref=p.plan_ref JOIN main.subathon_retained_contexts c ON "
         "c.reference=p.snapshot_ref WHERE p.plan_ref=? AND p.revision=? AND "
         "h.receipt_id=? AND p.valuation_state=2 AND p.valuation_format=0 AND "
         "p.monetary=1 AND p.missing_rate=0 AND p.exact_format_ref IS NULL AND "
         "p.exact_document IS NULL AND p.exact_snapshot_ref IS NULL AND "
         "p.original_decimal=p.historical_original_decimal AND "
         "p.currency=p.historical_currency AND p.currency=p.comparison_currency AND "
         "p.resolution_ref=p.policy_ref AND p.historical_resolution_ref=p.policy_ref AND "
         "p.effective_rate_decimal=X'31' AND p.fetched_rate_decimal IS NULL AND "
         "p.rate_source_ref IS NULL AND p.rate_timestamp_utc_ms IS NULL AND "
         "p.fetch_timestamp_utc_ms IS NULL AND p.manual_decision_ref IS NULL AND "
         "typeof(p.original_decimal)='blob' AND length(p.original_decimal)<=512 AND "
         "typeof(p.currency)='blob' AND length(p.currency)<=64 AND "
         "length(p.snapshot_ref)<=256 AND c.configuration_ref IS NULL AND "
         "typeof(c.document)='blob' AND length(c.document)<=32768",
         {bytes(plan), encode_plan_revision_uint64(1), encode_receipt_uint64(root.receipt.value),
          bytes(plan), encode_plan_revision_uint64(1), encode_receipt_uint64(root.receipt.value)}});
    if (rows.size() != 1)
        return std::nullopt;
    const auto &r = rows.front();
    if (r[0].isNull())
        return StoredComparison{{text(r[4]), text(r[5])}, text(r[7]), text(r[3])};
    return StoredCredit{{{text(r[0]), text(r[1])}, {{text(r[2]), text(r[3])}}},
                        {text(r[4]), text(r[5])},
                        text(r[6]),
                        text(r[7])};
}

} // namespace

QByteArray bytes(const std::string &value) {
    return value.empty() ? QByteArray("", 0) : QByteArray(value.data(), qsizetype(value.size()));
}
std::string text(const QVariant &cell) {
    const auto data = cell.toByteArray();
    return std::string(data.constData(), std::size_t(data.size()));
}

StoredChain read_chain(const SqliteWorkSession &session, const chain::ChainKey &key, bool attempts,
                       bool credit) {
    StoredChain out;
    out.key = key;
    constexpr auto where = " WHERE installation_ref=? AND root_ref=?";
    if (const auto rows =
            select(session,
                   QStringLiteral("SELECT normalized_occurrence_ref,admission_ref,"
                                  "profile_depth,profile_count,profile_active_roots,"
                                  "profile_pending_events,profile_owned_bytes,"
                                  "first_unit_ref FROM main.subathon_rule_chain_roots") +
                       where,
                   key);
        !rows.isEmpty()) {
        const auto &r = rows.front();
        out.root = StoredRoot{
            text(r[0]),
            text(r[1]),
            {{u32(r[2]), u32(r[3])}, u32(r[4]), u32(r[5]), std::size_t(r[6].toLongLong())},
            text(r[7])};
    }
    for (const auto &r :
         select(session,
                QStringLiteral("SELECT event_ref,ordinal,depth,parent_ref,capture_ref,unit_ref,"
                               "cause_kind,rule_ref,rule_version,action_ref,action_version,"
                               "position,source_unit_ref,occurrence_ref,occurrence_ordinal,"
                               "receipt_id FROM main.subathon_rule_chain_events") +
                    where + " ORDER BY ordinal",
                key)) {
        chain::EventBinding binding{key, text(r[0]), optional_text(r[3]), text(r[4]), {}};
        if (!r[6].isNull()) {
            if (u32(r[6]) == 0)
                binding.cause = chain::NamedAction{
                    {text(r[7]), text(r[8]), text(r[9]), text(r[10]), std::size_t(u32(r[11]))}};
            else
                binding.cause = chain::MilestoneOccurrence{text(r[12]), text(r[13]), u32(r[14])};
        }
        out.events.push_back(
            {{std::move(binding), u32(r[2]), u32(r[1])}, receipt(r[15]), text(r[5])});
    }
    for (const auto &r :
         select(session,
                QStringLiteral("SELECT unit_ref,sequence,purpose,anchor_ref,receipt_id,"
                               "operation_scope,operation_ref,pass_document,pass_format,"
                               "EXISTS(SELECT 1 FROM main.subathon_receipts t WHERE t.receipt_id="
                               "subathon_rule_chain_units.receipt_id) FROM "
                               "main.subathon_rule_chain_units") +
                    where + " ORDER BY sequence",
                key))
        out.units.push_back(
            {text(r[0]), u32(r[1]), purpose(r[2]), text(r[3]), receipt(r[4]), text(r[5]),
             text(r[6]), r[8].isNull() ? std::nullopt : std::optional{r[8].toLongLong()},
             r[7].isNull() ? std::nullopt : std::optional{r[7].toByteArray()}, r[9].toInt() == 1});
    if (attempts) {
        // run_unit names attempts U plus their unpadded one-based position, including failures.
        constexpr auto attempt_order = " ORDER BY length(unit_ref),unit_ref";
        for (const auto &r :
             select(session,
                    QStringLiteral("SELECT unit_ref,purpose,anchor_ref,receipt_id FROM "
                                   "main.subathon_rule_chain_attempts") +
                        where + attempt_order,
                    key))
            out.attempts.push_back({text(r[0]), purpose(r[1]), text(r[2]),
                                    r[3].isNull() ? std::nullopt : std::optional{receipt(r[3])}});
        for (const auto &r : select(session,
                                    QStringLiteral("SELECT unit_ref,kind,decision_ref FROM "
                                                   "main.subathon_rule_chain_closures") +
                                        where + attempt_order,
                                    key))
            out.closures.push_back({text(r[0]), int(u32(r[1])), optional_text(r[2])});
    }
    for (const auto &r : select(session,
                                QStringLiteral("SELECT kind,decision_ref FROM "
                                               "main.subathon_rule_chain_ends") +
                                    where + " ORDER BY kind",
                                key))
        out.ends.push_back({int(u32(r[0])), optional_text(r[1])});
    // Within each event, pending (1) precedes applied (0) or voided (2).
    for (const auto &r : select(session,
                                QStringLiteral("SELECT event_ref,kind,unit_ref FROM "
                                               "main.subathon_rule_chain_cancellations") +
                                    where + " ORDER BY event_ref,(kind=1) DESC,kind",
                                key))
        out.cancellations.push_back({text(r[0]), int(u32(r[1])), optional_text(r[2])});
    // Release order can differ from source order. Keep even rows missing their recording unit.
    for (const auto &r :
         select(session,
                QStringLiteral("SELECT o.source_unit_ref,o.occurrence_ref,o.ordinal,o.parent_ref,"
                               "o.unit_ref,o.disposition,o.event_ref,o.capture_ref FROM "
                               "main.subathon_rule_chain_occurrences o LEFT JOIN "
                               "main.subathon_rule_chain_units u USING(installation_ref,root_ref,"
                               "unit_ref) WHERE o.installation_ref=? AND o.root_ref=? "
                               "ORDER BY u.sequence,o.ordinal,o.source_unit_ref,o.occurrence_ref"),
                key))
        out.occurrences.push_back({text(r[0]), text(r[1]), u32(r[2]), text(r[3]), text(r[4]),
                                   int(u32(r[5])), optional_text(r[6]), optional_text(r[7])});
    if (const auto rows = select(session,
                                 QStringLiteral("SELECT last_event_ref,reason,unit_ref FROM "
                                                "main.subathon_rule_chain_cutoffs") +
                                     where,
                                 key);
        !rows.isEmpty())
        out.cutoff =
            StoredCutoff{text(rows.front()[0]), int(u32(rows.front()[1])), text(rows.front()[2])};
    for (const auto &r : select(session,
                                QStringLiteral("SELECT capture_ref,configuration_ref,document FROM "
                                               "main.subathon_rule_chain_captures") +
                                    where,
                                key))
        out.captures[text(r[0])] = {text(r[1]), r[2].toByteArray()};
    for (const auto &[ref, capture] : out.captures) {
        (void)ref;
        if (out.configurations.contains(capture.configuration_ref))
            continue;
        const auto rows =
            session.execute({"SELECT document FROM main.subathon_rule_chain_configurations WHERE "
                             "installation_ref=? AND configuration_ref=?",
                             {bytes(key.installation), bytes(capture.configuration_ref)}});
        if (!rows.isEmpty())
            out.configurations[capture.configuration_ref] = rows.front()[0].toByteArray();
    }
    if (credit)
        out.credit = read_credit(session, out);
    return out;
}

std::vector<std::string> chain_roots(const SqliteWorkSession &session,
                                     const std::string &installation) {
    std::vector<std::string> out;
    for (const auto &r :
         session.execute({"SELECT root_ref FROM main.subathon_rule_chain_roots WHERE "
                          "installation_ref=? UNION SELECT root_ref FROM "
                          "main.subathon_rule_chain_attempts WHERE installation_ref=? ORDER BY 1",
                          {bytes(installation), bytes(installation)}}))
        out.push_back(text(r[0]));
    return out;
}

std::vector<std::string>
unfinished_roots(const SqliteWorkSession &session, const std::string &installation,
                 const std::optional<std::vector<std::string>> &uncertified) {
    auto sql = QStringLiteral(
        "SELECT r.root_ref FROM main.subathon_rule_chain_roots r WHERE r.installation_ref=?");
    QList<QVariant> values{bytes(installation)};
    if (uncertified) {
        // Every lookup below is one chain's own key range. Foreign keys already secure what an
        // event names except its occurrence, and what a unit names except its receipt.
        sql += QStringLiteral(R"(
AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_ends x
    WHERE x.installation_ref=r.installation_ref AND x.root_ref=r.root_ref AND x.kind=0)
AND ((SELECT count(*)=max(e.ordinal)+1 FROM main.subathon_rule_chain_events e
      WHERE e.installation_ref=r.installation_ref AND e.root_ref=r.root_ref) IS NOT 1
  OR EXISTS(SELECT 1 FROM main.subathon_rule_chain_events e
    WHERE e.installation_ref=r.installation_ref AND e.root_ref=r.root_ref
    AND ((NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u
            WHERE u.installation_ref=e.installation_ref AND u.root_ref=e.root_ref
            AND u.anchor_ref=e.event_ref AND u.purpose=0)
          AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_cancellations c
            WHERE c.installation_ref=e.installation_ref AND c.root_ref=e.root_ref
            AND c.event_ref=e.event_ref AND c.kind=0))
      OR (e.cause_kind=1 AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_occurrences o
            WHERE o.installation_ref=e.installation_ref AND o.root_ref=e.root_ref
            AND o.source_unit_ref=e.source_unit_ref AND o.occurrence_ref=e.occurrence_ref))))
  OR EXISTS(SELECT 1 FROM main.subathon_rule_chain_attempts a
    WHERE a.installation_ref=r.installation_ref AND a.root_ref=r.root_ref
    AND EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u
      WHERE u.installation_ref=a.installation_ref AND u.root_ref=a.root_ref
      AND u.unit_ref=a.unit_ref)
    =EXISTS(SELECT 1 FROM main.subathon_rule_chain_closures c
      WHERE c.installation_ref=a.installation_ref AND c.root_ref=a.root_ref
      AND c.unit_ref=a.unit_ref))
  OR EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u
    WHERE u.installation_ref=r.installation_ref AND u.root_ref=r.root_ref
    AND NOT EXISTS(SELECT 1 FROM main.subathon_receipts t WHERE t.receipt_id=u.receipt_id))
  OR r.root_ref IN ()");
        for (const auto &root : *uncertified) {
            sql += values.size() == 1 ? QStringLiteral("?") : QStringLiteral(",?");
            values.push_back(bytes(root));
        }
        sql += QStringLiteral("))");
    }
    std::vector<std::string> out;
    for (const auto &r : session.execute({sql + " ORDER BY r.root_ref", values}))
        out.push_back(text(r[0]));
    return out;
}

std::vector<std::string> first_units(const SqliteWorkSession &session,
                                     const std::string &installation) {
    const auto key = bytes(installation);
    // One row per root, with its receipt only if every attempt names it.
    const auto roots = session.execute(
        {"SELECT a.root_ref,CASE WHEN count(a.receipt_id)=count(*) AND "
         "min(a.receipt_id)=max(a.receipt_id) THEN min(a.receipt_id) END FROM "
         "main.subathon_rule_chain_attempts a WHERE a.installation_ref=? AND NOT EXISTS(SELECT 1 "
         "FROM main.subathon_rule_chain_roots r WHERE r.installation_ref=a.installation_ref AND "
         "r.root_ref=a.root_ref) GROUP BY a.root_ref ORDER BY a.root_ref",
         {key}});
    const auto intake = [](const SqlRow &r) {
        return !r[1].isNull() && text(r[0]) == rule_intake::root(receipt(r[1]));
    };
    // A store before v30 has no intake table, but also no root with such a name.
    std::set<QByteArray> reviewed;
    if (std::ranges::any_of(roots, intake))
        for (const auto &r : session.execute(
                 {"SELECT receipt_id FROM main.subathon_rule_intake WHERE installation=? AND "
                  "phase=3 AND receipt_id IN (SELECT receipt_id FROM "
                  "main.subathon_rule_chain_attempts WHERE installation_ref=? AND root_ref NOT IN "
                  "(SELECT root_ref FROM main.subathon_rule_chain_roots WHERE installation_ref=?))",
                  {key, key, key}}))
            reviewed.insert(r[0].toByteArray());
    std::vector<std::string> out;
    for (const auto &r : roots)
        if (!intake(r) || !reviewed.contains(r[1].toByteArray()))
            out.push_back(text(r[0]));
    return out;
}

std::optional<std::string> root_for_occurrence(const SqliteWorkSession &session,
                                               const std::string &installation,
                                               const std::string &normalized_occurrence) {
    const auto rows = session.execute({"SELECT root_ref FROM main.subathon_rule_chain_roots WHERE "
                                       "installation_ref=? AND normalized_occurrence_ref=?",
                                       {bytes(installation), bytes(normalized_occurrence)}});
    return rows.isEmpty() ? std::nullopt : std::optional{text(rows.front()[0])};
}

bool receipt_has_operation(const SqliteWorkSession &session, core::ReceiptId id) {
    return !session
                .execute({"SELECT 1 FROM main.subathon_app_operations WHERE operation_kind=0 AND "
                          "receipt_id=? LIMIT 1",
                          {encode_receipt_uint64(id.value)}})
                .isEmpty();
}

bool receipt_has_open_attempt(const SqliteWorkSession &session, const std::string &installation,
                              core::ReceiptId id) {
    return !session
                .execute(
                    {"SELECT 1 FROM main.subathon_rule_chain_attempts a WHERE "
                     "a.installation_ref=? AND a.receipt_id=? AND NOT EXISTS(SELECT 1 FROM "
                     "main.subathon_rule_chain_units u WHERE u.installation_ref=a.installation_"
                     "ref AND u.root_ref=a.root_ref AND u.unit_ref=a.unit_ref) AND NOT "
                     "EXISTS(SELECT 1 FROM main.subathon_rule_chain_closures c WHERE "
                     "c.installation_ref=a.installation_ref AND c.root_ref=a.root_ref AND "
                     "c.unit_ref=a.unit_ref) LIMIT 1",
                     {bytes(installation), encode_receipt_uint64(id.value)}})
                .isEmpty();
}

namespace {
std::uint32_t count(const SqliteWorkSession &session, const char *table,
                    const chain::ChainKey &key) {
    const auto rows = select(
        session,
        QStringLiteral("SELECT count(*) FROM main.%1 WHERE installation_ref=? AND root_ref=?")
            .arg(QLatin1StringView(table)),
        key);
    return u32(rows.front()[0]);
}
} // namespace

std::uint32_t attempt_count(const SqliteWorkSession &session, const chain::ChainKey &key) {
    return count(session, "subathon_rule_chain_attempts", key);
}
std::uint32_t unit_count(const SqliteWorkSession &session, const chain::ChainKey &key) {
    return count(session, "subathon_rule_chain_units", key);
}
std::uint32_t closure_count(const SqliteWorkSession &session, const chain::ChainKey &key) {
    return count(session, "subathon_rule_chain_closures", key);
}

bool uncleared_marker(const SqliteWorkSession &session) {
    return !session
                .execute({"SELECT 1 FROM main.subathon_restore_markers m WHERE NOT EXISTS(SELECT 1 "
                          "FROM main.subathon_rule_chain_clearances c WHERE "
                          "c.marker_ref=m.marker_ref) LIMIT 1",
                          {}})
                .isEmpty();
}

void insert_attempt(const SqliteWorkSession &session, const chain::ChainKey &key,
                    const std::string &unit, chain::UnitPurpose purpose, const std::string &anchor,
                    std::optional<core::ReceiptId> receipt,
                    const std::optional<std::string> &normalized_occurrence) {
    const QVariant none(QMetaType::fromType<QByteArray>());
    (void)session.execute(
        {"INSERT INTO main.subathon_rule_chain_attempts(installation_ref,root_ref,unit_ref,"
         "purpose,anchor_ref,receipt_id,normalized_occurrence_ref) VALUES(?,?,?,?,?,?,?)",
         {bytes(key.installation), bytes(key.root), bytes(unit),
          qint64(purpose == chain::UnitPurpose::event_pass ? 0 : 1), bytes(anchor),
          receipt ? QVariant(encode_receipt_uint64(receipt->value)) : none,
          normalized_occurrence ? QVariant(bytes(*normalized_occurrence)) : none}});
}

void insert_closure(const SqliteWorkSession &session, const chain::ChainKey &key,
                    const std::string &unit, int kind, const std::optional<std::string> &decision) {
    const QVariant none(QMetaType::fromType<QByteArray>());
    (void)session.execute(
        {"INSERT INTO main.subathon_rule_chain_closures(installation_ref,root_ref,unit_ref,kind,"
         "decision_ref) VALUES(?,?,?,?,?)",
         {bytes(key.installation), bytes(key.root), bytes(unit), qint64(kind),
          decision ? QVariant(bytes(*decision)) : none}});
}

} // namespace subathon::server::rule_chain_state::store
