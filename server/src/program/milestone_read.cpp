// SPDX-License-Identifier: GPL-3.0-or-later
#include "milestone_read.hpp"
#include "clock_head_move_p.hpp"
#include "public_reply.hpp"
#include "setup_status.hpp"

#include <algorithm>
#include <new>
#include <span>
#include <subathon/server/sqlite_milestone_target_edits.hpp>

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
                            }) ||
        original->milestones.names != file.milestones.names)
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

QString achieved_name(const QString &operation, const QString &position) {
    return QString("CAST('%1'||CAST(%2 AS TEXT)||':'||%3 AS BLOB)")
        .arg(QString::fromStdString(std::string(milestone_achieved_stem)), operation, position);
}

// The rows of the milestone history. Columns: kind, ordinal, milestone, target, score, context
// and whether the row holds. Kind 1 is one summary row: whether any history exists, the length of
// the prefix in the target column, and whether the tables fit together. Kind 2 has the targets
// and kind 3 the members of the prefix. A member holds with its released group, operation, unit,
// result and the score after it. `head` selects the same columns with kind 0.
// With `states` (#1793), eight more columns: for each member the state that its operation left, as
// document, head token before, lifecycle, phase, Main, grace, confirmation and debt. They are NULL
// unless every other stored fact holds. The document leaves SQLite only with a possible size: one
// SAS1 state with one balance has six references of at most 4096 bytes, 1024 clock steps of 17
// bytes and less than 100 other bytes, so at most 43008. The 65th member never brings one.
constexpr int plain_columns = 7, state_columns = 8;
QString history_sql(bool states, const QString &head = {}) {
    const QString none = states ? QString(",NULL").repeated(state_columns) : QString{};
    const QString state = states ? R"(,
              CASE WHEN typeof(a.document)='blob' AND length(a.document) BETWEEN 1 AND 43008
                THEN a.document END,
              CASE WHEN typeof(c.head_token)='blob' AND length(c.head_token) BETWEEN 1 AND 4096
                THEN c.head_token END,
              a.lifecycle,a.phase,a.main_remaining_ms,a.grace_remaining_ms,
              a.awaiting_confirmation,a.time_debt_ms)"
                                 : QString{};
    const QString joined = states ? QString(R"(
            LEFT JOIN main.subathon_app_operations c ON m.ordinal<=64
              AND c.operation_scope=m.operation_scope AND c.operation_ref=m.operation_ref
            LEFT JOIN main.subathon_app_states a ON a.token=c.after_token
              AND a.token=m.completion_context_ref
              AND a.format_ref=CAST('%1' AS BLOB) AND a.configuration_ref=k.r
              AND typeof(a.lifecycle)='integer' AND typeof(a.phase)='integer'
              AND typeof(a.main_remaining_ms)='integer' AND typeof(a.grace_remaining_ms)='integer'
              AND typeof(a.awaiting_confirmation)='integer' AND typeof(a.time_debt_ms)='integer'
              AND a.balance_count=1
              AND (SELECT count(*) FROM main.subathon_app_balances WHERE token=a.token)=1)")
                                        .arg(QString::fromUtf8(detail::clock_head::state_format))
                                  : QString{};
    static const QString with = R"(WITH k(track,r) AS (SELECT ?,?),
        own(i) AS (SELECT installation_ref FROM main.subathon_account_installation
                   WHERE singleton=1),
        head(i,t,revision,size) AS (
            SELECT h.installation_ref,h.track_ref,h.prefix_revision,p.prefix_length
            FROM own JOIN k JOIN main.subathon_milestone_prefix_heads h
              ON h.installation_ref=own.i AND h.track_ref=k.track
            JOIN main.subathon_milestone_prefix_revisions p
              ON p.installation_ref=h.installation_ref AND p.track_ref=h.track_ref
              AND p.prefix_revision=h.prefix_revision) )";
    const QString rows = R"(SELECT 1,)" + milestone_history_present() +
                         R"(,NULL,(SELECT size FROM head),NULL,NULL,(
              (SELECT count(*) FROM main.subathon_milestone_definition_versions)=1
              AND (SELECT count(*) FROM main.subathon_milestone_definition_heads)=1
              AND EXISTS(SELECT 1 FROM own JOIN k
                  JOIN main.subathon_milestone_definition_versions v JOIN
                  main.subathon_milestone_definition_heads d
                  USING(installation_ref,track_ref,definition_revision)
                  WHERE v.installation_ref=i AND v.track_ref=track AND v.definition_revision=r
                  AND v.configuration_ref=r AND v.predecessor_revision IS NULL)
              AND (SELECT count(*) FROM main.subathon_milestone_prefix_heads)=1
              AND (SELECT max(prefix_length) FROM main.subathon_milestone_prefix_revisions)
                  =(SELECT size FROM head)
              AND (SELECT sum(prefix_length) FROM main.subathon_milestone_prefix_revisions)
                  =(SELECT count(*) FROM main.subathon_milestone_prefix_members)
              AND )" + milestone_achieved_count() +
                         R"(=(SELECT size FROM head)) IS TRUE)" + none + R"(
        UNION ALL SELECT *)" +
                         none + R"( FROM (SELECT 2,x.ordinal,
              CASE WHEN length(x.milestone_ref)<=4096 THEN x.milestone_ref END,
              x.target_micro_points,NULL,NULL,
              (x.installation_ref=i AND x.track_ref=track AND x.definition_revision=r
               AND typeof(x.milestone_ref)='blob' AND typeof(x.target_micro_points)='integer')
              IS TRUE
            FROM main.subathon_milestone_definition_targets x LEFT JOIN own LEFT JOIN k
            ORDER BY x.ordinal LIMIT 65)
        UNION ALL SELECT * FROM (SELECT 3,m.ordinal,
              CASE WHEN length(m.milestone_ref)<=4096 THEN m.milestone_ref END,
              m.target_micro_points,m.score_micro_points,
              CASE WHEN length(m.completion_context_ref)<=4096 THEN m.completion_context_ref END,
              (m.definition_revision=k.r AND m.origin=0 AND m.operation_scope=h.i
               AND m.edit_ref IS NULL AND m.edit_occurrence_ref IS NULL
               AND typeof(m.milestone_ref)='blob' AND typeof(m.target_micro_points)='integer'
               AND typeof(m.score_micro_points)='integer'
               AND m.score_micro_points>=m.target_micro_points
               AND m.application_occurrence_ref=)" +
                         achieved_name("m.operation_ref", "m.ordinal") + R"(
               AND EXISTS(SELECT 1 FROM main.subathon_milestone_groups g
                  JOIN main.subathon_app_operations o USING(operation_scope,operation_ref)
                  JOIN main.subathon_app_results z USING(operation_scope,operation_ref)
                  JOIN main.subathon_rule_chain_units u ON u.receipt_id=o.receipt_id
                  JOIN main.subathon_app_balances b ON b.token=o.after_token
                  WHERE g.occurrence_ref=m.application_occurrence_ref
                  AND g.operation_scope=m.operation_scope AND g.operation_ref=m.operation_ref
                  AND g.milestone_ref=m.milestone_ref
                  AND g.definition_revision_ref=m.definition_revision
                  AND g.target_micro_points=m.target_micro_points
                  AND g.score_micro_points=m.score_micro_points
                  AND g.completion_context_ref=m.completion_context_ref
                  AND g.presentation_ms IS NULL AND g.gap_ms IS NULL AND )" +
                         achieved("g") + R"(
                  AND o.after_token=m.completion_context_ref
                  AND z.format_ref=CAST('rule-chain.unit-result.v1' AS BLOB)
                  AND u.installation_ref=h.i AND u.operation_scope=m.operation_scope
                  AND u.operation_ref=m.operation_ref AND u.purpose=0
                  AND b.balance_kind=2 AND b.target_ref=h.t AND b.units=m.score_micro_points))
              IS TRUE)" + state +
                         R"(
            FROM head h JOIN k JOIN main.subathon_milestone_prefix_members m
              ON m.installation_ref=h.i AND m.track_ref=h.t AND m.prefix_revision=h.revision)" +
                         joined + R"(
            ORDER BY m.ordinal LIMIT 65)
        ORDER BY 1,2)";
    return with +
           (head.isEmpty() ? QString{} : "SELECT *" + none + " FROM (" + head + ") UNION ALL ") +
           rows;
}
QList<QVariant> history_args(const ServerFileConfiguration &file) {
    return {QByteArray::fromStdString(file.milestones.track_ref),
            QByteArray::fromStdString(file.configuration_ref)};
}

