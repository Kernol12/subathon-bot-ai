// SPDX-License-Identifier: GPL-3.0-or-later
// #1635, #1731 and #1617, rate-sync-schedules-logic-v1.md with corrections 05-10 and decisions
// 402.50 to 402.60. Rows of #1647, #1748 and #1791 stand with their number. The owner and its
// SQLite store are real. The clock, the rights, the change log, the timer and the transport are
// fakes, and no request leaves the process. The publishing step is absent (World), a fake (Newest)
// or the real one of #1791 (World::store and fixtureBytes).
// The rows of #1803 use the real change log instead of the fake one.
#include "../rates_016/original_fixture.hpp"
#include "../storage_035/v38_entry.hpp"
#include "../support/sqlite_rate_override_writer_fixture.hpp"
#include "frankfurter_ecb.hpp"
#include "program/writer_profile.hpp"
#include "rate_sync.hpp"
#include "sqlite_history_day.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"
#include <QTimeZone>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace {
using namespace storage_035_fixture;
using namespace std::chrono_literals;
using namespace std::string_literals;
using namespace subathon::server::rate_sync;
using Tx = TransactionOutcome;
constexpr auto profile = subathon::server::program::production_profile.writer;
constexpr auto most = std::numeric_limits<Number>::max();
constexpr Day version = 2026y / 12 / 23, other_version = 2026y / 12 / 24;
constexpr Day day16 = 2026y / 12 / 16, day17 = 2026y / 12 / 17, day18 = 2026y / 12 / 18,
              day19 = 2026y / 12 / 19;
// 21 December 2026 12:00:00 UTC, and 31 December 2026 23:59:59.
constexpr Ms start = 1'797'854'400'000, new_year = 1'798'761'600'000, last_second = new_year - 1000;
constexpr Ms minute = 60'000, hour = 60 * minute, tick_end = std::numeric_limits<Ms>::max();
// The list of the coordinator's check (402/ecb-check.md), written out again here.
const std::vector<std::string> codes{"AUD", "BRL", "CAD", "CHF", "CNY", "CZK", "DKK", "GBP",
                                     "HKD", "HUF", "IDR", "ILS", "INR", "ISK", "JPY", "KRW",
                                     "MXN", "MYR", "NOK", "NZD", "PHP", "PLN", "RON", "SEK",
                                     "SGD", "THB", "TRY", "USD", "ZAR"};

QByteArray say(Cause cause) {
    // clang-format off
    constexpr const char *names[]{
        "",        "denied",        "not_restored",  "unresolved",    "not_chosen",
        "stale",   "invalid",       "limit",         "cadence",       "full",
        "busy",    "provider_wait", "retry",         "clock_unknown", "invalid_reply", "transient",
        "corrupt", "unsupported",   "unavailable",   "not_saved",     "feature_not_implemented"};
    // clang-format on
    return names[int(cause)];
}
QByteArray say(const Reply &r) {
    constexpr const char *names[]{"accepted", "unchanged", "joined",
                                  "stored",   "pending",   "held",
                                  "rejected", "conflict",  "feature_not_implemented"};
    QByteArray text = r.replayed ? "replayed " : "";
    text += names[int(r.outcome)];
    if (r.cause != Cause::none)
        text += ' ' + say(r.cause);
    return r.attempt ? text + ' ' + QByteArray::number(qulonglong(*r.attempt)) : text;
}
void same(const QByteArray &actual, const QByteArray &wanted,
          std::source_location at = std::source_location::current()) {
    require(actual == wanted, QString("Got \"%1\", expected \"%2\"").arg(actual, wanted), at);
}
void check(bool ok, const char *what, std::source_location at = std::source_location::current()) {
    require(ok, what, at);
}

State chosen() {
    State s;
    s.list = version;
    s.generation = s.configuration = s.revision = 1;
    s.interval = 12 * hour, s.fetch_threshold = 24 * hour, s.publication_threshold = 72 * hour;
    s.activation = true;
    s.history = History::never_succeeded;
    s.last_work = {"seed", 0, "seed", {}};
    return s;
}
State counted() {
    auto s = chosen();
    s.issued = 9, s.sent = 7, s.uncertain = 2;
    return s;
}
Job queued(Day day, Day list = version) {
    return {1, 1, list, day, codes, Origin::dependent, Reason::busy};
}
Job queued_press(Reason reason) { return {1, 1, version, {}, codes, Origin::manual, reason}; }
Settings wanted_settings(std::chrono::milliseconds interval = 12h) {
    return {"Frankfurter/ECB", "EUR", version, interval};
}
FrankfurterHttpFrame frame(int status, const std::vector<std::string> &retry_after = {},
                           std::string body = "[]") {
    FrankfurterHttpFrame f{status, {}, std::move(body), 0, {}, {}};
    f.wire_body_bytes = f.decoded_body.size();
    for (const auto &value : retry_after)
        f.headers.push_back({f.headers.empty() ? "Retry-After" : "retry-after", value});
    return f;
}
// Two returned days for the 19th, three of the 29 codes.
const auto partial = R"([{"date":"2026-12-18","base":"EUR","quote":"USD","rate":1.1720},)"
                     R"({"date":"2026-12-18","base":"EUR","quote":"GBP","rate":0.8765},)"
                     R"({"date":"2026-12-17","base":"EUR","quote":"ISK","rate":147.10}])"s;

// One returned day with one currency.
std::string partial_for(const std::string &day) {
    return R"([{"date":")" + day + R"(","base":"EUR","quote":"USD","rate":1.2}])";
}

struct Crash {};
struct World {
    s3::DisposableFile file;
    std::optional<SqliteWriter> writer;
    std::optional<Service> service;
    QByteArray installation = "I";
    Policy policy;
    Clock now{start, Tick{"E", 0}};
    std::function<Clock()> clock = [this] { return now; };
    std::function<bool(Action, const Ref &)> right = [](Action, const Ref &) { return true; };
    std::function<Ref()> work = [this] { return "work-" + std::to_string(++works); };
    std::vector<Dispatch> sent;
    std::function<void()> after_send = [] {}; // Runs inside the send, once it is recorded.
    std::vector<SettingsEntry> logged;
    // Runs before the log row is written. False undoes the change.
    std::function<bool(const SqliteWorkSession &)> before_log = [](const auto &) { return true; };
    SqliteWorkResult last;
    enum Fault { none, throws_after, withheld, refused, crash } fault{};
    int works = 0, keys = 0;
    // #1731. Without a step the newest rates are never asked for, as in the rows of #1635.
    // #1791: `stores` is the real step.
    enum Step { no_step, accepts, refuses, fails, raises, stores } step{};
    int refs = 0;
    bool changed = true;
    std::vector<Proposal> proposed;
    std::vector<std::optional<Clock>> arms;

