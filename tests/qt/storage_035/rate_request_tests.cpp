// SPDX-License-Identifier: GPL-3.0-or-later
// #1635, rate-sync-schedules-logic-v1.md with corrections 05-08 and decision 402.50. Every row
// drives the real owner on a real store. The clock, the rights, the change log and the transport
// are fakes, and no request leaves the process.
#include "../storage_035/v35_entry.hpp"
#include "../support/sqlite_rate_override_writer_fixture.hpp"
#include "frankfurter_ecb.hpp"
#include "program/writer_profile.hpp"
#include "rate_sync.hpp"
#include "sqlite_history_day.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"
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
    constexpr const char *names[]{
        "",        "denied",        "not_restored",  "unresolved",    "not_chosen",
        "stale",   "invalid",       "limit",         "cadence",       "full",
        "busy",    "provider_wait", "clock_unknown", "invalid_reply", "transient",
        "corrupt", "unsupported",   "unavailable",   "not_saved",     "feature_not_implemented"};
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
    std::function<bool(Action, const Ref &)> right = [](Action, const Ref &) { return true; };
    std::function<Ref()> work = [this] { return "work-" + std::to_string(++works); };
    std::vector<Dispatch> sent;
    std::vector<SettingsEntry> logged;
    // Runs before the log row is written. False undoes the change.
    std::function<bool(const SqliteWorkSession &)> before_log = [](const auto &) { return true; };
    SqliteWorkResult last;
    enum Fault { none, throws_after, withheld, refused, crash } fault{};
    int works = 0, keys = 0;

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
                              [this] { return now; }, [this] { return work(); },
                              [this](Dispatch &&d) { sent.push_back(std::move(d)); }, policy});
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
            all << "day=" + QByteArray::number(unsigned(job.past_day->day()));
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
                    return s.execute({"SELECT 1 FROM subathon_reporting_currency WHERE revision=? "
                                      "AND actor=? AND operation=?",
                                      {qlonglong(e.revision), QByteArray::fromStdString(e.actor),
                                       QByteArray::fromStdString(e.work)}})
                               .size() == 1;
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

class RateRequestTests final : public QObject {
    Q_OBJECT
    s3::DisposableFile fresh_, v33_, v34_;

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
    // #1682. The choice made at v34 is served and edited after the advance.
    void upgraded() {
        row([this] {
            World w(v34_);
            same(w.choose(), "accepted");
            const auto before = w.sql("SELECT * FROM subathon_rate_sync_state");
            w.service.reset();
            s3::expect_current(advance(*w.writer), 35, 1);
            w.open();
            w.begin();
            (void)w.service->restore();
            s3::expect_rows(w.sql("SELECT * FROM subathon_rate_sync_state"), before, "Kept");
            same(w.choose(), "unchanged");
            same(w.choose(24h), "accepted");
            check(w.state().revision == 2 && w.state().interval == 24 * hour, "Edited at v35");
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
                check(w.last.transaction == Tx::rolled_back &&
                          w.last.error ==
                              (index == 5 ? WorkError::sql_failure : WorkError::work_exception),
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
};
} // namespace

// suite_tests.cpp's main runs this class after the stored state.
int run_rate_request_tests(int argc, char **argv) {
    RateRequestTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "rate_request_tests.moc"
