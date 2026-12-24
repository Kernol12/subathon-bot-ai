// SPDX-License-Identifier: GPL-3.0-or-later
#include "milestone_read.hpp"
#include "public_reply.hpp"
#include "setup_status.hpp"

#include <algorithm>
#include <new>

namespace subathon::server::program::setup {
milestone::Access owner(const StoredPermissionGraph *graph, std::string_view account) {
    using milestone::Access;
    if (!graph || !graph->owner.account ||
        graph->owner.state != core::PermissionOwnerState::present)
        return Access::unavailable;
    return *graph->owner.account == account ? Access::permit : Access::denied;
}
} // namespace subathon::server::program::setup

namespace subathon::server::program::milestone {
namespace {
using Prefix = std::vector<core::MilestoneCompletion>;

// R2 is byte-identical to the retained Start file. Re-decode it to check the supplied
// targets and actions independently of the in-memory configuration's reference.
bool eligible(const ServerFileConfiguration &file, bool derive) {
    auto resolution = decode_server_file(file.file_document);
    const auto *original = std::get_if<ServerFileConfiguration>(&resolution);
    if (!original || original->configuration_ref != file.configuration_ref ||
        original->file_ref != file.file_ref || original->rules_document != file.rules_document ||
        original->milestones.track_ref != file.milestones.track_ref ||
        !std::ranges::equal(original->milestones.targets, file.milestones.targets,
                            [](const auto &a, const auto &b) {
                                return a.milestone_ref == b.milestone_ref &&
                                       a.target_micro_points == b.target_micro_points;
                            }))
        return false;
    if (!derive)
        return true;
    for (const auto &rule : original->rules.data().rules)
        for (const auto &action : rule.actions) {
            auto delta = std::get_if<core::RuleDeltaAction>(&action.payload);
            auto fixed = delta ? std::get_if<core::RuleFixedDelta>(&delta->delta) : nullptr;
            if (!fixed || fixed->original_decimal.starts_with('-'))
                return false;
        }
    return true;
}

// One read-only snapshot. Check the durable recovery slot without sampling the timer.
// Keep all balance rows up to the second, so a wrong or extra row cannot disappear
// behind a track predicate. Only the bounded head token and an integer leave SQLite.
std::optional<ApplicationStateSnapshot> read_head(SqliteReader &reader,
                                                  const ServerFileConfiguration &file) {
    const auto ref = QByteArray::fromStdString(file.configuration_ref);
    const auto &track = file.milestones.track_ref;
    const auto result = reader.read(
        {R"(SELECT h.token,
            CASE WHEN typeof(b.balance_kind)='integer' AND b.balance_kind=?
                 AND b.target_ref=? AND typeof(b.units)='integer' THEN b.units END
            FROM main.subathon_app_head h
            JOIN main.subathon_app_states s ON s.token=h.token
            JOIN main.subathon_app_balances b ON b.token=h.token
            JOIN main.subathon_clock_checkpoint c ON c.singleton=h.singleton
            WHERE h.singleton=1 AND typeof(h.token)='blob' AND length(h.token) BETWEEN 1 AND 256
              AND s.configuration_ref=? AND typeof(s.balance_count)='integer' AND s.balance_count=1
              AND c.base_token=h.token AND c.configuration_ref=s.configuration_ref
              AND c.pending_revision IS NULL AND c.pending_ordinal IS NULL
              AND EXISTS(SELECT 1 FROM main.subathon_retained_configurations
                         WHERE reference=s.configuration_ref AND document=?)
              AND EXISTS(SELECT 1 FROM main.subathon_retained_configurations
                         WHERE reference=? AND document=?)
            LIMIT 2)",
         {int(ApplicationBalanceKind::score), QByteArray::fromStdString(track), ref,
          file.rules_document, QByteArray::fromStdString(file.file_ref), file.file_document}},
        2);
    if (result.error != StorageError::none || result.rows.size() != 1)
        return {};
    const auto &row = result.rows.front();
    if (row.size() != 2 || row[0].isNull() || row[1].isNull())
        return {};
    ApplicationStateSnapshot head{};
    head.token = row[0].toByteArray().toStdString();
    head.configuration_ref = file.configuration_ref;
    head.balances = {{ApplicationBalanceKind::score, track, row[1].toLongLong()}};
    return head;
}
} // namespace

std::optional<core::MilestoneProgressionData> progression(const ServerFileConfiguration &file,
                                                          const ApplicationStateSnapshot &head,
                                                          const Source &source) {
    const bool derive = std::holds_alternative<Derive>(source);
    const auto *prefix = std::get_if<Prefix>(&source);
    if ((!derive && !prefix) || server_file_policy_check(file, head.configuration_ref) ||
        file.milestones.targets.size() > 64 || head.balances.size() != 1 ||
        (prefix && prefix->size() > file.milestones.targets.size()))
        return {};
    const auto &score = head.balances.front();
    if (score.kind != ApplicationBalanceKind::score ||
        score.target_ref != file.milestones.track_ref || (derive && score.units < 0) ||
        !eligible(file, derive))
        return {};
    try {
        const auto result = core::advance_milestone_progression(
            {score.target_ref, file.configuration_ref, head.token, score.units,
             file.milestones.targets, prefix ? *prefix : Prefix{}});
        if (prefix && result.data().newly_completed_count != 0)
            return {};
        return result.data();
    } catch (const core::MilestoneProgressionFailure &) {
        return {};
    }
}

Reply observe(SqliteReader &reader, const ServerFileConfiguration *file, const Source &source) {
    auto failure = public_reply::failure(503, "unavailable");
    try {
        if (file && file->milestones.targets.size() <= 64) {
            if (const auto head = read_head(reader, *file))
                return project(file, *head, source);
        }
    } catch (const std::bad_alloc &) {
        // Keep the prebuilt failure available if the read cannot allocate its result.
    }
    return failure;
}

Access authorize(bool current, const SessionLookupRequest &lookup, CurrentSessionSource &sessions,
                 CurrentSessionClock &clock, const Permission &permission) {
    if (!current)
        return Access::unavailable;
    auto result = resolve_current_account_session(lookup, false, sessions, clock);
    if (const auto *actor = std::get_if<ResolvedAccountSession>(&result))
        return permission(*actor);
    switch (std::get<SessionFailure>(result)) {
    case SessionFailure::missing:
    case SessionFailure::revoked:
    case SessionFailure::expired:
    case SessionFailure::invalid_input:
        return Access::unauthorized;
    default:
        return Access::unavailable;
    }
}

std::optional<Reply> complete(const SqliteWorkResult &work, Access access, bool current,
                              const std::function<bool()> &enabled,
                              const std::function<Reply()> &observation) {
    if (work.transaction == TransactionOutcome::outcome_unknown ||
        work.error == WorkError::uncertain_outcome ||
        (work.transaction == TransactionOutcome::committed &&
         (work.error != WorkError::none || !work.value)))
        return std::nullopt;
    if (work.transaction != TransactionOutcome::committed || !current)
        return public_reply::failure(503, "unavailable");
    if (access == Access::unauthorized) {
        auto reply = public_reply::failure(401, "not_authorized");
        reply.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
        return reply;
    }
    if (access == Access::denied)
        return public_reply::failure(403, "not_authorized");
    if (access != Access::permit || !enabled())
        return public_reply::failure(503, "unavailable");
    return observation();
}
} // namespace subathon::server::program::milestone