// `rows` from the summary on, in the order of history_sql().
Source history(std::span<const SqlRow> rows, const ServerFileConfiguration &file) {
    const auto &targets = file.milestones.targets;
    if (rows.empty() || rows[0][0].toInt() != 1)
        return Unavailable{};
    if (!rows[0][1].toBool())
        return Derive{};
    const auto length = rows[0][3].toULongLong();
    if (rows[0][3].isNull() || !rows[0][6].toBool() || length > targets.size() ||
        rows.size() != 1 + targets.size() + length)
        return Unavailable{};
    Prefix prefix;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        const auto &row = rows[i];
        const bool member = i > targets.size();
        const auto at = member ? i - targets.size() - 1 : i - 1;
        if (row[0].toInt() != (member ? 3 : 2) || row[1].toULongLong() != at + 1 ||
            !row[6].toBool() || row[2].toByteArray().toStdString() != targets[at].milestone_ref ||
            row[3].toLongLong() != targets[at].target_micro_points)
            return Unavailable{};
        if (member)
            prefix.push_back({targets[at].milestone_ref, file.configuration_ref,
                              targets[at].target_micro_points, row[4].toLongLong(),
                              row[5].toByteArray().toStdString()});
    }
    return prefix;
}

// #1793: the server time of each member's operation, from the state that it left. Nothing when a
// fact is missing or contradicts another one.
std::optional<std::vector<std::int64_t>>
times(std::span<const SqlRow> members, const ServerFileConfiguration &file, const Prefix &prefix) {
    std::vector<std::int64_t> out;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const auto states = members[i].sliced(plain_columns);
        if (std::ranges::any_of(states, [](const QVariant &value) { return value.isNull(); }))
            return {};
        const auto state = detail::clock_head::decode_sas1(states[0].toByteArray());
        if (!state || state->configuration != file.configuration_ref ||
            state->basis != states[1].toByteArray().toStdString())
            return {};
        const auto &timer = state->timer;
        const std::array<qint64, state_columns - 2> facts{
            qint64(timer.lifecycle),  qint64(timer.phase),         timer.main_remaining_ms,
            timer.grace_remaining_ms, timer.awaiting_confirmation, state->debt};
        for (std::size_t n = 0; n < facts.size(); ++n)
            if (states[qsizetype(n) + 2].toLongLong() != facts[n])
                return {};
        if (state->balances.size() != 1 ||
            state->balances[0].kind != ApplicationBalanceKind::score ||
            state->balances[0].target_ref != file.milestones.track_ref ||
            state->balances[0].units != prefix[i].score_micro_points)
            return {};
        // The last clock step ends at the observation. No steps: the same retained observation.
        const auto &clock = state->clock;
        if (!clock.segments.empty() && clock.segments.back().utc_now_ms != clock.observed_utc_ms)
            return {};
        out.push_back(clock.observed_utc_ms);
    }
    return out;
}

