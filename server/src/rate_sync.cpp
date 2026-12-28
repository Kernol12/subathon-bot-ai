// SPDX-License-Identifier: GPL-3.0-or-later
#include "rate_sync.hpp"
#include "frankfurter_ecb.hpp"
#include "sqlite_history_day.hpp"
#include "sqlite_migration_inspection.hpp"
#include <QDate>
#include <algorithm>
#include <subathon/server/sqlite_rate_overrides.hpp>
#include <tuple>

namespace subathon::server::rate_sync {
namespace {
using Tx = TransactionOutcome;
constexpr Ms hour = 3'600'000, minute = 60'000, second = 1000;
constexpr auto last_number = std::numeric_limits<Number>::max();
constexpr auto last_ms = std::numeric_limits<Ms>::max();
const std::string provider = "Frankfurter/ECB", base = "EUR";

std::string iso(Day day) {
    return QDate(int(day.year()), int(unsigned(day.month())), int(unsigned(day.day())))
        .toString(Qt::ISODate)
        .toStdString();
}
Day day_of(const std::string &text) {
    const auto date = QDate::fromString(QString::fromStdString(text), Qt::ISODate);
    return std::chrono::year{date.year()} / date.month() / date.day();
}
constexpr Ms start_of(int year) {
    return std::chrono::sys_time<std::chrono::milliseconds>(
               std::chrono::sys_days{std::chrono::year{year} / 1 / 1})
        .time_since_epoch()
        .count();
}
// A UTC time outside the years 1-9999 is no time.
Clock checked(Clock now) {
    if (now.utc && (*now.utc < start_of(1) || *now.utc >= start_of(10000)))
        now.utc.reset();
    return now;
}
std::optional<Day> today(const Clock &now) {
    if (!now.utc)
        return {};
    const std::chrono::sys_time<std::chrono::milliseconds> time{
        std::chrono::milliseconds{*now.utc}};
    return Day{std::chrono::floor<std::chrono::days>(time)};
}

// The public answers and the names that the store keeps for them.
constexpr std::pair<Cause, Reason> reasons[]{{Cause::none, Reason::none},
                                             {Cause::denied, Reason::forbidden},
                                             {Cause::stale_binding, Reason::stale_binding},
                                             {Cause::invalid, Reason::invalid_selector},
                                             {Cause::busy, Reason::busy},
                                             {Cause::provider_wait, Reason::provider_wait},
                                             {Cause::retry, Reason::retry},
                                             {Cause::clock_unknown, Reason::clock_unknown},
                                             {Cause::invalid_reply, Reason::invalid_reply},
                                             {Cause::transient, Reason::transient}};
constexpr std::pair<Outcome, Disposition> outcomes[]{{Outcome::accepted, Disposition::accepted},
                                                     {Outcome::pending, Disposition::pending},
                                                     {Outcome::held, Disposition::held},
                                                     {Outcome::rejected, Disposition::rejected}};
Reason reason_of(Cause cause) {
    return std::ranges::find(reasons, cause, &std::pair<Cause, Reason>::first)->second;
}
Decision saved(const Reply &r) {
    const auto found =
        std::ranges::find(outcomes, r.outcome, &std::pair<Outcome, Disposition>::first);
    return {found->second, reason_of(r.cause), r.attempt, r.eligible_utc};
}
// Inside a turn a refusal is thrown as its Cause.
void need(bool ok, Cause cause) {
    if (!ok)
        throw cause;
}
// The store accepts more reasons and answers than this owner gives. One without a public name is
// damage.
Cause named(Reason reason) {
    const auto found = std::ranges::find(reasons, reason, &std::pair<Cause, Reason>::second);
    need(found != std::end(reasons), Cause::corrupt);
    return found->first;
}
Reply replayed(const Decision &d) {
    const auto *result = std::get_if<Disposition>(&d.result);
    need(result, Cause::corrupt);
    const auto outcome =
        std::ranges::find(outcomes, *result, &std::pair<Outcome, Disposition>::second);
    need(outcome != std::end(outcomes), Cause::corrupt);
    return {outcome->first, named(d.reason), d.attempt, d.eligible_utc, true};
}
Reply rejected(Cause cause, std::optional<Number> attempt = {}) {
    return {Outcome::rejected, cause, attempt, {}, false};
}
Reply accepted(std::optional<Number> attempt = {}) {
    return {Outcome::accepted, Cause::none, attempt, {}, false};
}
Reply unchanged(std::optional<Number> attempt = {}) {
    return {Outcome::unchanged, Cause::none, attempt, {}, false};
}

Cause cause_of(Refusal refusal) {
    switch (refusal) {
    case Refusal::invalid:
    case Refusal::conflict: // The identity of the change was used before.
        return Cause::invalid;
    case Refusal::corrupt:
        return Cause::corrupt;
    case Refusal::unsupported:
        return Cause::unsupported;
    case Refusal::limit:
        return Cause::limit;
    case Refusal::unavailable:
        return Cause::unavailable;
    case Refusal::feature_not_implemented:
        break;
    }
    return Cause::feature_not_implemented;
}
// The head in force with its whole proof, or the reason why there is none.
core::EffectiveRateSnapshot head_of(const SqliteWorkSession &session) {
    auto head = SqliteRateOverrideUnit(session).head();
    if (const auto *refusal = std::get_if<RateStoreRefusal>(&head))
        throw *refusal == RateStoreRefusal::resource_limit        ? Cause::limit
        : *refusal == RateStoreRefusal::unavailable               ? Cause::unavailable
        : *refusal == RateStoreRefusal::unsupported_retained_data ? Cause::unsupported
                                                                  : Cause::corrupt;
    return std::get<core::EffectiveRateSnapshot>(std::move(head));
}
// Empty or too long, before anything is copied or stored.
Cause fault(const Command &c) {
    for (const auto *text : {&c.actor, &c.producer, &c.key}) {
        if (text->empty())
            return Cause::invalid;
        if (text->size() > 256)
            return Cause::limit;
    }
    return Cause::none;
}

bool same_epoch(const Delay &wait, const Clock &now) {
    return wait.start && now.tick && wait.start->epoch == now.tick->epoch;
}
// What is left of an elapsed wait. Nothing without a tick of the same epoch after its start.
std::optional<Ms> left(const Delay &wait, const Clock &now) {
    if (!same_epoch(wait, now) || now.tick->ms < wait.start->ms)
        return {};
    const auto passed = Number(now.tick->ms) - Number(wait.start->ms);
    return passed >= Number(wait.ms) ? 0 : wait.ms - Ms(passed);
}
// The tick at which an elapsed wait ends. Nothing if no tick of its epoch can reach it.
std::optional<Ms> end_of(const Delay &wait) {
    return wait.start && wait.start->ms <= last_ms - wait.ms
               ? std::optional(wait.start->ms + wait.ms)
               : std::nullopt;
}
Hold elapsed(Number attempt, const Delay &wait, const Clock &now) {
    const auto rest = left(wait, now);
    return {attempt, rest, {}, rest ? std::optional(*rest == 0) : std::nullopt};
}
// Every wait on its own: relative, UTC, one per hour, without an end, unresolved date.
using Holds = std::array<std::optional<Hold>, 5>;
Holds holds(const Waits &w, const Clock &now) {
    Holds all;
    if (w.relative)
        all[0] = elapsed(w.relative->attempt, w.relative->value, now);
    if (const auto &utc = w.absolute_utc)
        all[1] = Hold{utc->attempt,
                      {},
                      utc->value,
                      now.utc ? std::optional(*now.utc >= utc->value) : std::nullopt};
    if (w.unreadable)
        all[2] = elapsed(w.unreadable->attempt, w.unreadable->value, now);
    if (w.embargo)
        all[3] = Hold{w.embargo->attempt, {}, {}, false};
    if (w.unresolved_date)
        all[4] = Hold{w.unresolved_date->attempt, {}, {}, {}};
    return all;
}
// All waits together. Unknown if none surely holds and one is not proved over.
std::optional<bool> eligible(const Holds &all) {
    std::optional<bool> result = true;
    for (const auto &hold : all) {
        if (hold && hold->met == false)
            return false;
        if (hold && !hold->met)
            result.reset();
    }
    return result;
}
// The end is known in advance only if a UTC time is all that is left.
std::optional<Ms> known_end(Holds all) {
    const auto utc = std::exchange(all[1], {});
    return utc && eligible(all) == true ? utc->until_utc : std::nullopt;
}

// An elapsed wait without its proof starts again in full at the first tick.
bool rearm(Delay &wait, const Clock &now) {
    if (!now.tick || same_epoch(wait, now))
        return false;
    wait.start = now.tick;
    return true;
}
bool rearm(Waits &w, const Clock &now) {
    bool changed = false;
    for (auto *wait : {&w.relative, &w.unreadable})
        changed |= *wait && rearm((*wait)->value, now);
    return changed;
}
// With the two waits that belong to the newest rates alone.
bool rearm(State &s, const Clock &now) {
    bool changed = rearm(s.waits, now);
    for (auto *wait : {&s.retry, &s.unanchored})
        changed |= *wait && rearm(**wait, now);
    return changed;
}
// The elapsed waits that hold a request: the provider's two and one of its own.
std::array<const Delay *, 3> delays(const Waits &w, const std::optional<Delay> &own) {
    return {w.relative ? &w.relative->value : nullptr,
            w.unreadable ? &w.unreadable->value : nullptr, own ? &*own : nullptr};
}
// The earliest time that all waits and the repeat after a failure permit, if the clocks prove it.
std::optional<Ms> permitted(const State &s, const Clock &now) {
    const auto &w = s.waits;
    if (!now.utc || w.embargo || w.unresolved_date)
        return {};
    auto at = std::max(*now.utc, w.absolute_utc ? w.absolute_utc->value : *now.utc);
    for (const auto *wait : delays(w, s.retry)) {
        const auto rest = wait ? left(*wait, now) : 0;
        if (!rest || (*rest && !end_of(*wait)) || *rest > last_ms - std::max<Ms>(*now.utc, 0))
            return {};
        at = std::max(at, *now.utc + *rest);
    }
    return at;
}
// Keeps the later end with the longer duration, so that even a lost proof shortens neither wait.
bool lengthen(std::optional<Wait<Delay>> &kept, Number attempt, Ms ms, const Clock &at) {
    if (!kept) {
        kept = {attempt, {ms, at.tick}};
        return true;
    }
    const auto old = kept->value;
    const auto rest = left(old, at);
    if (!rest && same_epoch(old, at)) { // An older receipt. Both ends are known.
        const auto gap = Number(old.start->ms) - Number(at.tick->ms);
        if (Number(ms) <= gap || Number(ms) - gap <= Number(old.ms))
            return false;
    }
    if (rest ? ms <= *rest : !at.tick && !old.start && ms <= old.ms)
        return false;
    kept->attempt = rest || ms > old.ms ? attempt : kept->attempt;
    kept->value = {std::max(old.ms, ms), at.tick};
    if (rest) { // The same end, counted back over the longer duration.
        auto &start = kept->value.start->ms;
        const Ms back = kept->value.ms - ms;
        start = start < std::numeric_limits<Ms>::min() + back ? std::numeric_limits<Ms>::min()
                                                              : start - back;
    }
    return true;
}
bool lengthen(std::optional<Wait<Ms>> &kept, Number attempt, Ms until) {
    if (kept && kept->value >= until)
        return false;
    kept = {attempt, until};
    return true;
}

FrankfurterHttpRequest request_for(const Job &job, Number attempt) {
    const auto day = job.past_day ? std::optional(iso(*job.past_day)) : std::nullopt;
    const auto ref = '/' + std::to_string(job.generation) + '/' +
                     std::to_string(job.configuration) + '/' + day.value_or("latest") + '/' +
                     std::to_string(attempt);
    auto made = make_frankfurter_request(
        {iso(job.list), "rate-request" + ref, "rate-evidence" + ref, base, job.quotes, day});
    auto *request = std::get_if<FrankfurterHttpRequest>(&made);
    need(request, Cause::invalid);
    return std::move(*request);
}
constexpr auto retry_after = "Retry-After";
bool asks_to_wait(const FrankfurterHttpFrame &frame) {
    return std::ranges::any_of(frame.headers, [](const auto &header) {
        return QByteArray::fromStdString(header.first).compare(retry_after, Qt::CaseInsensitive) ==
               0;
    });
}
// The adapter leaves a leap second open. Read as the second before it, one second earlier, it
// falls into the same century, and its end is one second later.
FrankfurterWait read_leap_second(const FrankfurterHttpRequest &request, FrankfurterWait wait,
                                 std::optional<Ms> utc) {
    const auto at = wait.retained_hint ? wait.retained_hint->find("23:59:60") : std::string::npos;
    if (wait.state != FrankfurterWaitState::indeterminate || at == std::string::npos)
        return wait;
    auto text = *wait.retained_hint;
    text.replace(at, 8, "23:59:59");
    const auto read = normalize_frankfurter_response(
        request, FrankfurterHttpFrame{503,
                                      {{retry_after, text}},
                                      {},
                                      0,
                                      utc ? std::optional(*utc - second) : std::nullopt,
                                      {}});
    if (const auto end = std::get<FrankfurterFailure>(read).wait.deadline_utc_ms)
        wait.deadline_utc_ms = *end + second;
    return wait;
}
// Adds what a 429 or 503 demands. Without the field, and for zero seconds, it demands nothing.
bool add_wait(Waits &w, Number attempt, const FrankfurterWait &wait, bool asked, const Clock &at) {
    if (wait.delay_ms)
        return *wait.delay_ms > 0 && lengthen(w.relative, attempt, *wait.delay_ms, at);
    if (wait.deadline_utc_ms)
        return lengthen(w.absolute_utc, attempt, *wait.deadline_utc_ms);
    if (wait.state == FrankfurterWaitState::unknown)
        return asked && lengthen(w.unreadable, attempt, hour, at);
    const auto &text = wait.retained_hint;
    if (text && text->find(',') !=
                    std::string::npos) { // A date with a two-digit year and no time to read it at.
        if (!w.unresolved_date) {
            w.unresolved_date = {attempt, *text};
            return true;
        }
        if (w.unresolved_date->value == *text)
            return false;
    }
    if (w.embargo)
        return false;
    w.embargo = {attempt, {}};
    return true;
}
// The first valid UTC time gives a kept date its century, once. A wrong weekday then makes it
// unreadable from this moment on.
bool resolve_date(Waits &w, const Clock &now) {
    if (!w.unresolved_date || !now.utc)
        return false;
    const auto [attempt, text] = *std::exchange(w.unresolved_date, {});
    const auto request =
        request_for({1, 1, ecb_versions[0], ecb_versions[0], {"USD"}, {}, {}}, attempt);
    const auto read = normalize_frankfurter_response(
        request, FrankfurterHttpFrame{503, {{retry_after, text}}, {}, 0, now.utc, {}});
    const auto wait = read_leap_second(request, std::get<FrankfurterFailure>(read).wait, now.utc);
    add_wait(w, attempt, wait, true, now);
    return true;
}

// The order in which the store keeps its jobs.
auto key(const Job &j) {
    return std::tie(j.generation, j.configuration, j.list, j.past_day, j.quotes);
}
Job job_for(const State &s, std::optional<Day> day, Origin origin) {
    return {s.generation, s.configuration, s.list, day, {ecb_quotes.begin(), ecb_quotes.end()},
            origin,       Reason::none};
}
void queue(State &s, Job job) {
    s.pending.push_back(std::move(job));
    std::ranges::sort(s.pending, {}, key);
}
// The job that waits for the same day, or the equal one for the newest rates.
auto waiting_for(auto &s, const Job &job) {
    return std::ranges::find_if(s.pending, [&job](const Job &j) {
        return job.past_day ? j.past_day == job.past_day : key(j) == key(job);
    });
}
auto open_as(State &s, Number attempt) {
    return std::ranges::find(s.open, attempt, &OpenJob::attempt);
}

// The equal request that is on its way.
const OpenJob *open_like(const State &s, const Job &job) {
    const auto at =
        std::ranges::find_if(s.open, [&job](const OpenJob &o) { return key(o.job) == key(job); });
    return at == s.open.end() ? nullptr : &*at;
}
// Whether the server's own request for the newest rates, or an equal one, is on its way.
bool asked(const State &s) { return open_like(s, job_for(s, {}, {})); }
// Whether the step of the repeat after a failure is proved over.
bool step_over(const State &s, const Clock &now) { return !s.retry || left(*s.retry, now) == 0; }
// The first slot of the grid strictly after this time, if it can be represented.
std::optional<Ms> slot_after(Ms anchor, Ms interval, Ms now) {
    now = std::max(now, anchor);
    const auto rest = interval - Ms((Number(now) - Number(anchor)) % Number(interval));
    return rest > last_ms - std::max<Ms>(now, 0) ? std::nullopt : std::optional(now + rest);
}
// Uses up every slot that is due.
bool use_slots(State &s, const Clock &now) {
    if (!s.next || !now.utc || *now.utc < *s.next)
        return false;
    s.next = slot_after(*s.anchor, s.interval, *now.utc);
    need(s.next.has_value(), Cause::limit);
    return true;
}
// The first accepted newest rates with a UTC time anchor the grid. Until then one more request
// follows a full interval after each success.
void succeed(State &s, Success success, bool changed, const Clock &at) {
    s.success = std::move(success);
    s.history = History::succeeded;
    s.status = changed ? Status::changed : Status::unchanged;
    s.status_reason = Reason::none;
    s.retry_step = 0;
    if (s.anchor)
        return;
    if (!at.utc) {
        s.unanchored = {s.interval, at.tick};
        return;
    }
    s.anchor = at.utc;
    s.next = slot_after(*at.utc, s.interval, *at.utc);
    need(s.next.has_value(), Cause::limit); // choose() has left room for it.
}
// One failed fetch of the newest rates. The step counts from the receipt.
void fail(State &s, Number attempt, FailureKind kind, Cause cause, const Clock &at) {
    constexpr Ms steps[]{minute, 5 * minute, 15 * minute, hour, hour};
    s.last_failure = {attempt, at, kind};
    s.status = Status::failed;
    s.status_reason = reason_of(cause);
    s.retry = {steps[s.retry_step], at.tick};
    if (s.retry_step < 4)
        ++s.retry_step;
}
State record(State s, const Ref &work, const std::string &text, const Reply &reply,
             const Command *by = nullptr) {
    need(s.revision < last_number, Cause::limit);
    s.last_work = {work, s.revision++, text, saved(reply)};
    if (by)
        s.last_intent = {by->producer, by->key, by->expected, text, saved(reply)};
    return s;
}
// The last command is answered again. Any other one has to name the stored revision.
std::optional<Reply> answered(const std::optional<State> &s, const Command &by,
                              const std::string &text) {
    const auto *last = s && s->last_intent ? &*s->last_intent : nullptr;
    if (last && last->producer == by.producer && last->key == by.key) {
        if (last->command == text && last->expected == by.expected)
            return replayed(last->decision);
        return Reply{Outcome::conflict, Cause::none, {}, {}, false};
    }
    need(by.expected == (s ? s->revision : 0), Cause::stale_binding);
    return {};
}
bool same_times(const std::optional<Clock> &a, const std::optional<Clock> &b) {
    const auto tick = [](const auto &c) {
        return c && c->tick ? std::optional(std::pair(c->tick->epoch, c->tick->ms)) : std::nullopt;
    };
    return a.has_value() == b.has_value() && (!a || a->utc == b->utc) && tick(a) == tick(b);
}
// The time since then. Absent without both, for a time in the future and beyond the numbers.
std::optional<Ms> since(std::optional<Ms> then, std::optional<Ms> now) {
    if (!then || !now || *then > *now || (*then < 0 && *now > last_ms + *then))
        return {};
    return *now - *then;
}
Warning shown(FrankfurterWarning warning) {
    return warning == FrankfurterWarning::due     ? Warning::due
           : warning == FrankfurterWarning::clear ? Warning::clear
                                                  : Warning::unknown;
}
// The history, the age of the last success and those of the sources, in their order. The adapter
// judges the last success and its own sources. The others have a publication time instead of a
// date.
void show_ages(View &v, const State &s, const std::vector<core::FetchedRateObservation> &sources,
               const Clock &now) {
    auto asked = FrankfurterHistory::unknown;
    if (s.history == History::never_succeeded)
        v.history = FetchHistory::never_succeeded, asked = FrankfurterHistory::never_succeeded;
    else if (s.history == History::succeeded)
        v.history = FetchHistory::succeeded, asked = FrankfurterHistory::accepted;
    v.success_utc = s.success ? checked(s.success->at).utc : std::nullopt;
    std::vector<core::FetchedRateObservation> own;
    std::ranges::copy_if(sources, std::back_inserter(own), [](const auto &source) {
        return source.data().context.provider_ref == provider;
    });
    const auto fresh = assess_frankfurter_freshness(
        {asked, v.success_utc, own, now.utc, std::chrono::milliseconds{s.fetch_threshold},
         std::chrono::milliseconds{s.publication_threshold}});
    v.fetch_age_ms = fresh.fetch_age_ms;
    v.fetch_warning =
        v.history == FetchHistory::never_succeeded ? Warning::no_fetch : shown(fresh.fetch_warning);
    for (const auto &source : sources) {
        const auto &context = source.data().context;
        BasisAge row;
        row.observation = context.observation_ref;
        const auto judged = std::ranges::find(fresh.observations, row.observation,
                                              &FrankfurterObservationFreshness::observation_ref);
        if (judged != fresh.observations.end()) {
            const auto date = judged->rate_date ? day_of(*judged->rate_date) : Day{};
            row.rate_date = date.ok() ? std::optional(date) : std::nullopt;
            row.date_warning = shown(judged->rate_date_warning);
        } else if ((row.publication_age_ms = since(context.publication_time.utc_ms, now.utc)))
            row.publication =
                *row.publication_age_ms >= s.publication_threshold ? Warning::due : Warning::clear;
        row.fetched_at_utc_ms = context.fetched_at_utc_ms;
        row.fetch_age_ms = since(row.fetched_at_utc_ms, now.utc);
        v.basis.push_back(std::move(row));
    }
}
qlonglong total_changes(const SqliteWorkSession &session) {
    return session.execute({"SELECT total_changes()", {}}).front().front().toLongLong();
}

// One writer turn and all that a later proof of it needs.
struct Change {
    std::optional<State> prior, next; // Without `next` nothing is written.
    Reply reply;
    std::optional<SettingsEntry> entry;
    SettingsLog log;
    std::optional<HistoryDayKey> key; // With the day that the reply arrived on and its rates.
    Day arrived;
    HistoryDayBatch batch;
    std::optional<Proposal> proposal; // With the answer of the publishing step.
    std::optional<Published> published;
    bool leaves_open{}; // If it stays unknown, an open request may be left that nobody settles.
};
} // namespace

struct Service::Impl {
    QByteArray installation;
    Ports ports;
    bool restored{};
    std::optional<Change> unknown; // The last commit, while its outcome is not proved.
    std::optional<Clock> armed;    // The last time that the caller got.
    // A reservation whose request did not leave, until the store has everything back. Only this
    // process knows it.
    struct Stopped {
        OpenJob open;
        State before; // The reservation started from it.
        Cause refused;
    };
    std::optional<Stopped> stopped;

