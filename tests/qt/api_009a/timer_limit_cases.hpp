// SPDX-License-Identifier: GPL-3.0-or-later
// #1845 part A: rows A01 to A10 of timer-limit-proposals-v1.md, which credit_tests.cpp runs on the
// real program. Revisions and results are laid out here from that contract and the stored
// identities, never from a product result.
#pragma once
#include "adjustment_cases.hpp"

namespace api009a4::timer_limits {
using correction::be64, correction::Case, correction::raw, correction::sha, correction::Steps;
using Data = core::TimerEditorialProposalData;
using Command = core::TimerEditorialCommand;
using Batch = core::TimerEditorialTransitionBatch;
using Warning = core::TimerCapWarning;
using Access = core::TimerEditorialAccess;
using May = core::TimerEditorialAccessState;
using End = core::TimerEditorialDisposition;
using Cap = core::TimerCapReplacement;
using Choice = core::TimerCapChoice;
using Deadline = core::TimerDeadlineReplacement;
using T = core::TimerTransition;
using Number = std::optional<std::int64_t>;
const std::vector<T> ended{T::HardEndReached, T::Finished};

// The timer with its settings. Grace is always the full one of the file, fresh each time.
struct State {
    std::int64_t main = 100;
    Number cap = {}, end = {};
    std::int64_t debt = 0;
    int phase = 0, life = 1, mode = 1; // Main, Active and an end with Grace
};
struct Try {
    const char *operation;
    core::TimerEditorialPayload payload;
    std::optional<std::string> reason = {};
    std::string revision = {}; // empty: the present one
    Access access = {May::allowed, "4"};
};
struct Want {
    std::optional<State> before, after = {}; // observed and accepted
    Steps steps = {{0, 1000, false}};
    std::vector<T> edit = {};
    Number reduced = {}; // requested and actual Main, beside four zeros
    std::optional<Warning> warning = {};
    End disposition = End::accepted;
    std::vector<T> seen = {}; // by the last step
};

inline core::TimerEditorialValues values(const State &s) {
    return {{core::TimerLifecycle(s.life), core::CountdownPhase(s.phase), s.main, 120000, false},
            s.debt,
            s.cap,
            {core::TimerEndMode(s.mode), 120000, core::GraceReuse::Fresh, s.end}};
}
inline Batch batch(const std::vector<T> &transitions) {
    Batch out{std::uint8_t(transitions.size()), {}};
    std::ranges::copy(transitions, out.entries.begin());
    return out;
}

// ---- The whole result in words, because its types have no comparison ----
inline QByteArray words(std::initializer_list<Number> numbers) {
    QByteArray out;
    for (const auto &one : numbers)
        out += (one ? QByteArray::number(qint64(*one)) : QByteArray("null")) + ' ';
    return out;
}
inline QByteArray words(const std::optional<std::string> &text) {
    return text ? '+' + framed(raw(*text)) : QByteArray("null");
}
inline QByteArray words(const std::optional<core::TimerEditorialValues> &v) {
    if (!v)
        return "null";
    const auto &t = v->timer;
    const auto &c = v->config;
    return words({int(t.lifecycle), int(t.phase), t.main_remaining_ms, t.grace_remaining_ms,
                  int(t.awaiting_confirmation), v->time_debt_ms, v->maximum_remaining_ms,
                  int(c.end_mode), c.grace_duration_ms, int(c.grace_reuse), c.hard_end_utc_ms});
}
inline QByteArray words(const Batch &b) {
    auto out = words({b.count});
    for (std::size_t i = 0; i < b.count; ++i)
        out += words({int(b.entries.at(i))});
    return out + ';';
}
inline QByteArray words(const Command &c) {
    auto out = words(std::optional(c.operation)) + words(std::optional(c.expected_revision)) +
               words(c.actor) + words(c.reason) + words({qint64(c.payload.index())});
    if (const auto *end = std::get_if<Deadline>(&c.payload))
        out += words({end->hard_end_utc_ms});
    if (const auto *cap = std::get_if<Cap>(&c.payload)) {
        out +=
            words({cap->maximum_remaining_ms, cap->choice ? Number(int(*cap->choice)) : Number()});
        if (const auto &p = cap->warning_preview)
            out += words(std::optional(p->revision)) +
                   words({p->main_remaining_ms, p->old_cap_ms, p->proposed_cap_ms});
    }
    return out;
}
inline std::vector<std::pair<std::string, QByteArray>> words(const Data &d) {
    const auto &in = d.input;
    QByteArray steps, seen, six = "null", warning = "null";
    for (const auto &step : in.observations)
        steps += words({step.elapsed_ms, step.utc_now_ms, int(step.paused)}) + ';';
    for (const auto &one : d.observation_transitions)
        seen += words(one);
    if (const auto &a = d.adjustment)
        six = words({a->requested_ms, a->main_adjustment_ms, a->debt_repaid_ms, a->debt_added_ms,
                     a->cap_limited_ms, a->unapplied_ms});
    if (const auto &w = d.warning)
        warning = words({w->main_remaining_ms, w->old_cap_ms, w->proposed_cap_ms, w->reduction_ms});
    return {{"disposition", words({int(d.disposition), int(d.prerequisite)})},
            {"steps", steps + words({in.final_utc_ms})},
            {"current values", words(std::optional(in.current.values))},
            {"observed values", words(d.observed_before)},
            {"accepted values", words(d.accepted_after)},
            {"observed transitions", seen},
            {"editorial transitions", words(d.editorial_transitions)},
            {"adjustment", six},
            {"warning", warning},
            {"access", words({int(in.access.state)}) + words(in.access.permission_revision)},
            {"revision", words(std::optional(in.current.revision))},
            {"command", words(in.command)}};
}

// ---- The program ----
struct Seen {
    std::optional<core::TimerEditorialSnapshot> current;
    qint64 root = 0;
    int mask = 0;
    std::optional<Data> proposal;
};
// One work that only reads: the checked limits and, for a command, the clock's cut as `change`
// leaves it and the proposal over both.
template <class Ports = TimerPorts>
Seen look(Credit &c, const Command *command = nullptr, const Access &access = {},
          const std::function<void(sd::LiveCut &)> &change = {}) {
    Seen out;
    const auto image = c.r.image();
    c.work([&](auto &s) {
        if constexpr (requires { Ports::limits(*c.r.program, s); }) {
            const auto read = Ports::limits(*c.r.program, s);
            if (!read)
                return;
            out = {read->current, read->cut.revision, read->mask, {}};
            if (!command)
                return;
            auto live = std::get<sd::LiveCut>(c.r.program->project(read->cut.head));
            if (change)
                change(live);
            out.proposal = Ports::propose(*read, live, *command, access);
        } else
            require(false, "the checked limits read is missing");
    });
    require(c.r.image() == image, "a read or a proposal leaves the store unchanged");
    return out;
}

struct Rig {
    Case k;
    State now; // the committed one with the settings in force
    Rig(const QByteArray &bytes, State state, bool start = true) : k(bytes, start), now(state) {}