struct Observed {
    ApplicationStateSnapshot head;
    Source source;
    std::vector<std::int64_t> times;
};
// One read-only snapshot. Check the durable recovery slot without sampling the timer.
// Keep all balance rows up to the second, so a wrong or extra row cannot disappear
// behind a track predicate. Only the bounded head token and an integer leave SQLite.
// Stored adds the history to the same statement and so to the same snapshot, and `timed` the
// states behind it.
std::optional<Observed> read_head(SqliteReader &reader, const ServerFileConfiguration &file,
                                  const Source &source, bool timed) {
    const bool history_too = std::holds_alternative<Stored>(source);
    const auto ref = QByteArray::fromStdString(file.configuration_ref);
    const auto &track = file.milestones.track_ref;
    const QString sql = R"(SELECT 0,0,h.token,NULL,
            CASE WHEN typeof(b.balance_kind)='integer' AND b.balance_kind=?
                 AND b.target_ref=? AND typeof(b.units)='integer' THEN b.units END,
            NULL,1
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
            LIMIT 2)";
    QList<QVariant> args{int(ApplicationBalanceKind::score),
                         QByteArray::fromStdString(track),
                         ref,
                         file.rules_document,
                         QByteArray::fromStdString(file.file_ref),
                         file.file_document};
    const auto result =
        history_too
            ? reader.read({history_sql(timed, sql), history_args(file) + args}, 2 + 1 + 65 + 65)
            : reader.read({sql, args}, 2);
    if (result.error != StorageError::none || result.rows.empty() ||
        (result.rows.size() > 1 && (!history_too || result.rows[1][0].toInt() == 0)))
        return {};
    const auto &row = result.rows.front();
    if (row.size() != plain_columns + (timed ? state_columns : 0) || row[0].toInt() != 0 ||
        row[2].isNull() || row[4].isNull())
        return {};
    ApplicationStateSnapshot head{};
    head.token = row[2].toByteArray().toStdString();
    head.configuration_ref = file.configuration_ref;
    head.balances = {{ApplicationBalanceKind::score, track, row[4].toLongLong()}};
    if (!history_too)
        return Observed{std::move(head), source, {}};
    const std::span rows(result.rows.cbegin() + 1, result.rows.cend());
    Observed out{std::move(head), history(rows, file), {}};
    if (const auto *prefix = std::get_if<Prefix>(&out.source); timed && prefix) {
        auto found = times(rows.last(prefix->size()), file, *prefix);
        if (!found)
            return {};
        out.times = std::move(*found);
    }
    return out;
}
} // namespace