    // Without a state no source is chosen. restore() is only asserted where it is the subject.
    explicit World(const s3::DisposableFile &donor, const std::optional<State> &state = {},
                   bool restored = true) {
        donor.copy_to(file);
        open();
        sql("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
        if (state)
            in([&](const auto &s) {
                const Day any[]{version, other_version};
                check(std::get<Saved>(save_state(s, "I", any, 0, *state)) == Saved::staged, "Seed");
            });
        begin();
        if (restored)
            (void)service->restore();
    }
    void open() {
        writer.emplace();
        check(writer->open(file.path(), profile) == StorageError::none, "Open the store");
    }
    void begin() {
        service.emplace(installation,
                        Ports{[this](const auto &unit) { return run(unit); },
                              [this](Action action, const Ref &actor, const QByteArray &where) {
                                  check(where == installation, "The right names the installation");
                                  check(actor.empty() == (action == Action::internal_sync),
                                        "Only the server itself has no actor");
                                  return right(action, actor);
                              },
                              [this] { return clock(); }, [this] { return work(); },
                              [this](Dispatch &&d) { sent.push_back(std::move(d)), after_send(); },
                              policy, publisher(),
                              [this](const std::optional<Clock> &next) { arms.push_back(next); }});
    }
    // The step writes one row of its own in the settlement, numbered above every revision.
    std::optional<std::variant<Published, Unfit>> publish(const SqliteWorkSession &s,
                                                          const Proposal &p) {
        proposed.push_back(p);
        if (step == refuses)
            return Unfit{};
        (void)s.execute(
            {"INSERT INTO subathon_reporting_currency VALUES(?,?,?,?,?,?)",
             {installation, qlonglong(1000 + p.open.attempt), QByteArray("EUR"), QByteArray("step"),
              qlonglong(start), QByteArray::fromStdString("rates " + p.work)}});
        if (step == raises)
            throw std::runtime_error("The step");
        if (step == fails)
            return {};
        return Published{"observation", "head", "decision", changed};
    }
    Publisher publisher() {
        if (step == no_step)
            return {};
        if (step == stores)
            return make_publisher({installation,
                                   [this] { return right(Action::internal_sync, {}); }, "P",
                                   [this] {
                                       const auto n = std::to_string(++refs);
                                       return NewRefs{"revision-" + n, "decision-" + n};
                                   }});
        return {[this](const SqliteWorkSession &s, const Proposal &p) { return publish(s, p); },
                [](const SqliteWorkSession &s, const Proposal &p, const Published &answer) {
                    return answer.observation == "observation" && answer.head == "head" &&
                           s.execute({"SELECT 1 FROM subathon_reporting_currency WHERE revision=? "
                                      "AND operation=?",
                                      {qlonglong(1000 + p.open.attempt),
                                       QByteArray::fromStdString("rates " + p.work)}})
                                   .size() == 1;
                }};
    }
    void store() {
        step = stores;
        begin();
        (void)service->restore();
    }
    // A new process on the same file. `uncertain` leaves the path that the writer has latched.
    void restart(bool uncertain = false) {
        service.reset();
        reopen(uncertain);
        begin();
    }
    void reopen(bool uncertain) {
        if (uncertain)
            writer.reset(), file.restart();
        else
            s3::shutdown_writer(*writer);
        open();
    }
    SqliteWorkResult run(const SqliteWriter::Work &unit) {
        const auto now_fault = std::exchange(fault, none);
        if (now_fault == refused)
            return {Tx::not_started, WorkError::busy, {}};
        last = writer->run_idle_owner_work([&](SqliteWorkContext context) {
            auto value = unit(context);
            if (now_fault == throws_after)
                throw std::runtime_error("After the commit");
            return value;
        });
        if (now_fault == crash)
            throw Crash{};
        auto answer = last;
        if (now_fault == withheld)
            answer.value.reset();
        return answer;
    }
    void in(auto body) { in_session(*writer, body); }
    SqlRows sql(const QString &statement) {
        return account_sessions_fixture::Observer(file.path()).rows(statement);
    }
    void damage(const QStringList &statements) {
        account_sessions_fixture::corrupt(file.path(), statements);
    }
    SqlRows image() {
        return sql("SELECT document FROM subathon_rate_sync_state") +
               sql("SELECT operation FROM subathon_reporting_currency ORDER BY revision") +
               sql("SELECT batch FROM subathon_history_days ORDER BY requested_day");
    }
    State state() {
        std::variant<Missing, State, Refusal> found;
        in([&](const auto &s) { found = read_state(s, "I", ecb_versions); });
        check(std::holds_alternative<State>(found), "The store holds a sound state");
        return std::get<State>(found);
    }
    // The stored waits and queued days: "relative=10/120000@E:0 never=10 day=19".
    QByteArray kept() {
        const auto s = state();
        QByteArrayList all;
        const auto add = [&all](const char *name, const auto &wait, auto value) {
            if (wait)
                all << name + QByteArray::number(qulonglong(wait->attempt)) + value(wait->value);
        };
        const auto time = [](Ms at) -> QByteArray {
            return '/' + QByteArray::number(qlonglong(at));
        };
        const auto delay = [time](const Delay &d) -> QByteArray {
            return d.start ? time(d.ms) + '@' + QByteArray::fromStdString(d.start->epoch) + ':' +
                                 QByteArray::number(qlonglong(d.start->ms))
                           : time(d.ms);
        };
        add("relative=", s.waits.relative, delay);
        add("utc=", s.waits.absolute_utc, time);
        add("hourly=", s.waits.unreadable, delay);
        add("never=", s.waits.embargo, [](auto) { return QByteArray(); });
        add("date=", s.waits.unresolved_date, [](const std::string &text) -> QByteArray {
            return '/' + QByteArray::fromStdString(text);
        });
        for (const auto &job : s.pending)
            all << (job.past_day ? "day=" + QByteArray::number(unsigned(job.past_day->day()))
                                 : "press");
        return all.join(' ');
    }
    std::string counts() {
        const auto s = state();
        return std::to_string(s.sent) + "/" + std::to_string(s.uncertain) + "/" +
               std::to_string(s.open.size());
    }
    SettingsLog log() {
        return {[this](const SqliteWorkSession &s, const SettingsEntry &e) {
                    logged.push_back(e);
                    if (!before_log(s))
                        return false;
                    (void)s.execute({"INSERT INTO subathon_reporting_currency VALUES(?,?,?,?,?,?)",
                                     {installation, qlonglong(e.revision), QByteArray("EUR"),
                                      QByteArray::fromStdString(e.actor), qlonglong(start),
                                      QByteArray::fromStdString(e.work)}});
                    return true;
                },
                [this](const SqliteWorkSession &s, const SettingsEntry &e) {
                    const auto actor = QByteArray::fromStdString(e.actor),
                               operation = QByteArray::fromStdString(e.work);
                    const auto rows =
                        s.execute({"SELECT revision=? AND actor=? AND operation=? "
                                   "FROM subathon_reporting_currency "
                                   "WHERE installation_ref=? AND (revision=? OR operation=?)",
                                   {qlonglong(e.revision), actor, operation, installation,
                                    qlonglong(e.revision), operation}});
                    return rows.empty() ? EntryProof::missing
                           : rows.size() == 1 && rows[0][0].toLongLong() == 1
                               ? EntryProof::exact
                               : EntryProof::inconsistent;
                }};
    }
    // The current revision and a new key, unless the row names them.
    Command command(const std::string &key = {}, std::optional<Number> expected = {}) {
        const auto rows = sql("SELECT 1 FROM subathon_rate_sync_state");
        return {"alice", "panel", key.empty() ? "key-" + std::to_string(++keys) : key,
                expected       ? *expected
                : rows.empty() ? 0
                               : state().revision};
    }
    QByteArray choose(const Settings &settings, const Command &c) {
        return say(service->choose(c, settings, log()));
    }
    QByteArray choose(std::chrono::milliseconds interval = 12h) {
        return choose(wanted_settings(interval), command());
    }
    QByteArray day(Day day, const Command &c) { return say(service->request_day(c, day)); }
    QByteArray day(Day wanted) { return day(wanted, command()); }
    QByteArray press(const Command &c) { return say(service->request_newest(c)); }
    QByteArray press() { return press(command()); }
    QByteArray wake() { return say(service->wake()); }
    // The reply arrives now.
    QByteArray settle(std::size_t index, FrankfurterHttpResult result, Sent sent_as = Sent::yes) {
        return say(service->settle(sent.at(index).ticket, {sent_as, now, std::move(result)}));
    }
    // Day 19 leaves as attempt 10 of a counted() state.
    void leave() {
        same(day(day19), "accepted 10");
        check(sent.size() == 1, "One dispatch");
    }
    HistoryDayFound found(Day day) {
        HistoryDayFound result;
        in([&](const auto &s) {
            result = find_history_day(s, {"I", "Frankfurter/ECB", "2026-12-23", day});
        });
        return result;
    }
};

// Another valid head: the pinned override of the rate writer's own fixture.
void move_head(World &w) {
    namespace rf = rate_fixture;
    const auto blob = [](const char *text) { return QByteArray(text); };
    w.in([&](const auto &s) {
        rf::seed_revision(s, rf::first_preview().proposal.candidate);
        (void)s.execute({"INSERT INTO subathon_rate_decisions VALUES(?,?,?,?,?,?,?,?,?)",
                         {blob("D"), blob("I"), blob("K"), blob("E"), blob("S"), rf::rin_format,
                          rf::first_intent, rf::rdc_format, rf::first_decision}});
        (void)s.execute({"INSERT INTO subathon_rate_occurrences VALUES(?,?,?,?)",
                         {blob("O"), blob("D"), blob("S"), rf::first_body}});
    });
}

struct Act {
    const char *name;
    QByteArray (*act)(World &);
    const char *wanted;
    std::optional<State> (*seed)() = [] { return std::optional(counted()); };
    bool restored = true;
};
template <Action allowed> QByteArray only(World &w, auto act) {
    w.right = [](Action action, const Ref &) { return action == allowed; };
    return act(w);
}
QByteArray look(World &w) {
    const auto shown = w.service->view("alice");
    return std::holds_alternative<View>(shown) ? "view" : say(std::get<Cause>(shown));
}
QByteArray restore(World &w) { return say(w.service->restore()); }
QByteArray another(World &w) { return w.day(day19); }
QByteArray press(World &w) { return w.press(); }
QByteArray edit(World &w) { return w.choose(24h); }
void rewrite(World &w, auto change) {
    auto bytes = w.sql("SELECT document FROM subathon_rate_sync_state")[0][0].toByteArray();
    change(bytes);
    w.damage({"UPDATE subathon_rate_sync_state SET document=X'" + bytes.toHex() + "'"});
}
// The largest revision, which no loop reaches: its eight bytes and those of its prior.
QByteArray last_revision(World &w) {
    rewrite(w, [](QByteArray &b) {
        const QByteArray end(7, '\xff');
        b.replace(59, 8, end + '\xff').replace(b.indexOf("seed") + 4, 8, end + '\xfe');
    });
    return w.day(day19, w.command({}, most));
}
template <auto change> std::optional<State> seeded() {
    auto s = counted();
    change(s);
    return s;
}
template <auto change> QByteArray asks(World &w) {
    auto s = wanted_settings(24h);
    change(s);
    return w.choose(s, w.command());
}
template <auto change> QByteArray restores(World &w) {
    rewrite(w, change);
    w.begin();
    return restore(w);
}
template <int length> QByteArray work_of(World &w) {
    w.work = [] { return Ref(length, 'w'); };
    return w.day(day19);
}
const auto nothing = [] { return std::optional<State>(); };

// Every refusal: no request, no change, no disclosure, and its own answer.
const Act refusals[]{
    {"no-choice-day", another, "rejected not_chosen", nothing},
    {"no-choice-view", look, "not_chosen", nothing},
    {"early-choose", edit, "rejected not_restored", nothing, false},
    {"early-day", another, "rejected not_restored", [] { return std::optional(counted()); }, false},
    {"no-choice-press", press, "rejected not_chosen", nothing},
    {"early-press", press, "rejected not_restored", [] { return std::optional(counted()); }, false},
    {"denied-press", [](World &w) { return only<Action::configure_provider>(w, press); },
     "rejected denied"},
    {"stale-press", [](World &w) { return w.press(w.command({}, 7)); }, "rejected stale"},
    {"early-view", look, "not_restored", [] { return std::optional(counted()); }, false},
    {"other-installation", [](World &w) { return w.installation = "J", w.begin(), restore(w); },
     "rejected unavailable"},
    {"denied-choose", [](World &w) { return only<Action::manual_sync>(w, edit); },
     "rejected denied"},
    {"denied-day", [](World &w) { return only<Action::configure_provider>(w, another); },
     "rejected denied"},
    {"denied-view", [](World &w) { return only<Action::manual_sync>(w, look); }, "denied"},
    {"denied-wake",
     [](World &w) { return only<Action::manual_sync>(w, [](World &v) { return v.wake(); }); },
     "rejected denied"},
    {"denied-restore",
     [](World &w) { return w.begin(), only<Action::view_usage_cache>(w, restore); },
     "rejected denied"},
    {"stale-day", [](World &w) { return w.day(day19, w.command({}, 7)); }, "rejected stale"},
    {"stale-edit", [](World &w) { return w.choose(wanted_settings(24h), w.command({}, 0)); },
     "rejected stale"},
    {"second-first-choice", [](World &w) { return w.choose(wanted_settings(), w.command({}, 1)); },
     "rejected stale", nothing},
    {"broken-head",
     [](World &w) {
         w.damage({"UPDATE subathon_rate_head SET revision_ref=X'5A'"});
         return w.day(day19);
     },
     "rejected corrupt"},
    // Exhausted numbers and one command that is too long.
    {"last-revision", last_revision, "rejected limit"},
    {"last-configuration", edit, "rejected limit",
     seeded<[](State &s) { s.configuration = most; }>},
    {"last-attempt", another, "rejected limit", seeded<[](State &s) { s.issued = most; }>},
    {"long-key", [](World &w) { return w.day(day19, w.command(std::string(257, 'k'))); },
     "rejected limit"},
    // R1616-1, one refusal of the store for each kind of its answers.
    {"store-invalid", work_of<0>, "rejected invalid"},
    {"store-limit", work_of<249>, "rejected limit"},
    {"store-corrupt", restores<[](QByteArray &b) { b += '\0'; }>, "rejected corrupt"},
    {"store-unsupported", restores<[](QByteArray &b) { b = "RFS2"; }>, "rejected unsupported"},
    // The settings.
    {"unknown-list", asks<[](Settings &s) { s.list = other_version; }>, "rejected unsupported",
     nothing},
    {"stored-unknown-list", restore, "rejected unsupported",
     seeded<[](State &s) { s.list = other_version; }>},
    {"job-unknown-list", restore, "rejected unsupported",
     seeded<[](State &s) { s.pending = {queued(day19, other_version)}; }>},
    {"other-source", asks<[](Settings &s) { s.source = "Other"; }>, "rejected invalid", nothing},
    {"other-base", asks<[](Settings &s) { s.base = "USD"; }>, "rejected invalid", nothing},
    {"fetch-threshold", asks<[](Settings &s) { s.fetch_threshold = -1ms; }>, "rejected invalid"},
    {"publication-threshold", asks<[](Settings &s) { s.publication_threshold = -1ms; }>,
     "rejected invalid"},
    {"no-interval", [](World &w) { return w.choose(0ms); }, "rejected invalid"},
    {"negative-interval", [](World &w) { return w.choose(-1ms); }, "rejected invalid"},
    {"too-fast", [](World &w) { return w.choose(12h - 1ms); }, "rejected cadence", nothing},
    {"faster-than-proved",
     [](World &w) { return w.policy.minimum = 6 * hour, w.begin(), restore(w), w.choose(4h); },
     "rejected cadence"},
    {"no-log",
     [](World &w) { return say(w.service->choose(w.command(), wanted_settings(24h), {})); },
     "rejected invalid"},
    // The day. Nothing is sent for a day that is not over.
    {"unreal-day", [](World &w) { return w.day(2026y / 2 / 30); }, "rejected invalid"},
    {"today", [](World &w) { return w.day(2026y / 12 / 21); }, "rejected invalid"},
    {"tomorrow", [](World &w) { return w.day(2026y / 12 / 22); }, "rejected invalid"}};

// How a provider's wait ends. At the first clock the reply arrives and day 18 is asked for (day 19
// on a seeded state). Each further clock wakes the owner. Only the last one permits a request.
constexpr Ms no_clock = std::numeric_limits<Ms>::min();
const char *const held = "held provider_wait";
struct At {
    Ms utc; // After the start.
    const char *epoch;
    Ms tick;
};
struct Waiting {
    const char *name;
    int status; // 0: `seed` sets the waits instead of a reply.
    std::vector<std::string> retry_after;
    std::vector<At> clocks;
    void (*seed)(Waits &) = nullptr;
};
std::vector<At> after(Ms wait) { return {{0, "E", 0}, {hour, "E", wait - 1}, {hour, "E", wait}}; }
void seven_minutes(Waits &w) { w.relative = {9, {7 * minute, Tick{"E", 0}}}; }
void and_nine_utc(Waits &w) { seven_minutes(w), w.absolute_utc = {8, start + 9 * minute}; }
void longer_hold(Waits &w) { w.unreadable = {9, {hour + 1, Tick{"E", 0}}}; }
constexpr Ms m = minute, h = hour;
const Waiting waits[]{
    {"429-without-field", 429, {}, {{0, "E", 0}}},
    {"503-without-field", 503, {}, {{0, "E", 0}}},
    {"zero-seconds", 429, {"0"}, {{0, "E", 0}}},
    {"leading-zeros", 429, {std::string(254, '0') + "120"}, after(2 * m)},
    {"empty", 429, {""}, after(h)},
    {"twice", 429, {"120", "120"}, after(h)},
    {"malformed", 503, {"soon"}, after(h)},
    // The full time starts at the first tick, and again at the first one of a new epoch.
    {"no-tick",
     503,
     {"120"},
     {{0, "", 0}, {h, "", 0}, {h, "E", m}, {h, "E", 3 * m - 1}, {h, "E", 3 * m}}},
    {"tick-overflow",
     429,
     {"120"},
     {{0, "E", tick_end - 100},
      {h, "E", tick_end},
      {h, "N", 0},
      {h, "N", 2 * m - 1},
      {h, "N", 2 * m}}},
    {"new-epoch",
     0,
     {},
     {{9 * m, "N", 100 * m}, {9 * m, "N", 107 * m - 1}, {9 * m, "N", 107 * m}},
     seven_minutes},
    {"date-without-utc",
     503,
     {"Mon, 21 Dec 2026 12:05:00 GMT"},
     {{no_clock, "E", 0}, {no_clock, "E", h}, {5 * m - 1, "E", h}, {5 * m, "E", h}}},
    {"leap-second",
     503,
     {"Mon, 21 Dec 2026 23:59:60 GMT"},
     {{0, "E", 0}, {12 * h - 1, "E", 0}, {12 * h, "E", 0}}},
    // Both waits hold together, and neither clock proves the other one.
    {"relative-and-utc",
     0,
     {},
     {{9 * m, "E", 2 * m}, {9 * m - 1, "E", 7 * m}, {9 * m, "E", 7 * m - 1}, {9 * m, "E", 7 * m}},
     and_nine_utc},
    {"longer-hold", 0, {}, after(h + 1), longer_hold}};
Clock clock_of(const At &at) {
    return {at.utc == no_clock ? std::nullopt : std::optional(start + at.utc),
            *at.epoch ? std::optional(Tick{at.epoch, at.tick}) : std::nullopt};
}

// A two-digit year at the first valid UTC time. Python's calendar gave the weekdays and times. The
// last weekday is wrong: unreadable from this moment, so one attempt after the full hour.
struct Dated {
    const char *text;
    Ms utc;
    std::optional<Ms> deadline;
};
const Dated dates[]{{"Thursday, 31-Dec-26 23:59:59 GMT", last_second - 1000, last_second},
                    {"Thursday, 31-Dec-76 23:59:59 GMT", last_second, 3'376'684'799'000},
                    {"Friday, 31-Dec-76 23:59:59 GMT", last_second - 1000, 220'924'799'000},
                    {"Thursday, 31-Dec-26 23:59:60 GMT", last_second, new_year},
                    {"Friday, 31-Dec-76 23:59:60 GMT", last_second + 500, 220'924'800'000},
                    {"Friday, 31-Dec-26 23:59:59 GMT", last_second - 1000, {}}};

// #1731, the newest rates with Correction 09. D1 is 1 December 2026, and epoch E started with it.
constexpr Ms d1 = 1'796'083'200'000;
constexpr Ms on(Ms day, Ms hours, Ms minutes = 0) {
    return d1 + ((day - 1) * 24 + hours) * hour + minutes * minute;
}
constexpr Day past = 2026y / 11 / 30, past2 = 2026y / 11 / 29, past3 = 2026y / 11 / 28;
const FrankfurterHttpResult timed_out = FrankfurterTransportFailure::timeout;

// "20:00" or "08:00:30.001", and with its day "D1 20:00".
QByteArray time_text(Ms ms) {
    const auto digits = [](Ms n, int width) {
        return QByteArray::number(qlonglong(n)).rightJustified(width, '0');
    };
    auto text = digits(ms / hour, 2) + ':' + digits(ms / minute % 60, 2);
    if (ms % minute)
        text += ':' + digits(ms / 1000 % 60, 2);
    return ms % 1000 ? text + '.' + digits(ms % 1000, 3) : text;
}
QByteArray day_text(std::optional<Ms> utc) {
    if (!utc)
        return "-";
    const Ms since = *utc - d1, day = 24 * hour;
    return 'D' + QByteArray::number(qlonglong(since / day + 1)) + ' ' + time_text(since % day);
}
QByteArray tick_text(const std::optional<Tick> &tick) {
    return tick ? QByteArray::fromStdString(tick->epoch) + '/' + time_text(tick->ms) : "-";
}
QByteArray arm_text(const std::optional<Clock> &arm) {
    if (!arm)
        return "off";
    return arm->utc || arm->tick ? day_text(arm->utc) + ' ' + tick_text(arm->tick) : "at once";
}
// The first success at D1 08:00 by attempt 1.
State anchored() {
    auto s = chosen();
    s.activation = false, s.anchor = on(1, 8), s.next = on(1, 20);
    s.issued = s.sent = 1;
    s.history = History::succeeded, s.status = Status::changed;
    s.success = {"first", 1, {on(1, 8), Tick{"E", 8 * hour}}, "observation", "head", {}};
    return s;
}

// A World with a publishing step. It starts at D1 08:00.
struct Newest final : World {
    using Where = std::source_location;
    explicit Newest(const s3::DisposableFile &donor, const std::optional<State> &state = {},
                    std::optional<Ms> minimum = {})
        : World(donor, state, false) {
        policy.minimum = minimum, step = accepts;
        at(on(1, 8));
        begin();
        (void)service->restore();
    }
    void at(Ms utc) { now = {utc, Tick{"E", utc - d1}}; }
    // A new process that starts with this clock.
    QByteArray again(Clock then) {
        restart();
        now = std::move(then);
        return say(service->restore());
    }
    void two_places() {
        policy.open_requests = 2;
        begin();
        (void)service->restore();
    }
    // The requests for the newest rates among all that were sent.
    std::vector<std::size_t> newest() const {
        std::vector<std::size_t> all;
        for (std::size_t i = 0; i < sent.size(); ++i)
            if (!sent[i].request.admitted.historical_date)
                all.push_back(i);
        return all;
    }
    // So many of them, and together with the days that the case names no other request.
    void asks(int wanted, int days = 0, Where line = Where::current()) const {
        const auto text = [](auto latest, auto all) {
            return "asked " + QByteArray::number(latest) + " of " + QByteArray::number(all);
        };
        same(text(newest().size(), sent.size()), text(wanted, wanted + days), line);
    }
    QByteArray reply(std::size_t index, FrankfurterHttpResult result,
                     Where line = Where::current()) {
        check(index < newest().size(), "The newest rates were asked for", line);
        return settle(newest()[index], std::move(result));
    }
    QByteArray good(std::size_t index, Where line = Where::current()) {
        return reply(index, frame(200, {}, partial_for("2026-12-01")), line);
    }
    View shown() {
        const auto view = service->view("alice");
        check(std::holds_alternative<View>(view), "A view");
        return std::get<View>(view);
    }
    void next(const QByteArray &wanted, Where line = Where::current()) {
        same("next " + day_text(shown().next_slot), "next " + wanted, line);
    }
    void permitted(const QByteArray &wanted, Where line = Where::current()) {
        same("permitted " + day_text(shown().permitted_utc), "permitted " + wanted, line);
    }
    // What was armed last since `mark` arms, and how many of them are exactly this one.
    QByteArray arm(std::size_t mark = 0) const {
        return arms.size() > mark ? arm_text(arms.back()) : "none";
    }
    auto armed(std::size_t mark, const Clock &wanted) const {
        return std::ranges::count(arms.begin() + std::ptrdiff_t(mark), arms.end(), arm_text(wanted),
                                  arm_text);
    }
    // The first choice, its request and the good reply, all at this time.
    void anchor(Ms then, std::chrono::milliseconds interval = 12h, Where line = Where::current()) {
        at(then);
        same(choose(interval), "accepted", line);
        same(wake(), "accepted 1", line);
        asks(1, 0, line);
        same(good(0), "accepted 1", line);
    }
    // Anchored at D1 08:00, and the request of the 20:00 slot fails at 20:00.
    void failed_slot(Where line = Where::current()) {
        anchor(on(1, 8), 12h, line);
        at(on(1, 20));
        (void)wake();
        asks(2, 0, line);
        same(reply(1, timed_out, line), "rejected transient 2", line);
    }
    // As anchor(), but at E/100h without a valid UTC time.
    void succeed_without_utc(Where line = Where::current()) {
        now = {{}, Tick{"E", 100 * hour}};
        same(choose(), "accepted", line);
        same(wake(), "accepted 1", line);
        asks(1, 0, line);
        same(good(0), "accepted 1", line);
    }
    void last_success(const QByteArray &wanted, Where line = Where::current()) {
        same("success " + day_text(shown().success_utc), "success " + wanted, line);
    }
    // A past day whose reply asks for no request before this time.
    void refuse_until(Ms utc) {
        const auto n = ' ' + QByteArray::number(qulonglong(state().issued + 1));
        same(day(past), "accepted" + n);
        const auto date = QLocale::c().toString(QDateTime::fromMSecsSinceEpoch(utc, QTimeZone::UTC),
                                                "ddd, dd MMM yyyy hh:mm:ss 'GMT'");
        same(settle(sent.size() - 1, frame(429, {date.toStdString()})),
             "rejected provider_wait" + n);
    }
    // Every stored field of the schedule, the repeats and the last results.
    QByteArray plan() {
        const auto s = state();
        const auto delay = [](const std::optional<Delay> &d) {
            return d ? time_text(d->ms) + '@' + tick_text(d->start) : "-";
        };
        const auto number = [](auto n) { return QByteArray::number(qulonglong(n)); };
        const auto &f = s.last_failure;
        const auto &ok = s.success;
        return QByteArrayList{
            "anchor " + day_text(s.anchor),
            "next " + day_text(s.next),
            "activation " + number(s.activation),
            "unanchored " + delay(s.unanchored),
            "step " + number(s.retry_step) + ' ' + delay(s.retry),
            "status " + number(s.status) + '/' + number(s.status_reason),
            "failure " + (f ? number(f->attempt) + '/' + number(f->kind) + ' ' +
                                  day_text(f->at.utc) + ' ' + tick_text(f->at.tick)
                            : "-"),
            "success " + (ok ? number(ok->attempt) + ' ' + QByteArray::fromStdString(ok->work) +
                                   ' ' + day_text(ok->at.utc) + ' ' + tick_text(ok->at.tick)
                             : "-")}
            .join(", ");
    }
};

// #1791, the real publishing step with correction 02 of rate-sync-publication-logic-v1.md. The rows
// compare every column of the six rate tables. The expected documents come from hand-written inputs
// and the shipped encoders. `r16` is the reviewed fixture of the stored bytes.
namespace core = subathon::core;
namespace r16 = rates_016;
using Observation = core::FetchedRateObservationInput;
using Tables = std::map<QString, std::set<QByteArrayList>>;
const QString observations = "subathon_rate_observations", revisions = "subathon_rate_revisions",
              decisions = "subathon_rate_decisions", manuals = "subathon_rate_occurrences",
              syncs = "subathon_rate_sync_publication_occurrences", heads = "subathon_rate_head";
Tables rates_in(const s3::DisposableFile &file) {
    account_sessions_fixture::Observer store(file.path());
    Tables all;
    for (const auto &table : {observations, revisions, decisions, manuals, syncs, heads}) {
        auto &rows = all[table];
        for (const auto &row : store.rows("SELECT * FROM " + table)) {
            QByteArrayList line;
            for (const auto &value : row)
                line << value.toByteArray();
            rows.insert(line);
        }
    }
    return all;
}
void same(const Tables &actual, const Tables &wanted,
          std::source_location at = std::source_location::current()) {
    for (const auto &[table, rows] : wanted)
        require(actual.at(table) == rows, "The rows of " + table, at);
}
// One reply with quotes of one or more days: day, currency and rate.
FrankfurterHttpFrame quotes(std::initializer_list<std::array<const char *, 3>> rows) {
    QStringList items;
    for (const auto &[date, quote, rate] : rows)
        items << QString(R"({"date":"%1","base":"EUR","quote":"%2","rate":%3})")
                     .arg(date, quote, rate);
    return frame(200, {}, ('[' + items.join(',') + ']').toStdString());
}
constexpr auto dec1 = "2026-12-01";
FrankfurterHttpFrame usd(const char *rate = "1.30") { return quotes({{dec1, "USD", rate}}); }
// The accepted observation of attempt n. Only its identity comes from the server.
Observation accepted_by(World &w, Number n, Ms receipt, std::vector<core::RateQuoteInput> rows) {
    const auto s = w.state();
    check(s.success && s.success->attempt == n, "The success of this attempt");
    const auto ref = "/1/1/latest/" + std::to_string(n);
    return {{s.success->observation,
             "Frankfurter/ECB",
             "2026-12-23",
             "rate-request" + ref,
             "rate-evidence" + ref,
             {},
             receipt,
             {dec1, {}},
             {}},
            std::move(rows)};
}
// One changed publication. Its first basis observation is the accepted one.
struct Change1791 {
    core::EffectiveRateSnapshotInput successor;
    RateSourceBasis basis;
    Ref decision, work;
    std::vector<std::uint32_t> expired;
};
QByteArray rob1(const Observation &o) {
    return rate_sql::encode("ROB1", rate_sql::document_bytes, o, rate_sql::observation_fields,
                            RateStoreRefusal::invalid_proposal);
}
void add(Tables &all, const Change1791 &c) {
    const auto b = [](const std::string &text) { return QByteArray::fromStdString(text); };
    const auto &o = c.basis.observations.front();
    const auto &id = o.context.observation_ref, &next = c.successor.snapshot_ref,
               &base = *c.successor.parent_snapshot_ref;
    const auto key = r16::hex("52534b31 000000") + char(c.work.size()) + b(c.work);
    std::vector<Ref> sources;
    for (const auto &source : c.basis.observations)
        sources.push_back(source.context.observation_ref);
    all[observations].insert({b(id), rate_fixture::rob_format, rob1(o)});
    all[revisions].insert(
        {b(next), b(base), rate_fixture::rsv_format, rate_fixture::snapshot_bytes(c.successor)});
    all[decisions].insert(
        {b(c.decision), "I", key, b(base), b(next), r16::rsi_id,
         encode_intent({"I", key.toStdString(), c.decision, base, next, id, c.basis.policy_ref,
                        sources, c.basis.edges}),
         r16::rsd_id,
         encode_decision({"I", key.toStdString(), c.decision, base, next, id,
                          o.context.source_evidence_ref, c.expired, o.context.fetched_at_utc_ms})});
    all[syncs].insert(
        {b(c.decision), b(next), b(id), r16::rso_id, encode_occurrence({c.decision, next, id})});
    all[heads] = {{"H", b(next)}};
}
// EUR/USD 13/10 alone, as the first revision or after a temporary override that it ends.
Change1791 only_usd(const Observation &o, const Ref &work, int n = 1, const Ref &base = "E") {
    const auto number = std::to_string(n);
    return {{"revision-" + number,
             base,
             o.context.fetched_at_utc_ms,
             {o},
             {},
             {core::FetchedRateConstraint{o.context.observation_ref, 1}},
             {{{{"EUR", "1", "1"}, {"USD", "13", "10"}}}}},
            {"P", {o}, {{0, 1}}},
            "decision-" + number,
            work,
            {}};
}
// The manual rate EUR/USD on the root: key K2, revision B2, occurrence V2, decision M2.
RateOverrideEdit eur_usd(const char *rate, bool pinned) {
    auto edit = r16::manual("K2", "E", "B2", "V2", "M2", pinned);
    edit.override_input.original_decimal = rate;
    return edit;
}
// Saved by the shipped preview and save.
void save_manual(World &w, const RateOverrideEdit &edit,
                 const RateSourceBasis &basis = r16::manual_basis,
                 const RateAuthorityFacts &authority = rate_fixture::authorized()) {
    w.in([&](const auto &s) {
        rate_fixture::Authority source(authority);
        const SqliteRateOverrideUnit unit(s);
        const auto trust = rate_fixture::literal_rate_trust();
        const auto preview = unit.preview(source, trust, edit, basis);
        check(std::holds_alternative<RateEditPreview>(preview), "The manual preview");
        const auto saved = unit.save(source, trust, edit, std::get<RateEditPreview>(preview), basis,
                                     [] { return std::optional<std::int64_t>(0); });
        check(std::holds_alternative<RateReceiptSelection>(saved), "The manual save");
    });
}
// Pins EUR against one currency after the other at 1, each with a reason of this many bytes. The
// references have three bytes, and the head is the last "B0n".
void save_pins(World &w, std::initializer_list<std::size_t> reasons) {
    const std::vector<std::string> quoted{"USD", "GBP", "JPY", "NOK", "PLN", "SEK"};
    std::vector<std::string> pairs;
    for (const auto &code : quoted)
        pairs.push_back("0000000345555200000003" +
                        QByteArray::fromStdString(code).toHex().toStdString());
    std::ranges::sort(pairs);
    auto authority = rate_fixture::authorized();
    authority.graph.use.accounts.front().individual_entries = {rate_fixture::grant(pairs)};
    std::string base = "E";
    for (std::size_t i = 0; const auto size : reasons) {
        const auto n = "0" + std::to_string(i + 1);
        auto edit = r16::manual("K" + n, base, "B" + n, "V" + n, "M" + n, true);
        edit.override_input.to_currency = quoted.at(i++);
        edit.override_input.original_decimal = "1";
        edit.override_input.reason.assign(size, 'r');
        save_manual(w, edit, r16::manual_basis, authority);
        base = "B" + n;
    }
}
core::EffectiveRateSnapshot revision(World &w, std::optional<std::string> ref = {}) {
    std::optional<RateRevisionResult> found;
    w.in([&](const auto &s) {
        const SqliteRateOverrideUnit unit(s);
        found = ref ? unit.revision(*ref) : unit.head();
    });
    check(std::holds_alternative<core::EffectiveRateSnapshot>(*found), "A verified revision");
    return std::get<core::EffectiveRateSnapshot>(*found);
}
// The rates of the verified head: "EURUSD=13/10".
QByteArray rates_of(World &w, std::initializer_list<const char *> pairs) {
    const auto head = revision(w);
    QByteArrayList all;
    for (const QByteArray pair : pairs)
        for (const auto &part : head.data().components) {
            const auto weight = [&part](const QByteArray &code) {
                const auto at = std::ranges::find(part.members, code.toStdString(),
                                                  &core::RatePotential::currency);
                return at == part.members.end() ? core::Exact(0) : at->weight;
            };
            const auto from = weight(pair.left(3)), to = weight(pair.right(3));
            if (from != 0 && to != 0)
                all << pair + '=' + QByteArray::fromStdString(core::Exact(to / from).str());
        }
    return all.join(' ');
}
// With the real step from the start. The first request leaves at D1 08:00.
Tables ask_first(Newest &w) {
    w.store();
    same(w.choose(), "accepted");
    same(w.wake(), "accepted 1");
    return rates_in(w.file);
}
void lose_next(World &w, subathon::server::testing::WorkControlFault fault) {
    check(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
              *w.writer, fault) == StorageError::none,
          "Arm the lost acknowledgement");
}
void settled(World &w, const char *counts, Number n, const Ref &head,
             const std::optional<Ref> &decision,
             std::source_location at = std::source_location::current()) {
    same(QByteArray::fromStdString(w.counts()), counts, at);
    const auto s = w.state();
    check(s.success && s.success->attempt == n && s.success->head == head &&
              s.success->decision == decision && s.success->work == s.last_work.work,
          "The success names the publication", at);
    check(s.status == (decision ? Status::changed : Status::unchanged), "Its status", at);
}

// #1802. The number of the references that the script gave last. The success has to carry it.
int scripted_suffix(World &w) {
    const int n = w.refs;
    const auto s = w.state();
    check((n == 1 || n == 2) && s.success && s.success->head == "revision-" + std::to_string(n),
          "The scripted revision");
    return n;
}

// #1814, the age of the rates in use. All ages are counted by hand in UTC.
constexpr auto clear = Warning::clear, due = Warning::due;
// The clock at this time. Its ticks count from 1 November, so they also fit the dates before D1.
void read_at(World &w, Ms utc) { w.now = {utc, Tick{"E", utc - on(-29, 0)}}; }
void reply_with(Newest &w, std::size_t index,
                std::initializer_list<std::array<const char *, 3>> rows,
                std::source_location at = std::source_location::current()) {
    const auto n = QByteArray::number(qulonglong(index + 1));
    same(w.reply(index, quotes(rows)), "accepted " + n, at);
}
// A pin on EUR/USD and EUR/GBP 0.90 from the synthetic source F, which has a publication time and
// no fetch time. Then the first reply from Frankfurter brings EUR/CHF 1.20.
Ref mixed(Newest &w, Ms published, const char *date, Ms then,
          const Settings &settings = wanted_settings()) {
    save_manual(w, eur_usd("1.50", true),
                {"P",
                 {{{"F", "p", "c", "q", "e", {}, {}, {"T", {}}, {"", published}},
                   {{"EUR", "GBP", "0.90"}}}},
                 {{0, 1}}});
    read_at(w, then);
    w.store();
    same(w.choose(settings, w.command()), "accepted");
    same(w.wake(), "accepted 1");
    reply_with(w, 0, {{date, "CHF", "1.20"}});
    return w.state().success->observation;
}
// What the view has to say about F and about a source from Frankfurter.
BasisAge from_f(std::optional<Ms> age, Warning warning) {
    return {"F", age, warning, {}, Warning::unknown, {}, {}};
}
BasisAge from_ecb(const Ref &source, Day date, Warning warning, std::optional<Ms> fetched,
                  std::optional<Ms> age) {
    return {source, {}, Warning::unknown, date, warning, fetched, age};
}
// One view, from one look at the clock, with exactly these sources in any order.
View in_use(Newest &w, const std::vector<BasisAge> &wanted,
            std::source_location at = std::source_location::current()) {
    int looks = 0;
    const auto clock = std::exchange(w.clock, [&] { return ++looks, w.now; });
    const auto v = w.shown();
    w.clock = clock;
    check(looks == 1, "One look at the clock", at);
    same("sources " + QByteArray::number(v.basis.size()),
         "sources " + QByteArray::number(wanted.size()), at);
    for (const auto &source : wanted) {
        const auto found = std::ranges::find(v.basis, source.observation, &BasisAge::observation);
        check(found != v.basis.end(), "The source is there", at);
        check(found->publication_age_ms == source.publication_age_ms, "Publication age", at);
        check(found->publication == source.publication, "Publication warning", at);
        check(found->rate_date == source.rate_date, "Date of the rates", at);
        check(found->date_warning == source.date_warning, "Date warning", at);
        check(found->fetched_at_utc_ms == source.fetched_at_utc_ms, "Fetched at", at);
        check(found->fetch_age_ms == source.fetch_age_ms, "Age of the fetch", at);
    }
    return v;
}
// The last success of the same view.
void fetched(const View &v, std::optional<Ms> success, std::optional<Ms> age, Warning warning,
             std::source_location at = std::source_location::current()) {
    check(v.success_utc == success, "Last success", at);
    check(v.fetch_age_ms == age, "Its age", at);
    check(v.fetch_warning == warning, "Its warning", at);
}

// The interval sweep of refusal_sweep_tests.cpp: at the edit at 13:00 and as the first choice.
struct SweepCase {
    const char *name;
    std::optional<Ms> limit;
    Ms interval;
    const char *first; // The slot after a first success at 08:00. None: rejected.
    const char *next;  // After the edit.
};
const SweepCase sweep[]{
    {"Frankfurter_NoLimit_4h", {}, 4 * hour, nullptr, "D1 20:00"},
    {"Frankfurter_NoLimit_12hMinus1ms", {}, 12 * hour - 1, nullptr, "D1 20:00"},
    {"Frankfurter_NoLimit_Zero", {}, 0, nullptr, "D1 20:00"},
    {"Frankfurter_NoLimit_Minus1ms", {}, -1, nullptr, "D1 20:00"},
    {"Frankfurter_Limit6h_4h", 6 * hour, 4 * hour, nullptr, "D1 20:00"},
    {"Frankfurter_Limit4hPlus1ms_4h", 4 * hour + 1, 4 * hour, nullptr, "D1 20:00"},
    {"Frankfurter_Limit1h_Zero", hour, 0, nullptr, "D1 20:00"},
    {"Frankfurter_Limit1h_Minus1h", hour, -hour, nullptr, "D1 20:00"},
    {"Frankfurter_NoLimit_12hPlus1ms", {}, 12 * hour + 1, "D1 20:00:00.001", "D1 20:00:00.001"},
    {"Frankfurter_NoLimit_24h", {}, 24 * hour, "D2 08:00", "D2 08:00"},
    {"Frankfurter_Limit4h_4h", 4 * hour, 4 * hour, "D1 12:00", "D1 16:00"},
    {"Frankfurter_Limit1h_4h", hour, 4 * hour, "D1 12:00", "D1 16:00"}};

// #1803. The real change log in `subathon_identity_security_audit`. One entry is written here as
// the SQL literals of its eight columns, by hand from the contract in server/src/rate_sync.hpp.
QString x(const QByteArray &bytes) { return "X'" + bytes.toHex().toUpper() + "'"; }
struct LogRow {
    int ordinal = 1;
    QByteArray work = "W", subject = "1", actor = "alice";
    Ms utc = start;
};
QString entry(const LogRow &r) {
    return "X'49'," + QString::number(r.ordinal) + ",'rate_configure_provider_accepted'," +
           x(r.work) + ',' + x(r.actor) + ',' + x("Frankfurter/ECB EUR") + ',' + x(r.subject) +
           ',' + QString::number(r.utc);
}
// The entry of another module, http-api-streamelements-setup-v1.md §5.
QString other_entry(int ordinal) {
    return "X'49'," + QString::number(ordinal) + ",'streamelements_token_entered'," +
           x(QByteArray(64, 'a')) + ",NULL," + x("streamelements") + ",NULL,1797854400001";
}
QString add(const QString &values) {
    return "INSERT INTO subathon_identity_security_audit VALUES(" + values + ")";
}
// Every entry, with the types of its values, in the order of the log. quote() ends a text at its
// first NUL, so all bytes of the category are compared with the two names that the rows write.
QString category_is(const QByteArray &name) {
    return "WHEN typeof(category)='text' AND hex(category)='" + name.toHex().toUpper() +
           "' THEN '''" + name + "''' ";
}
const QString all_entries =
    "SELECT quote(installation_ref)||','||quote(ordinal)||','||CASE " +
    category_is("rate_configure_provider_accepted") + category_is("streamelements_token_entered") +
    "ELSE 'another category' END||','||"
    "quote(operation_ref)||','||quote(actor_ref)||','||quote(target_ref)||','||"
    "quote(subject_ref)||','||quote(utc_ms) FROM subathon_identity_security_audit ORDER BY ordinal";
QByteArray lines(const SqlRows &rows) {
    QStringList all;
    for (const auto &r : rows)
        all << r[0].toString();
    return all.join('\n').toUtf8();
}
void log_is(World &w, const QStringList &wanted,
            std::source_location at = std::source_location::current()) {
    same(lines(w.sql(all_entries)), wanted.join('\n').toUtf8(), at);
}
// A fresh Work for each change, named by the next letter.
void works(World &w, const char *names) {
    w.work = [names]() mutable { return Ref(1, *names++); };
}
const Command first_choice{"alice", "panel", "one", 0};
QByteArray choose_logged(World &w, const Command &c, const Settings &s = wanted_settings(),
                         Ms utc = start) {
    return say(w.service->choose(c, s, make_settings_log(utc)));
}

// What an unknown commit left in the log, and how the log and the owner judge it.
struct LogProof {
    const char *name;
    bool lost, undone; // The acknowledgement is lost. The change was rolled back.
    QString change;    // Made after the writer is open again.
    QStringList left;  // The log during the proof.
    EntryProof proof;
    const char *answer;
    const char *again{}; // The same command afterwards, and the log then.
    QStringList after{};
};
using enum EntryProof;
const QString saved_entry = entry({}), bob = entry({.actor = "bob"});
const LogProof log_proofs[]{
    {"log-14-saved",
     true,
     false,
     add(other_entry(2)),
     {saved_entry, other_entry(2)},
     exact,
     "accepted",
     "replayed accepted",
     {saved_entry, other_entry(2)}},
    {"log-15-undone",
     true,
     true,
     {},
     {},
     missing,
     "rejected not_saved",
     "accepted",
     {entry({.work = "X"})}},
    {"log-16-deleted",
     false,
     false,
     "DELETE FROM subathon_identity_security_audit",
     {},
     missing,
     "rejected unresolved"},
    {"log-17-other-actor",
     false,
     false,
     "UPDATE subathon_identity_security_audit SET actor_ref=X'626F62'",
     {bob},
     inconsistent,
     "rejected unresolved"},
    {"log-24-twice",
     false,
     false,
     add(entry({.ordinal = 2})),
     {saved_entry, entry({.ordinal = 2})},
     inconsistent,
     "rejected unresolved"},
    {"log-25-undone-other-actor", true, true, add(bob), {bob}, inconsistent, "rejected unresolved"},
    {"log-26-undone-ordinal-used",
     true,
     true,
     add(other_entry(1)),
     {other_entry(1)},
     missing,
     "rejected not_saved",
     "accepted",
     {other_entry(1), entry({.ordinal = 2, .work = "X"})}},
    {"log-27-undone-other-work",
     true,
     true,
     add(entry({.work = "other"})),
     {entry({.work = "other"})},
     inconsistent,
     "rejected unresolved"}};

class RateRequestTests final : public QObject {
    Q_OBJECT
    s3::DisposableFile fresh_, v33_, v34_;
    std::optional<r16::Bases> bases_;

    static void rows(std::initializer_list<const char *> names) {
        QTest::addColumn<int>("index");
        for (int index = 0; const auto *name : names)
            QTest::newRow(name) << index++;
    }
    static void rows(const auto &table, auto name) {
        QTest::addColumn<int>("index");
        for (int index = 0; const auto &r : table)
            QTest::addRow("%s", r.*name) << index++;
    }

  private slots:
    void initTestCase() {
        row([this] {
            SqliteWriter writer;
            check(writer.open(fresh_.path(), s3::setup_profile) == StorageError::none, "Open");
            s3::expect_commit(s3::collect_migration<MigrationResult>([&](auto done) {
                                  return sd::enqueue_fresh_store(writer, {}, std::move(done));
                              }).work);
            s3::shutdown_writer(writer);
            build_empty_v22(v33_);
            rebuild_v23(v33_);
            rate_state_v34::build_v33(v33_);
            v33_.copy_to(v34_);
            setup_sections_v35::build_v34(v34_, 33);
        });
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void refuses_data() { rows(refusals, &Act::name); }
    void refuses() {
        QFETCH(int, index);
        row([this, index] {
            const auto &act = refusals[index];
            World w(fresh_, act.seed(), act.restored);
            const auto before = w.image();
            same(act.act(w), act.wanted);
            // Three rows bring their own damage. It stays as it is.
            if (!QByteArray(act.name).startsWith("store-") && act.act != last_revision)
                check(w.image() == before, "A refusal changes nothing");
            const auto after = w.image();
            (void)w.service->wake();
            check(w.sent.empty() && w.image() == after, "Nothing is sent, repaired or queued");
        });
    }
    void olderStore() {
        row([this] {
            World w(v33_, {}, false);
            same(restore(w), "rejected unavailable");
            same(w.choose(wanted_settings(), {"alice", "panel", "key", 0}),
                 "rejected not_restored");
            check(w.sent.empty() && w.logged.empty(), "No effect at version 33");
        });
    }
    // #1682, #1588 and #445. The choice made at an older head is served and edited after the
    // advance.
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
            World w(donor);
            same(w.choose(), "accepted");
            const auto before = w.sql("SELECT * FROM subathon_rate_sync_state");
            w.service.reset();
            s3::expect_current(advance(*w.writer), 38, 38 - start);
            w.open();
            w.begin();
            (void)w.service->restore();
            s3::expect_rows(w.sql("SELECT * FROM subathon_rate_sync_state"), before, "Kept");
            same(w.choose(), "unchanged");
            same(w.choose(24h), "accepted");
            check(w.state().revision == 2 && w.state().interval == 24 * hour, "Edited at v38");
        });
    }
    void list() {
        row([] {
            check(std::ranges::equal(ecb_quotes, codes), "The 29 checked currencies, sorted");
            check(std::size(ecb_versions) == 1 && ecb_versions[0] == version,
                  "One trusted version");
        });
    }