    Cause barred() const {
        return unknown ? Cause::unresolved : restored ? Cause::none : Cause::not_restored;
    }
    Cause barred(Action action, const Ref &actor) const {
        return ports.allowed(action, actor, installation) ? barred() : Cause::denied;
    }
    Clock clock() const { return checked(ports.clock()); }

    void write(const SqliteWorkSession &session, const Change &c) const {
        const auto result = save_state(session, installation, ecb_versions,
                                       c.prior ? c.prior->revision : 0, *c.next);
        if (const auto *refusal = std::get_if<Refusal>(&result))
            throw cause_of(*refusal);
        if (!c.entry)
            return;
        const auto before = total_changes(session);
        need(c.log.append(session, *c.entry), Cause::not_saved);
        if (total_changes(session) != before + 1)
            detail::CatalogWriterAccess::refuse_closure(session);
    }
    // `decide` sees `c.prior`, sets `c.next` if something changes, and answers. True only if the
    // change is surely saved. Otherwise `c.reply` says what became of it.
    bool turn(Change &c, const std::function<Reply(const SqliteWorkSession &)> &decide) {
        bool finished = false;
        const auto result = ports.run([&](const SqliteWorkContext &context) {
            const auto session = context.begin();
            try {
                auto found = read_state(session, installation, ecb_versions);
                if (const auto *refusal = std::get_if<Refusal>(&found))
                    throw cause_of(*refusal);
                if (auto *state = std::get_if<State>(&found))
                    c.prior = std::move(*state);
                c.reply = decide(session);
                if (c.next) {
                    write(session, c);
                    session.commit();
                    return QVariant(true);
                }
            } catch (Cause cause) {
                c.reply = rejected(cause);
            }
            finished = true;
            session.rollback();
            return QVariant();
        });
        if (result.transaction == Tx::committed && result.error == WorkError::none && result.value)
            return true;
        if (result.transaction == Tx::rolled_back) {
            if (!finished)
                c.reply = rejected(Cause::not_saved);
        } else if (result.transaction == Tx::not_started || !c.next)
            c.reply = rejected(Cause::unavailable);
        else {
            unknown = c;
            c.reply = rejected(Cause::unresolved);
        }
        return false;
    }

