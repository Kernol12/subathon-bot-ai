// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "frankfurter_ecb.hpp"
#include "sqlite_rate_sync.hpp"
#include <memory>
#include <subathon/server/frankfurter_rates.hpp>
#include <subathon/server/rate_sync.hpp>

// #1635, #1731 and #1617 (#402 part 1a.ii): the one owner of the exchange-rate requests. It chooses
// the source, reserves, releases and settles the requests for past days and for the newest rates,
// and it keeps every provider wait, the grid and the repeats after a failure. Every change is one
// writer turn on the state of sqlite-rate-sync-state-v1.md. #1617 adds the manual request for the
// newest rates and the full status. #1791 adds the real publishing step. The program runner owns
// the deadlines and the single HTTPS exchange. An uncertain save stops dispatch until process
// restart.
namespace subathon::server::rate_sync {
enum class Action { configure_provider, manual_sync, view_usage_cache, internal_sync };
// What the transport can prove. A complete reply proves `yes` by itself.
enum class Sent { no, yes, possibly };

// The qualified limits of the provider route.
struct Policy {
    std::optional<Ms> minimum;    // A proved interval below 12 hours. Production has none.
    std::size_t open_requests{1}; // To this provider at one time, for both lanes together.
    // The currencies that a manual request for the newest rates asks for. Production: all.
    std::vector<std::string> press{ecb_quotes.begin(), ecb_quotes.end()};
};

// Names the one reserved attempt. Only the service makes it, and the transport hands it back.
class Ticket {
  public:
    Ticket(Ticket &&) noexcept = default;
    Ticket &operator=(Ticket &&) noexcept = default;

  private:
    friend class Service;
    Ticket(QByteArray installation, OpenJob open)
        : installation_(std::move(installation)), open_(std::move(open)) {}
    QByteArray installation_;
    OpenJob open_;
};
// One permitted request, released once after its reservation is committed. Its request and evidence
// references are rate-request/G/C/D/N and rate-evidence/G/C/D/N with the generation, the
// configuration revision, the requested day or `latest`, and the attempt number.
struct Dispatch {
    FrankfurterHttpRequest request;
    Ticket ticket;
};
struct Completion {
    Sent sent{Sent::possibly};
    Clock receipt; // Replaces the two clock values of the frame.
    FrankfurterHttpResult result;
};

// A usable reply with the newest rates, for the step that publishes them.
struct Proposal {
    Ref work;     // The identity of the settlement.
    OpenJob open; // The attempt, with the head that it was reserved on.
    Clock at;     // The receipt.
    FrankfurterFetch fetch;
};
struct Published { // The fields of `Success` that the step decides.
    Ref observation, head;
    std::optional<Ref> decision;
    bool changed{};
    // The name that the step planned a new revision with, also if it made none. Only for `verify`,
    // and never stored: a longer name could exceed a limit that the publication kept.
    Ref candidate{};
    bool operator==(const Published &) const = default;
};
struct Unfit {}; // The proposal is refused and nothing was written: `invalid_proposal`.
// Both run in the owner's active session and never commit, like `SettingsLog`. `publish` writes in
// the change of the settlement. Without an answer the whole change is undone, and the same reply
// may settle again. For an applied publication, `verify` checks the exact stored answer. When the
// earlier state proves the settlement was unapplied, recovery does not check for leftover
// newest-rate publication rows.
struct Publisher {
    std::function<std::optional<std::variant<Published, Unfit>>(const SqliteWorkSession &,
                                                                const Proposal &)>
        publish;
    std::function<bool(const SqliteWorkSession &, const Proposal &, const Published &)> verify;
};

// #1791, the real step: correction 02 of rate-sync-publication-logic-v1.md.
struct NewRefs { // Fresh references, for one changed publication.
    Ref revision, decision;
};
struct PublisherPorts {
    QByteArray installation;
    std::function<bool()> allowed; // The current right for `internal_sync`.
    Ref policy;                    // The one versioned Frankfurter policy.
    std::function<NewRefs()> refs; // Asked at most once in each settlement.
    // Bound here, because not every program that contains the rate store links the adapter.
    decltype(&propose_frankfurter_latest) propose{&propose_frankfurter_latest};
};
[[nodiscard]] Publisher make_publisher(PublisherPorts);

// The facts of one publication, as the step derives them from the reply and the verified head.
struct NewestRates {
    Ref installation, work, evidence;
    std::optional<Ms> receipt; // UTC, if it is known.
    core::EffectiveRateSnapshot base;
    RateSourceBasis previous, basis; // Of the base and new. The accepted observation comes first.
    NewRefs refs;
};
// Stores the observation, and a successor of the base unless its rates stay in force unchanged. It
// never commits. A refusal means that nothing was written, a failed write throws.
[[nodiscard]] std::variant<Published, RateStoreRefusal>
store_newest_rates(const SqliteWorkSession &, const NewestRates &);

// #1803, the durable change log of the settings: a fresh SettingsLog per choice. The caller
// supplies server UTC milliseconds as a plain signed value. Without a time it refuses before
// calling (part 2 of #402). Schedule clocks remain independent. Both callbacks receive
// SettingsEntry and the owner's active SqliteWorkSession for the respective turn. `append` writes
// one durable entry last, in the transaction of the settings and receipt. Never commit, retry or
// send.
//
// The eight columns of `subathon_identity_security_audit` (T5 of identity-storage-v1.md):
// installation BLOB from singleton 1, ordinal INTEGER, category TEXT
// `rate_configure_provider_accepted` for `configure_provider` and `accepted`, operation BLOB of the
// fresh Work, actor account BLOB, target BLOB `Frankfurter/ECB EUR`, subject BLOB of the positive
// resulting state revision as unsigned ASCII decimal without leading zeros, UTC INTEGER. No NULLs,
// before or after values, producer, key, token, secret, digest, command or free text.
//
// The ordinal is the highest of the installation across all categories + 1. The table refuses
// exhaustion, and SQL failures propagate. Copies of this log keep the expected row, including the
// allocated ordinal and stamp, and never the session.
//
// `verify` issues one query for all eight columns where the installation and the category match and
// the operation equals Work or the subject equals the revision. Zero rows: `missing`. One whole row
// equal in all eight columns: `exact`. Otherwise: `inconsistent`. Read errors propagate.
[[nodiscard]] SettingsLog make_settings_log(Ms audit_utc);

struct Ports {
    // Runs the work at once: SqliteWriter::run_idle_owner_work.
    std::function<SqliteWorkResult(const SqliteWriter::Work &)> run;
    // The current right. The actor is empty for the server's own `internal_sync`.
    std::function<bool(Action, const Ref &actor, const QByteArray &installation)> allowed;
    std::function<Clock()> clock;
    std::function<Ref()> work; // A new Work identity, 1-248 bytes.
    std::function<void(Dispatch &&)> send;
    Policy policy{};
    Publisher publisher{}; // Without both: the newest rates are never asked for.
    // When to wake next, after a restore, each saved change and a wake that finds another time.
    // Absent: not at all. An empty clock: at once. Else at the UTC time and at the tick, each on
    // its own and in force until the next call, also if the clock steps back over it. A time that
    // is now or past wakes at once.
    std::function<void(const std::optional<Clock> &)> arm{};
};

// #1577, for the log of the server only: whether the last fetch and the rates in force are old.
struct Warnings {
    Warning fetch{}, basis{};
};

class Service final : public Requests {
  public:
    Service(QByteArray installation, Ports);
    ~Service() override;
    [[nodiscard]] Reply choose(const Command &, const Settings &, const SettingsLog &) override;
    [[nodiscard]] Reply request_day(const Command &, Day) override;
    [[nodiscard]] Reply request_newest(const Command &) override;
    [[nodiscard]] std::variant<View, Cause> view(const Ref &actor) override;

