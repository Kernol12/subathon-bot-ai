// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-008 (#1026) b1: the acceptance-only seam ChainStoreAccess
// (subathon/server/testing/rule_chain_state_access.hpp). It models stores that DB-01 or the
// owner never produce (C5, C6, C14, C16, A1, C36) and arms faults for the next §5 unit
// transaction (C3, C7). Part (c)'s corruptions (hide_unit, reveal_unit, closure_rolled_back)
// answer not_implemented here; arm_decision_fault stays with RULES-009 (#1027).
#include "rule_chain_host_p.hpp"
#include "sqlite_internal_receipts.hpp"
#include "sqlite_receipt_read.hpp"

#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/testing/rule_chain_state_access.hpp>

namespace subathon::server::rule_chain_state::testing {
namespace {
using store::bytes;

QList<QVariant> chain_values(const chain::ChainKey &key, const std::string &anchor) {
    return {bytes(key.installation), bytes(key.root), bytes(anchor)};
}

// One committed edit on the store, or `conflict` when the writer rolls it back.
template <class F> ChainRefusal edit(SqliteWriter &writer, F body) {
    const auto result =
        writer.run_idle_owner_work([&](const SqliteWorkContext &context) -> QVariant {
            const auto session = context.begin();
            body(session);
            session.commit();
            return true;
        });
    if (result.transaction == TransactionOutcome::committed)
        return ChainRefusal::none;
    return result.transaction == TransactionOutcome::rolled_back ? ChainRefusal::conflict
                                                                 : ChainRefusal::unavailable;
}

} // namespace

ChainRefusal ChainStoreAccess::apply(SqliteWriter &writer, const chain::ChainKey &key,
                                     const std::string &anchor, Corruption corruption) {
    constexpr auto event_where = "installation_ref=? AND root_ref=? AND event_ref=?";
    switch (corruption) {
    case Corruption::ordinal_gap: // C5: the anchor moves past the end, leaving a gap.
        return edit(writer, [&](const SqliteWorkSession &s) {
            auto values = chain_values(key, anchor);
            values.prepend(bytes(key.root));
            values.prepend(bytes(key.installation));
            (void)s.execute(
                {QStringLiteral("UPDATE main.subathon_rule_chain_events SET ordinal=(SELECT "
                                "max(ordinal)+1000 FROM main.subathon_rule_chain_events WHERE "
                                "installation_ref=? AND root_ref=?) WHERE ") +
                     event_where,
                 values});
        });
    case Corruption::undecodable_pass: // C5: the pass of the unit that admitted the anchor.
        return edit(writer, [&](const SqliteWorkSession &s) {
            auto values = chain_values(key, anchor);
            values.prepend(bytes(key.root));
            values.prepend(bytes(key.installation));
            (void)s.execute(
                {QStringLiteral("UPDATE main.subathon_rule_chain_units SET pass_document=X'00' "
                                "WHERE installation_ref=? AND root_ref=? AND purpose=0 AND "
                                "unit_ref=(SELECT unit_ref FROM main.subathon_rule_chain_events "
                                "WHERE ") +
                     event_where + ")",
                 values});
        });
    case Corruption::missing_capture:
        // C5: a capture row absent outright breaks the deferred events->captures FK, and the
        // writer does not admit such a store (its catalog inspection refuses). The seam models
        // the missing capture within the FKs: the anchor's capture no longer holds a capture.
        return edit(writer, [&](const SqliteWorkSession &s) {
            auto values = chain_values(key, anchor);
            values.prepend(bytes(key.root));
            values.prepend(bytes(key.installation));
            (void)s.execute(
                {QStringLiteral("UPDATE main.subathon_rule_chain_captures SET document=X'00' WHERE "
                                "installation_ref=? AND root_ref=? AND capture_ref=(SELECT "
                                "capture_ref FROM main.subathon_rule_chain_events WHERE ") +
                     event_where + ")",
                 values});
        });
    case Corruption::drop_root: // C6: every chain row goes; the receipt and operation stay.
        return edit(writer, [&](const SqliteWorkSession &s) {
            for (const auto *table :
                 {"subathon_rule_chain_cutoffs", "subathon_rule_chain_occurrences",
                  "subathon_rule_chain_cancellations", "subathon_rule_chain_ends",
                  "subathon_rule_chain_events", "subathon_rule_chain_units",
                  "subathon_rule_chain_closures", "subathon_rule_chain_attempts",
                  "subathon_rule_chain_roots", "subathon_rule_chain_captures"})
                (void)s.execute(
                    {QStringLiteral("DELETE FROM main.%1 WHERE installation_ref=? AND root_ref=?")
                         .arg(QLatin1StringView(table)),
                     {bytes(key.installation), bytes(key.root)}});
        });
    case Corruption::second_pass: // C14: a second event_pass unit for the anchor.
        return edit(writer, [&](const SqliteWorkSession &s) {
            const auto unit = "rule-chain.second-pass";
            store::insert_attempt(s, key, unit, chain::UnitPurpose::event_pass, anchor,
                                  std::nullopt, std::nullopt);
            auto values = QList<QVariant>{bytes(unit), qint64(store::unit_count(s, key))};
            values.append(chain_values(key, anchor));
            (void)s.execute(
                {"INSERT INTO main.subathon_rule_chain_units SELECT installation_ref,root_ref,?,?,"
                 "purpose,anchor_ref,receipt_id,operation_scope,operation_ref,pass_format,"
                 "pass_document FROM main.subathon_rule_chain_units WHERE installation_ref=? AND "
                 "root_ref=? AND anchor_ref=? AND purpose=0",
                 values});
        });
    case Corruption::oversized_configuration: // C16: limit + 1 B on the root's configuration.
    case Corruption::oversized_capture:       // A1: capture_bound + 1 B on the root's capture.
        return edit(writer, [&](const SqliteWorkSession &s) {
            const ChainStoreLimits limits;
            const auto rows = s.execute(
                {"SELECT c.capture_ref,c.configuration_ref FROM main.subathon_rule_chain_captures "
                 "c JOIN main.subathon_rule_chain_events e ON e.installation_ref=c.installation_"
                 "ref AND e.root_ref=c.root_ref AND e.capture_ref=c.capture_ref WHERE "
                 "e.installation_ref=? AND e.root_ref=? AND e.ordinal=0",
                 {bytes(key.installation), bytes(key.root)}});
            if (rows.size() != 1)
                throw std::runtime_error("No root capture");
            if (corruption == Corruption::oversized_configuration)
                (void)s.execute(
                    {"UPDATE main.subathon_rule_chain_configurations SET document=? WHERE "
                     "installation_ref=? AND configuration_ref=?",
                     {QByteArray(qsizetype(limits.configuration_bytes + 1), 'x'),
                      bytes(key.installation), rows.front()[1]}});
            else
                (void)s.execute({"UPDATE main.subathon_rule_chain_captures SET document=? WHERE "
                                 "installation_ref=? AND root_ref=? AND capture_ref=?",
                                 {QByteArray(qsizetype(limits.capture_bytes + 1), 'x'),
                                  bytes(key.installation), bytes(key.root), rows.front()[0]}});
        });
    case Corruption::foreign_digest: // C36: the anchor's next child receipts, bound elsewhere.
        return edit(writer, [&](const SqliteWorkSession &s) {
            const auto rows = s.execute(
                {"SELECT f.document,e.receipt_id FROM main.subathon_rule_chain_events e JOIN "
                 "main.subathon_rule_chain_captures c ON c.installation_ref=e.installation_ref AND "
                 "c.root_ref=e.root_ref AND c.capture_ref=e.capture_ref JOIN "
                 "main.subathon_rule_chain_configurations f ON f.installation_ref=c.installation_"
                 "ref AND f.configuration_ref=c.configuration_ref WHERE e.installation_ref=? AND "
                 "e.root_ref=? AND e.event_ref=?",
                 chain_values(key, anchor)});
            if (rows.size() != 1)
                throw std::runtime_error("No anchor capture");
            const auto configuration = decode_rule_configuration(rows.front()[0].toByteArray());
            const auto receipt =
                read_receipt(s, {decode_receipt_uint64(rows.front()[1].toByteArray())});
            if (!receipt)
                throw std::runtime_error("No anchor receipt");
            for (const auto &rule : configuration.data().rules)
                for (std::size_t i = 0; i < rule.actions.size(); ++i) {
                    if (!std::holds_alternative<core::RuleNamedEvent>(rule.actions[i].payload))
                        continue;
                    const core::RuleActionKey action{rule.rule_ref, rule.version_ref,
                                                     rule.actions[i].action_ref,
                                                     rule.actions[i].version_ref, i};
                    const auto child = host::child_event_ref(anchor, action);
                    const auto ns = internal_event_namespace;
                    (void)write_internal_receipt(
                        s,
                        {{std::string(reserved_internal_provider), key.installation},
                         std::string(ns),
                         keys::internal_receipt(ns, key.root, child)},
                        {"rule-chain.foreign", 1, {}, {}, {}, {}, {}, {}},
                        receipt->original_arrival);
                }
        });
    case Corruption::hide_unit:
    case Corruption::reveal_unit:
    case Corruption::closure_rolled_back:
        return ChainRefusal::not_implemented; // Part (c), RULES-009 (#1027).
    }
    return ChainRefusal::not_implemented;
}

ChainRefusal ChainStoreAccess::arm_unit_fault(RuleChainHost &host,
                                              server::testing::WorkControlFault fault) {
    if (host.state_->unit_fault)
        return ChainRefusal::conflict;
    host.state_->unit_fault = fault;
    return ChainRefusal::none;
}

ChainRefusal ChainStoreAccess::fail_next_unit(RuleChainHost &host) {
    host.state_->fail_unit = true;
    return ChainRefusal::none;
}

} // namespace subathon::server::rule_chain_state::testing