    // The first choice, its repeat and a real edit.
    void chooses() {
        row([this] {
            World w(fresh_);
            same(w.choose(), "accepted");
            auto s = w.state();
            check(s.revision == 1 && s.generation == 1 && s.configuration == 1 &&
                      s.list == version && s.interval == 12 * hour &&
                      s.fetch_threshold == 24 * hour && s.publication_threshold == 72 * hour &&
                      s.activation && s.history == History::never_succeeded && s.issued == 0,
                  "Revision 1 with the defaults and one queued activation");
            const SettingsEntry first{"alice",    "configure_provider", "Frankfurter/ECB EUR",
                                      "accepted", s.last_work.work,     1};
            check(w.logged == std::vector{first}, "One exact log entry");
            const auto before = w.image();
            same(w.choose(), "unchanged");
            check(w.image() == before && w.logged.size() == 1, "A repeat adds nothing");
            same(w.choose(24h), "accepted");
            s = w.state();
            check(s.revision == 2 && s.generation == 1 && s.configuration == 2 &&
                      s.interval == 24 * hour && s.activation && w.logged.size() == 2,
                  "One more change and entry in the same generation");
            check(w.sent.empty(), "The newest rates are not asked for here");
        });
    }
    void editKeeps() {
        row([this] {
            auto seed = counted();
            seed.pending = {queued(day19)};
            seed.waits.embargo = {9, {}}, seed.waits.relative = {8, {hour, Tick{"E", 0}}};
            World w(fresh_, seed);
            w.policy.minimum = 4 * hour;
            w.restart();
            (void)w.service->restore();
            same(w.choose(4h), "accepted");
            check(w.state().interval == 4 * hour, "A proved faster interval");
            same(w.kept(), "relative=8/3600000@E:0 never=9 day=19");
        });
    }

    // Settings and log entry are one change. A failed one leaves both and starts nothing.
    void logFaults_data() {
        rows({"false", "exception", "duplicate", "ignored", "abort", "failed-commit"});
    }
    void logFaults() {
        QFETCH(int, index);
        row([this, index] {
            World w(fresh_);
            same(w.choose(), "accepted");
            const auto before = w.image();
            const auto works = w.work;
            if (index == 2) // The log refuses a second entry for the same change.
                w.damage({"UPDATE subathon_reporting_currency SET operation=X'647570'"}),
                    w.work = [] { return Ref("dup"); };
            if (index == 3 || index == 4)
                w.sql(QString("CREATE TRIGGER fault BEFORE INSERT ON subathon_reporting_currency "
                              "BEGIN SELECT RAISE(%1); END")
                          .arg(index == 3 ? "IGNORE" : "ABORT,'x'"));
            w.before_log = [index](const SqliteWorkSession &s) {
                if (index == 1)
                    throw std::runtime_error("The log");
                if (index == 5) // A deferred key without its parent fails the COMMIT.
                    (void)s.execute({"INSERT INTO subathon_scene_revisions "
                                     "VALUES(X'49',X'53',X'41',X'44',NULL,X'01')",
                                     {}});
                return index != 0;
            };
            const auto faulty = w.image();
            same(w.choose(24h), "rejected not_saved");
            constexpr WorkError errors[]{WorkError::not_committed, WorkError::work_exception};
            check(w.last.transaction == Tx::rolled_back && !w.last.value &&
                      w.last.error == (index < 2 ? errors[index] : WorkError::sql_failure),
                  "The writer's own error, rolled back");
            check(w.image() == faulty && w.sent.empty() && w.state().revision == 1, "As before");
            w.sql("DROP TRIGGER IF EXISTS fault");
            w.before_log = [](const auto &) { return true; };
            w.work = works;
            same(w.choose(24h), "accepted");
            check(w.image().size() == before.size() + 1, "Saved with its entry afterwards");
        });
    }

    void replays() {
        row([this] {
            World w(fresh_);
            const Command first{"alice", "panel", "one", 0};
            same(w.choose(wanted_settings(), first), "accepted");
            auto before = w.image();
            same(w.choose(wanted_settings(), first), "replayed accepted");
            w.restart();
            (void)w.service->restore();
            same(w.choose(wanted_settings(), first), "replayed accepted");
            same(w.choose(wanted_settings(24h), first), "conflict");
            same(w.day(day19, first), "conflict");
            same(w.choose(wanted_settings(), {"alice", "other", "one", 0}), "rejected stale");
            w.right = [](Action, const Ref &) { return false; };
            same(w.choose(wanted_settings(), first), "rejected denied");
            w.right = [](Action, const Ref &) { return true; };
            check(w.image() == before && w.logged.size() == 1, "One change and one entry");
            const Command ask{"alice", "panel", "two", 1};
            same(w.day(day19, ask), "accepted 1");
            before = w.image();
            same(w.day(day19, ask), "replayed accepted 1");
            same(w.day(day18, ask), "conflict");
            same(w.choose(wanted_settings(), first), "rejected stale");
            check(w.image() == before && w.sent.size() == 1, "The older key has no effect");
        });
    }

    // One request at a time, one per day, two days in the queue.
    void days() {
        row([this] {
            World w(fresh_, counted());
            w.leave();
            const auto &sent = w.sent[0].request;
            const QByteArray url = QByteArray::fromStdString(sent.url);
            check(sent.admitted.quotes == codes && url.contains("providers=ecb&base=EUR") &&
                      url.contains("ZAR") && url.endsWith("&date=2026-12-19"),
                  "The whole list for the one day");
            check(sent.admitted.configuration_ref == "2026-12-23" &&
                      sent.admitted.request_ref == "rate-request/1/1/2026-12-19/10" &&
                      sent.admitted.evidence_ref == "rate-evidence/1/1/2026-12-19/10",
                  "The references name the binding, the day and the attempt");
            const auto one = w.image();
            same(w.day(day19), "joined 10");
            check(w.image() == one, "A follower writes nothing");
            same(w.day(day18), "pending busy");
            same(w.day(day18), "pending busy");
            same(w.day(day17), "pending busy");
            const auto queued = w.image();
            same(w.day(day16), "rejected full");
            same(w.wake(), "pending busy");
            check(w.image() == queued && w.sent.size() == 1, "Two days wait for the open one");
            same(w.kept(), "day=17 day=18");
            same(w.settle(0, FrankfurterTransportFailure::timeout), "rejected transient 10");
            same(w.wake(), "accepted 11");
            same(w.settle(1, FrankfurterTransportFailure::timeout), "rejected transient 11");
            same(w.wake(), "accepted 12");
            same(w.settle(2, FrankfurterTransportFailure::timeout), "rejected transient 12");
            same(w.wake(), "unchanged");
            check(w.sent.size() == 3, "A failure needs a new request");
        });
    }
    // Without a valid time no day counts as past. The demand waits, also across a restart.
    void unknownToday() {
        row([this] {
            auto seed = counted();
            seed.pending = {queued(day18)};
            World w(fresh_, seed);
            w.now.utc.reset();
            same(w.day(day18), "held clock_unknown");
            same(w.kept(), "day=18"); // Another origin, but the same demand.
            same(w.day(2026y / 12 / 25), "held clock_unknown");
            w.restart();
            same(restore(w), "unchanged");
            same(w.wake(), "held clock_unknown");
            same(w.kept(), "day=18 day=25");
            w.now.utc = start;
            same(w.wake(), "accepted 10");
            same(w.settle(0, FrankfurterTransportFailure::timeout), "rejected transient 10");
            same(w.wake(), "rejected invalid");
            check(w.sent.size() == 1 && w.kept().isEmpty(), "A later day is dropped");
        });
    }

    // A crash before or after the handoff. The number is never sent again.
    void restarts_data() { rows({"before-handoff", "after-handoff"}); }
    void restarts() {
        QFETCH(int, index);
        row([this, index] {
            World w(fresh_, counted());
            if (index)
                w.leave();
            else {
                w.fault = World::crash;
                bool crashed = false;
                try {
                    same(w.day(day19), "accepted 10");
                } catch (const Crash &) {
                    crashed = true;
                }
                check(crashed && w.sent.empty(), "Stopped between the commit and the handoff");
            }
            check(w.counts() == "7/3/1", "Reserved and counted as uncertain");
            w.restart();
            same(w.wake(), "rejected not_restored");
            same(restore(w), "accepted");
            check(w.counts() == "7/3/0", "Closed as uncertain");
            const auto closed = w.image();
            same(restore(w), "unchanged");
            same(w.wake(), "unchanged");
            check(w.image() == closed && w.sent.size() == std::size_t(index), "Never sent again");
            if (!index)
                return;
            same(w.settle(0, frame(200, {}, partial)), "unchanged 10");
            check(w.image() == closed, "Late rates are neither stored nor counted");
            same(w.settle(0, frame(429, {"120"})), "accepted 10");
            check(w.counts() == "7/3/0", "Late proof only lengthens the wait");
            same(w.kept(), "relative=10/120000@E:0");
            same(w.day(day18), held);
        });
    }

    void settles_data() {
        rows({"sent", "possible", "not-sent", "denied", "lost-clock", "other-store", "other-day",
              "stale-binding", "stale-binding-wait", "busy"});
    }
    void settles() {
        QFETCH(int, index);
        row([this, index] {
            auto seed = counted();
            if (index == 4)
                seed.waits.relative = {9, {minute, Tick{"E", 0}}};
            World w(fresh_, seed);
            w.now.tick->ms = minute;
            if (index == 3 || index == 4) { // Between the reservation and the handoff.
                w.right = [&w, index](Action, const Ref &) {
                    if (w.last.value && w.counts() == "7/3/1") {
                        if (index == 4)
                            w.now.tick = Tick{"N", 0};
                        return index == 4;
                    }
                    return true;
                };
                same(w.day(day19), index == 3 ? "held denied 10" : "held provider_wait 10");
                check(w.counts() == "7/2/0" && w.sent.empty() && w.state().pending.size() == 1,
                      "Proved not sent, and the day still waits");
                check(w.state().pending[0].past_day == day19, "The day that was asked for");
                return;
            }
            w.leave();
            const auto reserved = w.image();
            if (index < 3) {
                const Sent proof[]{Sent::yes, Sent::possibly, Sent::no};
                const char *const counts[]{"8/2/0", "7/3/0", "7/2/0"};
                same(w.settle(0, FrankfurterTransportFailure::transport, proof[index]),
                     "rejected transient 10");
                check(w.counts() == counts[index], "Each outcome moves its own count");
                const auto settled = w.image();
                same(w.settle(0, FrankfurterTransportFailure::transport, Sent::yes),
                     "unchanged 10");
                check(w.image() == settled, "The second completion counts nothing");
            } else if (index < 7) { // Attempt 21 was never issued here, and 10 names another day.
                auto foreign = counted();
                foreign.issued = index == 5 ? 20 : 9;
                World other(fresh_, foreign);
                (void)other.day(day18);
                w.sent.push_back(std::move(other.sent.at(0)));
                same(w.settle(1, frame(429, {"120"})),
                     index == 5 ? "rejected invalid 21" : "rejected invalid 10");
                check(w.image() == reserved, "No effect");
            } else if (index < 9) {
                same(w.choose(24h), "accepted");
                same(w.settle(0, index == 7 ? frame(200, {}, partial) : frame(429, {"120"})),
                     index == 7 ? "rejected stale 10" : "rejected provider_wait 10");
                check(w.counts() == "8/2/0" &&
                          w.state().waits.relative.has_value() == (index == 8) &&
                          std::holds_alternative<HistoryDayMissing>(w.found(day19)),
                      "Counted, and only a wait stays");
            } else {
                bool done = false;
                check(w.writer->enqueue_work([](auto) { return QVariant(); },
                                             [&done](auto) { done = true; }) == StorageError::none,
                      "Other work is queued");
                same(w.settle(0, frame(429, {"120"})), "rejected unavailable");
                same(w.wake(), "rejected unavailable");
                check(QTest::qWaitFor([&done] { return done; }), "The other work ends");
                check(w.image() == reserved, "Nothing ran");
                same(w.settle(0, frame(429, {"120"})), "rejected provider_wait 10");
            }
        });
    }

    // The end of each wait, kept across a restart before every step.
    void waiting_data() { rows(waits, &Waiting::name); }
    void waiting() {
        QFETCH(int, index);
        row([this, index] {
            const auto &[name, status, retry_after, clocks, seeds] = waits[index];
            const auto wanted = [&](std::size_t i) -> QByteArray {
                return i + 1 < clocks.size() ? held : status ? "accepted 11" : "accepted 10";
            };
            auto seed = counted();
            if (seeds)
                seeds(seed.waits);
            World w(fresh_, seed);
            if (status)
                w.leave();
            w.now = clock_of(clocks[0]);
            if (status)
                same(w.settle(0, frame(status, retry_after)), "rejected provider_wait 10");
            same(w.day(status ? day18 : day19), wanted(0));
            for (std::size_t i = 1; i < clocks.size(); ++i) {
                w.restart();
                same(restore(w), "unchanged");
                w.now = clock_of(clocks[i]);
                same(w.wake(), wanted(i));
            }
            check(w.sent.size() == (status ? 2 : 1), "One request at the end, none before");
        });
    }

    // 1635.2. A relative wait that is proved over ends with the next settlement, before the reply
    // can add a new one. Without a tick at the receipt nothing proves it, so it stays.
    void overWait_data() { rows({"success", "new-wait", "no-tick"}); }
    void overWait() {
        QFETCH(int, index);
        row([this, index] {
            auto seed = counted();
            seed.waits.relative = {9, {10 * minute, Tick{"E", 0}}};
            World w(fresh_, seed);
            w.now.tick->ms = 10 * minute;
            w.leave();
            if (index == 2)
                w.now.tick.reset();
            if (index == 1)
                same(w.settle(0, frame(429, {"120"})), "rejected provider_wait 10");
            else
                same(w.settle(0, frame(200, {}, partial)), "accepted 10");
            const char *const kept[]{"", "relative=10/120000@E:600000", "relative=9/600000@E:0"};
            same(w.kept(), kept[index]);
            if (index)
                return;
            w.restart();
            same(restore(w), "unchanged");
            w.now.tick = Tick{"N", 0};
            same(w.day(day18), "accepted 11");
        });
    }

    // 1635.3. A late reply to request 10 can have an older receipt than the wait that 11 brought.
    // Both ends are known in one epoch, and the later one holds.
    void olderReceipt_data() { rows({"shorter", "unreadable", "longer"}); }
    void olderReceipt() {
        QFETCH(int, index);
        row([this, index] {
            const char *const late[]{"1", "soon", "300"};
            const char *const kept[]{"relative=11/120000@E:60000 day=17",
                                     "hourly=11/3600000@E:60000 day=17",
                                     "relative=10/300000@E:0 day=17"};
            const Ms ends[]{180'000, 3'660'000, 300'000};
            World w(fresh_, counted());
            w.leave();
            same(restore(w), "accepted");
            same(w.day(day18), "accepted 11");
            w.now.tick->ms = minute;
            same(w.settle(1, frame(429, {index == 1 ? "soon" : "120"})),
                 "rejected provider_wait 11");
            same(w.day(day17), held);
            w.now.tick->ms = 0;
            same(w.settle(0, frame(429, {late[index]})),
                 index == 2 ? "accepted 10" : "unchanged 10");
            same(w.kept(), kept[index]);
            w.now.tick->ms = ends[index] - 1;
            same(w.wake(), held);
            w.now.tick->ms = ends[index];
            same(w.wake(), "accepted 12");
        });
    }
    // An earlier tick of the same epoch neither ends a wait nor starts it again.
    void earlierTick() {
        row([this] {
            auto seed = counted();
            seed.waits.relative = {9, {10 * minute, Tick{"E", 5 * minute}}};
            World w(fresh_, seed);
            w.now.tick->ms = 4 * minute;
            same(w.day(day19), held);
            same(w.kept(), "relative=9/600000@E:300000 day=19");
            w.now.tick->ms = 899'999;
            same(w.wake(), held);
            w.now.tick->ms = 900'000;
            same(w.wake(), "accepted 10");
        });
    }
    // A clock that changes between the commit and the send. The day waits again.
    void beforeSend_data() { rows({"no-utc", "the-day-itself", "through-wake", "hourly-proof"}); }
    void beforeSend() {
        QFETCH(int, index);
        row([this, index] {
            const Tick then{"E", hour};
            const Clock later[]{{{}, then},
                                {start - 48 * hour, then},
                                {start - 48 * hour, then},
                                {start, Tick{"N", 0}}};
            auto seed = counted();
            if (index == 2)
                seed.pending = {queued(day19)};
            if (index == 3)
                seed.waits.unreadable = {9, {hour, Tick{"E", 0}}};
            World w(fresh_, seed);
            w.now.tick = then;
            w.right = [&](Action, const Ref &) {
                if (w.last.value && w.counts() == "7/3/1")
                    w.now = later[index];
                return true;
            };
            same(index == 2 ? w.wake() : w.day(day19),
                 index == 3 ? "held provider_wait 10" : "held clock_unknown 10");
            check(w.counts() == "7/2/0" && w.sent.empty() && w.state().pending.size() == 1,
                  "Not sent, and the day still waits");
            check(w.state().pending[0].past_day == day19, "The day that was asked for");
        });
    }