    HistoryDayKey key_of(const State &s, Day day) const {
        return {installation, provider, iso(s.list), day};
    }
    bool stored(const SqliteWorkSession &session, const State &s, Day day) const {
        const auto found = find_history_day(session, key_of(s, day));
        if (const auto *refusal = std::get_if<HistoryDayRefusal>(&found))
            throw *refusal == HistoryDayRefusal::corrupt ? Cause::corrupt
            : *refusal == HistoryDayRefusal::limit       ? Cause::limit
            : *refusal == HistoryDayRefusal::unavailable ? Cause::unavailable
                                                         : Cause::invalid;
        return std::holds_alternative<HistoryDayBatch>(found);
    }
    bool publishes() const { return ports.publisher.publish && ports.publisher.verify; }
    // What the next request for the newest rates waits for besides the provider: the repeat after
    // a failure, nothing for the first one, its slot, or the interval before the first anchor.
    struct Newest {
        Origin origin;
        std::optional<Ms> slot;
        std::optional<Delay> wait;
        bool due(const Clock &now) const {
            return (!slot || (now.utc && *now.utc >= *slot)) && (!wait || left(*wait, now) == 0);
        }
    };
    std::optional<Newest> newest(const State &s) const {
        if (!publishes() || asked(s))
            return {};
        if (s.retry)
            return Newest{Origin::retry, {}, s.retry};
        if (s.activation)
            return Newest{Origin::activation, {}, {}};
        if (s.next || s.unanchored)
            return Newest{Origin::periodic, s.next, s.unanchored};
        return {};
    }
    // A press is the manual request for the newest rates.
    Job press_of(const State &s) const {
        auto job = job_for(s, {}, Origin::manual);
        job.quotes = ports.policy.press;
        return job;
    }
    auto waiting_press(auto &s) const {
        return publishes() ? std::ranges::find_if_not(s.pending, &has_day) : s.pending.end();
    }
    // Whether the server sends this press by itself: a repeat, the first request or a due slot.
    bool comes_anyway(const State &s, const Job &press, const Clock &now) const {
        const auto job = newest(s);
        return job && key(press) == key(job_for(s, {}, {})) &&
               (job->origin != Origin::periodic || job->due(now));
    }
    // The next time at which a wake can do something. Now, if it can already. What waits for the
    // open request is left out, because its settlement arms again.
    std::optional<Clock> next_wake(const State &s, const Clock &now) const {
        if (auto copy = s; rearm(copy, now) || (s.waits.unresolved_date && now.utc))
            return now;
        Clock next;
        // Adds one request and tells whether it is due. All its waits have to end, so the last one
        // of each clock counts, and of several requests the first one.
        const auto add = [&](const std::optional<Ms> &slot, const std::optional<Delay> &own) {
            if (s.waits.embargo || s.waits.unresolved_date)
                return false;
            bool due = true;
            Clock end;
            for (const auto &utc :
                 {slot, s.waits.absolute_utc ? std::optional(s.waits.absolute_utc->value) : slot})
                if (utc && !(now.utc && *now.utc >= *utc))
                    due = false, end.utc = std::max(end.utc, utc);
            for (const auto *wait : delays(s.waits, own)) {
                if (!wait || left(*wait, now) == 0)
                    continue;
                due = false;
                if (const auto tick = end_of(*wait); tick && same_epoch(*wait, now))
                    if (!end.tick || end.tick->ms < *tick)
                        end.tick = Tick{now.tick->epoch, *tick};
            }
            if (end.utc && (!next.utc || *end.utc < *next.utc))
                next.utc = end.utc;
            if (end.tick && (!next.tick || end.tick->ms < next.tick->ms))
                next.tick = end.tick;
            return due;
        };
        if (asked(s) && s.next) {
            if (now.utc && *now.utc >= *s.next)
                return now;
            next.utc = s.next;
        }
        if (s.open.size() < ports.policy.open_requests) {
            if (const auto job = newest(s); job && add(job->slot, job->wait))
                return now;
            if (waiting_press(s) != s.pending.end() && add({}, s.retry))
                return now;
            if (now.utc && std::ranges::any_of(s.pending, &has_day) && add({}, {}))
                return now;
        }
        return next.utc || next.tick ? std::optional(next) : std::nullopt;
    }
    static bool has_day(const Job &job) { return job.past_day.has_value(); }
    // Without a state no source is chosen. After a wake that changed nothing only `another` time is
    // armed, so that the same hold is not armed again.
    void arm(const std::optional<State> &s, const Clock &now, bool another = false) {
        auto next = s ? next_wake(*s, now) : std::nullopt;
        if (!ports.arm || (another && same_times(next, armed)))
            return;
        armed = std::move(next);
        ports.arm(armed);
    }
    // Why no request may leave now, if so. Only a past day needs a valid UTC time.
    std::optional<Reply> hold(const State &s, const Clock &now, bool day) const {
        if (s.open.size() >= ports.policy.open_requests)
            return Reply{Outcome::pending, Cause::busy, {}, {}, false};
        const auto all = holds(s.waits, now);
        if (eligible(all) != true)
            return Reply{Outcome::held, Cause::provider_wait, {}, known_end(all), false};
        if (day && !now.utc)
            return Reply{Outcome::held, Cause::clock_unknown, {}, {}, false};
        return {};
    }
    // A press waits for the repeat after a failure as well. That one has no end in UTC.
    std::optional<Reply> hold_press(const State &s, const Clock &now) const {
        auto held = hold(s, now, false);
        if (step_over(s, now))
            return held;
        if (!held)
            return Reply{Outcome::held, Cause::retry, {}, {}, false};
        held->eligible_utc.reset();
        return held;
    }
    // Takes the next number for this job. It counts as uncertain until it is settled, and it uses
    // up the one attempt of the hour. The newest rates also use up what made them due, unless a
    // press asks for another list.
    OpenJob reserve(const SqliteWorkSession &session, State &s, Job job, const Clock &now) const {
        const bool whole = key(job) == key(job_for(s, job.past_day, {}));
        need(whole || (!job.past_day && key(job) == key(press_of(s))), Cause::corrupt);
        need(s.issued < last_number, Cause::limit);
        const auto head = head_of(session);
        if (const auto at = waiting_for(s, job); at != s.pending.end())
            s.pending.erase(at);
        if (whole && !job.past_day) {
            s.activation = false;
            s.retry.reset(), s.unanchored.reset();
            (void)use_slots(s, now);
            s.status = Status::open, s.status_reason = Reason::none;
        }
        job.reason = Reason::none;
        ++s.issued, ++s.uncertain;
        const OpenJob open{std::move(job), s.issued, head.data().snapshot_ref};
        (void)request_for(open.job, open.attempt); // The adapter admits it.
        s.open.push_back(open);
        std::ranges::sort(s.open, {}, [](const OpenJob &o) { return key(o.job); });
        if (s.waits.unreadable)
            s.waits.unreadable->value = {hour, now.tick};
        return open;
    }
    // After the commit the right, the waits and the past day, or what made the newest rates due,
    // are proved once more. A press needs only the step of the repeat to be over. Then the one
    // request leaves, or all that it took is given back. The hour is the one from before this
    // reservation. The sample of this proof is the last one before the request leaves.
    Reply release(const Change &c, const OpenJob &open, Action action, const Ref &actor) {
        auto refused = ports.allowed(action, actor, installation) ? Cause::none : Cause::denied;
        const auto now = clock();
        auto waits = c.next->waits;
        waits.unreadable = c.prior->waits.unreadable;
        if (refused == Cause::none && eligible(holds(waits, now)) != true)
            refused = Cause::provider_wait;
        const auto date = today(now);
        const auto job = newest(*c.prior);
        const bool press = !open.job.past_day && open.job.origin == Origin::manual;
        const bool due = open.job.past_day ? date && *open.job.past_day < *date
                         : press           ? step_over(*c.prior, now)
                                           : job && job->due(now);
        if (refused == Cause::none && !due)
            refused = press ? Cause::retry : Cause::clock_unknown;
        if (refused != Cause::none) {
            stopped = {open, *c.prior, refused};
            return take_back(now);
        }
        arm(c.next, now);
        ports.send({request_for(open.job, open.attempt), Ticket(installation, open)});
        return c.reply;
    }
    // Gives back all that the stopped reservation took. A day and a press wait again, but a press
    // that was not queued before does not if the server sends the same by itself.
    Reply undo(State &s, const Clock &now) const {
        const auto &[open, before, refused] = *stopped;
        const auto at = open_as(s, open.attempt);
        need(at != s.open.end(), Cause::corrupt);
        s.open.erase(at);
        --s.uncertain;
        s.waits.unreadable = before.waits.unreadable;
        rearm(s.waits, now);
        auto reply = rejected(refused, open.attempt);
        bool waits = true;
        if (!open.job.past_day) {
            s.activation = before.activation;
            s.next = before.next;
            s.retry = before.retry, s.unanchored = before.unanchored;
            s.status = before.status, s.status_reason = before.status_reason;
            reply.outcome = Outcome::held;
            waits = waiting_for(before, open.job) != before.pending.end() ||
                    (open.job.origin == Origin::manual && !comes_anyway(s, open.job, now));
        }
        if (waits && s.pending.size() == 2) // Two others wait already.
            reply.outcome = Outcome::rejected;
        else if (waits) {
            auto job = open.job;
            if (!job.past_day)
                job.origin = Origin::manual;
            job.reason = reason_of(refused);
            queue(s, std::move(job));
            reply.outcome = Outcome::held;
        }
        if (s.last_intent && s.last_intent->decision.attempt == open.attempt)
            s.last_intent->decision = saved(reply);
        return reply;
    }
    Reply take_back(const Clock &now) {
        const auto work = ports.work();
        Change c;
        c.leaves_open = true;
        const bool done = turn(c, [&](const SqliteWorkSession &) {
            need(c.prior.has_value(), Cause::corrupt);
            auto s = *c.prior;
            const auto reply = undo(s, now);
            c.next = record(std::move(s), work,
                            "take back " + std::to_string(stopped->open.attempt), reply);
            return reply;
        });
        restored = restored && (done || unknown); // restore() gives back what is still stopped.
        if (done) {
            stopped.reset();
            arm(c.next, now);
        }
        return c.reply;
    }

