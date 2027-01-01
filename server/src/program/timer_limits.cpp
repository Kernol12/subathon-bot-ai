// SPDX-License-Identifier: GPL-3.0-or-later
// #1845 part A: TimerPorts::limits and TimerPorts::propose, which read the running timer and
// calculate a changed maximum or fixed end. Contract: docs/contracts/timer-limit-proposals-v1.md.
#include "clock_head_move_p.hpp"
#include "timer_adjustment_record.hpp"
#include "timer_ports.hpp"

#include <QtEndian>
#include <algorithm>
#include <stdexcept>

namespace subathon::server::program {
namespace {
namespace head = detail::clock_head;
using Steps = std::vector<core::TimerClockStep>;
constexpr std::size_t reference_bytes = 256;

template <class Integer> void append(QByteArray &out, Integer value) {
    char bytes[sizeof value];
    qToBigEndian(value, bytes);
    out.append(bytes, sizeof value);
}

std::string revision(const std::string &installation, const std::string &timer,
                     const detail::LiveStoredCut &cut, const core::TimerEditorialValues &values) {
    QByteArray facts = "timer.limits.rev.v1";
    for (const auto *one : {&installation, &timer, &cut.timer_lineage, &cut.head.configuration_ref,
                            &cut.head.token}) {
        append(facts, quint32(one->size()));
        facts += head::bytes(*one);
    }
    append(facts, cut.revision);
    for (const auto &limit : {values.maximum_remaining_ms, values.config.hard_end_utc_ms}) {
        facts.append(char(limit ? 1 : 0));
        if (limit)
            append(facts, qint64(*limit));
    }
    return head::text(head::sha256(facts));
}

// The core checks the sizes in its own input. They are checked here before the copy into it.
bool fits(const core::TimerEditorialCommand &command, const core::TimerEditorialAccess &access) {
    const auto small = [](const std::string &text) { return text.size() <= reference_bytes; };
    const auto *cap = std::get_if<core::TimerCapReplacement>(&command.payload);
    return small(command.operation) && small(command.expected_revision) &&
           (!command.actor || small(*command.actor)) &&
           (!command.reason || small(*command.reason)) &&
           (!access.permission_revision || small(*access.permission_revision)) &&
           (!cap || !cap->warning_preview || small(cap->warning_preview->revision));
}

// The steps from the head to now. Absent when the clock's cut does not belong to the stored one.
std::optional<Steps> observed(const detail::LiveStoredCut &cut, const detail::LiveCut &live) {
    const auto lifecycle = cut.head.timer.lifecycle;
    const auto &beat = cut.heartbeat;
    const auto &steps = live.segments;
    if (live.head_token != cut.head.token || live.clock_lineage != cut.clock_lineage ||
        live.paused == cut.pause.reasons.empty())
        return {};
    if (lifecycle == core::TimerLifecycle::Finished) {
        if (beat || !steps.empty())
            return {};
        return Steps{{0, live.utc_ms, live.paused}}; // for the core only, which needs a step
    }
    if (lifecycle != core::TimerLifecycle::Active || steps.size() != (beat ? 2U : 1U))
        return {};
    const auto &first = steps.front(), &last = steps.back();
    if ((beat && (first.elapsed_ms != beat->elapsed_ms || first.utc_now_ms != beat->utc_now_ms ||
                  first.paused != beat->paused)) ||
        last.elapsed_ms < 0 || last.utc_now_ms != live.utc_ms || last.paused != live.paused)
        return {};
    return steps;
}
} // namespace

std::optional<TimerLimits> TimerPorts::limits(Program &program, const SqliteWorkSession &session) {
    const auto *file = program.configuration(); // the settings of this turn (#1716)
    if (!file)
        throw std::logic_error("The timer has no settings in force");
    const auto &timer = file->timer;
    auto cut = detail::LiveClockStore::editable(session, program.installation_, timer.timer_ref,
                                                {file->configuration_ref, timer.config});
    if (!cut)
        return {};
    const core::TimerEditorialValues values{cut->head.timer, cut->head.time_debt_ms,
                                            timer.maximum_main_ms, timer.config};
    auto token = revision(program.installation_, timer.timer_ref, *cut, values);
    const auto mask = adjustment::pause_mask(cut->pause.reasons);
    return TimerLimits{std::move(*cut), {std::move(token), values}, mask};
}

std::optional<core::TimerEditorialProposalData>
TimerPorts::propose(const TimerLimits &read, const detail::LiveCut &live,
                    const core::TimerEditorialCommand &command,
                    const core::TimerEditorialAccess &access) {
    if (!std::holds_alternative<core::TimerCapReplacement>(command.payload) &&
        !std::holds_alternative<core::TimerDeadlineReplacement>(command.payload))
        return {};
    if (!fits(command, access))
        throw core::TimerEditorialFailure(core::TimerEditorialError::input_limit);
    auto steps = observed(read.cut, live);
    if (!steps)
        return {};
    core::TimerEditorialLimits bounds;
    bounds.reference_bytes = reference_bytes;
    auto data = core::project_timer_editorial_command(
                    {read.current, command, access, std::move(*steps), live.utc_ms}, bounds)
                    .data();
    if (!data.observed_before)
        return data;
    // The core has observed the same time as the clock.
    std::vector<core::TimerTransition> transitions;
    for (const auto &batch : data.observation_transitions)
        transitions.insert(transitions.end(), batch.entries.begin(),
                           batch.entries.begin() + batch.count);
    if (!head::same(data.observed_before->timer, live.advanced) || transitions != live.transitions)
        return {};
    return data;
}
} // namespace subathon::server::program
