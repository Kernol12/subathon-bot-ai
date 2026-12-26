// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <subathon/server/sqlite_writer.hpp>
#include <variant>
#include <vector>

// #1635, #1731 and #1617 (#402 part 1a.ii): what a caller may ask of the exchange-rate requests.
// The rules are rate-sync-schedules-logic-v1.md with its corrections 01-10, the stored state is
// sqlite-rate-sync-state-v1.md. The trusted side is server/src/rate_sync.hpp. A settings route
// (#981) must use the durable change log of #1803 in the same writer transaction. This interface
// alone grants no route.
namespace subathon::server::rate_sync {
// One command. The key is the producer's own, 1-256 bytes like the producer and the actor. The last
// command is answered again exactly. An older key, or a revision that is not the stored one (0: no
// source chosen yet), is `rejected` with `stale_binding`.
struct Command {
    std::string actor, producer, key;
    std::uint64_t expected{};
};

struct Settings {
    std::string source;               // Only "Frankfurter/ECB".
    std::string base;                 // Only "EUR".
    std::chrono::year_month_day list; // The version of the currency list.
    std::chrono::milliseconds interval{std::chrono::hours{12}};
    std::chrono::milliseconds fetch_threshold{std::chrono::hours{24}};
    std::chrono::milliseconds publication_threshold{std::chrono::hours{72}};
    bool operator==(const Settings &) const = default;
};

// The change-log entry of one settings change.
struct SettingsEntry {
    std::string actor, action, target, disposition;
    std::string work; // The identity of the change.
    std::uint64_t revision{};
    bool operator==(const SettingsEntry &) const = default;
};
// What the change log holds for one entry. `missing`: no row has its revision or its work. `exact`:
// one row has either of them, and it is this entry. Anything else is `inconsistent`.
enum class EntryProof { inconsistent, missing, exact };
// The caller's change log. Both run in the owner's active session and never commit. `append` writes
// exactly one row, last, with session.execute. False undoes the whole change. After an unknown
// commit only `exact` proves that the change was saved, and only `missing` that it was not.
struct SettingsLog {
    std::function<bool(const SqliteWorkSession &, const SettingsEntry &)> append;
    std::function<EntryProof(const SqliteWorkSession &, const SettingsEntry &)> verify;
};

enum class Outcome {
    accepted,  // Saved. With an attempt, it is reserved. After a replay it may not have left.
    unchanged, // Nothing to do. Nothing was written.
    joined,    // The same request is on its way as this attempt.
    stored,    // The day is stored already, see sqlite_history_day.hpp.
    pending,   // Queued behind the open request.
    held,      // Queued until the named cause ends.
    rejected,
    conflict, // This key was used for another command.
    feature_not_implemented
};
enum class Cause {
    none,
    denied,
    not_restored,
    unresolved, // The last commit is unknown. Only resolve() helps.
    not_chosen,
    stale_binding,
    invalid,
    limit,
    cadence, // Faster than 12 hours without a proved provider limit.
    full,    // Two requests wait already.
    busy,
    provider_wait,
    retry, // Only the repeat after a failed fetch is left to wait for. Never for a past day.
    clock_unknown,
    invalid_reply,
    transient,
    corrupt,
    unsupported,
    unavailable, // The store did not run the work.
    not_saved,   // The store ran the work and kept its earlier state.
    feature_not_implemented
};
struct Reply {
    Outcome outcome{Outcome::feature_not_implemented};
    Cause cause{};
    std::optional<std::uint64_t> attempt;
    std::optional<std::int64_t> eligible_utc; // Known only if a UTC deadline is all that is left.
    bool replayed{};                          // The answer of the same command before.
};

// One reason to wait. `met` is unknown while no valid clock proves it, and then it still holds.
struct Hold {
    std::uint64_t attempt{}; // The attempt whose reply set it.
    std::optional<std::int64_t> left_ms, until_utc;
    std::optional<bool> met;
};
// Fetch and publication warn at equality. Only a known lack of success gives `no_fetch`. A
// Frankfurter date warns strictly after the threshold from the following UTC midnight.
enum class Warning { unknown, no_fetch, clear, due };
enum class FetchHistory { unknown, never_succeeded, succeeded };
// One source of the rates in force, with both warnings on their own. A time that is missing, in the
// future or too far away to count gives no age, and without its age a publication warns `unknown`.
// No time replaces another one.
struct BasisAge {
    std::string observation;
    // Only from a known publication time. Frankfurter gives none, so there both stay unknown.
    std::optional<std::int64_t> publication_age_ms;
    Warning publication{};
    // Only for Frankfurter: the day that it names for its rates.
    std::optional<std::chrono::year_month_day> rate_date;
    Warning date_warning{};
    // When this source was fetched. A reply with a part of the rates leaves the others older than
    // the last success. They have no warning of their own.
    std::optional<std::int64_t> fetched_at_utc_ms, fetch_age_ms;
};
struct FailedFetch {
    std::uint64_t attempt{};
    std::optional<std::int64_t> utc;
};
struct View {
    Settings settings;
    std::uint64_t revision{};
    bool activation{}; // The first request for the newest rates is still queued.
    // The provider's waits, one reason each: a relative time, a UTC time, one attempt per hour
    // after an unreadable time, a time too long to represent, a two-digit year without a valid UTC
    // time.
    std::optional<Hold> relative, absolute_utc, unreadable, embargo, unresolved_date;
    std::optional<bool> eligible; // All waits met. Unknown without the clock that proves it.
    std::vector<std::chrono::year_month_day> waiting;
    std::optional<std::chrono::year_month_day> open;
    // The newest rates, in UTC: the next planned request, unknown before the first success with a
    // valid UTC time, and the earliest time that the waits and the repeat after a failure permit,
    // never before now. That one is unknown while the clocks do not prove it.
    std::optional<std::int64_t> next_slot, permitted_utc;
    // Since the last success. Unknown without a valid UTC time at either end.
    std::optional<std::int64_t> fetch_age_ms;
    std::optional<std::int64_t> success_utc;
    Warning fetch_warning{};
    // The attempt that asks for the newest rates now. Until it is settled an edit is `busy`.
    std::optional<std::uint64_t> newest;
    std::optional<Cause> press; // Why a manual request for the newest rates is still queued.
    // The last failed fetch of the newest rates, and why the latest one failed: `none` while one
    // is open and after a success.
    std::optional<FailedFetch> failed;
    Cause result{};
    unsigned retry_step{};     // 0-4 failures in a row, 4 also for more.
    std::optional<Hold> retry; // The repeat after them, named by the failed attempt.
    // This server's usage: requests sent or possibly sent, and the possibly sent ones among them.
    std::uint64_t requests{}, uncertain{};
    FetchHistory history{}; // `unknown` is stored as such and never guessed from a missing success.
    // Each source of the head in force once, in its order there. One that a manual rate hides
    // completely is not among them. All ages of a view count to the same time.
    std::vector<BasisAge> basis;
};

// Call on the authoritative Qt command thread only. Every call checks its own current right first.
class Requests {
  public:
    virtual ~Requests() = default;
    // The first choice and each later edit. Queues the first request, sends nothing. While a
    // request for the newest rates is open, a real edit is `rejected` with `busy`.
    [[nodiscard]] virtual Reply choose(const Command &, const Settings &, const SettingsLog &) = 0;
    // The rates of one past day, for the whole currency list.
    [[nodiscard]] virtual Reply request_day(const Command &, std::chrono::year_month_day) = 0;
    // The newest rates by hand. Sent at once if nothing holds them, together with what was due.
    // `held` or `pending` changes nothing if the same request waits already, else it is queued and
    // leaves later with the server's own right. `feature_not_implemented` while nothing here can
    // publish them.
    [[nodiscard]] virtual Reply request_newest(const Command &) = 0;
    [[nodiscard]] virtual std::variant<View, Cause> view(const std::string &actor) = 0;
};
} // namespace subathon::server::rate_sync