    Reply choose(const Command &by, const Settings &wanted, const SettingsLog &log) {
        const auto now = clock();
        const auto work = ports.work();
        const Ms interval = wanted.interval.count(), fetch = wanted.fetch_threshold.count(),
                 publication = wanted.publication_threshold.count();
        const auto text = "choose " + iso(wanted.list) + ' ' + std::to_string(interval) + ' ' +
                          std::to_string(fetch) + ' ' + std::to_string(publication) + ' ' +
                          by.actor;
        Change c;
        const bool done = turn(c, [&](const SqliteWorkSession &) -> Reply {
            if (const auto before = answered(c.prior, by, text))
                return *before;
            need(std::ranges::find(ecb_versions, wanted.list) != std::end(ecb_versions),
                 Cause::unsupported);
            const auto &minimum = ports.policy.minimum;
            need(interval >= 12 * hour || (minimum && *minimum <= interval), Cause::cadence);
            State s;
            if (c.prior) {
                s = *c.prior;
                if (s.list == wanted.list && s.interval == interval && s.fetch_threshold == fetch &&
                    s.publication_threshold == publication)
                    return unchanged();
                // The reply with the newest rates has to find its own settings.
                need(std::ranges::all_of(s.open, &has_day, &OpenJob::job), Cause::busy);
                need(s.configuration < last_number, Cause::limit);
                if (s.anchor && s.interval != interval) {
                    need(now.utc.has_value(), Cause::clock_unknown);
                    s.next = slot_after(*s.anchor, interval, *now.utc);
                    need(s.next.has_value(), Cause::limit);
                }
                if (s.unanchored) // It still counts from its start.
                    s.unanchored->ms = interval;
            } else {
                s.generation = 1;
                s.activation = true;
                s.history = History::never_succeeded;
            }
            // The first slot after any valid UTC time has to fit.
            need(s.anchor || interval <= last_ms - start_of(10000), Cause::limit);
            ++s.configuration;
            s.list = wanted.list;
            s.interval = interval;
            s.fetch_threshold = fetch;
            s.publication_threshold = publication;
            for (auto &job : s.pending) { // They wait on, for the new settings.
                job.configuration = s.configuration;
                job.list = s.list;
            }
            c.next = record(std::move(s), work, text, accepted(), &by);
            c.entry = {by.actor, "configure_provider", provider + ' ' + base, "accepted",
                       work,     c.next->revision};
            c.log = log;
            return accepted();
        });
        if (done)
            arm(c.next, now);
        return c.reply;
    }

