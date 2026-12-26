// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"
#include "milestone_read.hpp"
#include <subathon/server/milestone_group_decisions.hpp>
#include <subathon/server/sqlite_milestone_target_edits.hpp>

namespace subathon::server::program {
namespace {
bool reference(const std::string &value) { return !value.empty() && value.size() <= 4096; }
std::optional<Groups> operation_groups(const SqliteWorkSession &s, const std::string &scope,
                                       const std::string &op) {
    if (!reference(scope) || !reference(op))
        return {};
    auto rows = s.execute({R"(SELECT
        CASE WHEN typeof(occurrence_ref)='blob' AND length(occurrence_ref) BETWEEN 1 AND 4096 THEN occurrence_ref END,
        CASE WHEN typeof(milestone_ref)='blob' AND length(milestone_ref) BETWEEN 1 AND 4096 THEN milestone_ref END,
        CASE WHEN typeof(queue_order)='integer' AND queue_order BETWEEN 1 AND 4294967295 THEN queue_order END
        FROM subathon_milestone_groups g WHERE operation_scope=? AND operation_ref=? AND )" +
                               milestone::achieved("g") + R"( IS NOT TRUE
        ORDER BY queue_order LIMIT 65)",
                           {QByteArray::fromStdString(scope), QByteArray::fromStdString(op)}});
    if (rows.size() > 64)
        return {};
    Groups result;
    for (auto &row : rows) {
        auto order = row[2].toUInt();
        if (row[0].isNull() || row[1].isNull() || !order ||
            (!result.empty() && order <= result.back().queue_order))
            return {};
        result.push_back(
            {row[0].toByteArray().toStdString(), row[1].toByteArray().toStdString(), order});
    }
    return result;
}
} // namespace
ProgramMilestones::ProgramMilestones() : read_(operation_groups), own_reader_(true) {}
ProgramMilestones::ProgramMilestones(OperationReader r) : read_(std::move(r)) {}
std::optional<Groups> ProgramMilestones::planned() const {
    return Groups{}; // S7 has no milestone jobs.
}
Groups ProgramMilestones::stage(const SqliteWorkSession &s,
                                const chain_state::chain::EventBinding &event) {
    const auto require = [](bool holds) {
        if (!holds)
            throw SqliteBundleStorageFailure(SqliteBundleStorageReason::invalid_stored_data);
    };
    // The unit of this event, its operation and the only score before and after it.
    const auto rows = s.execute(
        {R"(SELECT u.operation_scope,u.operation_ref,o.after_token,b.units
        FROM main.subathon_rule_chain_units u
        JOIN main.subathon_app_operations o USING(operation_scope,operation_ref)
        JOIN main.subathon_app_balances b ON b.token=o.before_token
        JOIN main.subathon_app_head h ON h.token=o.after_token
        JOIN main.subathon_app_balances a ON a.token=o.after_token
          AND a.balance_kind=b.balance_kind AND a.target_ref=b.target_ref
        WHERE u.installation_ref=? AND u.root_ref=? AND u.anchor_ref=? AND u.purpose=0
          AND b.balance_kind=2 LIMIT 2)",
         {QByteArray::fromStdString(event.chain.installation),
          QByteArray::fromStdString(event.chain.root), QByteArray::fromStdString(event.event)}});
    const auto head = SqliteApplicationBundleStore(s).read_state();
    require(rows.size() == 1 && head && head->balances.size() == 1);
    const auto text = [&](int column) { return rows[0][column].toByteArray().toStdString(); };
    const auto &score = head->balances.front();
    require(head->token == text(2) && text(0) == event.chain.installation);
    (void)append_milestone_achievements(s, {{event.chain.installation, score.target_ref},
                                            {text(0), text(1)},
                                            head->configuration_ref,
                                            rows[0][3].toLongLong(),
                                            score.units,
                                            head->token});
    return planned().value();
}
std::optional<chain_state::GroupState> ProgramMilestones::state(const SqliteWorkSession &s,
                                                                const std::string &id) {
    using State = chain_state::GroupState;
    if (!reference(id))
        return {};
    auto rows =
        s.execute({"SELECT released FROM subathon_milestone_groups WHERE occurrence_ref=? LIMIT 2",
                   {QByteArray::fromStdString(id)}});
    if (rows.size() != 1)
        return {};
    if (rows.front().front().toInt() == 1)
        return State::released;
    SqliteMilestoneGroupDecisions decisions(s);
    switch (decisions.pending_disposition({id})) {
    case MilestonePendingDisposition::ready:
        return State::pending;
    case MilestonePendingDisposition::skipped:
        return State::skip;
    case MilestonePendingDisposition::absent_or_released:
        return {};
    case MilestonePendingDisposition::held: {
        auto holds = decisions.active_holds({id});
        if (holds.empty())
            return {};
        for (auto &h : holds)
            if (h.cause == MilestoneHoldCause::refund_review)
                return State::review;
        return State::defer;
    }
    }
    return {};
}
std::optional<Groups> ProgramMilestones::staged(const SqliteWorkSession &s,
                                                const std::string &scope, const std::string &op) {
    return read_ ? read_(s, scope, op) : std::nullopt;
}
// The bounds are those of operation_groups that the table itself does not secure. No index leads
// from an operation to its groups, so they are gathered once, before the passes are matched.
std::optional<std::vector<std::string>>
ProgramMilestones::uncertified_roots(const SqliteWorkSession &s, const std::string &installation) {
    if (!own_reader_)
        return {};
    std::vector<std::string> out;
    for (const auto &row : s.execute({R"(WITH staged AS MATERIALIZED (
        SELECT operation_scope,operation_ref,count(*) AS total,max(queue_order) AS highest
        FROM subathon_milestone_groups g WHERE )" +
                                          milestone::achieved("g") +
                                          R"( IS NOT TRUE GROUP BY operation_scope,operation_ref)
        SELECT DISTINCT u.root_ref FROM subathon_rule_chain_units u CROSS JOIN staged g
        ON g.operation_scope=u.operation_scope AND g.operation_ref=u.operation_ref
        WHERE u.installation_ref=? AND u.purpose=0
        AND NOT EXISTS(SELECT 1 FROM subathon_rule_chain_ends x
            WHERE x.installation_ref=u.installation_ref AND x.root_ref=u.root_ref AND x.kind=0)
        AND (g.total>64 OR g.highest>4294967295 OR g.total>(
            SELECT count(*) FROM subathon_rule_chain_occurrences o
            JOIN subathon_milestone_groups m ON m.occurrence_ref=o.occurrence_ref
            WHERE o.installation_ref=u.installation_ref AND o.root_ref=u.root_ref
            AND o.source_unit_ref=u.unit_ref AND m.operation_scope=u.operation_scope
            AND m.operation_ref=u.operation_ref AND )" +
                                          milestone::achieved("m") + R"( IS NOT TRUE)))",
                                      {QByteArray::fromStdString(installation)}}))
        out.push_back(row[0].toByteArray().toStdString());
    return out;
}
Answer<core::MilestoneProgressionData>
ProgramMilestones::progress(const SqliteWorkSession &s, const ServerFileConfiguration &file,
                            std::string_view started) const {
    using Result = std::optional<core::MilestoneProgressionData>;
    if (server_file_policy_check(file, started))
        return Result{};
    SqliteRetainedContextStore refs(s);
    auto r = refs.find({RetainedKind::configuration, file.configuration_ref});
    auto r2 = refs.find({RetainedKind::configuration, file.file_ref});
    if (!r || !r2 || r->document != file.rules_document || r2->document != file.file_document)
        return Result{};
    auto head = SqliteApplicationBundleStore(s).read_state();
    if (!head || head->configuration_ref != started)
        return Result{};
    return milestone::progression(file, *head, milestone::stored(s, file));
}
} // namespace subathon::server::program