    // Both warnings of the view, for the server itself. Reads only and arms nothing. The basis is
    // `due` if one source is, `clear` if each one is known to be fresh or there is none.
    [[nodiscard]] std::variant<Warnings, Cause> warnings();

    // First of all, and again after resolve() has found a reservation. Closes an open request as
    // uncertain and never sends it again. One for the newest rates is a failed fetch,
    // `interrupted`. Renews lost elapsed proofs. A request that this process has stopped before it
    // left is given back instead, if that could not be saved before.
    [[nodiscard]] Reply restore();
    // Renews lost elapsed proofs, resolves a date after UTC came back, uses up a slot that the open
    // request serves, then sends what may leave until `Policy::open_requests` are open: the newest
    // rates if they are due, a waiting manual request for them, the waiting days. Each request is
    // its own change, and the answer is that of the first one. While only the repeat after a
    // failure waits, the answer is `unchanged`, or `held` with `retry` if a manual request waits
    // for it. The caller wakes when `Ports::arm` says so, after a change of the clocks, and again
    // after `unavailable` or `not_saved`.
    [[nodiscard]] Reply wake();
    // Counts the outcome once, keeps the provider's wait and stores the day or publishes the newest
    // rates, all in one change. A proposal that the step refuses is `rejected` with
    // `invalid_reply`. Each failed fetch of the newest rates is repeated after its step. An
    // attempt that is closed already may only lengthen a wait. After `unavailable`, `not_saved` or
    // `unresolved` the transport keeps both values and settles again.
    [[nodiscard]] Reply settle(const Ticket &, const Completion &);
    // Finds out what became of an unknown commit. Until then nothing else runs. The answer is the
    // saved decision, `not_saved` if the change is proved absent, or still `unresolved`.
    [[nodiscard]] Reply resolve();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace subathon::server::rate_sync
