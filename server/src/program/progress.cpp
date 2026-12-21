// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"
#include <subathon/server/milestone_group_decisions.hpp>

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
        FROM subathon_milestone_groups WHERE operation_scope=? AND operation_ref=?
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
ProgramMilestones::ProgramMilestones() : read_(operation_groups) {}
ProgramMilestones::ProgramMilestones(OperationReader r) : read_(std::move(r)) {}
Groups ProgramMilestones::stage(const SqliteWorkSession &,
                                const chain_state::chain::EventBinding &) {
    return {}; // S7 has no milestone jobs.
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
Answer<core::MilestoneProgressionData>
ProgramMilestones::progress(const SqliteWorkSession &s, const ServerFileConfiguration &file,
                            std::string_view started) const {
    using Result = std::optional<core::MilestoneProgressionData>;
    if (server_file_policy_check(file, started))
        return Result{};
    // Re-decode the retained Start file so a caller cannot substitute targets
    // or a different set of actions under a matching reference.
    SqliteRetainedContextStore refs(s);
    auto r = refs.find({RetainedKind::configuration, file.configuration_ref});
    auto r2 = refs.find({RetainedKind::configuration, file.file_ref});
    if (!r || !r2 || r->document != file.rules_document || r2->document != file.file_document)
        return Result{};
    auto resolution = decode_server_file(r2->document);
    auto original = std::get_if<ServerFileConfiguration>(&resolution);
    if (!original || original->configuration_ref != started ||
        original->rules_document != r->document ||
        original->milestones.track_ref != file.milestones.track_ref ||
        original->milestones.targets.size() > 64 ||
        !std::ranges::equal(original->milestones.targets, file.milestones.targets,
                            [](auto &a, auto &b) {
                                return a.milestone_ref == b.milestone_ref &&
                                       a.target_micro_points == b.target_micro_points;
                            }))
        return Result{};
    for (auto &rule : original->rules.data().rules)
        for (auto &action : rule.actions) {
            auto delta = std::get_if<core::RuleDeltaAction>(&action.payload);
            auto fixed = delta ? std::get_if<core::RuleFixedDelta>(&delta->delta) : nullptr;
            if (!fixed || fixed->original_decimal.starts_with('-'))
                return Result{};
        }
    auto head = SqliteApplicationBundleStore(s).read_state();
    if (!head || head->configuration_ref != started || head->balances.size() != 1)
        return Result{};
    auto &score = head->balances.front();
    if (score.kind != ApplicationBalanceKind::score ||
        score.target_ref != file.milestones.track_ref || score.units < 0)
        return Result{};
    try {
        return Result{core::advance_milestone_progression({score.target_ref,
                                                           file.configuration_ref,
                                                           head->token,
                                                           score.units,
                                                           file.milestones.targets,
                                                           {}})
                          .data()};
    } catch (const core::MilestoneProgressionFailure &) {
        return Result{};
    }
}
} // namespace subathon::server::program