QString achieved(const QString &g) {
    // The position after the stem, the operation and ':', read back as canonical decimal.
    const auto position = QString("CAST(CAST(substr(%1.occurrence_ref,%2+length(%1.operation_ref)) "
                                  "AS TEXT) AS INTEGER)")
                              .arg(g)
                              .arg(milestone_achieved_stem.size() + 2);
    return QString("(%1.released=1 AND NOT EXISTS(SELECT 1 FROM main.subathon_milestone_actions "
                   "WHERE occurrence_ref=%1.occurrence_ref) AND %2 BETWEEN 1 AND 64 AND "
                   "%1.occurrence_ref=%3)")
        .arg(g, position, achieved_name(g + ".operation_ref", position));
}

Source stored(const SqliteWorkSession &s, const ServerFileConfiguration &file) {
    const auto rows = s.execute({history_sql(false), history_args(file)});
    return history({rows.cbegin(), rows.cend()}, file);
}

std::optional<core::MilestoneProgressionData> progression(const ServerFileConfiguration &file,
                                                          const ApplicationStateSnapshot &head,
                                                          const Source &source, bool preview) {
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
        if (prefix && !preview && result.data().newly_completed_count != 0)
            return {};
        return result.data();
    } catch (const core::MilestoneProgressionFailure &) {
        return {};
    }
}

Reply observe(SqliteReader &reader, const ServerFileConfiguration *file, const Source &source,
              Body body) {
    auto failure = public_reply::failure(503, "unavailable");
    try {
        if (file && file->milestones.targets.size() <= 64) {
            if (const auto read = read_head(reader, *file, source, body == Body::details))
                return project(file, read->head, read->source, body, read->times);
        }
    } catch (const std::bad_alloc &) {
        // Keep the prebuilt failure available if the read cannot allocate its result.
    }
    return failure;
}

Reply details(SqliteReader &reader, const ServerFileConfiguration *file) {
    return observe(reader, file, Stored{}, Body::details);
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