    Reply request_day(const Command &by, Day day) {
        const auto now = clock();
        const auto work = ports.work();
        const auto text = "day " + iso(day) + ' ' + by.actor;
        std::optional<OpenJob> open;
        Change c;
        const bool done = turn(c, [&](const SqliteWorkSession &session) -> Reply {
            need(c.prior.has_value(), Cause::not_chosen);
            if (const auto before = answered(c.prior, by, text))
                return *before;
            const auto date = today(now);
            need(!date || day < *date, Cause::invalid);
            auto s = *c.prior;
            if (stored(session, s, day))
                return {Outcome::stored, Cause::none, {}, {}, false};
            auto job = job_for(s, day, Origin::manual);
            if (const auto *running = open_like(s, job))
                return {Outcome::joined, Cause::none, running->attempt, {}, false};
            const auto at = waiting_for(s, job);
            const bool queued = at != s.pending.end();
            bool changed = rearm(s.waits, now);
            const auto held = hold(s, now, true);
            if (!held) {
                open = reserve(session, s, queued ? *at : job, now);
                changed = c.leaves_open = true;
            } else if (const auto reason = reason_of(held->cause); queued) {
                changed |= std::exchange(at->reason, reason) != reason;
            } else {
                need(s.pending.size() < 2, Cause::full);
                job.reason = reason;
                queue(s, std::move(job));
                changed = true;
            }
            const auto reply = held ? *held : accepted(open->attempt);
            if (changed)
                c.next = record(std::move(s), work, text, reply, &by);
            return reply;
        });
        if (done && open)
            return release(c, *open, Action::manual_sync, by.actor);
        if (done)
            arm(c.next, now);
        return c.reply;
    }

