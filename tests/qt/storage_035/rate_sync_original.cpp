// SPDX-License-Identifier: GPL-3.0-or-later
// #1616 cases C2-C8 and D1-D4, sqlite-rate-sync-state-v1.md §§3-5. Wire composes the expected bytes
// from the contract's layout, never through the store. Every row calls the public operation first.
#include "../storage_035/v38_entry.hpp"
#include "../support/sqlite_account_sessions_fixture.hpp"
#include "program/writer_profile.hpp"
#include "sqlite_rate_sync.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"
#include <limits>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace {
using namespace storage_035_fixture;
using namespace std::chrono_literals;
using namespace subathon::server::rate_sync;
using Tx = TransactionOutcome;
constexpr auto profile = subathon::server::program::production_profile.writer;
constexpr auto most = std::numeric_limits<Number>::max();
constexpr Day older = 2026y / 7 / 1, newer = 2026y / 10 / 1;
constexpr Day lists[]{older, newer};
constexpr Ms hour = 3'600'000, noon = 1'797'811'200'000;

struct Wire {
    QByteArray out;
    void raw(quint64 value, int width) {
        while (width--)
            out += char(value >> (8 * width));
    }
    void put(Number value) { raw(value, 8); }
    void put(Ms value) { raw(quint64(value), 8); }
    void put(const std::string &s) { raw(s.size(), 4), out += QByteArray::fromStdString(s); }
    void put(Day d) {
        out += QString::asprintf("%04d-%02u-%02u", int(d.year()), unsigned(d.month()),
                                 unsigned(d.day()))
                   .toLatin1();
    }
    template <class T>
        requires std::is_enum_v<T>
    void put(T value) {
        raw(quint64(value), 1);
    }
    template <class T> void put(const std::optional<T> &value) {
        raw(value.has_value(), 1);
        if (value)
            put(*value);
    }
    template <class T> void put(const std::vector<T> &values) {
        raw(values.size(), 4);
        for (const auto &value : values)
            put(value);
    }
    void put(const Tick &t) { all(t.epoch, t.ms); }
    void put(const Clock &c) { all(c.utc, c.tick); }
    void put(const Delay &d) { all(d.ms, d.start); }
    void put(const Job &j) {
        all(j.generation, j.configuration, j.list, j.past_day);
        raw(j.quotes.size(), 4);
        for (const auto &code : j.quotes)
            out += QByteArray::fromStdString(code);
        all(j.origin, j.reason);
    }
    void put(const OpenJob &o) { all(o.job, o.attempt, o.expected_head); }
    void put(const Failure &f) { all(f.attempt, f.at, f.kind); }
    void put(const Success &s) { all(s.work, s.attempt, s.at, s.observation, s.head, s.decision); }
    void put(const Rebase &r) { all(r.work, r.open, r.at, r.observations); }
    void put(const Decision &d) {
        raw(d.result.index(), 1);
        std::visit([this](auto result) { put(result); }, d.result);
        all(d.reason, d.attempt, d.eligible_utc);
    }
    void put(const LastWork &w) { all(w.work, w.prior, w.command, w.decision); }
    void put(const LastIntent &i) { all(i.producer, i.key, i.expected, i.command, i.decision); }
    void put(std::monostate) {}
    void put(const Waits &w) {
        raw(w.relative.has_value() | w.absolute_utc.has_value() << 1 |
                w.unreadable.has_value() << 2 | w.embargo.has_value() << 3 |
                w.unresolved_date.has_value() << 4,
            1);
        const auto wait = [this](const auto &set) {
            if (set)
                all(set->attempt, set->value);
        };
        wait(w.relative), wait(w.absolute_utc), wait(w.unreadable), wait(w.embargo),
            wait(w.unresolved_date);
    }
    void all(const auto &...values) { (put(values), ...); }
};
QByteArray wire(const State &s) {
    Wire w{"RFS1"};
    w.all(s.source, s.list, s.generation, s.configuration, s.interval, s.fetch_threshold,
          s.publication_threshold, s.anchor, s.next);
    w.raw(s.activation, 1);
    w.all(s.unanchored, s.revision, s.issued, s.uncertain, s.sent, s.pending, s.open,
          s.last_failure, s.status, s.status_reason);
    w.raw(s.retry_step, 1);
    w.all(s.retry, s.waits, s.history, s.success, s.rebase, s.last_work, s.last_intent);
    return w.out;
}

