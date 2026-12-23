// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <subathon/core/rule_actions.hpp>
#include <subathon/server/application_service.hpp>
#include <subathon/server/session_resolution.hpp>

namespace subathon::server::reviewed_credit {
// #1589 revision 1. One original phase-3 Twitch contribution, normal mode only.
// Synchronous between turns on the started host. One writer read, explicit rollback.
// No attempt, claim, award, job, dispatch or decision. Acceptance remains disabled.
// Verify installation, paired IDs, pending/unapplied state, retained paused arrival,
// author, RCF1, empty modifier context and plan 1. Never reconstruct missing facts.
// Evaluate the live pass on scratch state at one current cut. Only the trial ledger
// may bypass pause. It preserves all reasons. Any missing author right blocks the
// whole Accept. Unknown facts never grant access or turn into known zero.
//
// Examples (time in ms, targets in points, score deltas in micro-points)
// A | 250 bits, Main 80000/82000, +5000 and +2500000 goals from zero, targets 1,2,4
//   | live and paused preview +2000, repay 0, cut 3000, cross 1 then 2. Held store unchanged.
// B | paused-only +1000.5 then unpause | +1000 even on Reject (suppressed), verb change stale.
// C | Grace debt 3000, +5000 | repay 3000, +2000, cut 0. No match gives known zero.
// D | 1..64 and +64000000 | all 64 in order. 65 targets refuse without truncation.
// E | run 1000 | uncapped +5000 stays fresh. A unpaused now +3000, cut 2000, stale.
// F | score starts at 1 | only 2 crosses. Score, rights revisions, pause reasons, hold
//   | versions, last reviewed Resume or reviewer changes invalidate prior consent.
// G | missing session/port or denied verb/disclosure | redacted. One lost author GRANT
//   | holds both actions until restored. Absent original author cannot be replaced.
// H | Finished even unmatched, evidence, valuation, settlement, recovery or ordinary hold
//   | block Accept. Reject remains possible. Repeated payment or financial hold blocks both.
// I | wrong pair/installation, live, rejected, claimed or withheld cell | no details.
// J | group, unknown group plan or generation | Unsupported before writes.
// K | interrupted first attempt, reopen | NeedsResume. Kind 1 permits fresh preview only.
// L | >1024 previews even after credit | live credit and heartbeat work. Bad sample
//   | gives no estimate, latches unqualified and cancels the wake.
// M | busy or lost rollback acknowledgement | Unavailable. Unknown outcome stops writer.
// N | change target 4 to 5 | stale despite equal effects. Paused time alone stays fresh.
//
// Scoped exception to rule-chain-state-v1 §6 for phase-3 reviewed first attempts only.
// Authorized audited Resume closes uncertainty by kind 1 WITHOUT a pass or award.
// Require a new preview and decision. Live Resume is unchanged. R2 must offer reviewed
// Resume. R1a detects the open attempt and changed basis only.
// R1b checks the no-generation/no-group guard before committing an attempt and rechecks
// consent in work. Accept, CID claim, effects, checkpoint, pass, phase 3 to 4 and decision
// commit together. Never release to phase 2. Reject is final without credit. Only committed
// decisions reserve keys. Authorized exact retry reads the first result before stale checks.
enum class Intent { accept, reject };
enum class Status {
    inert,
    ready,
    stale,
    held,
    finished,
    needs_resume,
    unsupported,
    denied,
    unavailable
};
enum class Reason {
    evidence,
    valuation,
    settlement,
    recovery,
    ordinary,
    financial,
    repeated_payment,
    author_use,
    author_grant,
    authority_unavailable,
    capacity,
    numeric,
    finished
};
struct Selector {
    core::ContributionId cid;
    core::ReceiptId receipt;
};
// Opaque equality only, never authority. Recompute the versioned projection on the writer.
// Bind principal, intent, selector, capture, plan, current state and holds, Resume, pause
// reasons, lifecycle branch, configurations, rights, rule outcomes, deltas and crossings.
// Exclude clock-only movement, absolute Main after, tokens, observations and timestamps.
using Basis = std::array<std::uint8_t, 32>;
struct Request {
    ApplicationPrincipalBinding account;
    Selector subject;
    Intent intent;
    std::optional<Basis> previous{};
};
struct Crossing {
    std::string milestone_ref;
    std::int64_t target_micro_points;
    bool operator==(const Crossing &) const = default;
};
struct Award {
    std::vector<core::RequestedEffect> requests;
    std::vector<ApplicationEffect> actuals;
    std::int64_t main_added_ms{}, debt_repaid_ms{}, cap_loss_ms{};
    std::string track_ref;
    std::int64_t micro_points{};
    std::vector<Crossing> crossings;
};
struct Stop {
    std::string rule_ref;
    std::size_t position;
    core::RuleActionRefusal refusal;
    std::optional<core::RuleAuthorityChannel> channel;
};
struct Details {
    Selector subject;
    Intent intent;
    std::vector<Reason> blockers;
    std::vector<Stop> stops;
    std::optional<Award> award; // Suppressed on Reject. Absent when unknown.
};
struct Preview {
    Status status{Status::inert};
    std::optional<Details> details{};
    std::optional<Basis> basis{}; // Ready only. Refusals precede stale comparison.
};

// Trusted server adapter only. Read on the borrowed session, never retain proof or session.
// admission checks current sign-in and explicit review permission before protected reads.
// authorize checks this verb, canonical subject, targets and prospective quantities.
// disclose checks visibility of every returned fact. Require a stable, nonempty authority
// revision across all three checks. Denied and unavailable return neither details nor basis.
enum class Check { admission, authorize, disclose };
enum class Access { unavailable, denied, permit };
struct Decision {
    Access access{};
    std::string revision;
};
class Reviewer {
  public:
    virtual ~Reviewer() = default;
    virtual Decision check(const SqliteWorkSession &, Check, const ApplicationPrincipalBinding &,
                           const SessionLookupRequest &, const Details *) = 0;
};
} // namespace subathon::server::reviewed_credit