    Reply request_newest(const Command &by) {
        const auto now = clock();
        const auto work = ports.work();
        const auto text = "newest " + by.actor;
        std::optional<OpenJob> open;
        Change c;
        const bool done = turn(c, [&](const SqliteWorkSession &session) -> Reply {
            need(c.prior.has_value(), Cause::not_chosen);
            if (const auto before = answered(c.prior, by, text))
                return *before;
            if (!publishes())
                return {};
            auto s = *c.prior;
            auto job = press_of(s);
            if (const auto *running = open_like(s, job))
                return {Outcome::joined, Cause::none, running->attempt, {}, false};
            rearm(s, now);
            const auto held = hold_press(s, now);
            if (!held) {
                open = reserve(session, s, std::move(job), now);
                c.leaves_open = true;
            } else if (comes_anyway(s, job, now) || waiting_for(s, job) != s.pending.end()) {
                return *held; // Correction 10. Nothing is saved.
            } else {
                need(s.pending.size() < 2, Cause::full);
                job.reason = reason_of(held->cause);
                queue(s, std::move(job));
            }
            const auto reply = held ? *held : accepted(open->attempt);
            c.next = record(std::move(s), work, text, reply, &by);
            return reply;
        });
        if (done && open)
            return release(c, *open, Action::manual_sync, by.actor);
        if (done)
            arm(c.next, now);
        return c.reply;
    }

    // Counts the requests, because one may be settled before the next turn.
    Reply wake() {
        auto [first, more] = wake_once();
        for (std::size_t sent = 1; more && sent < ports.policy.open_requests; ++sent)
            more = wake_once(true).second;
        return first;
    }
    // One change with at most one request, and whether another one may follow it. The look `again`
    // after a request that left changes nothing if every place is taken.
    std::pair<Reply, bool> wake_once(bool again = false) {
        const auto now = clock();
        const auto work = ports.work();
        std::optional<OpenJob> open;
        Change c;
        const bool done = turn(c, [&](const SqliteWorkSession &session) {
            auto reply = unchanged();
            if (!c.prior || (again && c.prior->open.size() >= ports.policy.open_requests))
                return reply;
            auto s = *c.prior;
            bool changed = resolve_date(s.waits, now);
            changed |= rearm(s, now);
            changed |= asked(s) && use_slots(s, now); // The open request serves them.
            const auto send = [&](const Job &job) {
                open = reserve(session, s, job, now);
                changed = c.leaves_open = true;
                reply = accepted(open->attempt);
            };
            if (const auto job = newest(s); job && job->due(now)) {
                if (const auto held = hold(s, now, false))
                    reply = *held;
                else
                    send(job_for(s, {}, job->origin));
            }
            const auto wait = [&](Job &job, const Reply &held) {
                const auto reason = reason_of(held.cause);
                changed |= std::exchange(job.reason, reason) != reason;
                if (reply.outcome == Outcome::unchanged) // The first one that waits.
                    reply = held;
            };
            if (const auto at = waiting_press(s); !open && at != s.pending.end()) {
                if (const auto held = hold_press(s, now))
                    wait(*at, *held);
                else
                    send(*at);
            }
            const auto next_day = [&s] { return std::ranges::find_if(s.pending, &has_day); };
            const auto held = hold(s, now, true);
            if (!open && held)
                for (auto &job : s.pending)
                    if (has_day(job))
                        wait(job, *held);
            for (auto at = next_day(); !held && !open && at != s.pending.end(); at = next_day()) {
                changed = true;
                if (*at->past_day >= *today(now)) {
                    reply = rejected(Cause::invalid);
                    s.pending.erase(at);
                } else if (stored(session, s, *at->past_day)) {
                    reply = accepted();
                    s.pending.erase(at);
                } else
                    send(*at);
            }
            if (!changed)
                return reply;
            if (reply.outcome == Outcome::unchanged)
                reply = accepted();
            c.next = record(std::move(s), work, "wake", reply);
            return reply;
        });
        if (done && open) {
            const auto reply = release(c, *open, Action::internal_sync, {});
            return {reply, reply.outcome == Outcome::accepted &&
                               barred(Action::internal_sync, {}) == Cause::none};
        }
        if (done)
            arm(c.next, now);
        else if (c.reply.outcome != Outcome::rejected)
            arm(c.prior, now, true); // A clock may have come back.
        return {c.reply, false};
    }