State minimal() {
    State s;
    s.list = older;
    s.generation = s.configuration = s.revision = 1;
    s.interval = 12 * hour, s.fetch_threshold = 24 * hour, s.publication_threshold = 72 * hour;
    s.last_work = {"w", 0, "c", {}};
    return s;
}
// Every field is set. Its attempts, epochs and references all differ where they may.
State full() {
    auto s = minimal();
    const Clock at{noon, Tick{"epoch-1", 456}};
    s.list = newer;
    s.generation = 3, s.configuration = 5;
    s.anchor = noon, s.next = noon + 24 * hour, s.activation = true;
    s.issued = 7, s.uncertain = 2, s.sent = 4;
    s.pending = {{2, 4, older, {}, {"CHF", "USD"}, Origin::periodic, Reason::cadence},
                 {3, 5, newer, 2026y / 12 / 19, {"GBP"}, Origin::manual, Reason::none}};
    s.open = {{{3, 4, older, {}, {"USD"}, Origin::retry, Reason::none}, 6, "head-1"},
              {{3, 5, newer, {}, {"CHF", "USD"}, Origin::activation, Reason::none}, 7, "head-2"}};
    s.last_failure = {5, at, FailureKind::timeout};
    s.status = Status::changed;
    s.retry_step = 2, s.retry = {300'000, Tick{"epoch-2", 77}};
    s.waits.relative = {1, {60'000, Tick{"epoch-1", 5}}};
    s.waits.absolute_utc = {2, noon};
    s.waits.unreadable = {3, {hour, {}}};
    s.waits.embargo = {4, {}};
    s.waits.unresolved_date = {5, "Thursday, 31-Dec-26 23:59:60 GMT"};
    s.history = History::succeeded;
    s.success = {"work-7", 4, at, "observation-4", "head-4", "decision-4"};
    s.rebase = {"work-8",
                {{2, 4, older, {}, {"GBP"}, Origin::periodic, Reason::none}, 3, "head-0"},
                at,
                {"observation-5", "observation-6"}};
    s.last_work = {"work-9", 0, "settle", {Publication::published, Reason::none, 4, {}}};
    s.last_intent = {"panel", "key-1", 0, "save", {Disposition::held, Reason::busy, {}, noon}};
    return s;
}
State largest() {
    auto s = minimal();
    const std::string ref(256, 'r'), work(248, 'w');
    const Tick tick{ref, 1};
    const Clock at{noon, tick};
    std::vector<std::string> quotes;
    for (int i = 0; i < 255; ++i)
        quotes.push_back({char('A' + i / 676), char('A' + i / 26 % 26), char('A' + i % 26)});
    const Job first{1, 1, older, 1y / 1 / 1, quotes, Origin::manual, Reason::forbidden};
    auto last = first;
    last.past_day = 9999y / 12 / 31;
    const Decision held{Disposition::held, Reason::forbidden, 1, noon};
    s.activation = true, s.unanchored = {1, tick};
    s.issued = s.uncertain = 2;
    s.pending = {first, last}, s.open = {{first, 1, ref}, {last, 2, ref}};
    s.last_failure = {1, at, FailureKind::invalid_request};
    s.status = Status::failed, s.status_reason = Reason::forbidden;
    s.retry_step = 4, s.retry = {1, tick};
    s.waits = {{{1, {1, tick}}},
               {{1, noon}},
               {{1, {hour, tick}}},
               {{1, {}}},
               {{1, "Wednesday, 30-Dec-26 23:59:59 GMT"}}};
    s.history = History::succeeded, s.success = {work, 1, at, ref, ref, ref};
    s.rebase = {work, s.open[0], at, std::vector<Ref>(16, ref)};
    s.last_work = {work, 0, std::string(16384, 'c'), held};
    s.last_intent = {ref, ref, 0, std::string(8192, 'c'), held};
    return s;
}
State next(State s, const char *work) {
    s.last_work.prior = s.revision++;
    s.last_work.work = work;
    return s;
}

template <class T> struct Row {
    const char *name;
    void (*change)(T &);
    const char *result = "invalid";
};
// The row's name is its date text.
void dated(State &s) { s.waits.unresolved_date->value = QTest::currentDataTag(); }
const Row<State> states[]{
    // The digests come from a second composition outside C++.
    {"minimal", [](State &s) { s = minimal(); },
     "400d87e61a266df4b11fe76d8babfa509c6a083cada1d3d4f55ce31ebdfd719a"},
    {"full", [](State &) {}, "5ce05296bef040835e7e95173a4078466a7b4b45afe991e406798a8aec26f637"},
    {"largest", [](State &s) { s = largest(); },
     "257870f01c1bb6bf0573b1c8160c703b74f142676478c52424422efe912af01b"},
    {"unknown-clocks", [](State &s) { s.last_failure->at = {}, s.success->at = {{}, Tick{"e"}}; },
     nullptr},
    {"date-alone", [](State &s) { s.waits = {{}, {}, {}, {}, s.waits.unresolved_date}; }, nullptr},
    {"embargo-alone", [](State &s) { s.waits = {{}, {}, {}, s.waits.embargo, {}}; }, nullptr},
    // full() itself waits exactly one hour, without a start, and until a leap second.
    {"unreadable-longer", [](State &s) { ++s.waits.unreadable->value.ms; }, nullptr},
    {"relative-0", [](State &s) { s.waits.relative->value.ms = 0; }, nullptr},
    {"relative-1", [](State &s) { s.waits.relative->value.ms = 1; }, nullptr},
    // Each month and weekday name. The first weekday does not match, which is not checked here.
    {"Sunday, 31-Dec-26 23:59:60 GMT", dated, nullptr},
    {"Tuesday, 29-Feb-00 00:00:00 GMT", dated, nullptr},
    {"Saturday, 31-Jan-99 10:20:30 GMT", dated, nullptr},
    {"Wednesday, 31-Mar-27 10:20:30 GMT", dated, nullptr},
    {"Friday, 30-Apr-27 10:20:30 GMT", dated, nullptr},
    {"Monday, 31-May-27 10:20:30 GMT", dated, nullptr},
    {"Wednesday, 30-Jun-27 10:20:30 GMT", dated, nullptr},
    {"Saturday, 31-Jul-27 10:20:30 GMT", dated, nullptr},
    {"Tuesday, 31-Aug-27 10:20:30 GMT", dated, nullptr},
    {"Thursday, 30-Sep-27 10:20:30 GMT", dated, nullptr},
    {"Sunday, 31-Oct-27 10:20:30 GMT", dated, nullptr},
    {"Tuesday, 30-Nov-27 10:20:30 GMT", dated, nullptr}};
// Each change breaks a legal state in one way. Stored, the same bytes are corrupt or unsupported.
const Row<State> refusals[]{
    {"source", [](State &s) { s.source = Source(1); }},
    {"list-unreal", [](State &s) { s.list = 2026y / 2 / 30; }},
    {"list-unknown", [](State &s) { s.list = 2026y / 10 / 2; }, "unsupported"},
    {"pending-list", [](State &s) { s.pending[0].list = 2026y / 7 / 2; }, "unsupported"},
    {"open-list", [](State &s) { s.open[0].job.list = 2026y / 7 / 2; }, "unsupported"},
    {"rebase-list", [](State &s) { s.rebase->open.job.list = 2026y / 7 / 2; }, "unsupported"},
    {"generation", [](State &s) { s.generation = 0, s.pending = {}, s.open = {}; }},
    {"configuration", [](State &s) { s.configuration = 0, s.pending = {}, s.open = {}; }},
    {"generation-alone", [](State &s) { s = minimal(), s.generation = 0; }},
    {"configuration-alone", [](State &s) { s = minimal(), s.configuration = 0; }},
    {"interval", [](State &s) { s.interval = 0; }},
    {"fetch-threshold", [](State &s) { s.fetch_threshold = -1; }},
    {"publication-threshold", [](State &s) { s.publication_threshold = -1; }},
    {"anchor-alone", [](State &s) { s.next.reset(); }},
    {"next-alone", [](State &s) { s.anchor.reset(); }},
    {"next-is-anchor", [](State &s) { s.next = s.anchor; }},
    {"next-before-anchor", [](State &s) { s.next = *s.anchor - s.interval; }},
    {"next-off-grid", [](State &s) { ++*s.next; }},
    {"anchored-delay", [](State &s) { s.unanchored = Delay{}; }},
    {"unanchored-delay", [](State &s) { s.anchor = s.next = {}, s.unanchored = {-1, {}}; }},
    {"revision", [](State &s) { s.revision = 0, s.last_work.prior = most; }},
    {"revision-jump", [](State &s) { s.revision = 3; }},
    {"open-above-uncertain", [](State &s) { s.uncertain = 1; }},
    {"settled-above-issued", [](State &s) { s.sent = 6; }},
    {"settled-wraps", [](State &s) { s.sent = most; }},
    {"three-pending", [](State &s) { s.pending.push_back(s.pending[1]); }, "limit"},
    {"three-open", [](State &s) { s.open.push_back(s.open[1]); }, "limit"},
    {"pending-order", [](State &s) { std::swap(s.pending[0], s.pending[1]); }},
    {"pending-twice", [](State &s) { s.pending[1] = s.pending[0]; }},
    {"open-order", [](State &s) { std::swap(s.open[0], s.open[1]); }},
    {"open-twice", [](State &s) { s.open[1].job = s.open[0].job; }},
    {"latest-after-day",
     [](State &s) { s.pending[0] = s.pending[1], s.pending[1].past_day.reset(); }},
    {"job-generation", [](State &s) { s.pending[0].generation = 0; }},
    {"job-newer-generation", [](State &s) { s.pending[1].generation = 4; }},
    {"job-newer-configuration", [](State &s) { s.open[1].job.configuration = 6; }},
    {"day-unreal", [](State &s) { s.pending[1].past_day = 2026y / 2 / 29; }},
    {"day-year", [](State &s) { s.pending[1].past_day = 0y / 1 / 1; }},
    {"no-quotes", [](State &s) { s.pending[0].quotes = {}; }},
    {"256-quotes",
     [](State &s) { (s.pending[0].quotes = largest().pending[0].quotes).push_back("ZZZ"); },
     "limit"},
    {"quote-order", [](State &s) { s.pending[0].quotes = {"USD", "CHF"}; }},
    {"quote-twice", [](State &s) { s.pending[0].quotes = {"CHF", "CHF"}; }},
    {"quote-base", [](State &s) { s.pending[0].quotes = {"CHF", "EUR"}; }},
    {"quote-case", [](State &s) { s.pending[0].quotes = {"CHF", "usd"}; }},
    {"quote-length", [](State &s) { s.pending[0].quotes = {"CHF", "USDX"}; }},
    {"origin", [](State &s) { s.pending[0].origin = Origin(6); }},
    {"job-reason", [](State &s) { s.pending[0].reason = Reason(16); }},
    {"open-attempt-zero", [](State &s) { s.open[0].attempt = 0; }},
    {"open-attempt-above", [](State &s) { s.open[0].attempt = 8; }},
    {"open-attempt-twice", [](State &s) { s.open[0].attempt = 7; }},
    {"open-head", [](State &s) { s.open[0].expected_head = {}; }},
    {"failure-attempt", [](State &s) { s.last_failure->attempt = 8; }},
    {"failure-kind", [](State &s) { s.last_failure->kind = FailureKind(15); }},
    {"empty-epoch", [](State &s) { s.last_failure->at.tick->epoch = {}; }},
    {"long-epoch", [](State &s) { s.last_failure->at.tick->epoch.assign(257, 'e'); }, "limit"},
    {"status", [](State &s) { s.status = Status(7); }},
    {"status-reason", [](State &s) { s.status = Status::held, s.status_reason = Reason(16); }},
    {"changed-with-reason", [](State &s) { s.status_reason = Reason::busy; }},
    {"held-without-reason", [](State &s) { s.status = Status::held; }},
    {"failed-without-failure",
     [](State &s) {
         s.status = Status::failed, s.status_reason = Reason::transient, s.last_failure.reset();
     }},
    {"open-without-job", [](State &s) { s.status = Status::open, s.open = {}; }},
    {"stale-without-rebase", [](State &s) { s.status = Status::stale, s.rebase.reset(); }},
    {"changed-without-success", [](State &s) { s.history = History::unknown, s.success.reset(); }},
    {"retry-step", [](State &s) { s.retry_step = 5; }},
    {"retry-without-step", [](State &s) { s.retry_step = 0; }},
    {"retry-delay", [](State &s) { s.retry->ms = -1; }},
    {"wait-attempt-zero", [](State &s) { s.waits.embargo->attempt = 0; }},
    {"wait-attempt-above", [](State &s) { s.waits.absolute_utc->attempt = 8; }},
    {"wait-relative", [](State &s) { s.waits.relative->value.ms = -1; }},
    {"wait-unreadable", [](State &s) { s.waits.unreadable->value.ms = -1; }},
    {"wait-unreadable-0", [](State &s) { s.waits.unreadable->value.ms = 0; }},
    {"wait-unreadable-1", [](State &s) { s.waits.unreadable->value.ms = 1; }},
    {"wait-unreadable-short", [](State &s) { s.waits.unreadable->value.ms = hour - 1; }},
    // The 38,083 bytes that were the largest state before the two rules of #1623.
    {"wait-short-and-shapeless",
     [](State &s) {
         s = largest(), s.waits.unreadable->value.ms = 1;
         s.waits.unresolved_date->value.assign(256, 'd');
     }},
    {"date-empty", [](State &s) { s.waits.unresolved_date->value = {}; }},
    {"date-space", [](State &s) { s.waits.unresolved_date->value += ' '; }},
    {"date-control", [](State &s) { s.waits.unresolved_date->value[3] = '\n'; }},
    {"date-not-ascii", [](State &s) { s.waits.unresolved_date->value[3] = '\xe9'; }},
    {"date-newline", [](State &s) { s.waits.unresolved_date->value += '\n'; }},
    {"date-256", [](State &s) { s.waits.unresolved_date->value.assign(256, 'd'); }},
    {"x", dated},
    {" Thursday, 31-Dec-26 23:59:59 GMT", dated},
    {"Someday, 31-Dec-26 23:59:59 GMT", dated},
    {"Thu, 31-Dec-26 23:59:59 GMT", dated},
    {"thursday, 31-Dec-26 23:59:59 GMT", dated},
    {"Thursday, 31-DEC-26 23:59:59 GMT", dated},
    {"Thursday, 31-Dez-26 23:59:59 GMT", dated},
    {"Thursday, 31-Dec-26 23:59:59 gmt", dated},
    {"Thursday, 31-Dec-26 23:59:59 UTC", dated},
    {"Thursday; 31-Dec-26 23:59:59 GMT", dated},
    {"Thursday,_31-Dec-26 23:59:59 GMT", dated},
    {"Thursday, 31 Dec-26 23:59:59 GMT", dated},
    {"Thursday, 31-Dec 26 23:59:59 GMT", dated},
    {"Thursday, 31-Dec-26T23:59:59 GMT", dated},
    {"Thursday, 31-Dec-26 23.59:59 GMT", dated},
    {"Thursday, 31-Dec-26 23:59.59 GMT", dated},
    {"Thursday, 31-Dec-26 23:59:59+GMT", dated},
    {"Thursday, +1-Dec-26 23:59:59 GMT", dated},
    {"Thursday, 31-Dec-2x 23:59:59 GMT", dated},
    {"Thursday, 31-Dec-2026 23:59:59 GMT", dated},
    {"Thursday, 00-Dec-26 23:59:59 GMT", dated},
    {"Thursday, 31-Apr-26 23:59:59 GMT", dated},
    {"Thursday, 29-Feb-26 23:59:59 GMT", dated},
    {"Thursday, 31-Dec-26 24:00:00 GMT", dated},
    {"Thursday, 31-Dec-26 23:60:00 GMT", dated},
    {"Thursday, 31-Dec-26 23:59:61 GMT", dated},
    {"Thursday, 31-Dec-26 22:59:60 GMT", dated},
    {"Thursday, 31-Dec-26 23:58:60 GMT", dated},
    {"date-long", [](State &s) { s.waits.unresolved_date->value.assign(257, 'd'); }, "limit"},
    {"history", [](State &s) { s.history = History(3); }},
    {"success-unrecorded", [](State &s) { s.history = History::never_succeeded; }},
    {"succeeded-alone", [](State &s) { s.status = Status::idle, s.success.reset(); }},
    {"success-work", [](State &s) { s.success->work.assign(249, 'w'); }, "limit"},
    {"success-attempt", [](State &s) { s.success->attempt = 8; }},
    {"success-observation", [](State &s) { s.success->observation = {}; }},
    {"success-head", [](State &s) { s.success->head.assign(257, 'h'); }, "limit"},
    {"success-decision", [](State &s) { s.success->decision = ""; }},
    {"rebase-attempt", [](State &s) { s.rebase->open.attempt = 0; }},
    {"no-observations", [](State &s) { s.rebase->observations = {}; }},
    {"17-observations", [](State &s) { s.rebase->observations.assign(17, "o"); }, "limit"},
    {"work-empty", [](State &s) { s.last_work.work = {}; }},
    {"work-long", [](State &s) { s.last_work.work.assign(249, 'w'); }, "limit"},
    {"command-empty", [](State &s) { s.last_work.command = {}; }},
    {"command-long", [](State &s) { s.last_work.command.assign(16385, 'c'); }, "limit"},
    {"disposition", [](State &s) { s.last_work.decision.result = Disposition(7); }},
    {"publication", [](State &s) { s.last_work.decision.result = Publication(12); }},
    {"decision-reason", [](State &s) { s.last_intent->decision.reason = Reason(16); }},
    {"decision-attempt", [](State &s) { s.last_work.decision.attempt = 8; }},
    {"producer-empty", [](State &s) { s.last_intent->producer = {}; }},
    {"key-long", [](State &s) { s.last_intent->key.assign(257, 'k'); }, "limit"},
    {"intent-revision", [](State &s) { s.last_intent->expected = 1; }},
    {"intent-empty", [](State &s) { s.last_intent->command = {}; }},
    {"intent-long", [](State &s) { s.last_intent->command.assign(8193, 'c'); }, "limit"}};
// Byte 55 is the anchor's tag, 73 the activation and 74 the tag of the delay without an anchor.
const Row<QByteArray> damages[]{
    {"other-magic", [](QByteArray &b) { b[0] = 'H'; }, "corrupt"},
    {"version-0", [](QByteArray &b) { b[3] = '0'; }, "corrupt"},
    {"version-2", [](QByteArray &b) { b = "RFS2"; }, "unsupported"},
    {"version-9", [](QByteArray &b) { b[3] = '9'; }, "unsupported"},
    {"version-colon", [](QByteArray &b) { b[3] = ':'; }, "corrupt"},
    {"month", [](QByteArray &b) { b.replace("2026-12-19", "2026-13-19"); }, "corrupt"},
    {"day-text", [](QByteArray &b) { b.replace("2026-12-19", "2026-12-1x"); }, "corrupt"},
    {"tag", [](QByteArray &b) { b[74] = '\2'; }, "corrupt"},
    {"tag-with-value", [](QByteArray &b) { b[55] = '\2'; }, "corrupt"},
    {"activation", [](QByteArray &b) { b[73] = '\2'; }, "corrupt"},
    {"wait-bit", [](QByteArray &b) { b[b.indexOf("epoch-2") + 15] = '\x3f'; }, "corrupt"},
    // The text without its bit, the bit without its text, an hour less 1 ms, 31 November.
    {"date-extra", [](QByteArray &b) { b[b.indexOf("epoch-2") + 15] = '\x0f'; }, "corrupt"},
    {"date-missing", [](QByteArray &b) { b.remove(b.indexOf("Thursday") - 4, 36); }, "corrupt"},
    {"wait-short", [](QByteArray &b) { b.replace("\x36\xee\x80", "\x36\xee\x7f"); }, "corrupt"},
    {"date-unreal", [](QByteArray &b) { b.replace("31-Dec-26", "31-Nov-26"); }, "corrupt"},
    {"text-length", [](QByteArray &b) { b[b.indexOf("work-9") - 4] = '\xff'; }, "corrupt"},
    {"list-count", [](QByteArray &b) { b[b.indexOf("CHFUSD") - 4] = '\xff'; }, "corrupt"},
    {"decision-family", [](QByteArray &b) { b[b.indexOf("settle") + 6] = '\2'; }, "corrupt"},
    {"truncated", [](QByteArray &b) { b.chop(1); }, "corrupt"},
    {"suffix", [](QByteArray &b) { b += '\0'; }, "corrupt"},
    {"empty", [](QByteArray &b) { b = {}; }, "corrupt"},
    {"too-long", [](QByteArray &b) { b.resize(65537, '0'); }, "corrupt"},
    {"text-type", nullptr, "corrupt"}};

// D2. The first row meets no stored state, the others revision 2 with the work-10 of full().
const struct {
    const char *name;
    Number expected;
    void (*change)(State &);
    const char *result;
} proposals[]{{"no-row", 2, [](State &) {}, "conflict"},
              {"first-again", 0, [](State &s) { s = minimal(); }, "conflict"},
              {"stale", 1, [](State &s) { s = next(full(), "work-11"); }, "conflict"},
              {"later", 3, [](State &s) { s = next(s, "work-12"); }, "conflict"},
              {"last-work", 2, [](State &s) { s.last_work.work = "work-10"; }, "conflict"},
              {"success-work", 2, [](State &s) { s.last_work.work = "work-7"; }, "conflict"},
              {"rebase-work", 2, [](State &s) { s.last_work.work = "work-8"; }, "conflict"},
              {"other-prior", 1, [](State &) {}, "invalid"},
              {"last-revision", most, [](State &) {}, "limit"}};
QByteArray say(Refusal refusal) {
    constexpr const char *names[]{"invalid",
                                  "conflict",
                                  "corrupt",
                                  "unsupported",
                                  "limit",
                                  "unavailable",
                                  "feature_not_implemented"};
    return names[int(refusal)];
}
QByteArray say(Missing) { return "missing"; }
QByteArray say(const State &state) { return wire(state); }
QByteArray say(Saved saved) { return saved == Saved::staged ? "staged" : "identical"; }
QByteArray say(Resolved r) { return r == Resolved::applied ? "applied" : "unapplied"; }
void same(const QByteArray &actual, const QByteArray &wanted) {
    require(actual == wanted, QString("Got %1, expected %2").arg(actual.left(40), wanted.left(40)));
}

struct Db {
    s3::DisposableFile file;
    std::optional<SqliteWriter> writer;
    QByteArray installation = "I";

    explicit Db(const s3::DisposableFile &donor) {
        donor.copy_to(file);
        open();
        sql("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
    }
    void open(StorageLimits limits = profile) {
        writer.emplace();
        require(writer->open(file.path(), limits) == StorageError::none, "Open the store");
    }
    void reopen(StorageLimits limits = profile) {
        s3::shutdown_writer(*writer);
        open(limits);
    }
    SqlRows sql(const QString &statement) {
        return account_sessions_fixture::Observer(file.path()).rows(statement);
    }
    void store(const QByteArray &bytes, const QString &literal = "X'%1'") {
        account_sessions_fixture::corrupt(
            file.path(), {"INSERT OR REPLACE INTO subathon_rate_sync_state VALUES(X'49'," +
                          literal.arg(QString::fromLatin1(bytes.toHex())) + ")"});
    }
    void holds(const std::optional<QByteArray> &bytes) {
        s3::expect_rows(sql("SELECT * FROM subathon_rate_sync_state"),
                        bytes ? SqlRows{{QByteArray("I"), *bytes}} : SqlRows{}, "The stored row");
    }
    SqliteWorkResult work(std::function<void(const SqliteWorkSession &)> body, bool commit = true) {
        const auto unit = [&](SqliteWorkContext context) {
            const auto session = context.begin();
            body(session);
            if (commit)
                session.commit();
            return QVariant(1);
        };
        return qt_test_support::run_work(*writer, unit, 10000);
    }
    QByteArray call(auto operation, bool commit = true) {
        QByteArray result;
        const auto done = work(
            [&](const auto &session) {
                result =
                    std::visit([](const auto &value) { return say(value); }, operation(session));
            },
            commit);
        if (commit)
            s3::expect_commit(done);
        return result;
    }
    QByteArray read() {
        return call([&](const auto &s) { return read_state(s, installation, lists); });
    }
    QByteArray save(Number expected, const State &state, bool commit = true) {
        return call(
            [&](const auto &s) { return save_state(s, installation, lists, expected, state); },
            commit);
    }
    QByteArray resolve(const std::optional<State> &prior, const State &proposed) {
        return call(
            [&](const auto &s) { return resolve_save(s, installation, lists, prior, proposed); });
    }
};

class RateSyncTests final : public QObject {
    Q_OBJECT
    s3::DisposableFile fresh_, v33_, v34_;

    static void rows(std::initializer_list<const char *> names) {
        QTest::addColumn<int>("index");
        for (int index = 0; const auto *name : names)
            QTest::newRow(name) << index++;
    }
    static void rows(const auto &table) {
        QTest::addColumn<int>("index");
        for (int index = 0; const auto &r : table)
            QTest::newRow(r.name) << index++;
    }

  private slots:
    void initTestCase() {
        row([this] {
            SqliteWriter writer;
            require(writer.open(fresh_.path(), s3::setup_profile) == StorageError::none, "Open");
            s3::expect_commit(s3::collect_migration<MigrationResult>([&](auto done) {
                                  return sd::enqueue_fresh_store(writer, {}, std::move(done));
                              }).work);
            build_empty_v22(v33_);
            rebuild_v23(v33_);
            rate_state_v34::build_v33(v33_);
            v33_.copy_to(v34_);
            setup_sections_v35::build_v34(v34_, 33);
        });
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // C2. Only the bound installation from v34 on is served, and only there is a missing row an
    // answer.
    void bindings_data() { rows({"bound", "v33", "no-installation", "other", "empty", "long"}); }
    void bindings() {
        QFETCH(int, index);
        row([this, index] {
            Db db(index == 1 ? v33_ : fresh_);
            if (index == 2)
                db.sql("DELETE FROM subathon_account_installation");
            if (index > 2)
                db.installation = index == 3 ? "J" : QByteArray(index == 4 ? 0 : 4097, 'I');
            const char *wanted = index == 4 ? "invalid" : index == 5 ? "limit" : "unavailable";
            same(db.read(), index ? wanted : "missing");
            same(db.save(0, full()), index ? wanted : "staged");
            same(db.resolve({}, full()), index ? wanted : "applied");
        });
    }
    // #1682, #1875, #1588 and #445. The state of an older store keeps its bytes, and v38 reads,
    // extends and settles it.
    void upgraded_data() {
        QTest::addColumn<int>("start");
        QTest::newRow("v34") << 34;
        QTest::newRow("v36") << 36;
        QTest::newRow("v37") << 37;
    }
    void upgraded() {
        QFETCH(int, start);
        row([this, start] {
            s3::DisposableFile donor;
            v34_.copy_to(donor);
            if (start >= 36)
                timer_adjustments_v37::build_v36(donor, 34);
            if (start == 37)
                scene_publications_v38::build_v37(donor, 36);
            Db db(donor);
            const auto first = full(), second = next(full(), "work-10");
            same(db.save(0, first), "staged");
            s3::expect_current(advance(*db.writer), 38, 38 - start);
            db.open();
            db.holds(wire(first));
            same(db.read(), wire(first));
            same(db.resolve({}, first), "applied");
            same(db.save(0, first), "identical");
            same(db.save(1, second), "staged");
            db.reopen();
            db.holds(wire(second));
            same(db.read(), wire(second));
            same(db.resolve(first, second), "applied");
        });
    }
    // C3 and C4. The exact bytes and every field come back after a restart.
    void keeps_data() { rows(states); }
    void keeps() {
        QFETCH(int, index);
        row([this, index] {
            auto state = full();
            states[index].change(state);
            Db db(fresh_);
            same(db.save(0, state), "staged");
            if (states[index].result)
                same(QCryptographicHash::hash(wire(state), QCryptographicHash::Sha256).toHex(),
                     states[index].result);
            db.holds(wire(state));
            db.reopen();
            same(db.read(), wire(state));
        });
    }
    // C3. The store and what was read from it own their bytes.
    void owns() {
        row([this] {
            Db db(fresh_);
            auto state = full();
            const auto before = wire(state);
            std::variant<Missing, State, Refusal> kept;
            s3::expect_commit(db.work([&](const auto &s) {
                same(say(std::get<Saved>(save_state(s, "I", lists, 0, state))), "staged");
                kept = read_state(s, "I", lists);
                state.last_work.command[0] = 'S';
                state.pending[0].quotes[0] = "AUD";
            }));
            require(wire(state) != before, "The caller's state changed");
            db.holds(before);
            same(wire(std::get<State>(kept)), before);
            db.reopen();
            same(db.read(), before);
        });
    }
    // C5-C8. What a save refuses is never read either.
    void refuses_data() { rows(refusals); }
    void refuses() {
        QFETCH(int, index);
        row([this, index] {
            auto state = full();
            refusals[index].change(state);
            const QByteArray result = refusals[index].result;
            Db db(fresh_);
            same(db.save(0, state), result);
            db.holds({});
            db.store(wire(state));
            same(db.read(), result == "unsupported" ? result : "corrupt");
        });
    }
    // C5. Each result with and without a reason and an attempt, by the table of §4.
    void decisions() {
        row([this] {
            enum Need { any, none, required, never };
            const auto fits = [](Need need, bool present) {
                return need == any || (need == required) == present;
            };
            constexpr std::array dispositions{any, none, never, any, required, required, never};
            constexpr std::array publications{never,    never,    none,     none,
                                              none,     required, required, required,
                                              required, required, never,    never};
            Db db(fresh_);
            for (std::size_t i = 0; i < dispositions.size() + publications.size(); ++i)
                for (bool reason : {false, true})
                    for (bool attempt : {false, true}) {
                        const bool first = i < dispositions.size();
                        const auto at = first ? i : i - dispositions.size();
                        const auto need = first ? dispositions[at] : publications[at];
                        auto state = full();
                        auto &decision = state.last_work.decision;
                        if (first)
                            decision.result = Disposition(at);
                        else
                            decision.result = Publication(at);
                        decision.reason = reason ? Reason::quota : Reason::none;
                        decision.attempt = attempt ? std::optional<Number>(1) : std::nullopt;
                        const bool legal =
                            need != never && fits(need, reason) && (need != none || attempt);
                        require(db.save(0, state, false) == (legal ? "staged" : "invalid"),
                                QString("Family %1, result %2, reason %3, attempt %4")
                                    .arg(!first)
                                    .arg(at)
                                    .arg(reason)
                                    .arg(attempt));
                    }
        });
    }
    // C8. Damage is never repaired, replaced or taken as an absence.
    void damaged_data() { rows(damages); }
    void damaged() {
        QFETCH(int, index);
        row([this, index] {
            Db db(fresh_);
            same(db.save(0, full()), "staged");
            auto bytes = wire(full());
            const auto &[name, change, result] = damages[index];
            if (change)
                change(bytes);
            db.store(bytes, change ? "X'%1'" : "CAST(X'%1' AS TEXT)");
            const auto stored = db.sql("SELECT * FROM subathon_rate_sync_state");
            same(db.read(), result);
            same(db.save(1, next(full(), "work-10")), result);
            same(db.resolve(full(), next(full(), "work-10")), result);
            s3::expect_rows(db.sql("SELECT * FROM subathon_rate_sync_state"), stored, "Kept");
        });
    }
    // C6. Only the revision breaks here, because 0 - 1 wraps to the largest prior.
    void revisionZero() {
        row([this] {
            Db db(fresh_);
            auto zero = minimal();
            zero.revision = 0, zero.last_work.prior = most;
            db.store(wire(zero));
            same(db.read(), "corrupt");
            db.holds(wire(zero));
            db.store(wire(minimal()));
            same(db.resolve(zero, minimal()), "invalid");
            db.holds(wire(minimal()));
        });
    }
    // D1. One row, written once for each change and not at all for a repeat.
    void changes() {
        row([this] {
            Db db(fresh_);
            const auto second = next(full(), "work-10");
            const std::pair<Number, State> steps[]{
                {0, full()}, {0, full()}, {1, second}, {1, second}};
            for (int i = 0; const auto &[expected, state] : steps) {
                SqlRows counts;
                QByteArray got;
                s3::expect_commit(db.work([&](const auto &s) {
                    counts += s.execute({"SELECT total_changes()", {}});
                    got = std::visit([](auto value) { return say(value); },
                                     save_state(s, "I", lists, expected, state));
                    counts += s.execute({"SELECT total_changes()", {}});
                }));
                const bool repeat = i++ % 2;
                same(got, repeat ? "identical" : "staged");
                require(counts[1][0].toInt() - counts[0][0].toInt() == !repeat, "Written once");
                db.holds(wire(state));
            }
            db.reopen();
            same(db.read(), wire(second));
        });
    }
    // D2. The store holds revision 2. Every refused change leaves it.
    void conflicts_data() { rows(proposals); }
    void conflicts() {
        QFETCH(int, index);
        row([this, index] {
            const auto &[name, expected, change, result] = proposals[index];
            Db db(fresh_);
            const auto second = next(full(), "work-10");
            auto proposed = next(second, "work-11");
            change(proposed);
            if (index == 0) {
                same(db.save(expected, proposed), result);
                db.holds({});
                return;
            }
            same(db.save(0, full()), "staged");
            same(db.save(1, second), "staged");
            same(db.save(expected, proposed), result);
            db.holds(wire(second));
        });
    }
    // D3. A failed unit reports no success and keeps the earlier state.
    void faults_data() {
        rows({"rollback", "failed-commit", "ignored-insert", "ignored-update", "sql-fault",
              "short-read", "short-bind"});
    }
    void faults() {
        QFETCH(int, index);
        row([this, index] {
            Db db(fresh_);
            const bool first = index == 2;
            const auto prior = largest(), change = next(prior, "work-10");
            if (!first)
                same(db.save(0, prior), "staged");
            else
                same(db.read(), "missing");
            auto limits = profile;
            (index == 5 ? limits.result_value_bytes : limits.bound_value_bytes) =
                index >= 5 ? 32768 : 1 << 20;
            db.reopen(limits);
            // An open writer keeps its recognized catalog. A new one refuses the extra object.
            if (index >= 2 && index <= 4)
                db.sql(QString("CREATE TRIGGER fault BEFORE %1 ON subathon_rate_sync_state BEGIN "
                               "SELECT RAISE(%2); END")
                           .arg(first ? "INSERT" : "UPDATE", index == 4 ? "ABORT,'x'" : "IGNORE"));
            QByteArray staged;
            const auto done = db.work(
                [&](const auto &s) {
                    staged = std::visit([](auto value) { return say(value); },
                                        first ? save_state(s, "I", lists, 0, prior)
                                              : save_state(s, "I", lists, 1, change));
                    if (index == 1) // A deferred key without its parent fails the COMMIT.
                        (void)s.execute({"INSERT INTO subathon_scene_revisions "
                                         "VALUES(X'49',X'53',X'41',X'44',NULL,X'01')",
                                         {}});
                },
                index != 0);
            same(staged, index < 2 ? "staged" : "");
            require(!done.value && done.transaction == Tx::rolled_back, "No success is reported");
            if (index)
                require(done.error == (index == 5   ? WorkError::result_limit
                                       : index == 6 ? WorkError::resource_limit
                                                    : WorkError::sql_failure),
                        "The writer failure passes through");
            db.sql("DROP TRIGGER IF EXISTS fault");
            db.reopen();
            same(db.read(), first ? "missing" : wire(prior));
        });
    }
    // D4. A new session proves the unknown commit from the exact bytes alone.
    void unknown() {
        row([this] {
            using namespace subathon::server::testing;
            Db db(fresh_);
            same(db.read(), "missing");
            require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        *db.writer, WorkControlFault::lose_next_commit_ack) == StorageError::none,
                    "Arm the lost acknowledgement");
            QByteArray staged;
            const auto done = db.work([&](const auto &s) {
                staged = std::visit([](auto value) { return say(value); },
                                    save_state(s, "I", lists, 0, full()));
            });
            same(staged, "staged");
            require(!done.value && done.transaction == Tx::outcome_unknown, "No success");
            db.file.restart();
            db.open();
            same(db.resolve({}, full()), "applied");
            same(db.read(), wire(full()));
        });
    }
    void resolves_data() {
        rows({"applied", "unapplied", "never-written", "vanished", "other-first", "other-work",
              "other-body", "later", "invalid", "other-earlier-body"});
    }
    void resolves() {
        QFETCH(int, index);
        row([this, index] {
            const auto prior = full(), proposed = next(prior, "work-10");
            Db db(fresh_);
            same(db.read(), "missing");
            auto body = proposed;
            ++body.issued;
            auto earlier = prior;
            ++earlier.issued;
            const std::optional<State> stored[]{proposed,  prior,
                                                {},        {},
                                                minimal(), next(prior, "work-x"),
                                                body,      next(proposed, "work-11"),
                                                prior,     earlier};
            if (stored[index])
                db.store(wire(*stored[index]));
            auto asked = proposed;
            if (index == 8)
                asked.revision = 9;
            const bool initial = index == 2 || index == 4;
            constexpr const char *wanted[]{"applied",  "unapplied", "unapplied", "conflict",
                                           "conflict", "conflict",  "conflict",  "conflict",
                                           "invalid",  "conflict"};
            same(db.resolve(initial ? std::nullopt : std::optional(prior), initial ? prior : asked),
                 wanted[index]);
            db.holds(stored[index] ? std::optional(wire(*stored[index])) : std::nullopt);
        });
    }
    // D4. The exact proposed bytes prove nothing to a caller that names another predecessor.
    void otherPredecessor() {
        row([this] {
            const auto first = full(), second = next(first, "work-10"),
                       third = next(second, "work-11");
            Db db(fresh_);
            db.store(wire(third));
            same(db.resolve(second, third), "applied");
            same(db.resolve(first, third), "invalid");
            db.holds(wire(third));
        });
    }
};
} // namespace

// suite_tests.cpp's main runs this class before the past days.
int run_rate_sync_tests(int argc, char **argv) {
    RateSyncTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "rate_sync_original.moc"