    // After an unreadable time: one attempt per full hour over both kinds of requests, until one
    // succeeds. The store always holds the full hour from its start.
    void hourly_data() { rows({"failure", "restart", "edit", "later-wait", "success", "late"}); }
    void hourly() {
        QFETCH(int, index);
        row([this, index] {
            World w(fresh_, counted());
            w.leave();
            same(w.settle(0, frame(429, {"soon"})), "rejected provider_wait 10");
            same(w.kept(), "hourly=10/3600000@E:0");
            same(w.day(day18), held);
            w.now.tick->ms = hour;
            same(w.wake(), "accepted 11");
            same(w.kept(), "hourly=10/3600000@E:3600000"); // Consumed with the reservation.
            const auto next = [&](Ms end, const char *epoch = "E") {
                w.now.tick = Tick{epoch, end - 1};
                same(w.wake(), held);
                w.now.tick->ms = end;
                same(w.wake(), "accepted 12");
                check(w.sent.size() == 3, "One attempt");
            };
            if (index == 1) { // The restart proves no elapsed time.
                w.now.tick->ms += 59 * minute;
                w.restart();
                same(restore(w), "accepted");
                w.now.tick = Tick{"N", 5 * minute};
                same(w.day(day17), held);
                same(w.wake(), held);
                same(w.kept(), "hourly=10/3600000@N:300000 day=17");
                return next(65 * minute, "N");
            }
            if (index == 5) // A late reply to the first attempt brings a longer wait.
                same(w.settle(0, frame(429, {"7200"})), "accepted 10");
            if (index == 3)
                same(w.settle(1, frame(429, {"7200"})), "rejected provider_wait 11");
            else if (index >= 4)
                same(w.settle(1, frame(200, {}, partial_for("2026-12-18"))), "accepted 11");
            else
                same(w.settle(1, FrankfurterTransportFailure::timeout), "rejected transient 11");
            if (index == 2) {
                w.now.tick->ms += 59 * minute;
                same(w.choose(24h), "accepted");
            }
            // A success ends the hourly limit at once, and only this one.
            const char *const kept[]{"hourly=10/3600000@E:3600000",
                                     "",
                                     "hourly=10/3600000@E:3600000",
                                     "relative=11/7200000@E:3600000 hourly=10/3600000@E:3600000",
                                     "",
                                     "relative=10/7200000@E:3600000"};
            same(w.kept(), kept[index]);
            if (index == 4)
                return same(w.day(day17), "accepted 12");
            same(w.day(day17), held); // Not twice in the same hour.
            next(index == 3 || index == 5 ? 3 * hour : 2 * hour);
        });
    }
    // A valid time that no clock can hold ends never: not by time, edit, restart or demand.
    void embargo_data() { rows({"257-digits", "above-the-largest"}); }
    void embargo() {
        QFETCH(int, index);
        row([this, index] {
            World w(fresh_, counted());
            w.leave();
            same(w.settle(0, frame(429, {index ? "9223372036854776" : std::string(257, '9')})),
                 "rejected provider_wait 10");
            same(w.day(day18), held);
            same(w.choose(24h), "accepted");
            w.restart();
            same(restore(w), "unchanged");
            w.now = {start + 200 * 365 * 24 * hour, Tick{"N", 200 * 365 * 24 * hour}};
            same(w.wake(), held);
            same(w.day(day17), held);
            same(w.kept(), "never=10 day=17 day=18");
            check(w.sent.size() == 1, "Both days wait for good");
        });
    }

    // 1623.1. The real adapter hands over the text, and the store takes exactly this text.
    void adapterToStore() {
        row([this] {
            World w(fresh_, counted());
            w.leave();
            const std::string text = "Thursday, 31-Dec-26 23:59:59 GMT";
            const auto &request = w.sent[0].request;
            const auto made = make_frankfurter_request(request.admitted);
            check(std::get<FrankfurterHttpRequest>(made).url == request.url, "The real request");
            const auto result = normalize_frankfurter_response(request, frame(503, {text}));
            const auto &wait = std::get<FrankfurterFailure>(result).wait;
            check(wait.state == FrankfurterWaitState::indeterminate && wait.retained_hint == text &&
                      !wait.deadline_utc_ms,
                  "Unresolved without a time of receipt");
            w.now.utc.reset();
            same(w.settle(0, frame(503, {text})), "rejected provider_wait 10");
            w.restart();
            same(restore(w), "unchanged");
            same(w.kept(), "date=10/" + QByteArray::fromStdString(text));
        });
    }
    void resolvesDates_data() { rows(dates, &Dated::text); }
    void resolvesDates() {
        QFETCH(int, index);
        row([this, index] {
            const auto &[text, utc, deadline] = dates[index];
            const Ms wait = deadline ? std::max<Ms>(*deadline - utc, 0) : hour;
            auto seed = counted();
            seed.waits.unresolved_date = {9, text};
            World w(fresh_, seed);
            w.now.utc.reset();
            same(w.day(day19), held);
            w.now.tick->ms = 100 * hour; // No tick ever ends it.
            same(w.wake(), held);
            w.restart();
            same(restore(w), "unchanged");
            same(w.kept(), "date=9/" + QByteArray(text) + " day=19");
            w.now = {utc, Tick{"E", 0}};
            same(w.wake(), wait ? held : "accepted 10");
            const auto once = deadline ? "utc=9/" + QByteArray::number(qlonglong(*deadline))
                                       : QByteArray("hourly=9/3600000@E:0");
            if (!wait)
                return same(w.kept(), once);
            same(w.kept(), once + " day=19");
            w.now = {utc + wait - 1, Tick{"E", wait - 1}};
            same(w.wake(), held);
            w.now = {utc + wait, Tick{"E", wait}};
            same(w.wake(), "accepted 10");
        });
    }
    // The product cannot meet two such dates. If one still arrives, the first text stays and the
    // second becomes the wait without an end.
    void secondDate() {
        row([this] {
            World w(fresh_, counted());
            w.leave();
            w.now.utc.reset();
            const auto first = frame(503, {"Thursday, 31-Dec-26 23:59:59 GMT"});
            same(w.settle(0, first), "rejected provider_wait 10");
            const auto once = w.image();
            same(w.settle(0, first), "unchanged 10");
            check(w.image() == once, "The same text adds nothing");
            same(w.settle(0, frame(503, {"Friday, 01-Jan-27 23:59:59 GMT"})), "accepted 10");
            same(w.kept(), "never=10 date=10/Thursday, 31-Dec-26 23:59:59 GMT");
            w.now.utc = new_year + 1000 * hour;
            same(w.day(day18), held);
            same(w.wake(), held);
            // It still holds after the first date is over.
            same(w.kept(), "utc=10/1798761599000 never=10 day=18");
        });
    }

    // One reply with two returned days is the day's result for good.
    void stores() {
        row([this] {
            World w(fresh_, counted());
            w.leave();
            const auto before = w.state();
            const auto head = w.sql("SELECT revision_ref FROM subathon_rate_head");
            w.now.utc = start + 1234;
            same(w.settle(0, frame(200, {}, partial)), "accepted 10");
            const auto held_day = w.found(day19);
            const auto *batch = std::get_if<HistoryDayBatch>(&held_day);
            check(batch && batch->quotes == codes && batch->groups.size() == 2, "Stored");
            auto omitted = codes;
            std::erase_if(omitted,
                          [](const auto &c) { return c == "USD" || c == "GBP" || c == "ISK"; });
            check(batch->omitted == omitted, "The other 26 codes are named as missing");
            using Rates = std::vector<std::pair<std::string, std::string>>;
            const std::pair<Day, Rates> wanted[]{{day18, {{"USD", "1.1720"}, {"GBP", "0.8765"}}},
                                                 {day17, {{"ISK", "147.10"}}}};
            for (int i = 0; const auto &[day, rates] : wanted) {
                const auto &group = batch->groups[std::size_t(i++)];
                const auto &[context, quotes] = group.observation.data();
                Rates got;
                for (const auto &q : quotes)
                    got.emplace_back(q.to_currency, q.rate.original());
                check(group.returned_day == day && got == rates &&
                          context.fetched_at_utc_ms == start + 1234 &&
                          context.request_ref == "rate-request/1/1/2026-12-19/10",
                      "Exact days, spelling, time and request");
            }
            const auto s = w.state();
            check(w.counts() == "8/2/0" && s.status == before.status && !s.last_failure &&
                      !s.success && s.history == before.history && s.activation && !s.retry_step &&
                      w.sql("SELECT revision_ref FROM subathon_rate_head") == head,
                  "The newest rates are untouched");
            same(w.day(day18), "accepted 11");
            same(w.settle(1, frame(429, {std::string(257, '9')})), "rejected provider_wait 11");
            const auto kept = w.image();
            same(w.day(day19), "stored");
            w.restart();
            same(restore(w), "unchanged");
            same(w.day(day19), "stored");
            check(w.image() == kept && w.sent.size() == 2, "Read again under the hold, not asked");
        });
    }
    // A reply that is no result: counted as sent once, nothing stored, no second request by itself.
    void historyFaults_data() {
        rows({"no-utc", "empty", "unrequested", "status", "conflict", "sql-fault", "ignored",
              "damaged"});
    }
    void historyFaults() {
        QFETCH(int, index);
        row([this, index] {
            const char *const bad =
                R"([{"date":"2026-12-18","base":"EUR","quote":"XAU","rate":1}])";
            World w(fresh_, counted());
            w.leave();
            if (index == 7) {
                same(w.settle(0, frame(200, {}, partial)), "accepted 10");
                w.damage({"UPDATE subathon_history_days SET batch=X'48445931'"});
                const auto damaged = w.image();
                same(w.day(day19), "rejected corrupt");
                return check(w.image() == damaged && w.sent.size() == 1, "Not asked again");
            }
            if (index == 0)
                w.now.utc.reset();
            if (index == 4) { // Another whole result for the same key.
                World other(fresh_, counted());
                other.leave();
                same(other.settle(0, frame(200, {}, partial_for("2026-12-17"))), "accepted 10");
                const auto batch = other.sql("SELECT batch FROM subathon_history_days")[0][0];
                w.sql("INSERT INTO subathon_history_days VALUES(X'49',"
                      "CAST('Frankfurter/ECB' AS BLOB),CAST('2026-12-23' AS BLOB),20806,X'" +
                      batch.toByteArray().toHex() + "')");
            }
            const auto days = w.sql("SELECT * FROM subathon_history_days");
            if (index == 5 || index == 6) {
                w.sql(QString("CREATE TRIGGER fault BEFORE INSERT ON subathon_history_days BEGIN "
                              "SELECT RAISE(%1); END")
                          .arg(index == 5 ? "ABORT,'x'" : "IGNORE"));
                const auto reserved = w.image();
                same(w.settle(0, frame(200, {}, partial)), "rejected not_saved");
                check(w.last.transaction == Tx::rolled_back && !w.last.value &&
                          w.last.error == WorkError::sql_failure,
                      "The writer's own error");
                check(w.image() == reserved && w.counts() == "7/3/1", "Still reserved");
                w.sql("DROP TRIGGER fault");
                same(w.settle(0, frame(200, {}, partial)), "accepted 10");
                return check(w.counts() == "8/2/0", "Settled once");
            }
            const std::pair<FrankfurterHttpFrame, const char *> replies[]{
                {frame(200, {}, partial), "rejected clock_unknown 10"},
                {frame(200), "rejected invalid_reply 10"},
                {frame(200, {}, bad), "rejected invalid_reply 10"},
                {frame(500), "rejected transient 10"},
                {frame(200, {}, partial), "rejected invalid_reply 10"}};
            same(w.settle(0, replies[index].first), replies[index].second);
            check(w.counts() == "8/2/0" && w.sql("SELECT * FROM subathon_history_days") == days,
                  "Counted once, and no result is stored or replaced");
            same(w.wake(), "unchanged");
            check(w.sent.size() == 1, "Only a new request asks again");
        });
    }

