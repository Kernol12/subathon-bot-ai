// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <subathon/server/sqlite_writer.hpp>
#include <variant>
#include <vector>

// #1616 (#402 part 1a.i), sqlite-rate-sync-state-v1.md: the one stored state of the exchange-rate
// schedule. §3 fixes the RFS1 bytes, §4 the invariants and bounds, §5 the store. An enumerator's
// place is its stored value, so new ones go last. An absent optional means unknown or not set.
namespace subathon::server::rate_sync {
using Day = std::chrono::year_month_day; // Years 1-9999.
using Ms = std::int64_t;
using Number = std::uint64_t;
using Ref = std::string; // Opaque, 1-256 bytes. A WorkRef has at most 248.

// clang-format off
enum class Source { frankfurter_ecb_eur };
enum class Origin { manual, activation, periodic, retry, dependent, recovery };
enum class Reason {
    none, forbidden, stale_binding, invalid_selector, credentials, access, route, cadence, quota,
    provider_wait, retry, busy, clock_unknown, storage_unavailable, invalid_reply, transient
};
enum class Disposition { accepted, joined, replayed, pending, held, rejected, conflict };
enum class Publication {
    replayed, identity_conflict, stale_effective_head, unchanged, published, denied, invalid_input,
    resource_limit, invalid_stored_data, unsupported_stored_data, storage_failure, indeterminate
};
enum class History { unknown, never_succeeded, succeeded };
enum class Status { idle, held, open, failed, stale, changed, unchanged };
enum class FailureKind { // FrankfurterFailureKind, then the two of the owner.
    invalid_request, resource_limit, timeout, cancelled, transport, framing, rejected_request,
    missing_rates, limited, unavailable, http_failure, invalid_document, invalid_row,
    interrupted, invalid_proposal
};
// clang-format on

struct Tick {
    Ref epoch;
    Ms ms{};
};
struct Clock {
    std::optional<Ms> utc;
    std::optional<Tick> tick;
};
struct Delay {
    Ms ms{};
    std::optional<Tick> start;
};
// Generation, configuration revision and list are the binding. The day and quotes are the selector.
struct Job {
    Number generation{}, configuration{};
    Day list{};
    std::optional<Day> past_day; // Absent: the latest rates.
    std::vector<std::string> quotes;
    Origin origin{};
    Reason reason{};
};
struct OpenJob {
    Job job;
    Number attempt{};
    Ref expected_head;
};
struct Failure {
    Number attempt{};
    Clock at;
    FailureKind kind{};
};
template <class Value> struct Wait {
    Number attempt{}; // The attempt whose reply set this wait.
    Value value{};
};
struct Waits { // Every engaged wait holds, for the latest rates and past days together.
    std::optional<Wait<Delay>> relative;
    std::optional<Wait<Ms>> absolute_utc;
    std::optional<Wait<Delay>> unreadable;            // One attempt per elapsed hour.
    std::optional<Wait<std::monostate>> embargo;      // Valid, but too long to represent.
    std::optional<Wait<std::string>> unresolved_date; // A short-year date without a valid UTC time.
};
struct Success {
    Ref work;
    Number attempt{};
    Clock at;
    Ref observation, head;
    std::optional<Ref> decision;
};
struct Rebase { // A result that met a newer head. It waits for one new evaluation.
    Ref work;
    OpenJob open;
    Clock at;
    std::vector<Ref> observations;
};
struct Decision {
    std::variant<Disposition, Publication> result;
    Reason reason{};
    std::optional<Number> attempt;
    std::optional<Ms> eligible_utc;
};
struct LastWork {
    Ref work;
    Number prior{};
    std::string command;
    Decision decision;
};
struct LastIntent {
    Ref producer, key;
    Number expected{};
    std::string command;
    Decision decision;
};

struct State {
    Source source{};
    Day list{}; // The version of the currency list.
    Number generation{}, configuration{};
    Ms interval{}, fetch_threshold{}, publication_threshold{};
    std::optional<Ms> anchor, next; // UTC.
    bool activation{};
    std::optional<Delay> unanchored;
    Number revision{};
    Number issued{}, uncertain{}, sent{};
    std::vector<Job> pending;
    std::vector<OpenJob> open;
    std::optional<Failure> last_failure;
    Status status{};
    Reason status_reason{};
    std::uint8_t retry_step{};
    std::optional<Delay> retry;
    Waits waits;
    History history{};
    std::optional<Success> success;
    std::optional<Rebase> rebase;
    LastWork last_work;
    std::optional<LastIntent> last_intent;
};

enum class Refusal {
    invalid,
    conflict,    // The store holds another state, which stays.
    corrupt,     // Stored damage, never repaired.
    unsupported, // A newer format or a list version that `lists` does not hold.
    limit,
    unavailable, // Not exactly release 1 or a head from v34 to v38, or not the bound installation.
    feature_not_implemented
};
struct Missing {}; // No source was chosen yet.
enum class Saved { staged, identical };
enum class Resolved { applied, unapplied };

// All run on the caller's active session and never commit. A SqliteWorkFailure passes through.
// `lists` holds the versions of the currency list that the caller trusts.
[[nodiscard]] std::variant<Missing, State, Refusal>
read_state(const SqliteWorkSession &, const QByteArray &installation, std::span<const Day> lists);
// `expected` is the stored revision that the change started from, 0 when no row exists.
[[nodiscard]] std::variant<Saved, Refusal> save_state(const SqliteWorkSession &,
                                                      const QByteArray &installation,
                                                      std::span<const Day> lists, Number expected,
                                                      const State &proposed);
// After an unknown commit, in a new session: did `proposed` replace `prior` (absent: no row)?
[[nodiscard]] std::variant<Resolved, Refusal>
resolve_save(const SqliteWorkSession &, const QByteArray &installation, std::span<const Day> lists,
             const std::optional<State> &prior, const State &proposed);
} // namespace subathon::server::rate_sync