    // The whole reply as the store keeps a past day.
    static HistoryDayBatch batch_of(FrankfurterFetch fetch) {
        HistoryDayBatch batch{
            std::move(fetch.admitted.quotes), std::move(fetch.omitted_quotes), {}};
        for (auto &rates : fetch.observations) {
            const auto day = day_of(*rates.data().context.source_rate_time.original_text);
            batch.groups.push_back({day, std::move(rates)});
        }
        return batch;
    }

    Reply settle(const OpenJob &leader, const Completion &done) {
        const auto n = leader.attempt;
        const auto work = ports.work();
        const auto request = request_for(leader.job, n);
        const auto at = checked(done.receipt);
        auto result = done.result;
        auto *frame = std::get_if<FrankfurterHttpFrame>(&result);
        if (frame) {
            frame->receipt_utc_ms = at.utc;
            frame->receipt_monotonic_ms = at.tick ? std::optional(at.tick->ms) : std::nullopt;
        }
        const auto sent = frame ? Sent::yes : done.sent;
        auto read = normalize_frankfurter_response(request, result);
        const auto *failure = std::get_if<FrankfurterFailure>(&read);
        const bool limited = failure && (failure->kind == FrankfurterFailureKind::limited ||
                                         failure->kind == FrankfurterFailureKind::unavailable);
        const auto wait = limited ? std::optional(read_leap_second(request, failure->wait, at.utc))
                                  : std::nullopt;

        Change c;
        const bool saved = turn(c, [&](const SqliteWorkSession &session) -> Reply {
            need(c.prior.has_value(), Cause::not_chosen);
            auto s = *c.prior;
            const auto open = open_as(s, n);
            const bool live = open != s.open.end();
            if (n > s.issued || (live && (key(open->job) != key(leader.job) ||
                                          open->expected_head != leader.expected_head)))
                return rejected(Cause::invalid, n);
            // This receipt can still prove that an older relative wait is over. If it stayed, each
            // later restart would lose the proof and wait once more in full.
            if (live && s.waits.relative && left(s.waits.relative->value, at) == 0)
                s.waits.relative.reset();
            const bool longer = wait && add_wait(s.waits, n, *wait, asks_to_wait(*frame), at);
            const auto text = "settle " + std::to_string(n) + ' ' + std::to_string(int(sent));
            if (!live) { // Closed before. It counts nothing twice.
                if (!longer)
                    return unchanged(n);
                c.next = record(std::move(s), work, text, accepted(n));
                return accepted(n);
            }
            s.open.erase(open);
            s.uncertain -= sent != Sent::possibly;
            s.sent += sent == Sent::yes;

            auto cause = limited                         ? Cause::provider_wait
                         : frame && frame->status == 200 ? Cause::invalid_reply
                                                         : Cause::transient;
            // Both lists begin alike. A reply without any rate is no failure of the adapter.
            static_assert(int(FailureKind::invalid_row) ==
                          int(FrankfurterFailureKind::invalid_row));
            auto kind = failure ? FailureKind(int(failure->kind)) : FailureKind::missing_rates;
            if (auto *fetch = std::get_if<FrankfurterFetch>(&read);
                fetch && !fetch->observations.empty()) {
                if (key(leader.job) != key(job_for(s, leader.job.past_day, {})))
                    cause = Cause::stale_binding;
                else if (!leader.job.past_day) {
                    c.proposal = Proposal{work, leader, at, std::move(*fetch)};
                    const auto answer = ports.publisher.publish(session, *c.proposal);
                    need(answer.has_value(), Cause::not_saved);
                    if (const auto *rates = std::get_if<Published>(&*answer)) {
                        cause = Cause::none;
                        c.published = *rates;
                        succeed(s, {work, n, at, rates->observation, rates->head, rates->decision},
                                rates->changed, at);
                    } else
                        kind = FailureKind::invalid_proposal;
                } else if (!at.utc)
                    cause = Cause::clock_unknown;
                else {
                    c.key = key_of(s, *leader.job.past_day);
                    c.arrived = *today(at);
                    c.batch = batch_of(std::move(*fetch));
                    const auto kept = store_history_day(session, *c.key, c.arrived, c.batch);
                    if (std::holds_alternative<HistoryDayStored>(kept))
                        cause = Cause::none;
                    else
                        c.key.reset();
                }
            }
            if (cause == Cause::none)
                s.waits.unreadable.reset(); // A success ends only this wait.
            else if (!leader.job.past_day)
                fail(s, n, kind, cause, at);
            const auto reply = cause == Cause::none ? accepted(n) : rejected(cause, n);
            c.next = record(std::move(s), work, text, reply);
            return reply;
        });
        if (saved)
            arm(c.next, clock());
        return c.reply;
    }

    Reply restore() {
        const auto now = clock();
        const auto work = ports.work();
        Change c;
        const bool done = turn(c, [&](const SqliteWorkSession &) {
            if (!c.prior)
                return unchanged();
            auto s = *c.prior;
            if (stopped)
                (void)undo(s, now);
            if (!rearm(s, now) && s.open.empty() && !stopped)
                return unchanged();
            for (const auto &open : s.open)
                if (!open.job.past_day)
                    fail(s, open.attempt, FailureKind::interrupted, Cause::transient, now);
            s.open.clear(); // Each stays counted as uncertain.
            c.next = record(std::move(s), work, "restore", accepted());
            return accepted();
        });
        restored = done || c.reply.outcome == Outcome::unchanged;
        if (done)
            stopped.reset();
        if (restored)
            arm(done ? c.next : c.prior, now);
        return c.reply;
    }

    std::variant<View, Cause> view() {
        const auto now = clock();
        View v;
        Change c;
        std::optional<core::EffectiveRateSnapshot> head;
        turn(c, [&](const SqliteWorkSession &session) {
            need(c.prior.has_value(), Cause::not_chosen);
            need(c.prior->last_failure || !c.prior->retry, Cause::corrupt);
            const auto latest = named(c.prior->status_reason);
            v.result = c.prior->status == Status::failed ? latest : Cause::none;
            for (const auto &job : c.prior->pending)
                if (job.past_day)
                    v.waiting.push_back(*job.past_day);
                else {
                    v.press = named(job.reason);
                    if (const auto held = hold_press(*c.prior, now))
                        v.press = held->cause; // What a new press would be told now.
                }
            head = head_of(session);
            return unchanged();
        });
        if (c.reply.outcome != Outcome::unchanged)
            return c.reply.cause;
        const auto &s = *c.prior;
        using std::chrono::milliseconds;
        v.settings = {provider,
                      base,
                      s.list,
                      milliseconds{s.interval},
                      milliseconds{s.fetch_threshold},
                      milliseconds{s.publication_threshold}};
        v.revision = s.revision;
        v.activation = s.activation;
        const auto all = holds(s.waits, now);
        std::tie(v.relative, v.absolute_utc, v.unreadable, v.embargo, v.unresolved_date) =
            std::tuple_cat(all);
        v.eligible = eligible(all);
        v.next_slot = s.next;
        v.permitted_utc = permitted(s, now);
        show_ages(v, s, head->data().sources, now);
        for (const auto &open : s.open)
            if (open.job.past_day)
                v.open = open.job.past_day;
            else
                v.newest = open.attempt;
        if (const auto &f = s.last_failure)
            v.failed = {f->attempt, checked(f->at).utc};
        v.retry_step = s.retry_step;
        if (s.retry)
            v.retry = elapsed(v.failed->attempt, *s.retry, now);
        v.requests = s.sent + s.uncertain;
        v.uncertain = s.uncertain;
        return v;
    }