    // An unknown commit stops everything until the store proves the exact result. A saved
    // reservation is never sent afterwards.
    void unknown_data() {
        rows({"lost-commit", "lost-rollback", "after-commit", "withheld", "other-state",
              "no-log-row", "other-log-row", "reservation", "settlement", "other-day-row"});
    }
    void unknown() {
        QFETCH(int, index);
        row([this, index] {
            using namespace subathon::server::testing;
            enum { settings, reservation, settlement };
            const int kind = index < 7 ? settings : index == 7 ? reservation : settlement;
            const bool lost = index < 2 || kind == reservation;
            World w(fresh_, counted());
            if (kind == settlement)
                w.leave();
            const auto before = w.image();
            if (lost)
                check(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                          *w.writer, index == 1 ? WorkControlFault::lose_next_rollback_ack
                                                : WorkControlFault::lose_next_commit_ack) ==
                          StorageError::none,
                      "Arm the lost acknowledgement");
            else
                w.fault = index == 2 ? World::throws_after : World::withheld;
            w.before_log = [index](const auto &) { return index != 1; };
            const Command c{"alice", "panel", "key", 1};
            const auto change = [&] {
                return kind == settings      ? w.choose(wanted_settings(24h), c)
                       : kind == reservation ? w.day(day19, c)
                                             : w.settle(0, frame(200, {}, partial));
            };
            same(change(), "rejected unresolved");
            check(w.last.transaction == (lost ? Tx::outcome_unknown : Tx::committed) &&
                      (index != 2 || (w.last.error == WorkError::work_exception && !w.last.value)),
                  "No normal result");
            const auto sent = w.sent.size();
            if (lost)
                w.reopen(true);
            const auto after = w.image();
            check((after == before) == (index == 1), "The old or the new state, never a part");
            same(w.day(day18), "rejected unresolved");
            same(w.choose(48h), "rejected unresolved");
            same(w.wake(), "rejected unresolved");
            w.fault = World::refused; // The proof itself is withheld at first.
            same(say(w.service->resolve()), "rejected unresolved");
            if (index == 4) // Another producer's command at the same revision.
                rewrite(w, [](QByteArray &b) { b.replace("panel", "panem"); });
            if (index == 5)
                w.sql("DELETE FROM subathon_reporting_currency");
            if (index == 6)
                w.sql("UPDATE subathon_reporting_currency SET actor=X'626F62'");
            if (index == 9)
                w.damage({"UPDATE subathon_history_days SET batch=X'48445931'"});
            if (kind == reservation)
                move_head(w);
            const auto resolved = w.image();
            const bool proved = index < 4 || index == 7 || index == 8;
            const char *const answer = index == 1         ? "rejected not_saved"
                                       : !proved          ? "rejected unresolved"
                                       : kind == settings ? "accepted"
                                                          : "accepted 10";
            same(say(w.service->resolve()), answer);
            check(w.image() == resolved && w.sent.size() == sent, "The proof changes nothing");
            if (!proved)
                return same(w.wake(), "rejected unresolved");
            w.before_log = [](const auto &) { return true; };
            if (kind == settings) {
                same(change(), index == 1 ? "accepted" : "replayed accepted");
                check(w.sql("SELECT * FROM subathon_reporting_currency").size() == 1, "One entry");
            } else if (kind == settlement) {
                same(change(), "unchanged 10");
                check(w.counts() == "8/2/0", "Counted once");
            } else {
                same(w.wake(), "rejected not_restored");
                same(restore(w), "accepted");
                check(w.counts() == "7/3/0" && w.sent.empty(), "Closed as uncertain, never sent");
            }
        });
    }

    // Each reason on its own, and nothing that the clocks do not prove.
    void shows() {
        row([this] {
            auto seed = counted();
            seed.pending = {queued(day19)};
            seed.waits = {{{5, {7 * minute, Tick{"E", 0}}}},
                          {{6, start + 9 * minute}},
                          {{7, {hour, Tick{"E", 0}}}},
                          {{8, {}}},
                          {{9, "Thursday, 31-Dec-26 23:59:59 GMT"}}};
            World w(fresh_, seed);
            const auto before = w.image();
            const auto shown = [&w] {
                const auto view = w.service->view("alice");
                check(std::holds_alternative<View>(view), "A view");
                return std::get<View>(view);
            };
            const auto is = [](const std::optional<Hold> &hold, Number attempt,
                               std::optional<Ms> left, std::optional<Ms> until,
                               std::optional<bool> met) {
                return hold && hold->attempt == attempt && hold->left_ms == left &&
                       hold->until_utc == until && hold->met == met;
            };
            w.now = {start, Tick{"E", 2 * minute}};
            auto v = shown();
            check(v.settings == wanted_settings() && v.revision == 1 && v.activation &&
                      v.waiting == std::vector{day19} && !v.open && v.requests == 9 &&
                      v.uncertain == 2,
                  "The choice, the queue and this server's usage");
            check(is(v.relative, 5, 5 * minute, {}, false) &&
                      is(v.absolute_utc, 6, {}, start + 9 * minute, false) &&
                      is(v.unreadable, 7, 58 * minute, {}, false) &&
                      is(v.embargo, 8, {}, {}, false) && is(v.unresolved_date, 9, {}, {}, {}) &&
                      v.eligible == false,
                  "Five independent reasons");
            w.restart();
            same(restore(w), "unchanged");
            w.now = {};
            v = shown();
            check(is(v.relative, 5, {}, {}, {}) &&
                      is(v.absolute_utc, 6, {}, start + 9 * minute, {}) &&
                      is(v.unreadable, 7, {}, {}, {}) && v.eligible == false,
                  "No clock, no proof");
            check(w.image() == before && w.sent.empty(), "Looking changes nothing");

            seed.waits = {{{5, {7 * minute, Tick{"E", 0}}}}, {}, {}, {}, {}};
            World one(fresh_, seed);
            const auto eligible = [&one](std::optional<Tick> tick) {
                one.now.tick = std::move(tick);
                return std::get<View>(one.service->view("alice")).eligible;
            };
            check(!eligible(Tick{"N", hour}) && !eligible({}) &&
                      eligible(Tick{"E", 7 * minute - 1}) == false &&
                      eligible(Tick{"E", 7 * minute}) == true,
                  "Unknown, held and eligible");
        });
    }
    // The store accepts queued days that do not match the current choice, and saved answers that
    // this owner never gives. Neither is used.
    void unusable_data() { rows({"only-usd", "older-configuration", "joined", "cadence"}); }
    void unusable() {
        QFETCH(int, index);
        row([this, index] {
            const bool queue = index < 2;
            auto seed = counted();
            if (queue)
                seed.pending = {queued(day19)};
            if (index == 0)
                seed.pending[0].quotes = {"USD"};
            if (index == 1)
                seed.configuration = 2;
            World w(fresh_, seed);
            const auto c = w.command();
            if (!queue) {
                w.now.utc.reset();
                same(w.day(day19, c), "held clock_unknown");
                auto s = w.state();
                const auto expected = s.revision++;
                s.last_work = {"other", expected, "other", {}};
                s.last_intent->decision = {Disposition::joined, Reason::none, 9, {}};
                if (index == 3)
                    s.last_intent->decision = {Disposition::rejected, Reason::cadence, {}, {}};
                w.in([&](const auto &session) {
                    (void)save_state(session, "I", ecb_versions, expected, s);
                });
            }
            const auto before = w.image();
            if (queue)
                same(w.wake(), "rejected corrupt");
            same(w.day(day19, c), "rejected corrupt");
            check(w.counts() == "7/2/0" && w.image() == before && w.sent.empty(), "As before");
        });
    }

    // #1731 and #1617. The 42 old cases of tests/acceptance/rates_005 at ba891a71, each under its
    // old name with its own times and counts. The three with a manual request come first.
    void S1_ImmediateAttemptRetryAnchorAndManualKeepGrid() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            (void)w.wake();
            w.asks(1);
            same(w.reply(0, timed_out), "rejected transient 1");
            w.at(on(1, 8, 1));
            (void)w.wake();
            w.asks(2);
            same(w.good(1), "accepted 2");
            w.next("D1 20:01");
            w.at(on(1, 10));
            same(w.press(), "accepted 3");
            w.asks(3);
            same(w.good(2), "accepted 3");
            w.last_success("D1 10:00");
            w.next("D1 20:01");
            const auto mark = w.arms.size();
            same(w.again({on(1, 11), Tick{"N", 0}}), "unchanged");
            check(w.armed(mark, w.now) == 0, "No immediate wake");
            same(w.arm(mark), "D1 20:01 -");
            (void)w.wake();
            w.asks(3);
            w.next("D1 20:01");
            w.last_success("D1 10:00");
        });
    }
    void ManualPressJoinsPendingRetry() {
        row([this] {
            Newest w(fresh_);
            w.failed_slot();
            w.at(on(1, 20) + 30'000);
            same(w.press(), "held retry");
            w.asks(2);
            w.at(on(1, 20, 1));
            (void)w.wake();
            w.asks(3);
            same(w.good(2), "accepted 3");
            (void)w.wake();
            w.asks(3);
        });
    }
    // The policy of this case permits another list and two open requests.
    void DifferentQuotesPressWaitsOnItsOwn() {
        row([this] {
            Newest w(fresh_);
            w.policy.open_requests = 2, w.policy.press = {"GBP"};
            w.begin();
            same(restore(w), "unchanged");
            w.failed_slot();
            const auto quotes = [&w](std::size_t i) {
                return w.sent.at(w.newest().at(i)).request.admitted.quotes;
            };
            const auto automatic = quotes(1);
            const std::vector<std::string> other{"GBP"};
            check(automatic != other, "Another list");
            w.at(on(1, 20) + 30'000);
            same(w.press(), "held retry");
            w.asks(2);
            w.at(on(1, 20, 1));
            (void)w.wake();
            w.asks(4);
            const auto a = quotes(2), b = quotes(3);
            check((a == automatic && b == other) || (a == other && b == automatic), "One of each");
        });
    }
    void S2_RestoreCatchUpAndBackstepDoesNotReplay() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            const Clock back{on(3, 9), Tick{"N", 0}};
            const auto mark = w.arms.size();
            same(w.again(back), "unchanged"); // Four slots passed.
            check(w.armed(mark, back) == 1, "One immediate wake");
            same(w.arm(mark), "D3 09:00 N/00:00");
            (void)w.wake();
            w.asks(2);
            w.next("D3 20:00");
            same(w.good(1), "accepted 2");
            check(w.armed(mark, back) == 1, "Nothing else is due");
            w.now = {on(3, 8), Tick{"N", minute}};
            (void)w.wake();
            w.asks(2);
            w.next("D3 20:00");
        });
    }
    void S3_ShorterEditWithoutQualifiedLimitIsRejected() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 13));
            check(w.choose(4h).startsWith("rejected"), "Rejected");
            w.next("D1 20:00");
            w.at(on(1, 20));
            (void)w.wake();
            w.asks(2);
            w.next("D2 08:00");
        });
    }
    void FirstConfigurationBelowTwelveHoursWithoutLimitIsRejected() {
        row([this] {
            Newest w(fresh_);
            check(w.choose(4h).startsWith("rejected"), "Rejected");
            same(look(w), "not_chosen");
            (void)w.wake();
            w.asks(0);
            w.anchor(on(1, 8));
            w.next("D1 20:00");
        });
    }
    void LongerEditNeedsNoLimitAndDropsOldSlot() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 13));
            same(w.choose(24h), "accepted");
            w.next("D2 08:00");
            w.at(on(1, 20));
            (void)w.wake();
            w.asks(1);
        });
    }
    void SlotIsDueAtEquality() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 20) - 1);
            (void)w.wake();
            w.asks(1);
            w.at(on(1, 20));
            (void)w.wake();
            w.asks(2);
            w.next("D2 08:00");
        });
    }
    void HeldSlotsCollapseIntoOneDispatch() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.refuse_until(on(2, 21));
            for (const Ms then : {on(1, 20), on(2, 8)}) {
                w.at(then);
                (void)w.wake();
                w.asks(1, 1);
            }
            w.at(on(2, 21));
            (void)w.wake();
            w.asks(2, 1);
            w.next("D3 08:00");
        });
    }
    void IntervalEditRetainsPendingRetry() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 20));
            (void)w.wake();
            w.asks(2);
            same(w.reply(1, timed_out), "rejected transient 2");
            w.at(on(1, 20) + 30'000);
            same(w.choose(24h), "accepted");
            w.next("D2 08:00");
            w.at(on(1, 20, 1));
            (void)w.wake();
            w.asks(3);
        });
    }
    void IntervalEditRetainsPendingActivation() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            w.refuse_until(on(1, 8, 1));
            const auto generation = w.state().generation;
            const auto held_edit = [&](std::chrono::milliseconds interval) {
                same(w.choose(interval), "accepted");
                w.next("-");
                same(w.arm(), "D1 08:01 -");
                check(w.state().generation == generation, "The same generation");
                (void)w.wake();
                w.asks(0, 1);
            };
            held_edit(48h);
            w.at(on(1, 8) + 30'000);
            held_edit(24h);
            w.at(on(1, 8, 1));
            (void)w.wake();
            w.asks(1, 1);
            same(w.good(0), "accepted 2");
            w.next("D2 08:01");
        });
    }
    void IntervalEditRetainsPendingActivationRetry() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            (void)w.wake();
            w.asks(1);
            same(w.reply(0, timed_out), "rejected transient 1");
            w.at(on(1, 8) + 30'000);
            same(w.choose(24h), "accepted");
            w.next("-");
            (void)w.wake();
            w.asks(1);
            w.at(on(1, 8, 1));
            (void)w.wake();
            w.asks(2);
            same(w.good(1), "accepted 2");
            w.next("D2 08:01");
        });
    }
    void S5_UnanchoredSuccessArmsElapsedIntentUntilQualifiedSuccess() {
        row([this] {
            Newest w(fresh_);
            const auto mark = w.arms.size();
            w.succeed_without_utc();
            w.asks(1);
            same(w.arm(mark), "- E/112:00");
            w.now = {on(2, 15) - 1, Tick{"E", 112 * hour - 1}};
            (void)w.wake();
            w.asks(1);
            check(w.state().success.has_value(), "The first success is kept");
            check(!w.shown().fetch_age_ms, "Its age is unknown");
            w.next("-");
            w.now = {on(2, 15), Tick{"E", 112 * hour}};
            (void)w.wake();
            w.asks(2);
            same(w.good(1), "accepted 2");
            w.next("D3 03:00");
        });
    }
    void S5_RestartWithoutEpochProofRearmsFullInterval() {
        row([this] {
            Newest w(fresh_);
            w.succeed_without_utc();
            const auto mark = w.arms.size();
            (void)w.again({{}, Tick{"N", 20 * hour}});
            same(w.arm(mark), "- N/32:00");
            check(w.armed(mark, w.now) == 0, "No immediate wake");
            w.now.tick->ms = 32 * hour - 1;
            (void)w.wake();
            w.asks(1);
            w.now.tick->ms = 32 * hour;
            (void)w.wake();
            w.asks(2);
        });
    }
    void S5_SuccessWithoutTickArmsAtFirstQualifiedTick() {
        row([this] {
            Newest w(fresh_);
            w.now = {{}, Tick{"E", 100 * hour}};
            same(w.choose(), "accepted");
            (void)w.wake();
            w.asks(1);
            w.now = {};
            const auto done = w.arms.size();
            same(w.good(0), "accepted 1");
            check(w.armed(done, {}) == 0, "No immediate wake");
            same(w.arm(done), "off");
            w.now = {{}, Tick{"N", 20 * hour}};
            const auto first = w.arms.size();
            (void)w.wake();
            w.asks(1);
            same(w.arm(first), "- N/32:00");
            check(w.armed(first, w.now) == 0, "No immediate wake");
            w.now.tick->ms = 32 * hour;
            (void)w.wake();
            w.asks(2);
        });
    }
    void ConfigureWithoutClocksArmsImmediateWake() {
        row([this] {
            Newest w(fresh_);
            w.now = {};
            const auto mark = w.arms.size();
            same(w.choose(), "accepted");
            w.asks(0);
            check(w.armed(mark, {}) == 1, "One immediate wake");
            same(w.arm(mark), "at once");
            (void)w.wake();
            w.asks(1);
            check(w.armed(mark, {}) == 1, "The wake adds none");
        });
    }
    void FurtherUnanchoredSuccessRearms() {
        row([this] {
            Newest w(fresh_);
            w.succeed_without_utc();
            w.now.tick->ms = 112 * hour;
            (void)w.wake();
            w.asks(2);
            const auto mark = w.arms.size();
            same(w.good(1), "accepted 2");
            same(w.arm(mark), "- E/124:00");
            check(w.armed(mark, w.now) == 0, "No immediate wake");
            w.now.tick->ms = 124 * hour - 1;
            (void)w.wake();
            w.asks(2);
            w.now.tick->ms = 124 * hour;
            (void)w.wake();
            w.asks(3);
        });
    }
    void DueSlotJoinsPendingRetry() {
        row([this] {
            Newest w(fresh_, {}, minute);
            w.anchor(on(1, 8), 2min);
            w.at(on(1, 8, 2));
            (void)w.wake();
            w.asks(2);
            same(w.reply(1, timed_out), "rejected transient 2");
            w.at(on(1, 8, 3));
            (void)w.wake();
            w.asks(3);
            same(w.reply(2, timed_out), "rejected transient 3");
            for (const Ms then : {on(1, 8, 4), on(1, 8, 6)}) {
                w.at(then);
                (void)w.wake();
                w.asks(3);
            }
            w.at(on(1, 8, 8));
            (void)w.wake();
            w.asks(4);
            same(w.good(3), "accepted 4");
            w.next("D1 08:10");
            (void)w.wake();
            w.asks(4);
        });
    }
    void Edit_data() { rows(sweep, &SweepCase::name); }
    void Edit() {
        QFETCH(int, index);
        row([this, index] {
            const auto &c = sweep[index];
            Newest w(fresh_, {}, c.limit);
            w.anchor(on(1, 8));
            w.at(on(1, 13));
            const auto answer = w.choose(std::chrono::milliseconds{c.interval});
            check(answer.startsWith(c.first ? "accepted" : "rejected"), "The right answer");
            w.next(c.next);
        });
    }
    void FirstConfiguration_data() { rows(sweep, &SweepCase::name); }
    void FirstConfiguration() {
        QFETCH(int, index);
        row([this, index] {
            const auto &c = sweep[index];
            Newest w(fresh_, {}, c.limit);
            const auto answer = w.choose(std::chrono::milliseconds{c.interval});
            check(answer.startsWith(c.first ? "accepted" : "rejected"), "The right answer");
            same(look(w), c.first ? "view" : "not_chosen");
            (void)w.wake();
            w.asks(c.first ? 1 : 0);
            if (c.first) {
                same(w.good(0), "accepted 1");
                return w.next(c.first);
            }
            same(w.choose(), "accepted");
            (void)w.wake();
            w.asks(1);
        });
    }

    // N1. Five failures in a row, the last step twice. A success ends the ladder.
    void ladder() {
        row([this] {
            const struct {
                Ms minute;
                FrankfurterHttpResult reply;
                const char *answer;
                FailureKind kind;
                Ms next;
            } fails[]{{0, timed_out, "rejected transient 1", FailureKind::timeout, 1},
                      {1, frame(200, {}, "{"), "rejected invalid_reply 2",
                       FailureKind::invalid_document, 6},
                      {6, frame(429), "rejected provider_wait 3", FailureKind::limited, 21},
                      {21, frame(503), "rejected provider_wait 4", FailureKind::unavailable, 81},
                      {81, frame(500), "rejected transient 5", FailureKind::http_failure, 141}};
            Newest w(fresh_);
            same(w.choose(), "accepted");
            for (Number n = 1; const auto &fail : fails) {
                w.at(on(1, 8, fail.minute));
                same(w.wake(), "accepted " + QByteArray::number(qulonglong(n)));
                same(w.reply(n - 1, fail.reply), fail.answer);
                const auto s = w.state();
                check(s.last_failure && s.last_failure->attempt == n &&
                          s.last_failure->kind == fail.kind && s.status == Status::failed &&
                          s.retry_step == std::min<Number>(n, 4),
                      "One more failure");
                same(QByteArray::fromStdString(w.counts()),
                     QByteArray::number(qulonglong(n++)) + "/0/0");
                w.permitted(day_text(on(1, 8, fail.next)));
                w.at(on(1, 8, fail.next) - 1);
                same(w.wake(), "unchanged");
            }
            const auto &asked = w.sent[0].request;
            check(!asked.admitted.historical_date && asked.admitted.quotes == codes &&
                      asked.url.find("date=") == std::string::npos &&
                      asked.admitted.request_ref == "rate-request/1/1/latest/1" &&
                      asked.admitted.evidence_ref == "rate-evidence/1/1/latest/1",
                  "The whole list without a day");
            w.at(on(1, 8, 141));
            same(w.wake(), "accepted 6");
            same(w.good(5), "accepted 6");
            w.next("D1 22:21");
            w.at(on(1, 22, 21));
            same(w.wake(), "accepted 7");
            same(w.reply(6, timed_out), "rejected transient 7");
            w.permitted("D1 22:22");
        });
    }
    // N3. Nothing about a past day and no refused right touches the plan for the newest rates.
    void daysLeaveThePlan() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 20));
            same(w.wake(), "accepted 2");
            same(w.reply(1, timed_out), "rejected transient 2");
            const auto plan = w.plan();
            w.at(on(1, 20) + 10'000);
            same(w.day(past), "accepted 3");
            same(w.settle(2, frame(200, {}, partial_for("2026-11-30"))), "accepted 3");
            same(w.plan(), plan);
            same(w.day(past), "stored");
            same(w.day(past2), "accepted 4");
            same(w.settle(3, timed_out), "rejected transient 4");
            same(w.plan(), plan);
            w.right = [](Action, const Ref &) { return false; };
            same(w.day(past3), "rejected denied");
            w.at(on(1, 20, 1));
            same(w.wake(), "rejected denied");
            same(w.plan(), plan);
            w.right = [](Action, const Ref &) { return true; };
            same(w.wake(), "accepted 5");
            w.asks(3, 2);
        });
    }

    // N4. The merged table of waits, each set by a past day, holds the newest rates as well.
    void waitingNewest_data() { rows(waits, &Waiting::name); }
    void waitingNewest() {
        QFETCH(int, index);
        row([this, index] {
            const auto &[name, status, retry_after, clocks, seeds] = waits[index];
            const auto wanted = [&](std::size_t i) -> QByteArray {
                return i + 1 < clocks.size() ? held : status ? "accepted 11" : "accepted 10";
            };
            auto seed = counted();
            if (seeds)
                seeds(seed.waits);
            Newest w(fresh_, seed);
            w.now = {start, Tick{"E", 0}};
            if (status)
                w.leave();
            w.now = clock_of(clocks[0]);
            if (status)
                same(w.settle(0, frame(status, retry_after)), "rejected provider_wait 10");
            same(w.wake(), wanted(0));
            for (std::size_t i = 1; i < clocks.size(); ++i) {
                w.asks(0, status ? 1 : 0);
                w.restart();
                same(restore(w), "unchanged");
                w.now = clock_of(clocks[i]);
                same(w.wake(), wanted(i));
            }
            w.asks(1, status ? 1 : 0);
        });
    }
    // N5. One attempt per full hour over both lanes. A success of either ends only this wait.
    void hourlyForBoth_data() { rows({"newest-succeeds", "day-succeeds"}); }
    void hourlyForBoth() {
        QFETCH(int, index);
        row([this, index] {
            if (index) {
                Newest w(fresh_);
                w.anchor(on(1, 8));
                w.at(on(1, 18, 30));
                same(w.day(past), "accepted 2");
                same(w.settle(1, frame(429, {"soon"})), "rejected provider_wait 2");
                same(w.day(past2), held);
                w.at(on(1, 19, 30));
                same(w.wake(), "accepted 3");
                same(w.settle(2, frame(200, {}, partial_for("2026-11-29"))), "accepted 3");
                w.at(on(1, 20)); // Half an hour after that attempt.
                same(w.wake(), "accepted 4");
                return w.asks(2, 2);
            }
            Newest w(fresh_, counted());
            w.now = {start, Tick{"E", 0}};
            w.leave();
            same(w.settle(0, frame(429, {"soon"})), "rejected provider_wait 10");
            same(w.day(day18), held);
            w.now.tick->ms = hour - 1;
            same(w.wake(), held);
            w.now.tick->ms = hour;
            same(w.wake(), "accepted 11");
            w.asks(1, 1);
            same(w.kept(), "hourly=10/3600000@E:3600000 day=18");
            same(w.reply(0, timed_out), "rejected transient 11");
            w.now.tick->ms = 2 * hour - 1;
            same(w.wake(), held);
            w.now.tick->ms = 2 * hour;
            same(w.wake(), "accepted 12");
            w.asks(2, 1);
            same(w.settle(0, frame(429, {"7200"})), "accepted 10"); // Late, another wait.
            same(w.good(1), "accepted 12");
            same(w.kept(), "relative=10/7200000@E:7200000 day=18");
        });
    }
    // N6, R1616-1. What the store may hold or refuse never permits a request for the newest rates.
    void evidence_data() { rows({"wrong-weekday", "one-millisecond", "malformed-date"}); }
    void evidence() {
        QFETCH(int, index);
        row([this, index] {
            auto seed = counted();
            if (index == 1)
                seed.waits.unreadable = {9, {hour, Tick{"E", 0}}};
            else
                seed.waits.unresolved_date = {9, dates[index ? 0 : 5].text};
            const auto wait = [&](Newest &w) {
                w.now = {{}, Tick{"E", 0}};
                same(w.wake(), held);
                if (index != 1) {
                    w.now.utc = last_second - 1000;
                    same(w.wake(), held);
                }
                w.now = {last_second - (index == 2 ? 1 : 1000), Tick{"E", hour - 1}};
                same(w.wake(), held);
                w.asks(0);
                w.now = {last_second, Tick{"E", hour}};
                same(w.wake(), "accepted 10");
                w.asks(1);
            };
            Newest sound(fresh_, seed);
            wait(sound);
            if (!index)
                return;
            Newest w(fresh_, seed);
            rewrite(w, [index](QByteArray &bytes) {
                const auto before = bytes;
                index == 1 ? bytes.replace(QByteArray::fromHex("000000000036ee80"),
                                           QByteArray::fromHex("0000000000000001"))
                           : bytes.replace("Thursday", "Thorsday");
                check(bytes != before, "Damaged");
            });
            same(w.again({last_second + hour, Tick{"E", 2 * hour}}), "rejected corrupt");
            same(w.wake(), "rejected not_restored");
            w.asks(0);
        });
    }

    // N7, S3 of the schedule contract.
    void providerLimit() {
        row([this] {
            Newest w(fresh_, {}, 4 * hour);
            w.anchor(on(1, 8));
            w.at(on(1, 13));
            same(w.choose(4h), "accepted");
            w.refuse_until(on(1, 18));
            w.next("D1 16:00");
            w.permitted("D1 18:00");
            w.at(on(1, 16));
            same(w.wake(), held);
            w.asks(1, 1);
            w.next("D1 16:00");
            w.permitted("D1 18:00");
            w.at(on(1, 18));
            same(w.wake(), "accepted 3");
            w.asks(2, 1);
            w.next("D1 20:00");
        });
    }
    // N8. An edit that cannot find its next slot changes nothing.
    void refusedEdit_data() { rows({"no-utc", "overflow"}); }
    void refusedEdit() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_, anchored());
            w.at(on(1, 13));
            const auto before = w.image();
            if (index) {
                const std::chrono::milliseconds largest{tick_end - on(1, 8)};
                same(w.choose(largest + 1ms), "rejected limit");
                check(w.image() == before && w.logged.empty(), "As before");
                same(w.choose(largest), "accepted");
                return check(w.state().next == tick_end, "The last slot that fits");
            }
            w.now.utc.reset();
            same(w.choose(24h), "rejected clock_unknown");
            check(w.image() == before && w.logged.empty(), "As before");
            w.at(on(1, 13));
            same(w.choose(24h), "accepted");
            w.next("D2 08:00");
        });
    }
    // N11, C2b. One open request holds both lanes. Then the newest rates go first.
    void newestFirst() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 20) - 1);
            same(w.day(past), "accepted 2");
            same(w.day(past2), "pending busy");
            same(w.day(past3), "pending busy");
            w.at(on(1, 20));
            same(w.wake(), "pending busy");
            w.asks(1, 1);
            w.next("D1 20:00");
            same(w.settle(1, timed_out), "rejected transient 2");
            same(w.wake(), "accepted 3");
            w.asks(2, 1);
            same(w.wake(), "pending busy");
            same(w.kept(), "day=28 day=29");
            same(w.good(1), "accepted 3");
            same(w.wake(), "accepted 4");
            same(w.settle(3, timed_out), "rejected transient 4");
            same(w.wake(), "accepted 5");
            w.asks(2, 3);
            check(w.sent[3].request.admitted.historical_date == "2026-11-28" &&
                      w.sent[4].request.admitted.historical_date == "2026-11-29",
                  "Then both days");
        });
    }
    // N13. Stopped between the commit and the send, while two days wait. Everything that the
    // request took is given back. In a day case nothing but one day is due. The writer refuses the
    // unsaved ones and loses its answer to the unknown one, so only the restore gives back.
    void takenBack_data() {
        rows({"activation-denied", "activation-clock", "slot-denied", "slot-clock", "retry-denied",
              "retry-clock", "day-denied", "activation-unsaved", "day-unsaved",
              "activation-unknown"});
    }
    void takenBack() {
        QFETCH(int, index);
        row([this, index] {
            using namespace subathon::server::testing;
            const bool unsaved = index > 6;
            const int kind = !unsaved ? index / 2 : index == 8 ? 3 : 0;
            const bool denied = unsaved || index % 2 == 0;
            auto seed = kind % 2 ? anchored() : chosen();
            seed.issued = seed.sent = 9;
            seed.pending = {queued(past3), queued(past2)};
            if (kind == 3)
                seed.next = on(2, 8), seed.pending.pop_back();
            if (denied || !kind) // One attempt per hour, permitted again at 20:00.
                seed.waits.unreadable = {9, {hour, Tick{"E", 19 * hour}}};
            if (kind == 2) {
                seed.activation = false;
                seed.retry_step = 1, seed.retry = {minute, Tick{"E", 20 * hour - minute}};
                seed.last_failure = {9, {}, FailureKind::timeout};
                seed.status = Status::failed, seed.status_reason = Reason::transient;
            }
            Newest w(fresh_, seed);
            w.at(on(1, 20));
            const auto plan = w.plan(), kept = w.kept();
            const auto right = w.right;
            bool stopped = false;
            w.right = [&](Action, const Ref &) {
                if (!w.last.value || w.state().open.empty())
                    return true;
                stopped = true;
                if (!denied)
                    w.at(on(1, 20) - 1);
                if (index == 9) {
                    w.sql("CREATE TRIGGER fault BEFORE UPDATE ON subathon_rate_sync_state "
                          "BEGIN SELECT RAISE(ABORT,'x'); END");
                    check(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                              *w.writer, WorkControlFault::lose_next_rollback_ack) ==
                              StorageError::none,
                          "Arm the lost acknowledgement");
                } else if (unsaved)
                    w.fault = World::refused;
                return !denied;
            };
            same(w.wake(), index == 9 ? "rejected unresolved"
                           : unsaved  ? "rejected unavailable"
                           : denied   ? "held denied 10"
                           : kind     ? "held clock_unknown 10"
                                      : "held provider_wait 10");
            check(stopped && w.sent.empty(), "Reserved and not sent");
            if (index == 9) {
                w.writer.reset(); // The next one opens the store without the trigger.
                w.sql("DROP TRIGGER fault");
                w.reopen(true);
                w.right = right;
                same(say(w.service->resolve()), "rejected not_saved");
            }
            if (unsaved) {
                w.right = right;
                for (const auto &answer : {w.wake(), w.day(past), w.choose(24h)})
                    same(answer, "rejected not_restored");
                same(look(w), "not_restored");
                same(restore(w), "accepted");
            }
            same(w.plan(), plan);
            same(w.kept(), kept);
            same(QByteArray::fromStdString(w.counts()), "9/0/0");
            w.right = right;
            w.at(on(1, 20));
            same(w.wake(), "accepted 11");
            w.asks(kind == 3 ? 0 : 1, kind == 3 ? 1 : 0);
            check(w.sent.size() == 1, "In the same hour");
        });
    }

    // N14. A publishing step that fails leaves the request open, and the same reply settles later.
    void stepFaults_data() { rows({"false", "exception", "sql-fault"}); }
    void stepFaults() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            same(w.wake(), "accepted 1");
            const auto reserved = w.image();
            if (index == 2)
                w.sql("CREATE TRIGGER fault BEFORE INSERT ON subathon_reporting_currency "
                      "BEGIN SELECT RAISE(ABORT,'x'); END");
            else
                w.step = index ? World::raises : World::fails;
            same(w.good(0), "rejected not_saved");
            constexpr WorkError errors[]{WorkError::not_committed, WorkError::work_exception,
                                         WorkError::sql_failure};
            check(w.last.transaction == Tx::rolled_back && w.last.error == errors[index],
                  "The writer's own error, rolled back");
            check(w.proposed.size() == 1 && w.image() == reserved, "As before");
            same(QByteArray::fromStdString(w.counts()), "0/1/1");
            w.sql("DROP TRIGGER IF EXISTS fault");
            w.step = World::accepts;
            same(w.good(0), "accepted 1");
            same(w.good(0), "unchanged 1");
            check(w.proposed.size() == 2, "Published once");
            same(QByteArray::fromStdString(w.counts()), "1/0/0");
            w.next("D1 20:00");
        });
    }
    // N15. A refused proposal is a failed fetch.
    void refusedProposal() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            same(w.wake(), "accepted 1");
            w.step = World::refuses;
            same(w.good(0), "rejected invalid_reply 1");
            const auto s = w.state();
            check(s.last_failure && s.last_failure->attempt == 1 &&
                      s.last_failure->kind == FailureKind::invalid_proposal &&
                      s.status == Status::failed && s.retry_step == 1,
                  "One failed fetch");
            check(!s.anchor && !s.success && s.history == History::never_succeeded, "No success");
            same(QByteArray::fromStdString(w.counts()), "1/0/0");
            w.permitted("D1 08:01");
        });
    }
    // N16, X2 and X3. The answer to the commit of a success is lost.
    void unknownSuccess_data() { rows({"applied", "not-applied", "not-published"}); }
    void unknownSuccess() {
        QFETCH(int, index);
        row([this, index] {
            using namespace subathon::server::testing;
            Newest w(fresh_);
            same(w.choose(), "accepted");
            same(w.wake(), "accepted 1");
            const auto reserved = w.image();
            if (index == 1) // The rates are published, then the state cannot be saved.
                w.sql("CREATE TRIGGER fault BEFORE UPDATE ON subathon_rate_sync_state "
                      "BEGIN SELECT RAISE(ABORT,'x'); END");
            check(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                      *w.writer, index == 1 ? WorkControlFault::lose_next_rollback_ack
                                            : WorkControlFault::lose_next_commit_ack) ==
                      StorageError::none,
                  "Arm the lost acknowledgement");
            same(w.good(0), "rejected unresolved");
            check(w.last.transaction == Tx::outcome_unknown, "No normal result");
            w.writer.reset(); // The next one opens the store without the trigger.
            w.sql("DROP TRIGGER IF EXISTS fault");
            w.reopen(true);
            check((w.image() == reserved) == (index == 1), "The old or the new state");
            const auto mark = w.arms.size();
            same(w.wake(), "rejected unresolved");
            same(w.day(past), "rejected unresolved");
            same(w.choose(24h), "rejected unresolved");
            same(w.good(0), "rejected unresolved");
            check(w.sent.size() == 1 && w.proposed.size() == 1, "Nothing runs");
            same(w.arm(mark), "none");
            if (index == 2)
                w.sql("DELETE FROM subathon_reporting_currency WHERE revision>1000");
            const char *const proof[]{"accepted 1", "rejected not_saved", "rejected unresolved"};
            same(say(w.service->resolve()), proof[index]);
            if (index == 2)
                return same(w.wake(), "rejected unresolved");
            if (index == 1)
                same(w.good(0), "accepted 1");
            same(w.arm(mark), "D1 20:00 -");
            same(w.good(0), "unchanged 1");
            const auto s = w.state();
            check(s.success && s.success->attempt == 1, "One success");
            same(QByteArray::fromStdString(w.counts()), "1/0/0");
        });
    }
    // N17, ruling 402.51. A real edit waits for the open request for the newest rates.
    void editWhileOpen() {
        row([this] {
            Newest w(fresh_);
            const Command first{"alice", "panel", "one", 0};
            same(w.choose(wanted_settings(), first), "accepted");
            same(w.wake(), "accepted 1");
            const auto open = w.image();
            same(w.choose(24h), "rejected busy");
            same(w.choose(wanted_settings(), first), "replayed accepted");
            same(w.choose(), "unchanged");
            check(w.image() == open && w.logged.size() == 1, "Nothing written");
            same(w.good(0), "accepted 1");
            w.next("D1 20:00");
            const auto s = w.state();
            check(s.anchor == on(1, 8) && s.success && s.success->attempt == 1, "One success");
            same(QByteArray::fromStdString(w.counts()), "1/0/0");
            same(w.choose(24h), "accepted");
            w.next("D2 08:00");
        });
    }
    void editWhileDayIsOpen() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            same(w.day(past), "accepted 1");
            same(w.choose(24h), "accepted");
        });
    }

    // N18, X1 and X4. A request that was open at the restart is one failed fetch.
    void interrupted_data() { rows({"anchored", "unanchored"}); }
    void interrupted() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_);
            if (index)
                same(w.choose(), "accepted");
            else {
                w.anchor(on(1, 8));
                w.at(on(1, 20));
            }
            const Number n = index ? 1 : 2;
            const auto with = [&n](const char *text) {
                return text + QByteArray::number(qulonglong(n));
            };
            same(w.wake(), with("accepted "));
            const Ms first = index ? 5 * minute : 0;
            if (index) { // No tick at the restore, so the first one comes later.
                same(w.again({w.now.utc, {}}), "accepted");
                w.now.tick = Tick{"N", first};
                same(w.wake(), "accepted");
            } else
                same(w.again({w.now.utc, Tick{"N", first}}), "accepted");
            const auto s = w.state();
            check(s.last_failure && s.last_failure->attempt == n &&
                      s.last_failure->kind == FailureKind::interrupted &&
                      s.status == Status::failed && s.retry_step == 1,
                  "One failed fetch");
            const auto counts = w.counts();
            same(QByteArray::fromStdString(counts), index ? "0/1/0" : "1/1/0");
            w.next(index ? "-" : "D2 08:00");
            const auto plan = w.plan();
            same(w.good(n - 1), with("unchanged ")); // Late.
            same(w.reply(n - 1, timed_out), with("unchanged "));
            same(w.plan(), plan);
            check(w.counts() == counts, "Counted once");
            w.now.tick->ms = first + minute - 1;
            same(w.wake(), "unchanged");
            w.asks(int(n));
            w.now.tick->ms = first + minute;
            same(w.wake(), "accepted " + QByteArray::number(qulonglong(n + 1)));
            w.asks(int(n) + 1);
        });
    }
    // N19, R3. A new epoch proves nothing about the step before.
    void retryAcrossRestart() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            same(w.wake(), "accepted 1");
            same(w.reply(0, timed_out), "rejected transient 1");
            same(w.again({on(1, 8) + 59'999, Tick{"N", 0}}), "accepted");
            w.now = {on(1, 9), Tick{"N", minute - 1}};
            same(w.wake(), "unchanged");
            w.now.tick->ms = minute;
            same(w.wake(), "accepted 2");
            w.asks(2);
        });
    }
    // N20. A hold that stays the same causes no work.
    void unchangedHold() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.refuse_until(on(1, 21));
            same(w.day(past2), held);
            w.at(on(1, 20));
            const auto mark = w.arms.size();
            const auto revision = w.state().revision;
            same(w.wake(), held);
            const auto once = w.image();
            const auto arms = w.arms.size();
            same(w.wake(), held);
            same(w.wake(), held);
            check(w.image() == once && w.state().revision <= revision + 1, "One write at most");
            check(w.arms.size() == arms && arms <= mark + 1, "Not armed again");
            w.asks(1, 1);
        });
    }
    // N21. Without a publishing step only the days work, as before.
    void withoutStep() {
        row([this] {
            World w(fresh_);
            same(w.choose(), "accepted");
            same(w.wake(), "unchanged");
            same(w.day(day19), "accepted 1");
            same(w.settle(0, frame(200, {}, partial)), "accepted 1");
            same(w.wake(), "unchanged");
            w.restart();
            same(restore(w), "unchanged");
            same(w.wake(), "unchanged");
            check(w.sent.size() == 1 && w.state().activation, "The first request still waits");
        });
    }
    // N25.
    void editAtSlot() {
        row([this] {
            Newest w(fresh_, anchored(), hour);
            w.at(on(1, 12)); // 08:00 and one interval of 4 hours.
            same(w.choose(4h), "accepted");
            w.next("D1 16:00");
            same(w.wake(), "unchanged");
            w.asks(0);
        });
    }
    // N26. Unchanged rates are a success like any other.
    void unchangedRates() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            same(w.wake(), "accepted 1");
            same(w.reply(0, timed_out), "rejected transient 1");
            w.at(on(1, 8, 1));
            same(w.wake(), "accepted 2");
            const auto head = w.state().open.at(0).expected_head;
            w.changed = false;
            same(w.good(1), "accepted 2");
            const auto s = w.state();
            check(s.status == Status::unchanged && s.status_reason == Reason::none &&
                      s.history == History::succeeded && !s.retry_step && !s.retry,
                  "The ladder has ended");
            const auto &ok = s.success;
            check(ok && ok->attempt == 2 && ok->at.utc == on(1, 8, 1) &&
                      ok->observation == "observation" && ok->head == "head" &&
                      ok->decision == "decision" && ok->work == s.last_work.work,
                  "The answer of the step is kept");
            const auto &p = w.proposed.at(0);
            check(p.work == ok->work && p.open.attempt == 2 && p.open.expected_head == head &&
                      p.at.utc == on(1, 8, 1) && p.fetch.observations.size() == 1,
                  "The step sees the reply and its reservation");
            w.next("D1 20:01");
            w.at(on(1, 9, 31));
            check(w.shown().fetch_age_ms == 90 * minute, "90 minutes old");
            w.at(on(1, 8));
            check(!w.shown().fetch_age_ms, "A success in the future has no age");
        });
    }
    // N27. The slot that passes while its predecessor is on its way is used up.
    void slotWhileOpen() {
        row([this] {
            Newest w(fresh_, {}, hour);
            w.anchor(on(1, 8), 4h);
            w.at(on(1, 12));
            same(w.wake(), "accepted 2");
            w.at(on(1, 16));
            same(w.wake(), "accepted");
            w.asks(2);
            w.next("D1 20:00");
            same(w.good(1), "accepted 2");
            same(w.wake(), "unchanged");
            w.asks(2);
            w.next("D1 20:00");
            check(w.state().anchor == on(1, 8), "The same grid");
            same(QByteArray::fromStdString(w.counts()), "2/0/0");
        });
    }
    // N28, ruling 402.53. Before the first anchor an edit changes the length of the wait, and the
    // wait still counts from its start.
    void unanchoredEdit() {
        row([this] {
            Newest w(fresh_);
            w.succeed_without_utc();
            w.now.tick->ms = 105 * hour;
            const auto mark = w.arms.size();
            same(w.choose(24h), "accepted");
            same(w.arm(mark), "- E/124:00");
            w.now.tick->ms = 112 * hour;
            same(w.wake(), "unchanged");
            w.asks(1);
            w.now.tick->ms = 113 * hour;
            same(w.choose(12h), "accepted");
            same(w.wake(), "accepted 2");
            w.asks(2);
        });
    }
    // N29, ruling 402.53. An edit that keeps the interval keeps a held slot, also without UTC.
    void thresholdEdit() {
        row([this] {
            Newest w(fresh_, anchored());
            w.refuse_until(on(1, 22));
            w.at(on(1, 21));
            auto settings = wanted_settings();
            for (const auto threshold : {25h, 26h}) {
                w.now.utc = threshold == 25h ? std::nullopt : std::optional(on(1, 21));
                settings.fetch_threshold = threshold;
                same(w.choose(settings, w.command()), "accepted");
                w.next("D1 20:00");
            }
            same(w.wake(), held);
            w.at(on(1, 22));
            same(w.wake(), "accepted 3");
            w.asks(1, 1);
            w.next("D2 08:00");
        });
    }

    // The findings of the first review, ruling 402.55. R1731-1: a tick that comes back in the same
    // epoch is armed by the wake that changes nothing, once.
    void tickReturns_data() { rows({"retry", "day"}); }
    void tickReturns() {
        QFETCH(int, index);
        row([this, index] {
            auto seed = counted();
            seed.activation = false;
            seed.waits.relative = {9, {minute, Tick{"E", 0}}};
            seed.pending = {queued(past)};
            seed.pending[0].reason = Reason::provider_wait;
            Newest w(fresh_, index ? std::optional(seed) : std::nullopt);
            w.now = {on(1, 8), Tick{"E", 0}};
            if (!index) {
                same(w.choose(), "accepted");
                same(w.wake(), "accepted 1");
                same(w.reply(0, timed_out), "rejected transient 1");
            }
            same(w.again({on(1, 8) + 20'000, {}}), "unchanged");
            same(w.arm(), "off");
            const auto before = w.image();
            const auto mark = w.arms.size();
            w.now = {on(1, 8) + 30'000, Tick{"E", 30'000}};
            for (int wakes = 0; wakes < 2; ++wakes) {
                same(w.wake(), index ? held : "unchanged");
                same(w.arm(mark), "- E/00:01");
            }
            check(w.image() == before, "Nothing written");
            w.now = {on(1, 8, 1), Tick{"E", minute}};
            w.fault = World::refused; // A refusal arms nothing, although the request is due.
            same(w.wake(), "rejected unavailable");
            check(w.arms.size() == mark + 1, "Armed once");
            same(w.wake(), index ? "accepted 10" : "accepted 2");
            w.asks(index ? 0 : 2, index ? 1 : 0);
        });
    }
    // R1731-3. Before the first anchor the interval leaves room for a slot after any valid time.
    void largestInterval_data() { rows({"first-choice", "edit"}); }
    void largestInterval() {
        QFETCH(int, index);
        row([this, index] {
            const std::chrono::milliseconds largest{tick_end - 253'402'300'800'000};
            Newest w(fresh_);
            if (index)
                same(w.choose(), "accepted");
            const auto before = w.image();
            for (const auto interval : {std::chrono::milliseconds{tick_end}, largest + 1ms})
                same(w.choose(interval), "rejected limit");
            same(look(w), index ? "view" : "not_chosen");
            check(w.image() == before && w.logged.size() == std::size_t(index), "Nothing written");
            same(w.choose(largest), "accepted");
            same(w.wake(), "accepted 1");
            same(w.good(0), "accepted 1");
            const auto s = w.state();
            check(s.anchor == on(1, 8) && s.next == on(1, 8) + largest.count(), "Anchored");
        });
    }
    // R1731-4 and R1731-5. A stored receipt that is no time, and a wait that its tick cannot end.
    void unknownTimes_data() { rows({"age", "permitted"}); }
    void unknownTimes() {
        QFETCH(int, index);
        row([this, index] {
            auto seed = anchored();
            if (index)
                seed.waits.relative = {1, {2 * minute, Tick{"E", tick_end - 100}}};
            else
                seed.success->at.utc = std::numeric_limits<Ms>::min();
            Newest w(fresh_, seed);
            if (index) {
                w.now.tick->ms = tick_end - 100;
                w.permitted("-");
            } else
                check(!w.shown().fetch_age_ms, "The age is unknown");
        });
    }
    // R1731-6. The clock steps back after the last check. No sample is left before the send.
    void lastSample() {
        row([this] {
            Newest w(fresh_, anchored());
            int before_send = 0;
            w.clock = [&] {
                before_send += w.sent.empty();
                w.at(on(1, 20) - (before_send > 2 ? minute : 0));
                return w.now;
            };
            same(w.wake(), "accepted 2");
            w.asks(1);
            same("samples " + QByteArray::number(before_send), "samples 2");
        });
    }
    // R1731-7. The receipt anchors the grid, not the send.
    void laterReceipt() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            same(w.wake(), "accepted 1");
            w.at(on(1, 8) + 20'000);
            same(w.good(0), "accepted 1");
            w.next("D1 20:00:20");
        });
    }

    // #1617, the manual request with Correction 10. N2, R1: a press adds nothing to the repeat that
    // waits already, also while a provider's wait holds both. A past day does not wait for it.
    void pressDuringRepeat() {
        row([this] {
            Newest w(fresh_);
            same(w.choose(), "accepted");
            for (std::size_t n = 0; const Ms then : {0, 1, 6}) {
                w.at(on(1, 8, then));
                (void)w.wake();
                check(w.reply(n++, timed_out).startsWith("rejected transient"), "Failed");
            }
            w.at(on(1, 8, 20));
            const auto refused = [&w](const char *wanted) {
                const auto before = w.image();
                const auto answer = w.service->request_newest(w.command());
                same(say(answer), wanted);
                check(!answer.eligible_utc, "No time is known");
                check(w.image() == before, "Nothing is saved or queued");
            };
            refused("held retry");
            w.refuse_until(on(1, 9)); // The day leaves at once.
            refused(held);
            w.asks(3, 1);
            w.at(on(1, 9));
            same(w.wake(), "accepted 5");
            w.asks(4, 1);
        });
    }
    // 402.60 point 3. A press in the queue that only the repeat holds. One request serves both.
    void queuedDuringRepeat() {
        row([this] {
            auto seed = anchored();
            seed.retry_step = 1, seed.retry = {minute, Tick{"E", 8 * hour}};
            seed.last_failure = {1, {}, FailureKind::timeout};
            seed.pending = {queued_press(Reason::retry)};
            Newest w(fresh_, seed);
            const auto before = w.image();
            same(w.wake(), "held retry");
            same(w.arm(), "- E/08:01");
            check(w.image() == before, "Nothing written");
            w.at(on(1, 8, 1));
            same(w.wake(), "accepted 2");
            same(w.wake(), "unchanged");
            w.asks(1);
            same(w.kept(), "");
        });
    }
    // N9, C2a. A press just before the slot leaves the slot due. The next one joins it.
    void pressBeforeSlot() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 19, 59));
            same(w.press(), "accepted 2");
            same(w.good(1), "accepted 2");
            w.next("D1 20:00");
            w.at(on(1, 20));
            same(w.wake(), "accepted 3");
            const auto before = w.image();
            same(w.press(), "joined 3");
            check(w.image() == before, "A follower writes nothing");
            w.asks(3);
            w.next("D2 08:00");
        });
    }
    // N10, C1. The slot that falls due while the press is on its way is served by it.
    void slotDuringPress() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 19, 59));
            const auto c = w.command();
            same(w.press(c), "accepted 2");
            w.at(on(1, 20));
            same(w.wake(), "accepted");
            w.next("D2 08:00");
            const auto before = w.image();
            same(w.press(c), "replayed accepted 2");
            same(w.day(past, c), "conflict");
            check(w.image() == before, "Nothing written");
            same(w.good(1), "accepted 2");
            same(w.wake(), "unchanged");
            w.asks(2);
        });
    }
    // N12. A held press stays through an edit and leaves with the server's own right.
    void heldPress() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.refuse_until(on(1, 10));
            same(w.press(), held);
            const auto queued_for = [&w](Cause why) {
                check(w.kept().endsWith(" press") && w.shown().press == why, "It waits");
            };
            queued_for(Cause::provider_wait);
            const auto server_only = [](Action action, const Ref &) {
                return action != Action::manual_sync;
            };
            w.right = server_only;
            same(w.choose(24h), "accepted");
            queued_for(Cause::provider_wait);
            w.at(on(1, 10));
            const auto plan = w.plan();
            w.right = [&w](Action, const Ref &) { return w.state().open.empty(); };
            same(w.wake(), "held denied 3");
            same(w.plan(), plan);
            queued_for(Cause::denied);
            w.asks(1, 1);
            w.right = server_only;
            same(w.wake(), "accepted 4");
            w.asks(2, 1);
            check(w.state().open.at(0).job.origin == Origin::manual, "Still asked for by hand");
            w.next("D2 08:00");
        });
    }
    // N12. Stopped between the commit and the send, at 10:00 or for the slot of 20:00. All that the
    // press took is given back, and it waits, unless the activation is due again or two days wait.
    void pressTakenBack_data() { rows({"free", "unsaved", "two-days", "activation", "slot"}); }
    void pressTakenBack() {
        QFETCH(int, index);
        row([this, index] {
            const bool two_days = index == 2, slot = index == 4;
            auto seed = index == 3 ? chosen() : anchored();
            seed.issued = seed.sent = 9;
            seed.waits.unreadable = {9, {hour, Tick{"E", 9 * hour}}}; // Permitted again at 10:00.
            if (two_days)
                seed.pending = {queued(past3), queued(past2)};
            if (slot) // The request of the slot serves this press too.
                seed.pending = {queued_press(Reason::busy)};
            Newest w(fresh_, seed);
            const Ms then = on(1, slot ? 20 : 10);
            w.at(then);
            const auto plan = w.plan(), kept = w.kept();
            const auto right = w.right;
            w.right = [&](Action, const Ref &) {
                if (!w.last.value || w.state().open.empty())
                    return true;
                if (slot)
                    w.at(then - 1);
                if (index == 1)
                    w.fault = World::refused;
                return slot;
            };
            const char *const answers[]{"held denied 10", "rejected unavailable",
                                        "rejected denied 10", "held denied 10",
                                        "held clock_unknown 10"};
            same(slot ? w.wake() : w.press(), answers[index]);
            w.right = right;
            if (index == 1)
                same(restore(w), "accepted");
            check(w.sent.empty(), "Not sent");
            same(w.plan(), plan);
            same(w.kept(), index < 2 ? kept + " press" : kept);
            same(QByteArray::fromStdString(w.counts()), "9/0/0");
            w.at(then);
            same(w.wake(), "accepted 11");
            w.asks(two_days ? 0 : 1, two_days ? 1 : 0);
        });
    }
    // N22, F1 and F3. The warning about the age of the last success.
    void fetchWarning() {
        row([this] {
            const auto shows = [](Newest &w, Warning warning, std::optional<Ms> age,
                                  std::source_location line = std::source_location::current()) {
                const auto v = w.shown();
                check(v.fetch_warning == warning, "The warning", line);
                check(v.fetch_age_ms == age, "The age", line);
            };
            Newest never(fresh_);
            same(never.choose(), "accepted");
            shows(never, Warning::no_fetch, {});
            auto seed = anchored();
            Newest w(fresh_, seed);
            w.at(on(2, 8) - 1);
            shows(w, Warning::clear, 24 * hour - 1);
            w.at(on(2, 8));
            shows(w, Warning::due, 24 * hour);
            auto settings = wanted_settings();
            settings.fetch_threshold = 25h;
            same(w.choose(settings, w.command()), "accepted");
            shows(w, Warning::clear, 24 * hour);
            const std::optional<Ms> receipts[]{{}, on(2, 8) + 1, std::numeric_limits<Ms>::min()};
            for (const auto &receipt : receipts) {
                seed.success->at.utc = receipt;
                Newest other(fresh_, seed);
                other.at(on(2, 8));
                shows(other, Warning::unknown, {});
            }
            seed = chosen();
            seed.history = History::unknown;
            Newest unknown(fresh_, seed);
            shows(unknown, Warning::unknown, {});
        });
    }
    // N23. The whole status while a press is on its way and after it has failed.
    void failureShown() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 10));
            same(w.press(), "accepted 2");
            auto v = w.shown();
            check(v.newest == 2 && v.result == Cause::none && v.requests == 2 && v.uncertain == 1,
                  "On its way and counted once");
            same(w.choose(24h), "rejected busy");
            same(w.reply(1, timed_out), "rejected transient 2");
            w.refuse_until(on(1, 11));
            w.at(on(1, 10) + 20'000);
            const auto before = w.image();
            v = w.shown();
            check(!v.newest && !v.press && v.requests == 3 && v.uncertain == 0, "None is open");
            w.last_success("D1 08:00");
            check(v.fetch_age_ms == 2 * hour + 20'000 && v.fetch_warning == Warning::clear,
                  "The last success stays");
            check(v.failed && v.failed->attempt == 2 && v.failed->utc == on(1, 10) &&
                      v.result == Cause::transient && v.absolute_utc && v.eligible == false,
                  "The failure and the provider's wait");
            check(v.retry_step == 1 && v.retry && v.retry->attempt == 2 &&
                      v.retry->left_ms == 40'000 && v.retry->met == false && !v.retry->until_utc,
                  "What is left of the minute");
            w.now.tick.reset();
            v = w.shown();
            check(v.retry_step == 1 && v.retry && !v.retry->left_ms && !v.retry->met, "No proof");
            check(w.image() == before, "Looking changes nothing");
            auto seed = anchored();
            seed.last_failure = {1, {}, FailureKind::timeout};
            seed.status = Status::failed, seed.status_reason = Reason::quota;
            Newest odd(fresh_, seed);
            same(look(odd), "corrupt"); // This owner never gives this reason.
            // R1617-2 and R1617-3, compared together so that neither hides the other.
            seed = anchored();
            seed.retry_step = 1, seed.retry = {minute, Tick{"E", 8 * hour}};
            Newest no_failure(fresh_, seed);
            seed = anchored();
            seed.status = Status::held, seed.status_reason = Reason::provider_wait;
            Newest on_hold(fresh_, seed);
            same("repeat without a failure: " + look(no_failure) +
                     ", result while held: " + say(on_hold.shown().result),
                 "repeat without a failure: corrupt, result while held: ");
        });
    }
    // N24. Two days fill the queue.
    void pressWithoutRoom() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            same(w.day(past), "accepted 2");
            same(w.day(past2), "pending busy");
            same(w.day(past3), "pending busy");
            const auto before = w.image();
            same(w.press(), "rejected full");
            check(w.image() == before, "Nothing written");
            w.asks(1, 1);
        });
    }
    // N31. A press sends the one request for what is due, or waits with it.
    void pressServesDue_data() { rows({"activation", "slot", "held-slot"}); }
    void pressServesDue() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_);
            if (index)
                w.anchor(on(1, 8));
            else
                same(w.choose(), "accepted");
            if (index == 2)
                w.refuse_until(on(1, 21));
            if (index)
                w.at(on(1, 20));
            const char *const next[]{"-", "D2 08:00", "D2 08:00"};
            if (index == 2) {
                const auto before = w.image();
                const auto answer = w.service->request_newest(w.command());
                same(say(answer), held);
                check(answer.eligible_utc == on(1, 21), "Only this time is left");
                check(w.image() == before, "Nothing is saved or queued");
                w.at(on(1, 21));
                same(w.wake(), "accepted 3");
            } else {
                same(w.press(), index ? "accepted 2" : "accepted 1");
                check(w.state().open.at(0).job.origin == Origin::manual, "Asked for by hand");
            }
            check(!w.state().activation, "Used up");
            w.next(next[index]);
            same(w.wake(), "unchanged");
            w.asks(index ? 2 : 1, index == 2 ? 1 : 0);
        });
    }
    // N32, 402.60 point 4.
    void pressWithoutStep() {
        row([this] {
            World w(fresh_);
            same(w.choose(), "accepted");
            const auto before = w.image();
            same(w.press(), "feature_not_implemented");
            check(w.image() == before && w.sent.empty(), "Nothing is saved, sent or queued");
            same(w.day(day19), "accepted 1");
        });
    }
    // N33, 402.60. A press that fails starts the repeat and leaves the grid alone.
    void failedPress() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 10));
            same(w.press(), "accepted 2");
            same(w.reply(1, timed_out), "rejected transient 2");
            const auto s = w.state();
            check(s.last_failure && s.last_failure->attempt == 2 && s.retry_step == 1, "Step 1");
            same(QByteArray::fromStdString(w.counts()), "2/0/0");
            w.at(on(1, 10, 1) - 1);
            same(w.wake(), "unchanged");
            w.at(on(1, 10, 1));
            same(w.wake(), "accepted 3");
            same(w.good(2), "accepted 3");
            w.next("D1 20:00");
            w.at(on(1, 20) - 1);
            same(w.wake(), "unchanged");
            w.asks(3);
            w.at(on(1, 20));
            same(w.wake(), "accepted 4");
        });
    }

    // The findings of the review, ruling 402.62. R1617-1: the view names what holds a press now.
    void pressHeldAnew() {
        row([this] {
            Newest w(fresh_);
            w.anchor(on(1, 8));
            w.at(on(1, 9));
            same(w.day(past), "accepted 2");
            same(w.press(), "pending busy");
            same("press " + say(w.shown().press.value_or(Cause::none)), "press busy");
            same(w.settle(1, frame(429, {"Tue, 01 Dec 2026 11:00:00 GMT"})),
                 "rejected provider_wait 2");
            const auto before = w.image();
            same("press " + say(w.shown().press.value_or(Cause::none)), "press provider_wait");
            same(w.press(), held);
            check(w.image() == before, "Nothing written");
            w.at(on(1, 11));
            same(w.wake(), "accepted 3");
            w.asks(2, 1);
        });
    }
    // R1617-4. The reply to the press comes inside its send and leaves room for the third day.
    void roomAfterReply() {
        row([this] {
            Newest w(fresh_, anchored());
            w.two_places();
            same(w.day(past), "accepted 2");
            same(w.day(past2), "accepted 3");
            same(w.press(), "pending busy");
            same(w.day(past3), "pending busy");
            same(w.settle(0, frame(200, {}, partial_for("2026-11-30"))), "accepted 2");
            QByteArray answer;
            w.after_send = [&] {
                if (answer.isEmpty())
                    answer = w.good(0);
            };
            same(w.wake(), "accepted 4");
            same(answer, "accepted 4");
            w.asks(1, 3);
            same(w.kept(), "");
        });
    }
    // R1617-5. The first send takes the right of the server away.
    void rightBetweenSends() {
        row([this] {
            auto seed = anchored();
            seed.pending = {queued(past2), queued(past)};
            Newest w(fresh_, seed);
            w.two_places();
            SqlRows after;
            w.after_send = [&] {
                w.right = [](Action action, const Ref &) {
                    return action != Action::internal_sync;
                };
                after = w.image();
            };
            same(w.wake(), "accepted 2");
            w.asks(0, 1);
            same(w.kept(), "day=30");
            check(w.image() == after, "No further number and no further revision");
        });
    }

    // #1791. The first publication, from the root.
    void storesFirst() {
        row([this] {
            Newest w(fresh_);
            auto rates = ask_first(w);
            same(w.reply(0, usd()), "accepted 1");
            const auto o = accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}});
            add(rates, only_usd(o, "work-" + std::to_string(w.works)));
            same(rates_in(w.file), rates);
            check(rates[manuals].empty() && rates[revisions].size() == 2, "One child of the root");
            same(rates_of(w, {"EURUSD"}), "EURUSD=13/10");
            settled(w, "1/0/0", 1, "revision-1", "decision-1");
            w.next("D1 20:00");
        });
    }
    // The newest usable day alone. A currency of an older day is not taken over.
    void newestDay() {
        row([this] {
            Newest w(fresh_);
            auto rates = ask_first(w);
            same(w.reply(0, quotes({{"2026-11-30", "GBP", "0.80"}, {dec1, "USD", "1.30"}})),
                 "accepted 1");
            const auto o = accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}});
            add(rates, only_usd(o, "work-" + std::to_string(w.works)));
            same(rates_in(w.file), rates);
            same(rates_of(w, {"EURUSD", "EURGBP", "USDGBP"}), "EURUSD=13/10");
        });
    }
    // The same rates again are a success without a new revision. Another spelling makes one.
    void asksAgain_data() { rows({"same", "spelling"}); }
    void asksAgain() {
        QFETCH(int, index);
        row([this, index] {
            const auto *const text = index ? "1.300" : "1.30";
            Newest w(fresh_);
            auto rates = ask_first(w);
            same(w.reply(0, usd()), "accepted 1");
            add(rates, only_usd(accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}}),
                                "work-" + std::to_string(w.works)));
            w.at(on(1, 9));
            same(w.press(), "accepted 2");
            same(w.reply(1, usd(text)), "accepted 2");
            const auto o = accepted_by(w, 2, on(1, 9), {{"EUR", "USD", text}});
            const auto id = QByteArray::fromStdString(o.context.observation_ref);
            if (index)
                add(rates, only_usd(o, "work-" + std::to_string(w.works), 2, "revision-1"));
            else
                rates[observations].insert({id, rate_fixture::rob_format, rob1(o)});
            same(rates_in(w.file), rates);
            check(rates[observations].size() == 2, "Fresh evidence");
            settled(w, "2/0/0", 2, index ? "revision-2" : "revision-1",
                    index ? std::optional<Ref>("decision-2") : std::nullopt);
            check(w.state().anchor == on(1, 8), "The same grid");
            w.next("D1 20:00");
        });
    }
    void keepsPin() {
        row([this] {
            Newest w(fresh_);
            const auto pin = eur_usd("1.50", true);
            save_manual(w, pin);
            auto rates = ask_first(w);
            same(w.reply(0, quotes({{dec1, "USD", "1.30"}, {dec1, "GBP", "0.80"}})), "accepted 1");
            const auto o =
                accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}, {"EUR", "GBP", "0.80"}});
            const auto &id = o.context.observation_ref;
            add(rates, {{"revision-1",
                         "B2",
                         on(1, 8),
                         {o},
                         {pin.override_input},
                         {core::ManualRateConstraint{"V2"}, core::FetchedRateConstraint{id, 2}},
                         {{{{"EUR", "1", "1"}, {"GBP", "4", "5"}, {"USD", "3", "2"}}}}},
                        {"P", {o}, {{0, 1}, {0, 2}}},
                        "decision-1",
                        "work-" + std::to_string(w.works),
                        {}});
            same(rates_in(w.file), rates);
            same(rates_of(w, {"EURUSD", "USDEUR", "EURGBP", "USDGBP"}),
                 "EURUSD=3/2 USDEUR=2/3 EURGBP=4/5 USDGBP=8/15");
        });
    }
    // 1791.3. A pin that hides the fetched pair makes one successor, and none for the same reply.
    void pinSameAgain() {
        row([this] {
            Newest w(fresh_);
            const auto pin = eur_usd("1.50", true);
            save_manual(w, pin);
            auto rates = ask_first(w);
            same(w.reply(0, usd()), "accepted 1");
            auto change = only_usd(accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}}),
                                   "work-" + std::to_string(w.works), 1, "B2");
            change.successor.sources.clear();
            change.successor.overrides = {pin.override_input};
            change.successor.constraints = {core::ManualRateConstraint{"V2"}};
            change.successor.components = {{{{"EUR", "1", "1"}, {"USD", "3", "2"}}}};
            add(rates, change);
            same(rates_in(w.file), rates);
            settled(w, "1/0/0", 1, "revision-1", "decision-1");
            w.at(on(1, 9));
            same(w.press(), "accepted 2");
            same(w.reply(1, usd()), "accepted 2");
            const auto o = accepted_by(w, 2, on(1, 9), {{"EUR", "USD", "1.30"}});
            rates[observations].insert({QByteArray::fromStdString(o.context.observation_ref),
                                        rate_fixture::rob_format, rob1(o)});
            same(rates_in(w.file), rates);
            settled(w, "2/0/0", 2, "revision-1", {});
        });
    }
    // The fetched pair ends a temporary rate. G872-1: its rows stay readable after a restart.
    void endsTemporary_data() { rows({"active", "reopened"}); }
    void endsTemporary() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_);
            const auto manual = eur_usd("1.25", false);
            save_manual(w, manual);
            auto rates = ask_first(w);
            same(w.reply(0, usd()), "accepted 1");
            const auto o = accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}});
            auto change = only_usd(o, "work-" + std::to_string(w.works), 1, "B2");
            change.expired = {0};
            add(rates, change);
            if (index)
                same(w.again(w.now), "unchanged");
            same(rates_in(w.file), rates);
            const auto head = revision(w);
            check(head.data().snapshot_ref == "revision-1" && head.data().overrides.empty(),
                  "No active manual rate");
            same(rates_of(w, {"EURUSD"}), "EURUSD=13/10");
            const core::EffectiveRateSnapshotInput before{
                "B2",
                "E",
                {},
                {},
                {manual.override_input},
                {core::ManualRateConstraint{"V2"}},
                {{{{"EUR", "1", "1"}, {"USD", "5", "4"}}}}};
            check(rate_fixture::snapshot_bytes(revision(w, "B2")) ==
                      rate_fixture::snapshot_bytes(before),
                  "The earlier revision with its manual rate");
        });
    }
    // The pin is replaced while the request is on its way. The reply builds on the new head.
    void headMoves() {
        row([this] {
            Newest w(fresh_);
            save_manual(w, eur_usd("1.50", true));
            (void)ask_first(w);
            auto pin = r16::manual("K3", "B2", "B3", "V3", "M3", true);
            pin.override_input.original_decimal = "1.75";
            pin.replacement = "V2";
            save_manual(w, pin);
            auto rates = rates_in(w.file);
            same(w.reply(0, quotes({{dec1, "USD", "1.30"}, {dec1, "GBP", "0.80"}})), "accepted 1");
            const auto o =
                accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}, {"EUR", "GBP", "0.80"}});
            const auto &id = o.context.observation_ref;
            add(rates, {{"revision-1",
                         "B3",
                         on(1, 8),
                         {o},
                         {pin.override_input},
                         {core::ManualRateConstraint{"V3"}, core::FetchedRateConstraint{id, 2}},
                         {{{{"EUR", "1", "1"}, {"GBP", "4", "5"}, {"USD", "7", "4"}}}}},
                        {"P", {o}, {{0, 1}, {0, 2}}},
                        "decision-1",
                        "work-" + std::to_string(w.works),
                        {}});
            same(rates_in(w.file), rates);
            same(rates_of(w, {"EURUSD", "USDEUR", "EURGBP", "USDGBP"}),
                 "EURUSD=7/4 USDEUR=4/7 EURGBP=4/5 USDGBP=16/35");
            settled(w, "1/0/0", 1, "revision-1", "decision-1");
            same(w.wake(), "unchanged");
            w.asks(1);
        });
    }
    // Another policy, or a head whose policy nobody can prove, refuses the proposal.
    void otherPolicy_data() { rows({"other-policy", "no-intent"}); }
    void otherPolicy() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_);
            if (index)
                w.in([](const auto &s) {
                    rate_fixture::seed_revision(s, {"S", "E", {}, {}, {}, {}, {}});
                });
            else
                save_manual(w, eur_usd("1.50", true), {"other", {}, {}});
            const auto rates = ask_first(w);
            same(w.reply(0, usd()), "rejected invalid_reply 1");
            same(rates_in(w.file), rates);
            check(rates.at(observations).empty(), "No observation");
            const auto s = w.state();
            check(s.last_failure && s.last_failure->attempt == 1 &&
                      s.last_failure->kind == FailureKind::invalid_proposal && s.retry_step == 1 &&
                      !s.success,
                  "One failed fetch");
            same(QByteArray::fromStdString(w.counts()), "1/0/0");
            same(w.choose(24h), "accepted");
        });
    }
    // The first Work encodes to the key of an old manual change. The next one is free.
    void keyTaken() {
        row([this] {
            Newest w(fresh_);
            auto manual = eur_usd("1.25", false);
            manual.operation = r16::text(r16::x1); // RSK1 of W1.
            save_manual(w, manual);
            auto rates = ask_first(w);
            const auto before = w.image();
            w.work = [n = 0]() mutable { return "W" + std::to_string(++n); };
            same(w.reply(0, usd()), "rejected not_saved");
            same(rates_in(w.file), rates);
            check(w.image() == before, "The request is still open");
            same(w.reply(0, usd()), "accepted 1");
            const auto o = accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}});
            const auto n = scripted_suffix(w);
            auto change = only_usd(o, "W2", n, "B2");
            change.expired = {0};
            add(rates, change);
            same(rates_in(w.file), rates);
            settled(w, "1/0/0", 1, change.successor.snapshot_ref, change.decision);
            w.asks(1);
        });
    }
    // G872-4. A Work that no key can hold leaves the request open for the next one.
    void workBounds_data() { rows({"1-byte", "248-bytes", "0-bytes", "249-bytes"}); }
    void workBounds() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_);
            auto rates = ask_first(w);
            const auto before = w.image();
            const Ref sound(index == 1 ? 248 : 1, 'w');
            if (index > 1) {
                w.work = [index] { return Ref(index == 2 ? 0 : 249, 'w'); };
                same(w.reply(0, usd()), "rejected not_saved");
                same(rates_in(w.file), rates);
                check(w.image() == before, "The request is still open");
            }
            w.work = [sound] { return sound; };
            same(w.reply(0, usd()), "accepted 1");
            const auto o = accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}});
            const auto stored = rates_in(w.file);
            const auto n = scripted_suffix(w);
            add(rates, only_usd(o, sound, n));
            same(stored, rates);
            check(stored.at(decisions).begin()->at(2).size() == (index == 1 ? 256 : 9),
                  "The whole key");
            check(w.state().success->work == sound, "The same Work in the success");
            check(w.state().last_work.work == sound, "The same Work as the last one");
        });
    }
    // Without the right nothing is stored, and a restart counts the request as interrupted.
    void rightLost() {
        row([this] {
            int asked = 0;
            Newest w(fresh_);
            const auto rates = ask_first(w);
            const auto before = w.image();
            const auto right = w.right;
            w.right = [&asked](Action action, const Ref &) {
                asked += action == Action::internal_sync;
                return action != Action::internal_sync;
            };
            same(w.reply(0, usd()), "rejected not_saved");
            check(w.image() == before, "The request is still open");
            same(rates_in(w.file), rates);
            check(asked == 1, "The step asks for the current right");
            w.right = right;
            same(w.again({on(1, 8, 1), Tick{"N", 0}}), "accepted");
            const auto s = w.state();
            check(s.last_failure && s.last_failure->kind == FailureKind::interrupted &&
                      s.retry_step == 1 && !s.success,
                  "One interrupted fetch");
            same(QByteArray::fromStdString(w.counts()), "0/1/0");
            same(rates_in(w.file), rates);
            w.asks(1);
        });
    }
    // The answer to the commit is lost. Only the exact stored rows prove the publication.
    void provesStored_data() { rows({"head-moved", "occurrence-removed"}); }
    void provesStored() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_);
            auto rates = ask_first(w);
            lose_next(w, subathon::server::testing::WorkControlFault::lose_next_commit_ack);
            same(w.reply(0, usd()), "rejected unresolved");
            w.writer.reset();
            w.reopen(true);
            const auto o = accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}});
            const auto change = only_usd(o, "work-" + std::to_string(w.works));
            add(rates, change);
            same(rates_in(w.file), rates);
            if (index)
                w.sql("DELETE FROM subathon_rate_sync_publication_occurrences");
            else
                save_manual(w, r16::manual("K3", "revision-1", "B3", "V3", "M3", true),
                            change.basis);
            rates = rates_in(w.file);
            const auto before = w.image();
            same(say(w.service->resolve()), index ? "rejected unresolved" : "accepted 1");
            same(w.wake(), index ? "rejected unresolved" : "unchanged");
            same(rates_in(w.file), rates);
            check(w.image() == before, "Nothing is repaired or counted again");
            w.asks(1);
            if (!index)
                settled(w, "1/0/0", 1, "revision-1", "decision-1");
        });
    }
    // R1791-1. The same reply again, on a revision near the limit of 24,576 parsed bytes. Six pins
    // with their constraints take 6 x 21 bytes and the reasons 5 x 4,096 + 3,911, seven currencies
    // 7 x 5. With both names and the time the successor has 24,552 + 10 + 3 + 8 = 24,573 bytes. The
    // plan of the second settlement has 24,552 + 10 + 10 = 24,572. Named by the 36 bytes of the
    // observation it would have 24,598.
    void provesUnchanged() {
        row([this] {
            Newest w(fresh_);
            save_pins(w, {4096, 4096, 4096, 4096, 4096, 3911});
            (void)ask_first(w);
            same(w.reply(0, usd()), "accepted 1");
            w.at(on(1, 9));
            same(w.press(), "accepted 2");
            lose_next(w, subathon::server::testing::WorkControlFault::lose_next_commit_ack);
            same(w.reply(1, usd()), "rejected unresolved");
            w.writer.reset();
            w.reopen(true);
            const auto rates = rates_in(w.file);
            const auto image = w.image();
            check(rates.at(observations).size() == 2, "The second reply is stored");
            same(say(w.service->resolve()), "accepted 2");
            same(rates_in(w.file), rates);
            check(w.image() == image, "Nothing is repaired or counted again");
            settled(w, "2/0/0", 2, "revision-1", {});
            w.asks(2);
        });
    }
    // R1791-2. A writer that allows 65 statements in one turn. Each of the four pins costs five to
    // verify. The settlement takes 34 + 5 x 4 = 54. The proof takes 37 + 5 x 4 = 57 if both
    // revisions share one pass, and 34 + 2 x 5 x 4 = 74 with one pass each.
    void provesInOnePass() {
        row([this] {
            Newest w(fresh_);
            save_pins(w, {1, 1, 1, 1});
            (void)ask_first(w);
            const auto open = [&w] {
                auto limits = profile;
                limits.statements_per_batch = 65;
                w.writer.emplace();
                check(w.writer->open(w.file.path(), limits) == StorageError::none, "Open");
            };
            s3::shutdown_writer(*w.writer);
            open();
            lose_next(w, subathon::server::testing::WorkControlFault::lose_next_commit_ack);
            same(w.reply(0, usd()), "rejected unresolved");
            w.writer.reset();
            w.file.restart();
            open();
            const auto rates = rates_in(w.file);
            const auto image = w.image();
            check(rates.at(heads).contains({"H", "revision-1"}), "The publication is stored");
            same(say(w.service->resolve()), "accepted 1");
            same(rates_in(w.file), rates);
            check(w.image() == image, "Nothing is repaired or counted again");
            settled(w, "1/0/0", 1, "revision-1", "decision-1");
            w.asks(1);
        });
    }
    // The rates are written, then the state cannot be saved, and the answer to the rollback is
    // lost. The same reply settles later with its own receipt.
    void stateFails() {
        row([this] {
            Newest w(fresh_);
            auto rates = ask_first(w);
            const auto before = w.image();
            const Completion reply{Sent::yes, w.now, usd()};
            w.sql("CREATE TRIGGER fault BEFORE UPDATE ON subathon_rate_sync_state "
                  "BEGIN SELECT RAISE(ABORT,'x'); END");
            lose_next(w, subathon::server::testing::WorkControlFault::lose_next_rollback_ack);
            same(say(w.service->settle(w.sent[0].ticket, reply)), "rejected unresolved");
            w.writer.reset(); // The next one opens the store without the trigger.
            w.sql("DROP TRIGGER fault");
            w.reopen(true);
            same(rates_in(w.file), rates);
            check(w.image() == before, "The request is still open");
            w.at(on(1, 10));
            same(say(w.service->resolve()), "rejected not_saved");
            same(say(w.service->settle(w.sent[0].ticket, reply)), "accepted 1");
            const auto o = accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}});
            add(rates, only_usd(o, "work-" + std::to_string(w.works), 2));
            same(rates_in(w.file), rates);
            settled(w, "1/0/0", 1, "revision-2", "decision-2");
            check(w.state().success->at.utc == on(1, 8), "The receipt of the reply");
            w.next("D1 20:00");
            w.asks(1);
        });
    }
    // G872-3. The inner step writes the bytes of the reviewed fixture: stores A, B and B'.
    void fixtureBytes_data() { rows({"first", "expired", "pinned"}); }
    void fixtureBytes() {
        QFETCH(int, index);
        row([this, index] {
            if (!bases_)
                bases_.emplace().build();
            const bool first = index == 0, pinned = index == 2;
            const auto store = bases_->fresh();
            store->open();
            if (!first)
                r16::save(*store, r16::manual("K2", "E", "B2", "V2", "M2", pinned),
                          r16::manual_basis);
            const std::string n = first ? "1" : "2";
            const auto answer =
                r16::call<std::variant<Published, RateStoreRefusal>>(*store, [&](const auto &s) {
                    return store_newest_rates(
                        s, {"I",
                            "W" + n,
                            "A" + n,
                            first ? std::nullopt : std::optional<Ms>(r16::receipt_utc),
                            std::get<core::EffectiveRateSnapshot>(SqliteRateOverrideUnit(s).head()),
                            r16::manual_basis,
                            {"P", {r16::observation("O" + n)}, {{0, 1}}},
                            {"S" + n, "D" + n}});
                });
            const auto *published = std::get_if<Published>(&answer);
            check(published && published->observation == "O" + n && published->head == "S" + n &&
                      published->decision == "D" + n && published->changed,
                  "A changed publication");
            auto closure = first ? r16::Closure{} : r16::closure_b();
            if (pinned) { // The valid pair of X12p: the pin stays and nothing expires.
                auto decision = r16::x5_in;
                decision.expired.clear();
                closure.revision_document = rate_fixture::snapshot_bytes(r16::pinned_successor());
                closure.decision_body = encode_decision(decision);
            }
            const auto wanted =
                first ? bases_->store_a(closure) : bases_->store_b(closure, {}, pinned);
            same(rates_in(store->file), rates_in(wanted->file));
            const auto head = r16::call<RateRevisionResult>(
                *store, [](const auto &s) { return SqliteRateOverrideUnit(s).head(); });
            check(std::holds_alternative<core::EffectiveRateSnapshot>(head), "A verified head");
        });
    }

    // #1647 point 1. The earlier document alone does not prove that nothing was saved. The day and
    // the entry of the change have to be missing.
    void unapplied_data() { rows({"day-left", "day-gone", "other-entry"}); }
    void unapplied() {
        QFETCH(int, index);
        row([this, index] {
            const QString document = "SELECT document FROM subathon_rate_sync_state",
                          days = "SELECT * FROM subathon_history_days",
                          entries = "SELECT * FROM subathon_reporting_currency";
            const bool edit = index == 2;
            World w(fresh_, counted());
            if (!edit)
                w.leave();
            const auto earlier = w.sql(document);
            w.fault = World::withheld;
            same(edit ? w.choose(24h) : w.settle(0, frame(200, {}, partial)),
                 "rejected unresolved");
            const auto day = w.sql(days);
            check(w.last.transaction == Tx::committed && w.sql(document) != earlier &&
                      day.size() == (edit ? 0 : 1),
                  "Saved, but the answer is lost");
            rewrite(w, [&](QByteArray &b) { b = earlier[0][0].toByteArray(); });
            if (index == 1)
                w.sql("DELETE FROM subathon_history_days");
            if (edit)
                w.sql("UPDATE subathon_reporting_currency SET actor=X'626F62'");
            check(w.sql(document) == earlier && w.sql(days) == (index == 1 ? SqlRows{} : day),
                  "The earlier document and the day of this row");
            const auto log = w.sql(entries);
            check(edit ? log.size() == 1 && log[0][1].toLongLong() == 2 &&
                             log[0][3].toByteArray() == "bob" &&
                             log[0][5].toByteArray() == QByteArray::fromStdString(w.logged[0].work)
                       : log.empty(),
                  "Only the actor of the entry differs");
            const auto stored = w.sql(document) + w.sql(days) + log;
            const auto sent = w.sent.size();
            same(say(w.service->resolve()),
                 index == 1 ? "rejected not_saved" : "rejected unresolved");
            check(w.sql(document) + w.sql(days) + w.sql(entries) == stored && w.sent.size() == sent,
                  "The proof changes nothing");
            if (index != 1)
                return same(w.wake(), "rejected unresolved");
            check(w.counts() == "7/3/1" && sent == 1, "Still reserved, and sent once");
            same(w.settle(0, frame(200, {}, partial)), "accepted 10");
            // Only the key is compared, because each reply gets a new observation id.
            const auto again = w.sql(days);
            check(w.counts() == "8/2/0" && w.sent.size() == 1 && again.size() == 1 &&
                      again[0].first(4) == day[0].first(4),
                  "Settled once, with one day");
        });
    }
    // #1647 point 2. The log writes exactly its one row, whose missing parent fails the COMMIT.
    void failedCommit() {
        row([this] {
            World w(fresh_);
            same(w.choose(), "accepted");
            const auto before = w.image();
            const auto works = w.logged.size();
            const QString children = "SELECT 1 FROM subathon_scene_revisions";
            const auto changes = [](const SqliteWorkSession &s) {
                return s.execute({"SELECT total_changes()", {}})[0][0].toLongLong();
            };
            auto log = w.log();
            int appended = 0;
            log.append = [&](const SqliteWorkSession &s, const SettingsEntry &) {
                const auto start_at = changes(s);
                (void)s.execute({"INSERT INTO subathon_scene_revisions "
                                 "VALUES(X'49',X'53',X'41',X'44',NULL,X'01')",
                                 {}});
                check(changes(s) == start_at + 1 && s.execute({children, {}}).size() == 1 &&
                          s.execute({"SELECT 1 FROM subathon_scene_drafts", {}}).empty(),
                      "One row without its parent");
                ++appended;
                return true;
            };
            same(say(w.service->choose(w.command(), wanted_settings(24h), log)),
                 "rejected not_saved");
            check(appended == 1 && w.last.transaction == Tx::rolled_back &&
                      w.last.error == WorkError::sql_failure && !w.last.value,
                  "The log was complete, and the COMMIT failed");
            check(w.image() == before && w.state().revision == 1 && w.sql(children).empty() &&
                      w.logged.size() == works && w.sent.empty(),
                  "As before");
            same(w.choose(24h), "accepted");
            check(w.image().size() == before.size() + 1 && w.state().revision == 2,
                  "Saved once afterwards");
        });
    }
    // #1647 point 3. Stopped before the send while two other days wait: there is no room for it.
    void stoppedWithoutRoom() {
        row([this] {
            auto seed = counted();
            seed.pending = {queued(day17), queued(day18)};
            World w(fresh_, seed);
            bool reserved = false;
            w.right = [&](Action, const Ref &) {
                reserved = reserved || (w.last.value && w.counts() == "7/3/1");
                return !reserved;
            };
            same(w.day(day19), "rejected denied 10");
            const auto s = w.state();
            check(reserved && s.issued == 10 && w.counts() == "7/2/0" && w.sent.empty(),
                  "Taken back, and nothing is sent");
            const auto parts = [](const Job &j) {
                return std::tuple(j.generation, j.configuration, j.list, j.past_day, j.quotes,
                                  j.origin, j.reason);
            };
            check(std::ranges::equal(s.pending, seed.pending, {}, parts, parts),
                  "The two days wait as before");
        });
    }
    // #1647 point 5. Damage comes before the used-up numbers.
    void damagedAtLimit() {
        row([this] {
            auto seed = counted();
            seed.issued = most;
            seed.pending = {queued(day19)};
            seed.pending[0].quotes = {"USD"};
            World w(fresh_, seed);
            const auto c = w.command();
            const auto before = w.image();
            const auto woken = w.wake(), asked = w.day(day19, c);
            same("wake " + woken + ", day " + asked, "wake rejected corrupt, day rejected corrupt");
            check(w.image() == before && w.counts() == "7/2/0" && w.sent.empty(), "As before");
        });
    }

    // #1748, R1617-6. A press uses up the repeat that is due and that the server has not sent yet.
    void pressServesRepeat() {
        row([this] {
            Newest w(fresh_);
            w.failed_slot();
            w.at(on(1, 20, 1));
            same(w.press(), "accepted 3");
            const auto s = w.state();
            check(s.open.size() == 1 && s.open[0].job.origin == Origin::manual && !s.retry,
                  "One request by hand, and no repeat is left");
            same(w.wake(), "unchanged");
            same(w.good(2), "accepted 3");
            same(w.wake(), "unchanged");
            w.asks(3);
            w.next("D2 08:00");
        });
    }
    // #1748. A press needs `manual_sync`, and the server's own request needs `internal_sync`.
    void rightsApart_data() { rows({"no-manual-sync", "no-internal-sync"}); }
    void rightsApart() {
        QFETCH(int, index);
        row([this, index] {
            Newest w(fresh_, chosen());
            const auto missing = index ? Action::internal_sync : Action::manual_sync;
            w.right = [missing](Action action, const Ref &) { return action != missing; };
            const auto before = w.image();
            same(index ? w.wake() : w.press(), "rejected denied");
            check(w.image() == before && w.sent.empty(), "Nothing is saved or sent");
            same(index ? w.press() : w.wake(), "accepted 1");
            w.asks(1);
            check(w.state().open.at(0).job.origin == (index ? Origin::manual : Origin::activation),
                  "The request whose right is there");
        });
    }
    // #1748, R1617-8. The look after a request that left finds every place taken.
    void fullAfterSend() {
        row([this] {
            Newest w(fresh_, anchored());
            w.two_places();
            w.at(on(1, 9));
            same(w.day(past), "accepted 2");
            same(w.day(past2), "accepted 3");
            same(w.settle(1, frame(429, {"7200"})), "rejected provider_wait 3");
            same(w.press(), held);
            same(w.day(past3), held);
            std::vector<SqlRows> after;
            w.after_send = [&] { after.push_back(w.image()); };
            w.at(on(1, 11));
            same(w.wake(), "accepted 4");
            w.asks(1, 2);
            const auto s = w.state();
            check(s.open.size() == 2 && s.open[0].attempt == 4 && s.open[1].attempt == 2,
                  "The press and the first day are open");
            check(s.pending.size() == 1 && s.pending[0].past_day == past3, "The third day waits");
            check(s.pending[0].reason == Reason::provider_wait, "Its reason stays");
            check(after.size() == 1 && w.image() == after[0] && s.revision == 7,
                  "The state of the send is the last one");
        });
    }

    // #1814 A01, F1. Each age against its own threshold, and no warning changes a rate.
    void agesOfBothSources() {
        row([this] {
            Newest w(fresh_);
            const auto then = on(1, 12);
            const auto chf = mixed(w, on(0, 12), dec1, then);
            const struct {
                Ms now, fetch, published;
                Warning fetch_warning, publication;
            } reads[]{
                {on(2, 11, 59), 24 * hour - minute, 48 * hour - minute, clear, clear},
                {on(2, 12), 24 * hour, 48 * hour, due, clear},
                {on(3, 12) - 1, 48 * hour - 1, 72 * hour - 1, due, clear},
                {on(3, 12), 48 * hour, 72 * hour, due, due},
                {on(3, 12) + 1, 48 * hour + 1, 72 * hour + 1, due, due},
            };
            for (const auto &r : reads) {
                read_at(w, r.now);
                const auto v = in_use(w, {from_f(r.published, r.publication),
                                          from_ecb(chf, 2026y / 12 / 1, clear, then, r.fetch)});
                check(v.history == FetchHistory::succeeded, "The history");
                fetched(v, then, r.fetch, r.fetch_warning);
                same(rates_of(w, {"EURGBP", "EURCHF"}), "EURGBP=9/10 EURCHF=6/5");
            }
        });
    }
    // A02, F2. A refresh with the same rates renews only the fetch. A failure renews nothing.
    void agesAfterRefresh() {
        row([this] {
            Newest w(fresh_);
            const auto then = on(35, 23) + 1000, midnight = on(36, 0), again = midnight + 1000;
            const auto chf = mixed(w, on(32, 23) + 1000, "2027-01-01", then);
            const auto expect = [&](Ms published, Warning date, Ms age) {
                return in_use(
                    w, {from_f(published, due), from_ecb(chf, 2027y / 1 / 1, date, then, age)});
            };
            read_at(w, midnight);
            fetched(expect(73 * hour - 1000, clear, hour - 1000), then, hour - 1000, clear);
            read_at(w, midnight + 1);
            fetched(expect(73 * hour - 999, due, hour - 999), then, hour - 999, clear);
            read_at(w, again);
            same(w.press(), "accepted 2");
            reply_with(w, 1, {{"2027-01-01", "CHF", "1.20"}});
            fetched(expect(73 * hour, due, hour), again, 0, clear);
            same(w.press(), "accepted 3");
            same(w.reply(2, timed_out), "rejected transient 3");
            const auto v = expect(73 * hour, due, hour);
            fetched(v, again, 0, clear);
            check(v.result == Cause::transient && v.failed && v.failed->attempt == 3,
                  "The failure is shown");
            same(rates_of(w, {"EURGBP", "EURCHF"}), "EURGBP=9/10 EURCHF=6/5");
        });
    }
    // A03 and A04, F3. Never asked is known at once. An unknown history stays unknown.
    void neverFetched() {
        row([this] {
            Newest w(fresh_);
            w.store();
            same(w.choose(), "accepted");
            const auto v = in_use(w, {});
            check(v.history == FetchHistory::never_succeeded, "The history");
            fetched(v, {}, {}, Warning::no_fetch);
        });
    }
    void unknownHistory() {
        row([this] {
            auto seed = chosen();
            seed.history = History::unknown;
            Newest w(fresh_, seed);
            w.store();
            check(w.state().history == History::unknown, "Stored as unknown");
            const auto v = in_use(w, {});
            check(v.history == FetchHistory::unknown, "The history");
            fetched(v, {}, {}, Warning::unknown);
        });
    }
    // A05, F3. A success in the future, and one whose time is no time.
    void unusableSuccess() {
        row([this] {
            Newest w(fresh_);
            const auto then = on(-14, 12);
            read_at(w, then);
            (void)ask_first(w);
            reply_with(w, 0, {{"2026-11-16", "USD", "1.10"}});
            const auto usd = w.state().success->observation;
            w.now = {then - 1, Tick{"E", w.now.tick->ms + 1}};
            check(w.shown().history == FetchHistory::succeeded, "The history");
            fetched(in_use(w, {from_ecb(usd, 2026y / 11 / 16, clear, then, {})}), then, {},
                    Warning::unknown);
            auto seed = anchored();
            seed.success->at.utc = std::numeric_limits<Ms>::min();
            Newest other(fresh_, seed);
            other.now.utc = tick_end;
            const auto v = in_use(other, {});
            check(v.history == FetchHistory::succeeded, "The history without a time");
            fetched(v, {}, {}, Warning::unknown);
        });
    }
    // A06. A reply without a valid UTC time. Only its date can be judged.
    void fetchedWithoutUtc() {
        row([this] {
            Newest w(fresh_);
            read_at(w, on(-10, 12));
            (void)ask_first(w);
            w.now.utc.reset();
            reply_with(w, 0, {{"2026-11-19", "USD", "1.25"}});
            const auto usd = w.state().success->observation;
            read_at(w, on(-10, 13));
            const auto v = in_use(w, {from_ecb(usd, 2026y / 11 / 19, clear, {}, {})});
            check(v.history == FetchHistory::succeeded, "The history");
            fetched(v, {}, {}, Warning::unknown);
        });
    }
    // A07, F11. A reply with a part of the rates leaves the other source with its own ages.
    void agesOfRetainedRates() {
        row([this] {
            Newest w(fresh_);
            const auto first = on(-14, 12), second = on(-10, 12), midnight = on(-7, 0);
            const Day old_day = 2026y / 11 / 16, new_day = 2026y / 11 / 19;
            read_at(w, first);
            (void)ask_first(w);
            reply_with(w, 0, {{"2026-11-16", "USD", "1.10"}, {"2026-11-16", "GBP", "0.80"}});
            const auto old_ref = w.state().success->observation;
            for (const auto &[age, warning] : {std::pair{24 * hour - 1, clear}, {24 * hour, due}}) {
                read_at(w, first + age);
                const auto v = in_use(w, {from_ecb(old_ref, old_day, clear, first, age)});
                check(v.history == FetchHistory::succeeded, "The history");
                fetched(v, first, age, warning);
            }
            read_at(w, second);
            same(w.press(), "accepted 2");
            reply_with(w, 1, {{"2026-11-19", "USD", "1.20"}});
            const auto new_ref = w.state().success->observation;
            check(new_ref != old_ref, "Two sources");
            const auto both = [&](Warning old_date, Warning new_date, std::optional<Ms> old_age,
                                  std::optional<Ms> new_age) {
                return in_use(w, {from_ecb(old_ref, old_day, old_date, first, old_age),
                                  from_ecb(new_ref, new_day, new_date, second, new_age)});
            };
            read_at(w, second + hour);
            fetched(both(due, clear, 97 * hour, hour), second, hour, clear);
            read_at(w, midnight);
            fetched(both(due, clear, 156 * hour, 60 * hour), second, 60 * hour, due);
            read_at(w, midnight + 1);
            fetched(both(due, due, 156 * hour + 1, 60 * hour + 1), second, 60 * hour + 1, due);
            w.now.utc.reset();
            fetched(both(Warning::unknown, Warning::unknown, {}, {}), second, {}, Warning::unknown);
        });
    }
    // A08. The thresholds that were chosen: 25 hours for the fetch, 48 for the publication.
    void chosenThresholds() {
        row([this] {
            Newest w(fresh_);
            auto settings = wanted_settings();
            settings.fetch_threshold = 25h, settings.publication_threshold = 48h;
            const auto then = on(34, 0);
            const auto chf = mixed(w, on(33, 0), "2027-01-01", then, settings);
            const struct {
                Ms after;
                Warning fetch, publication, date;
            } reads[]{{24 * hour - 1, clear, clear, clear},
                      {24 * hour, clear, due, clear},
                      {24 * hour + 1, clear, due, due},
                      {25 * hour - 1, clear, due, due},
                      {25 * hour, due, due, due}};
            for (const auto &r : reads) {
                read_at(w, then + r.after);
                fetched(in_use(w, {from_f(24 * hour + r.after, r.publication),
                                   from_ecb(chf, 2027y / 1 / 1, r.date, then, r.after)}),
                        then, r.after, r.fetch);
            }
        });
    }
    // A09. A source that a pin hides completely is not in use and gives no warning.
    void hiddenByPin() {
        row([this] {
            Newest w(fresh_);
            (void)ask_first(w);
            same(w.reply(0, usd()), "accepted 1");
            const auto o = accepted_by(w, 1, on(1, 8), {{"EUR", "USD", "1.30"}});
            save_manual(w, r16::manual("K3", "revision-1", "B3", "V3", "M3", true),
                        only_usd(o, "work-" + std::to_string(w.works)).basis);
            read_at(w, on(5, 12));
            fetched(in_use(w, {}), on(1, 8), 100 * hour, due);
            same(rates_of(w, {"EURUSD"}), "EURUSD=5/4");
        });
    }
    // A10. Two warnings, and nothing else happens.
    void warningChangesNothing() {
        row([this] {
            Newest w(fresh_);
            (void)ask_first(w);
            same(w.reply(0, usd()), "accepted 1");
            const auto source = w.state().success->observation;
            const auto image = w.image();
            const auto plan = w.plan();
            const auto rates = rates_in(w.file);
            const auto arms = w.arms.size();
            read_at(w, on(5, 0) + 1);
            const auto v =
                in_use(w, {from_ecb(source, 2026y / 12 / 1, due, on(1, 8), 88 * hour + 1)});
            fetched(v, on(1, 8), 88 * hour + 1, due);
            check(v.result == Cause::none && v.requests == 1 && v.uncertain == 0 && !v.press &&
                      !v.newest,
                  "No failure and no other request");
            check(w.image() == image && w.arms.size() == arms, "Nothing is saved or armed");
            same(w.plan(), plan);
            check(w.state().status == Status::changed, "The stored status");
            same(rates_in(w.file), rates);
            same(rates_of(w, {"EURUSD"}), "EURUSD=13/10");
            w.asks(1);
        });
    }
    // A11. Rates that cannot be verified give no part of a view.
    void damagedRates() {
        row([this] {
            Newest w(fresh_);
            (void)ask_first(w);
            same(w.reply(0, usd()), "accepted 1");
            w.sql("DELETE FROM subathon_rate_sync_publication_occurrences");
            const auto image = w.image();
            const auto rates = rates_in(w.file);
            same(look(w), "corrupt");
            check(w.image() == image, "Nothing is repaired");
            same(rates_in(w.file), rates);
            w.asks(1);
        });
    }
    // A12. A publication in the future, no clock, and a difference that no age can hold.
    void unusablePublication() {
        row([this] {
            const Day date = 2026y / 12 / 1;
            const auto then = on(1, 13);
            Newest w(fresh_);
            const auto chf = mixed(w, on(1, 12), dec1, then);
            w.now = {on(1, 12) - 1, Tick{"E", w.now.tick->ms + 1}};
            fetched(in_use(w, {from_f({}, Warning::unknown), from_ecb(chf, date, clear, then, {})}),
                    then, {}, Warning::unknown);
            w.now.utc.reset();
            fetched(in_use(w, {from_f({}, Warning::unknown),
                               from_ecb(chf, date, Warning::unknown, then, {})}),
                    then, {}, Warning::unknown);
            Newest other(fresh_);
            const auto source = mixed(other, std::numeric_limits<Ms>::min(), dec1, then);
            fetched(in_use(other,
                           {from_f({}, Warning::unknown), from_ecb(source, date, clear, then, 0)}),
                    then, 0, clear);
        });
    }

    // #1803 rows 01-10. The command reaches the state, and the log holds its hand-written entry
    // only.
    void logExact() {
        row([this] {
            World w(fresh_);
            works(w, "W");
            const auto mark = [] { return QUuid::createUuid().toByteArray().toStdString(); };
            const Command c{"alice", mark(), mark(), 0};
            same(choose_logged(w, c), "accepted");
            const auto s = w.state();
            check(s.revision == 1 && s.activation && s.last_intent &&
                      s.last_intent->producer == c.producer && s.last_intent->key == c.key,
                  "Revision 1 of this command");
            log_is(w, {entry({})});
            check(w.sent.empty(), "Nothing is sent");
        });
    }
    void logOrder() {
        row([this] {
            World w(v34_);
            w.sql(add(other_entry(7)));
            works(w, "W");
            same(choose_logged(w, first_choice), "accepted");
            w.restart();
            (void)w.service->restore();
            works(w, "X");
            same(choose_logged(w, {"alice", "panel", "two", 1}, wanted_settings(24h), start - 1),
                 "accepted");
            log_is(w, {other_entry(7), entry({.ordinal = 8}),
                       entry({.ordinal = 9, .work = "X", .subject = "2", .utc = start - 1})});
            check(w.sent.empty(), "Nothing is sent");
        });
    }
    void logBounds() {
        row([this] {
            World w(fresh_, chosen());
            rewrite(w, [](QByteArray &b) {
                const QByteArray end(7, '\xff');
                b.replace(59, 8, end + '\xfe').replace(b.indexOf("seed") + 4, 8, end + '\xfd');
            });
            const Ref actor = Ref(255, 'a') + '\0', work = Ref(247, 'w') + '\0';
            w.work = [work] { return work; };
            same(choose_logged(w, {actor, "panel", "one", most - 1}, wanted_settings(24h)),
                 "accepted");
            log_is(w, {entry({.work = QByteArray::fromStdString(work),
                              .subject = "18446744073709551615",
                              .actor = QByteArray::fromStdString(actor)})});
            check(w.state().configuration == 2 && w.sent.empty(), "The second configuration");
        });
    }
    void logOnce() {
        row([this] {
            World w(fresh_);
            works(w, "W");
            same(choose_logged(w, first_choice), "accepted");
            const auto before = w.image();
            w.restart();
            (void)w.service->restore();
            works(w, "XYZV");
            same(choose_logged(w, first_choice), "replayed accepted");
            same(choose_logged(w, first_choice, wanted_settings(24h)), "conflict");
            same(choose_logged(w, {"alice", "panel", "two", 1}), "unchanged");
            same(choose_logged(w, {"alice", "panel", "three", 0}, wanted_settings(24h)),
                 "rejected stale");
            log_is(w, {entry({})});
            check(w.image() == before && w.sent.empty(), "The first change only");
        });
    }
    // The schedule has no UTC time, and the entry has its own.
    void logWithoutScheduleTime() {
        row([this] {
            Newest w(fresh_, anchored());
            w.now.utc.reset();
            works(w, "W");
            auto settings = wanted_settings();
            settings.fetch_threshold = 25h;
            same(choose_logged(w, {"alice", "panel", "one", 1}, settings), "accepted");
            check(w.state().fetch_threshold == 25 * hour && w.sent.empty(), "Only the threshold");
            w.next("D1 20:00");
            log_is(w, {entry({.subject = "2"})});
        });
    }
    void logRefusedBySql() {
        row([this] {
            World w(fresh_);
            works(w, "WX");
            w.sql("CREATE TRIGGER fault BEFORE INSERT ON subathon_identity_security_audit "
                  "BEGIN SELECT RAISE(ABORT,'x'); END");
            same(choose_logged(w, first_choice), "rejected not_saved");
            check(w.last.transaction == Tx::rolled_back && w.last.error == WorkError::sql_failure,
                  "The error of the table reaches the writer");
            check(w.image().empty(), "No settings without their entry");
            log_is(w, {});
            w.sql("DROP TRIGGER fault");
            same(choose_logged(w, first_choice), "accepted");
            log_is(w, {entry({.work = "X"})});
            check(w.sent.empty(), "Nothing is sent");
        });
    }
    // #1803 rows 14-27. The proof reads the real log through resolve() only.
    void logProof_data() { rows(log_proofs, &LogProof::name); }
    void logProof() {
        QFETCH(int, index);
        row([this, index] {
            using subathon::server::testing::WorkControlFault;
            const auto &r = log_proofs[index];
            World w(fresh_);
            works(w, "WX");
            bool undo = r.undone;
            QByteArray staged;
            std::vector<EntryProof> proofs;
            const auto ask = [&] {
                const auto real = make_settings_log(start);
                const SettingsLog log{
                    [&, real](const SqliteWorkSession &s, const SettingsEntry &e) {
                        const bool written = real.append(s, e);
                        staged = lines(s.execute({all_entries, {}}));
                        return written && !undo;
                    },
                    [&, real](const SqliteWorkSession &s, const SettingsEntry &e) {
                        proofs.push_back(real.verify(s, e));
                        return proofs.back();
                    }};
                return say(w.service->choose(first_choice, wanted_settings(), log));
            };
            if (r.lost)
                lose_next(w, r.undone ? WorkControlFault::lose_next_rollback_ack
                                      : WorkControlFault::lose_next_commit_ack);
            else
                w.fault = World::withheld;
            same(ask(), "rejected unresolved");
            same(staged, saved_entry.toUtf8());
            check(w.last.transaction == (r.lost ? Tx::outcome_unknown : Tx::committed),
                  "The commit is unknown to the owner");
            if (r.lost)
                w.reopen(true);
            const auto state = w.image();
            log_is(w, r.undone ? QStringList() : QStringList{saved_entry});
            check(state.empty() == r.undone, "Settings and entry stand or fall together");
            same(w.wake(), "rejected unresolved");
            if (!r.change.isEmpty())
                w.sql(r.change);
            if (index == 0) {
                w.now = {start + hour, Tick{"E", hour}};
                w.right = [](Action action, const Ref &) {
                    return action != Action::internal_sync;
                };
                same(say(w.service->resolve()), "rejected denied");
                check(proofs.empty(), "Without the right nothing is read");
                w.right = [](Action, const Ref &) { return true; };
            }
            same(say(w.service->resolve()), r.answer);
            check(proofs == std::vector{r.proof}, "The judgement of the log");
            log_is(w, r.left);
            check(w.image() == state && (r.undone || w.state().revision == 1),
                  "The proof writes nothing");
            if (r.again) {
                undo = false;
                same(ask(), r.again);
                log_is(w, r.after);
                check(w.state().revision == 1, "One change");
            } else
                same(w.wake(), "rejected unresolved");
            check(w.sent.empty(), "Nothing is sent");
        });
    }
};
} // namespace

// suite_tests.cpp's main runs this class after the stored state.
int run_rate_request_tests(int argc, char **argv) {
    RateRequestTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "rate_request_original.moc"