    qint64 root() {
        return k.c.r.inspect("SELECT revision FROM subathon_clock_checkpoint")[0][0].toLongLong();
    }
    std::string revision() {
        const auto at = root();
        const auto row = k.c.r.inspect("SELECT installation_ref,timer_ref,lineage_ref,"
                                       "configuration_ref,base_token FROM subathon_clock_evidence "
                                       "WHERE ordinal=0 AND revision=" +
                                       QString::number(at))[0];
        require(row[0] == QByteArray("I") && row[1] == QByteArray("main") &&
                    row[3] == raw(k.c.file.configuration_ref) && row[4] == raw(k.c.head().token),
                "the identities of the root");
        QByteArray facts = "timer.limits.rev.v1";
        for (const auto &one : row)
            facts += framed(one.toByteArray());
        facts += be64(at);
        for (const auto &limit : {now.cap, now.end})
            facts += limit ? QByteArray(1, 1) + be64(*limit) : QByteArray(1, 0);
        return sha(facts).toStdString();
    }
    // The read alone, with a sample that it has to leave.
    void reads(qint64 at, int mask) {
        k.c.r.next = {{70000, 71000}};
        const auto seen = look(k.c);
        require(k.c.r.next.size() == 1, "the read takes no clock sample");
        k.c.r.next.clear();
        require(seen.current && words(seen.current->values) == words(values(now)), "the settings");
        require(root() == at && seen.root == at && seen.mask == mask, "root and pause mask");
        require(seen.current->revision.size() == 32 && seen.current->revision == revision(),
                "the revision");
    }
    core::TimerCapWarningPreview preview(std::int64_t main, std::int64_t proposed) {
        return {revision(), main, now.cap, proposed};
    }
    Command command(const Try &t) {
        return {t.operation, t.revision.empty() ? revision() : t.revision, "A", t.reason,
                t.payload};
    }
    void expect(const Try &t, const Want &want) {
        Data d;
        d.input = {{revision(), values(now)},
                   command(t),
                   t.access,
                   want.steps,
                   want.steps.back().utc_now_ms};
        d.disposition = want.disposition;
        if (want.before) {
            d.observed_before = values(*want.before);
            d.observation_transitions.resize(want.steps.size());
            d.observation_transitions.back() = batch(want.seen);
        }
        if (want.after)
            d.accepted_after = values(*want.after);
        d.editorial_transitions = batch(want.edit);
        if (want.reduced)
            d.adjustment = core::TimerEditorialAdjustment{*want.reduced, *want.reduced, 0, 0, 0, 0};
        d.warning = want.warning;
        const auto seen = look(k.c, &d.input.command, t.access);
        const std::string name = t.operation;
        require(seen.proposal.has_value(), name + ": a proposal");
        const auto is = words(*seen.proposal), expected = words(d);
        for (std::size_t i = 0; i < expected.size(); ++i)
            require(is[i].second == expected[i].second,
                    name + ": " + expected[i].first +
                        (i < 9 ? " " + is[i].second.toStdString() + ", expected " +
                                     expected[i].second.toStdString()
                               : std::string()));
    }
    // Without a proposal once `change` has made the clock's cut another one.
    void refuses(const Try &t, const std::string &what,
                 const std::function<void(sd::LiveCut &)> &change = {}) {
        const auto one = command(t);
        const auto seen = look(k.c, &one, t.access, change);
        require(seen.current && !seen.proposal, "no proposal: " + what);
    }
};
inline QByteArray endsAt(const char *utc) {
    return edit(fileFor(100), R"("hard_end_utc_ms": null)",
                QByteArray(R"("hard_end_utc_ms": )") + utc);
}

inline void A01() {
    Rig g(fileFor(100, true), {.cap = 82000}, false);
    require(!look(g.k.c).current, "Ready has no cut");
    g.k.c.begin();
    g.reads(1, 0);
    g.reads(1, 0);
    g.k.c.manual(true);
    g.reads(2, 1);
}
inline void A02() {
    Rig g(fileFor(100), {});
    const auto preview = g.preview(100, 60);
    const Warning warning{100, {}, 60, 40};
    g.expect({"ask", Cap{60, {}, {}}},
             {.before = State{}, .warning = warning, .disposition = End::cap_choice_required});
    g.expect({"keep", Cap{60, Choice::keep, preview}, ""},
             {.before = State{}, .after = State{.cap = 60}, .warning = warning});
    g.expect({"reduce", Cap{60, Choice::reduce, preview}, "too long"},
             {.before = State{},
              .after = State{.main = 60, .cap = 60},
              .reduced = -40,
              .warning = warning});
    g.expect({"abort", Cap{60, Choice::abort, preview}},
             {.before = State{}, .warning = warning, .disposition = End::aborted});
}
inline void A03() {
    Rig g(fileFor(100, true), {.cap = 82000});
    for (const auto &[name, cap] :
         {std::pair{"equal", Number(100)}, {"above", Number(101)}, {"none", Number()}})
        g.expect({name, Cap{cap, {}, {}}}, {.before = g.now, .after = State{.cap = cap}});
}
inline void A04() {
    Rig g(fileFor(80000), {.main = 80000});
    const auto old = g.revision();
    const Cap reduce{60000, Choice::reduce, g.preview(80000, 60000)};
    g.expect({"ask", Cap{60000, {}, {}}}, {.before = g.now,
                                           .warning = Warning{80000, {}, 60000, 20000},
                                           .disposition = End::cap_choice_required});
    require(g.k.c.r.fire({5000, 6000}), "heartbeat");
    g.reads(1, 0);
    require(g.revision() == old, "a heartbeat keeps the revision");
    g.k.c.r.now = {5010, 6010};
    g.expect({"reduce", reduce, {}, old}, {.before = State{.main = 74990},
                                           .after = State{.main = 60000, .cap = 60000},
                                           .steps = {{5000, 6000, false}, {10, 6010, false}},
                                           .reduced = -14990,
                                           .warning = Warning{74990, {}, 60000, 14990}});
    g.k.c.r.now = {20001, 21001};
    g.expect({"late", reduce, {}, old}, {.before = State{.main = 59999},
                                         .after = State{.main = 59999, .cap = 60000},
                                         .steps = {{5000, 6000, false}, {15001, 21001, false}},
                                         .reduced = 0});
}
inline void A05() {
    Rig g(fileFor(80000), {.main = 80000});
    const auto old = g.revision();
    const Cap reduce{60000, Choice::reduce, g.preview(80000, 60000)};
    Cheer lane(g.k.c);
    lane.ready();
    g.k.c.enter();
    require(g.k.c.turn(Outcome::committed) && g.k.c.follows(85000), "the Cheer is credited");
    g.now.main = 85000;
    require(g.revision() != old, "a credit changes the revision");
    g.expect({"stale", reduce, {}, old}, {.before = {}, .disposition = End::revision_conflict});
    g.expect({"fresh", Cap{60000, {}, {}}}, {.before = g.now,
                                             .warning = Warning{85000, {}, 60000, 25000},
                                             .disposition = End::cap_choice_required});
    for (const auto &[may, end] :
         {std::pair{May::denied, End::access_denied}, {May::unknown, End::access_unknown}})
        g.expect({"stale", reduce, {}, old, {may, {}}}, {.before = {}, .disposition = end});
}
inline void A06() {
    Rig g(fileFor(100), {});
    g.k.c.manual(true);
    g.k.c.r.now = {10, 1010};
    g.expect({"zero", Cap{0, Choice::reduce, g.preview(100, 0)}},
             {.before = State{},
              .after = State{.main = 0, .cap = 0, .phase = 1},
              .steps = {{10, 1010, true}},
              .edit = {T::MainExpired, T::GraceStarted},
              .reduced = -100,
              .warning = Warning{100, {}, 0, 100}});
    g.reads(2, 1);
}
inline void A07() {
    Rig g(fileFor(100), {});
    g.k.accept({-150, "one", correction::carry}, {100}, {0, 120000, 50, 1}, "00020001",
               {-150, -100, 0, 50, 0, 0});
    g.now = {.main = 0, .debt = 50, .phase = 1};
    g.expect({"zero", Cap{0, {}, {}}},
             {.before = g.now, .after = State{.main = 0, .cap = 0, .debt = 50, .phase = 1}});
    g.expect({"end", Deadline{1000}},
             {.before = g.now,
              .after = State{.main = 0, .end = 1000, .debt = 50, .phase = 1, .life = 2},
              .edit = ended});
}
inline void A08() {
    const Steps paused{{0, 1000, true}};
    {
        Rig g(fileFor(100), {});
        g.k.c.manual(true);
        g.expect({"future", Deadline{1001}},
                 {.before = State{}, .after = State{.end = 1001}, .steps = paused});
        for (const auto &[name, utc] : {std::pair{"now", 1000}, {"past", 999}})
            g.expect({name, Deadline{utc}}, {.before = State{},
                                             .after = State{.end = utc, .life = 2},
                                             .steps = paused,
                                             .edit = ended});
        g.reads(2, 1);
    }
    Rig g(endsAt("1001"), {.end = 1001});
    g.k.c.manual(true);
    for (const auto &[name, end] : {std::pair{"later", Number(2000)}, {"none", Number()}})
        g.expect({name, Deadline{end}},
                 {.before = g.now, .after = State{.end = end}, .steps = paused});
    g.reads(2, 1);
}
inline void A09() {
    Rig g(endsAt("1000"), {.end = 1000}, false);
    g.k.c.r.now = {0, 999};
    g.k.c.begin();
    g.k.c.r.now = {1, 1000};
    for (const auto &[name, end] : {std::pair{"later", Number(2000)}, {"none", Number()}})
        g.expect({name, Deadline{end}}, {.before = State{.end = 1000, .life = 2},
                                         .after = State{.end = end, .life = 2},
                                         .steps = {{1, 1000, false}},
                                         .seen = ended});
}
inline void A10() {
    const Try late{"late", Deadline{100000}};
    {
        Rig g(edit(fileFor(100), R"("end_mode": "grace")", R"("end_mode": "immediate")"), {});
        g.k.accept({-100, "one", correction::stop}, {100}, {0, 120000, 0, 0, 2}, "00020005",
                   {-100, -100, 0, 0, 0, 0});
        g.now = {.main = 0, .life = 2, .mode = 0};
        g.expect({"finished", Deadline{2000}},
                 {.before = g.now, .after = State{.main = 0, .end = 2000, .life = 2, .mode = 0}});
    }
    Rig g(fileFor(80000), {.main = 80000});
    require(g.k.c.r.fire({5000, 6000}), "heartbeat");
    g.k.c.r.now = {5010, 6010};
    g.expect(late, {.before = State{.main = 74990},
                    .after = State{.main = 74990, .end = 100000},
                    .steps = {{5000, 6000, false}, {10, 6010, false}}});
    g.refuses(late, "head token", [](auto &live) { live.head_token += '1'; });
    g.refuses(late, "clock lineage", [](auto &live) { live.clock_lineage += '1'; });
    g.refuses(late, "pause flag", [](auto &live) { live.paused = true; });
    g.refuses(late, "heartbeat prefix", [](auto &live) { live.segments = {{5010, 6010, false}}; });
    g.refuses(late, "final UTC", [](auto &live) { ++live.utc_ms; });
    g.refuses(late, "advanced Main", [](auto &live) { --live.advanced.main_remaining_ms; });
    g.refuses(late, "transitions", [](auto &live) { live.transitions = ended; });
    g.refuses({"delta", core::TimerSignedDelta{5, {}}}, "a signed delta");
    g.refuses({"start", core::TimerFirstStartDeadlineCheck{}}, "a Start check");
}
} // namespace api009a4::timer_limits