    // Only the exact old state without the entry and without the day, or the exact new one with
    // every linked row, is a proof. This turn itself never commits.
    Reply resolve() {
        const auto c = *unknown;
        std::optional<bool> applied;
        const auto result = ports.run([&](const SqliteWorkContext &context) {
            const auto session = context.begin();
            const auto found = resolve_save(session, installation, ecb_versions, c.prior, *c.next);
            if (const auto *which = std::get_if<Resolved>(&found)) {
                const bool is = *which == Resolved::applied;
                bool linked = !c.entry || c.log.verify(session, *c.entry) ==
                                              (is ? EntryProof::exact : EntryProof::missing);
                if (c.key && !is)
                    linked = linked && std::holds_alternative<HistoryDayMissing>(
                                           find_history_day(session, *c.key));
                else if (c.key) {
                    // Storing the same day again compares every byte.
                    const auto day = store_history_day(session, *c.key, c.arrived, c.batch);
                    const auto *same = std::get_if<HistoryDayStored>(&day);
                    linked = linked && same && *same == HistoryDayStored::identical;
                }
                if (is && c.published)
                    linked = linked && ports.publisher.verify(session, *c.proposal, *c.published);
                if (linked)
                    applied = is;
            }
            session.rollback();
            return QVariant();
        });
        if (!applied || result.transaction != Tx::rolled_back ||
            result.error != WorkError::not_committed)
            return rejected(Cause::unresolved);
        unknown.reset();
        if (*applied)
            stopped.reset(); // Only the change that gives it back runs while it is kept.
        restored = restored && !c.leaves_open;
        if (restored)
            arm(*applied ? c.next : c.prior, clock());
        return *applied ? c.reply : rejected(Cause::not_saved);
    }
};

SettingsLog make_settings_log(Ms audit_utc) {
    // The row that `append` has written. Every copy of this log shares it.
    const auto expected = std::make_shared<SqlRow>();
    const auto blob = [](const std::string &text) { return QByteArray::fromStdString(text); };
    const auto category = [](const SettingsEntry &e) {
        return QString::fromStdString("rate_" + e.action + '_' + e.disposition);
    };
    return {[=](const SqliteWorkSession &session, const SettingsEntry &e) {
                const auto rows = session.execute(
                    {"INSERT INTO subathon_identity_security_audit SELECT i.installation_ref,"
                     "(SELECT COALESCE(MAX(a.ordinal),0)+1 FROM subathon_identity_security_audit a "
                     "WHERE a.installation_ref=i.installation_ref),?,?,?,?,?,? "
                     "FROM subathon_account_installation i WHERE i.singleton=1 RETURNING *",
                     {category(e), blob(e.work), blob(e.actor), blob(e.target),
                      blob(std::to_string(e.revision)), qlonglong(audit_utc)}});
                if (rows.size() != 1)
                    return false;
                *expected = rows[0];
                return true;
            },
            [=](const SqliteWorkSession &session, const SettingsEntry &e) {
                const auto rows = session.execute(
                    {"SELECT * FROM subathon_identity_security_audit WHERE installation_ref="
                     "(SELECT installation_ref FROM subathon_account_installation WHERE "
                     "singleton=1) AND category=? AND (operation_ref=? OR subject_ref=?) LIMIT 2",
                     {category(e), blob(e.work), blob(std::to_string(e.revision))}});
                if (rows.empty())
                    return EntryProof::missing;
                return rows.size() == 1 && rows[0] == *expected ? EntryProof::exact
                                                                : EntryProof::inconsistent;
            }};
}

Service::Service(QByteArray installation, Ports ports)
    : impl_(std::make_unique<Impl>(std::move(installation), std::move(ports))) {}
Service::~Service() = default;

Reply Service::choose(const Command &by, const Settings &wanted, const SettingsLog &log) {
    if (const auto cause = impl_->barred(Action::configure_provider, by.actor);
        cause != Cause::none)
        return rejected(cause);
    if (const auto cause = fault(by); cause != Cause::none)
        return rejected(cause);
    if (wanted.source != provider || wanted.base != base || !wanted.list.ok() ||
        wanted.interval.count() <= 0 || wanted.fetch_threshold.count() < 0 ||
        wanted.publication_threshold.count() < 0 || !log.append || !log.verify)
        return rejected(Cause::invalid);
    return impl_->choose(by, wanted, log);
}
Reply Service::request_day(const Command &by, Day day) {
    if (const auto cause = impl_->barred(Action::manual_sync, by.actor); cause != Cause::none)
        return rejected(cause);
    if (const auto cause = fault(by); cause != Cause::none)
        return rejected(cause);
    if (!day.ok() || int(day.year()) < 1 || int(day.year()) > 9999)
        return rejected(Cause::invalid);
    return impl_->request_day(by, day);
}
Reply Service::request_newest(const Command &by) {
    if (const auto cause = impl_->barred(Action::manual_sync, by.actor); cause != Cause::none)
        return rejected(cause);
    if (const auto cause = fault(by); cause != Cause::none)
        return rejected(cause);
    return impl_->request_newest(by);
}
std::variant<View, Cause> Service::view(const Ref &actor) {
    if (const auto cause = impl_->barred(Action::view_usage_cache, actor); cause != Cause::none)
        return cause;
    return impl_->view();
}
std::variant<Warnings, Cause> Service::warnings() {
    if (const auto cause = impl_->barred(Action::internal_sync, {}); cause != Cause::none)
        return cause;
    const auto read = impl_->view();
    if (const auto *cause = std::get_if<Cause>(&read))
        return *cause;
    const auto &v = std::get<View>(read);
    // Each source has only the warning that applies to it. The other one is unknown.
    const auto is = [](Warning warning) {
        return [warning](const BasisAge &row) {
            return row.publication == warning || row.date_warning == warning;
        };
    };
    return Warnings{v.fetch_warning, std::ranges::any_of(v.basis, is(Warning::due)) ? Warning::due
                                     : std::ranges::all_of(v.basis, is(Warning::clear))
                                         ? Warning::clear
                                         : Warning::unknown};
}
Reply Service::restore() {
    const auto cause = impl_->barred(Action::internal_sync, {});
    return cause == Cause::none || cause == Cause::not_restored ? impl_->restore()
                                                                : rejected(cause);
}
Reply Service::wake() {
    const auto cause = impl_->barred(Action::internal_sync, {});
    return cause == Cause::none ? impl_->wake() : rejected(cause);
}
// The outcome of a request that has left is counted without a right.
Reply Service::settle(const Ticket &ticket, const Completion &done) {
    if (const auto cause = impl_->barred(); cause != Cause::none)
        return rejected(cause);
    if (ticket.installation_ != impl_->installation)
        return rejected(Cause::invalid, ticket.open_.attempt);
    return impl_->settle(ticket.open_, done);
}
Reply Service::resolve() {
    if (!impl_->ports.allowed(Action::internal_sync, {}, impl_->installation))
        return rejected(Cause::denied);
    return impl_->unknown ? impl_->resolve() : unchanged();
}
} // namespace subathon::server::rate_sync
