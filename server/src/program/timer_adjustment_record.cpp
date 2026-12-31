// SPDX-License-Identifier: GPL-3.0-or-later
#include "timer_adjustment_record.hpp"

#include "clock_head_move_p.hpp"
#include "sqlite_clock_follow_p.hpp"

#include <QtEndian>
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace subathon::server::program::adjustment {
namespace {
namespace ba = bundle_access;
namespace head = detail::clock_head;
using head::bytes;
using head::text;
using Data = core::TimerEditorialProposalData;
constexpr auto operation_scope = "timer.adjust.v1";
constexpr auto largest = std::numeric_limits<std::int64_t>::max();

template <class Integer> QByteArray big_endian(Integer value) {
    QByteArray out(sizeof value, '\0');
    qToBigEndian(value, out.data());
    return out;
}
QByteArray framed(const std::string &value) {
    return big_endian(quint32(value.size())) + bytes(value);
}
QVariant none() { return QVariant(QMetaType::fromType<qint64>()); }
QVariant number(const std::optional<std::int64_t> &value) {
    return value ? QVariant(qint64(*value)) : none();
}

// The columns of the table in their order, and how clock_select bounds each.
const QStringList columns{
    "root_revision",       "root_ordinal",    "installation_ref", "timer_ref",
    "actor_ref",           "operation_ref",   "revision_before",  "revision_after",
    "permission_revision", "observed_utc_ms", "reason",           "requested_ms",
    "negative_policy",     "cap_ms",          "main_ms_before",   "grace_ms_before",
    "debt_ms_before",      "phase_before",    "waiting_before",   "lifecycle_before",
    "main_ms_after",       "grace_ms_after",  "debt_ms_after",    "phase_after",
    "waiting_after",       "lifecycle_after", "transitions",      "main_adjustment_ms",
    "debt_repaid_ms",      "debt_added_ms",   "cap_limited_ms",   "unapplied_ms"};
constexpr auto kinds = "ssrrrrrrrsrsssssssssssssssdsssss";
enum Column {
    root_at,
    actor_at = 4,
    operation_at,
    before_at,
    permission_at = 8,
    reason_at = 10,
    requested_at,
    policy_at
};

// The identities of timer-editorial-commands-api-v1 §4. No difference here can overflow: both
// sides are nonnegative, or both are not positive.
bool exact(const Data &d) {
    const auto &[q, m, p, a, c, u] = *d.adjustment;
    const auto &x = *d.observed_before, &y = *d.accepted_after;
    const auto main = x.timer.main_remaining_ms, debt = x.time_debt_ms;
    for (const auto value : {p, a, c, main, debt, x.timer.grace_remaining_ms,
                             y.timer.main_remaining_ms, y.timer.grace_remaining_ms, y.time_debt_ms})
        if (value < 0)
            return false;
    if (y.timer.main_remaining_ms - main != m || y.time_debt_ms - debt != a - p)
        return false;
    if (q >= 0) {
        const auto room = x.maximum_remaining_ms
                              ? std::max<std::int64_t>(*x.maximum_remaining_ms - main, 0)
                              : largest;
        return p == std::min(q, debt) && m == std::min(q - p, room) && c == q - p - m && a == 0 &&
               u == 0;
    }
    if (m != std::max(q, -main) || p != 0 || c != 0)
        return false;
    const auto rest = q - m; // not positive
    switch (*std::get<core::TimerSignedDelta>(d.input.command.payload).negative_policy) {
    case core::RefundDeficitPolicy::StopAtZero:
        return a == 0 && u == rest;
    case core::RefundDeficitPolicy::CarryTimeDebt:
        return a + rest == 0 && u == 0;
    case core::RefundDeficitPolicy::RequireReview:
        return rest == 0 && a == 0 && u == 0;
    }
    return false;
}

// The whole row of an accepted correction. It is written once and compared on every use.
SqlRow cells(const Bound &bound, const Correction &correction) {
    const auto &d = correction.data;
    const auto &command = d.input.command;
    const auto &delta = std::get<core::TimerSignedDelta>(command.payload);
    const auto mask = std::uint8_t(command.expected_revision.front());
    SqlRow row{correction.root,
               qint64(0),
               bytes(bound.installation),
               bytes(bound.timer),
               bytes(*command.actor),
               bytes(command.operation),
               bytes(command.expected_revision),
               bytes(revision(bound, d.accepted_after->timer, mask, correction.root)),
               big_endian(quint64(std::stoull(*d.input.access.permission_revision))),
               qint64(d.input.final_utc_ms),
               command.reason ? QVariant(bytes(*command.reason)) : none(),
               qint64(delta.requested_ms),
               delta.negative_policy ? QVariant(qint64(*delta.negative_policy)) : none(),
               number(bound.cap)};
    for (const auto *values : {&*d.observed_before, &*d.accepted_after}) {
        const auto &timer = values->timer;
        row += SqlRow{qint64(timer.main_remaining_ms),
                      qint64(timer.grace_remaining_ms),
                      qint64(values->time_debt_ms),
                      qint64(timer.phase),
                      qint64(timer.awaiting_confirmation ? 1 : 0),
                      qint64(timer.lifecycle)};
    }
    QByteArray transitions;
    const auto batch = [&](const core::TimerEditorialTransitionBatch &one) {
        transitions.append(char(one.count));
        for (std::size_t i = 0; i < one.count; ++i)
            transitions.append(char(one.entries[i]));
    };
    std::ranges::for_each(d.observation_transitions, batch);
    batch(d.editorial_transitions);
    const auto &a = *d.adjustment;
    return row + SqlRow{transitions,
                        qint64(a.main_adjustment_ms),
                        qint64(a.debt_repaid_ms),
                        qint64(a.debt_added_ms),
                        qint64(a.cap_limited_ms),
                        qint64(a.unapplied_ms)};
}

// The root of the scoped operation, at most one by its index.
struct Root {
    ba::ClockSelect select;
    SqlRows rows;
};
Root own_root(const SqliteWorkSession &session, const Bound &bound,
              const ApplicationOperationKey &operation) {
    auto select = ba::clock_select(
        {"revision",        "ordinal",         "kind",          "installation_ref",
         "timer_ref",       "lineage_ref",     "base_token",    "configuration_ref",
         "ledger_revision", "operation_scope", "operation_ref", "episode_ref",
         "schedule_id",     "nominal_ms",      "fold_run",      "member_count",
         "link_revision",   "link_ordinal",    "page_no",       "format_version",
         "document"},
        "sssrrrrrsrrrrsssssssd",
        "FROM main.subathon_clock_evidence WHERE kind=0 AND installation_ref=? AND "
        "operation_scope=? AND operation_ref=? LIMIT 2",
        {bytes(bound.installation), bytes(operation.operation_scope),
         bytes(operation.operation_ref)});
    auto rows = session.execute(select.statement);
    return {std::move(select), std::move(rows)};
}

// A state whose document says the same as its typed row and which has the bound settings.
std::optional<head::Sas1> coherent(const Bound &bound, const ApplicationStateSnapshot &state) {
    auto document = head::decode_sas1(state.envelope.document);
    if (!document || state.envelope.format_ref != head::state_format ||
        state.configuration_ref != bound.config.configuration_ref ||
        document->configuration != state.configuration_ref ||
        !head::same(document->timer, state.timer) || document->debt != state.time_debt_ms ||
        !std::ranges::equal(document->balances, state.balances, bundle_detail::same_balance))
        return {};
    return document;
}

QList<QVariant> timer_key(const Bound &bound) {
    return {bytes(bound.installation), bytes(bound.timer)};
}
constexpr auto of_timer = "FROM main.subathon_timer_adjustments WHERE installation_ref=? AND "
                          "timer_ref=? ";

// The selected record, at most one. Everything but the command itself is calculated again from
// its own root and the two states, and then has to be the stored row, cell by cell.
std::optional<Correction> proved(const SqliteWorkSession &session, const Bound &bound,
                                 const QString &which, const QList<QVariant> &keys) {
    const auto select = ba::clock_select(columns, kinds, of_timer + which, keys);
    const auto rows = session.execute(select.statement);
    if (rows.isEmpty())
        return {};
    const auto sound = [&session](bool holds) {
        if (!holds)
            detail::CatalogWriterAccess::refuse_closure(session);
    };
    const auto &row = rows.front();
    sound(rows.size() == 1 && ba::main_width(row, select) == columns.size());
    const auto blob = [&](int at) { return text(row[at].toByteArray()); };
    const auto absent = [&](int at) { return ba::stored_as(row, select.cells[at], "null"); };
    Command command{blob(actor_at),
                    blob(operation_at),
                    blob(before_at),
                    {},
                    {row[requested_at].toLongLong(), {}}};
    if (!absent(reason_at))
        command.reason = blob(reason_at);
    if (!absent(policy_at))
        command.delta.negative_policy = core::RefundDeficitPolicy(row[policy_at].toInt());
    const auto permission = row[permission_at].toByteArray();
    Correction correction{row[root_at].toLongLong(), {}};
    sound(command.revision.size() == 33 && permission.size() == 8);

    const auto operation = key(bound, command.actor, command.operation);
    const auto root = own_root(session, bound, operation);
    sound(root.rows.size() == 1 && ba::main_width(root.rows.front(), root.select) == 21);
    const auto &own = root.rows.front();
    const auto body = ba::decode_root(own[20].toByteArray());
    sound(body.has_value());
    const auto g = body->counters[0], r = body->counters[1];
    sound(r >= 1 && g >= r && g < largest && r == correction.root - 1 &&
          body->after == bytes(head::generated_ref(operation, state_purpose)));
    sound(ba::same_cells(
        own, root.select,
        {r + 1,
         qint64(0),
         qint64(0),
         bytes(bound.installation),
         bytes(bound.timer),
         bytes(bound.lineage),
         body->after,
         bytes(bound.config.configuration_ref),
         own[8].toLongLong(),
         bytes(operation.operation_scope),
         bytes(operation.operation_ref),
         none(),
         none(),
         none(),
         none(),
         qint64(1),
         none(),
         none(),
         none(),
         qint64(1),
         ba::clock_root_document(operation, body->before, body->after, g, r, g + 1, r + 1)}));

    const auto before = detail::LiveClockStore::state(session, text(body->before));
    const auto after = detail::LiveClockStore::state(session, text(body->after));
    const auto was = coherent(bound, before), is = coherent(bound, after);
    sound(was && is && is->basis == before.token && is->policy == was->policy &&
          std::ranges::equal(is->balances, was->balances, bundle_detail::same_balance));
    const auto &steps = is->clock.segments;
    const auto mask = std::uint8_t(command.revision.front());
    const auto unpaused = [](const core::TimerClockStep &step) { return !step.paused; };
    sound(mask < 64 && !(mask & (1u << unsigned(core::PauseReason::RecoveryReview))) &&
          !steps.empty() && steps.back().paused == (mask != 0) &&
          std::all_of(steps.begin(), steps.end() - 1, unpaused) &&
          steps.back().utc_now_ms == is->clock.observed_utc_ms);

    const auto prior =
        session.execute({QString("SELECT root_revision ") + of_timer +
                             "AND root_revision<? ORDER BY root_revision DESC LIMIT 1",
                         timer_key(bound) + QList<QVariant>{correction.root}});
    sound(command.revision ==
          revision(bound, before.timer, mask,
                   prior.isEmpty() ? qint64(0) : prior.front().front().toLongLong()));
    correction.data = project(bound, command, qFromBigEndian<quint64>(permission.constData()),
                              before.timer, before.time_debt_ms, steps);
    const auto &result = correction.data.accepted_after;
    sound(result && head::same(result->timer, after.timer) &&
          result->time_debt_ms == after.time_debt_ms &&
          ba::same_cells(row, select, cells(bound, correction)));
    return correction;
}
} // namespace

std::uint8_t pause_mask(const core::PauseReasons &reasons) {
    unsigned mask = 0;
    for (const auto reason : reasons)
        mask |= 1u << unsigned(reason);
    return std::uint8_t(mask);
}

std::string revision(const Bound &bound, const core::TimerState &timer, std::uint8_t mask,
                     qint64 root) {
    auto facts = QByteArray("timer.adjust.rev.v1") + framed(bound.installation) +
                 framed(bound.timer) + framed(bound.config.configuration_ref);
    for (const unsigned fact : {unsigned(timer.lifecycle), unsigned(timer.phase),
                                unsigned(timer.awaiting_confirmation), unsigned(mask)})
        facts.append(char(fact));
    return text(QByteArray(1, char(mask)) + head::sha256(facts + big_endian(root)));
}

ApplicationOperationKey key(const Bound &bound, const std::string &actor,
                            const std::string &operation) {
    return {operation_scope, text(head::sha256(framed(bound.installation) + framed(bound.timer) +
                                               framed(actor) + framed(operation)))};
}

Data project(const Bound &bound, const Command &command, std::uint64_t permission,
             const core::TimerState &timer, std::int64_t debt,
             const std::vector<core::TimerClockStep> &steps) {
    core::TimerEditorialInput input;
    input.current = {command.revision, {timer, debt, bound.cap, bound.config.config}};
    input.command = {command.operation, command.revision, command.actor, command.reason,
                     command.delta};
    input.access = {core::TimerEditorialAccessState::allowed, std::to_string(permission)};
    input.observations = steps;
    input.final_utc_ms = steps.empty() ? std::int64_t{0} : steps.back().utc_now_ms;
    core::TimerEditorialLimits limits;
    limits.reference_bytes = 256;
    auto data = core::project_timer_editorial_command(input, limits).data();
    if (data.disposition == core::TimerEditorialDisposition::accepted && !exact(data))
        throw std::logic_error("A time correction is not exact");
    return data;
}

std::int64_t actual(const core::TimerEditorialAdjustment &a) {
    // Within the request: only one of the two debt numbers is ever set.
    return a.main_adjustment_ms + a.debt_repaid_ms - a.debt_added_ms;
}

std::optional<Correction> find(const SqliteWorkSession &session, const Bound &bound,
                               const std::string &actor, const std::string &operation) {
    auto found = proved(session, bound, "AND actor_ref=? AND operation_ref=? LIMIT 2",
                        timer_key(bound) + QList<QVariant>{bytes(actor), bytes(operation)});
    // A root without its record is no free operation.
    if (!found && !own_root(session, bound, key(bound, actor, operation)).rows.isEmpty())
        detail::CatalogWriterAccess::refuse_closure(session);
    return found;
}

std::optional<Correction> latest(const SqliteWorkSession &session, const Bound &bound) {
    auto found = proved(session, bound, "ORDER BY root_revision DESC LIMIT 1", timer_key(bound));
    // The newest record may be gone or say another timer. Its clock root still tells. The index
    // holds the roots by operation scope, so this reads those of the corrections only.
    const auto above = session.execute(
        {"SELECT 1 FROM main.subathon_clock_evidence INDEXED BY subathon_clock_operation_once "
         "WHERE kind=0 AND installation_ref=? AND operation_scope=? AND timer_ref=? AND "
         "revision>? LIMIT 1",
         {bytes(bound.installation), QByteArray(operation_scope), bytes(bound.timer),
          found ? found->root : qint64(0)}});
    if (!above.isEmpty())
        detail::CatalogWriterAccess::refuse_closure(session);
    return found;
}

void insert(const SqliteWorkSession &session, const Bound &bound, const Correction &correction) {
    const auto row = cells(bound, correction);
    (void)session.execute({"INSERT INTO main.subathon_timer_adjustments(" + columns.join(',') +
                               ") VALUES(" + QString("?,").repeated(columns.size() - 1) + "?)",
                           row});
    (void)ba::clock_changes(session);
    const auto &command = correction.data.input.command;
    const auto stored = find(session, bound, *command.actor, command.operation);
    if (!stored || cells(bound, *stored) != row)
        detail::CatalogWriterAccess::refuse_closure(session);
}
} // namespace subathon::server::program::adjustment
