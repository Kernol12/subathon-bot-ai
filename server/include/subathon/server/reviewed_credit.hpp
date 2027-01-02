// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <subathon/core/rule_actions.hpp>
#include <subathon/server/application_service.hpp>
#include <subathon/server/session_resolution.hpp>

namespace subathon::server::reviewed_credit {
// #1589 revision 1, #1610 revision 2, #1611 revision 3, #1614 revision 5 (texts of a Reject),
// #1619 revision 4 (the credit of an
// Accept), #1847 revisions 6 (the Reject of a tip) and 7 (its Accept), #1576 revision 8 (its Accept
// at the recorded rate), #1967 revision 9 (its Accept at a rate entered by hand).
// Revision 10 (#2123) covers elapsed time.
// One original phase-3 Twitch
// contribution or StreamElements tip, normal mode only. Synchronous between turns
// on the started host. The PREVIEW is one writer read with an explicit rollback. It has no
// attempt, claim, award, job, dispatch or decision.
// Verify installation, paired IDs, pending/unapplied state, retained paused arrival,
// author, RCF1, empty modifier context and plan 1. Never reconstruct missing facts.
// Evaluate the live pass on scratch state at one current cut. Only the private review ledger
// may bypass pause (R1589-4). It preserves all reasons. Any missing author right blocks the
// whole Accept. Unknown facts never grant access or turn into known zero.
//
// Examples (time in ms, targets in points, score deltas in micro-points)
// A | 250 bits, Main 80000/82000, +5000 and +2500000 goals from zero, targets 1,2,4
//   | live and paused preview +2000, repay 0, cut 3000, cross 1 then 2. Held store unchanged.
// B | paused-only +1000.5 then unpause | +1000 even on Reject (suppressed), verb change stale.
// C | Grace debt 3000, +5000 | repay 3000, +2000, cut 0. No match gives known zero.
// D | 1..64 and +64000000 | all 64 in order. 65 targets refuse without truncation.
// E | run 1000 | uncapped +5000 stays fresh. A unpaused now +3000, cut 2000, fresh.
// F | score starts at 1 | only 2 crosses. Score, rights revisions, pause reasons, hold
//   | versions, last reviewed Resume or reviewer changes invalidate prior consent.
// G | missing session/port or denied verb/disclosure | redacted. One lost author GRANT
//   | holds both actions until restored. Absent original author cannot be replaced.
// H | Finished even unmatched, evidence, valuation, settlement, recovery or ordinary hold
//   | block Accept. Reject remains possible. Repeated payment or financial hold blocks both.
// I | wrong pair/installation, live, rejected, claimed or withheld cell | no details.
// J | group, unknown group plan or generation | Unsupported before writes. A reached milestone is
//   | none of them: it has nothing to release (#1771).
// K | interrupted first attempt, reopen | NeedsResume. Kind 1 permits fresh preview only.
// L | >1024 previews even after credit | live credit and heartbeat work. Bad sample
//   | gives no estimate, latches unqualified and cancels the wake.
// M | busy or lost rollback acknowledgement | Unavailable. Unknown outcome stops writer.
// N | change target 4 to 5 | stale despite equal effects. Paused time alone stays fresh.
// O | Reject (R1589-6) | no blocker: Ready shows the suppressed award, +2000 as in A.
//   | Ordinary hold v1: Ready shows the blocker and NO amount, never a zero or a hidden award.
//   | Hold added, moved to v2 or removed after the preview: stale. Clock movement alone: fresh.
// P | another live Cheer after a paused preview or decision (R1589-4) | it stays pending in
//   | phase 3. The review ledger never changes the host's pause.
// Q | COMMIT acknowledgement lost | uncertain, NEVER unavailable or write_failed. After restart
//   | the journal answers the same key: repeated, or a free key if nothing was stored.
// R | failure after the first write, before COMMIT | everything rolls back: write_failed. An
//   | Accept then closes U1 with kind 0, and the same request may try again as U2.
// S | Accept with the Ready basis of A, nothing changed | applied, as U1. Main 82000, loss 3000,
//   | score 2500000, m1 then m2, as live. The pause stays. One claim, one linked decision.
// T | consent of another reviewer, verb or file, or a changed grant revision, pause reason or
//   | crossing | before the attempt: stale, nothing stored. After it: stale, U1 has kind 0.
// U | author USE or GRANT lost, or a blocker of H | held with the reason, before stale. Never a
//   | partial credit. Hard end reached, even unmatched: finished. J: unsupported.
// V | the process ends after the attempt's COMMIT or at any write of the work | U1 stays open,
//   | needs_resume. Head, balances, decision and claim are untouched.
// W | Resume of U1 with r1 | kind 1, no pass, no award. The old basis is stale, a new preview is
//   | Ready and a new Accept uses U2. The same Resume again: repeated, also beside an open U2.
//   | With r2, or for a unit that is not open: wrong_target.
// X | the generic Resume of the rule host for U1, also with an item built by hand | not_offered.
// Y | Accept of B, C and D | +1000. Debt 0, Main 2000 and back to the main countdown. No match:
//   | one empty pass with a claim. All 64 in order.
// Z | the Accept of S again, also after a restart or a later credit | repeated: the first
//   | decision, pair and effects, no write. Any other field of the request changed: conflict.
//   | A second Accept or Reject under another key: unavailable. The first one wins.
// A tip also verifies its payment registration or its hold as a repeated payment, its captured
// support, money and rates. Its review is pending after a pause or for a repeated payment, else
// not_required. A paused tip is one whose receipt met the pause, also when the pause has ended.
//
// The choices of an Accept (Settle, #1847). Only a tip needs any: `paused` after a pause at its
// receipt, `completion` for a confirmed payment under require_settlement_review whose refund
// coverage is unverified, `rate` for a tip held for missing_rate or valuation_unresolved. A given
// `completion` lifts that settlement blocker. A given `rate` lifts valuation if the verified rates
// in force, read once per check, give an exact value. Without such a pair or above the bounds of an
// exact value it stays. Damaged or unreadable rates are unavailable. `paused` lifts no blocker.
// After held, a missing `paused` or a choice that does not apply is unsupported.
// `manual` (#1967) is the other choice for the same two holds, never together with `rate`: one
// positive decimal in either direction, for this original alone. It reads and changes no table.
// A Reject has none, else unavailable before any read.
// The accepted completion is choice 1 of the contribution's settlement row, with decision_ref and
// the actor. The captured settlement of the receipt and the provider's report never change.
// Either rate choice selects intake revision 2 in SRO1. The linked chain plan remains revision 1. A
// manual choice binds the entered pair and spelling, the exact conversion and all existing consent
// facts. The manual evidence retains the decision, actor and reason of the authorized revision.
// Repeat checks the winning history before comparing the request, including the recovered rate
// choice.
// SRW1 and SRP1 do not hold the choices, because stored and bound facts fix them. A repeat derives
// them: the pause is byte 3 of the retained RI1 context, the completion is that settlement row, the
// rate is the selected intake revision 2 in SRO1, and its evidence tells which of the two it was.
//
// The recorded-rate choice binds the complete exact valuation and displayed conversion in addition
// to the existing consent facts. Only this applied decision has original and selected intake
// revisions 1 and 2 in SRO1. Its child changes only the valuation of revision 1 and adds the
// authorized audit. The linked chain plan remains revision 1 and includes the accepted review, any
// chosen completion and the actual requests. On repeat verify both intake revisions, audit,
// settlement, credit and root before deriving the choices and comparing the request.
// In the basis these are "SRV1", the framed ERV1 of the value, then currency, rate, value and
// sources of the Conversion, after everything that another Accept has. Its bytes stay as they were.
// For a rate entered by hand they are "SRM1", then resolution, entered from, entered to, spelling,
// target, and numerator and denominator of the effective rate and of the product.
//
// Scoped exception to rule-chain-state-v1 §6 for phase-3 reviewed first attempts only.
// Authorized audited Resume closes uncertainty by kind 1 WITHOUT a pass or award. Require a new
// preview and decision. Such an attempt is offered and closed only by this Resume for the named
// contribution, never by the generic one (1330.7). It must not become invisible: until R2 the
// preview of that contribution shows needs_resume, and the list of R2 must show it. Recovery of
// live contributions (phase 2, release units, rooted chains, other hosts) is unchanged.
// Never release to phase 2. Reject is final without credit. Only committed decisions reserve
// keys. Authorized exact retry reads the first result before stale checks.
//
// The DECISION (#1610) of a normal Reject is one owner transaction, in this order. An Accept
// makes the same steps 1 to 4 and then continues as described under ACCEPT.
// 1. A malformed or oversize request or a missing Reviewer is unavailable before any read.
// 2. admission, also for the installation's review keys. A denial ends here, before the pair
//    and the key are read, so an invalid pair looks like a valid one (R1589-3).
// 3. A used key: verify its record, check_stored (authorize, disclose), then compare all
//    canonical request bytes and the choices. Equal is repeated, else conflict. No estimate, no
//    write.
// 4. A free key: selection, one cut and the trial as in the preview, authorize, disclose, then
//    needs_resume, unsupported, held, the choices and last the basis (stale). Only a financial hold
//    or a repeated payment holds a Reject. Any other verified blocker permits it.
// 5. Patch the verified review, pending or not_required for a tip, to rejected. Store work, entry
// and cursor. These four changes
//    commit together and are the only ones. Phase 3, blockers and holds stay. No attempt,
//    pass, claim, effect, clock change, dispatch or job.
// Refusals and known rollbacks leave the key free. Answer rejected or applied only after a
// normally acknowledged COMMIT, and any answer without a write only after a normally
// acknowledged ROLLBACK. Every unknown transaction outcome is uncertain. uncertain and
// committed_unavailable stop further turns, previews and decisions until the restart.
//
// The ACCEPT (#1611 the attempt, #1619 the credit) has three transactions in one turn, without
// another turn or an automatic retry between them.
// 1. Check as in steps 1 to 4 of the decision, but every blocker holds an Accept. The order is
//    needs_resume, unsupported, finished, held, the choices (unsupported), stale. A refusal stores
//    nothing. No rate is read for a contribution that needs a Resume.
// 2. In the same transaction store one attempt of the chain "rule-intake:<receipt>": purpose 0,
//    anchor and occurrence equal the root, the receipt, unit "U" + the next number without
//    padding. COMMIT it before any work.
// 3. Work: repeat every check on the current state. Only this acknowledged attempt may be open,
//    as the last of a contiguous history. A match publishes exactly what this check computed, in
//    one COMMIT and this order: with `rate`, revision 2 of the intake plan. Review pending, or
//    not_required for a tip, to accepted, with `rate` in the same change also the resolution. The
//    accepted completion of a tip, if it needed one. Root capture, root and event. Chain
//    plan, operation, claim of the CID, effects, application 1, head and checkpoint. Custody
//    phase 3 to 4 and the unit with its pass. The milestones it reached, if any: a released group
//    without actions for each, the new prefix and its head (#1771,
//    sqlite-milestone-target-edits-v1 revision 3). Work, the entry linked to the operation, cursor.
//    The intake entry keeps phase 3, every pause reason stays.
//    The private attempt of the server program runs the same steps without this publication. Its
//    work always rolls back: write_failed. Only tests call it.
// 4. Only after a known rollback of the work: kind 0 for this unit, without a decision.
// The reply has the writer's report of the transaction that decided the answer: of the attempt
// if none was stored, else of the work, or of the closure if its own failure is the answer.
// Preview, decision, attempt and Resume all require that the contribution has no stored pass,
// and an attempt never stores the last number U4294967295. Otherwise unavailable. If that unit is
// already stored, it stays readable and closable.
// needs_resume at step 1 found an earlier attempt and stops nothing. If the attempt of this call
// stays open because its kind 0 is known to be missing, the answer is needs_resume too, and it
// stops like uncertain and committed_unavailable above, Resume included. Never infer a closure
// or adopt the attempt of an earlier call. An Accept that is not applied reserves no key.
// Nothing here wakes the clock: the caller reads the timer and the milestones again.
//
// RESUME (#1611). review_attempt reads the open unit of one pair, resume_review closes it.
// 1. A malformed or oversize request or a missing Reviewer is unavailable before any read.
// 2. check_resume admission: current sign-in and the explicit Resume permission, which the
//    review permission does not include. A denial ends here, before pair and attempts are read.
// 3. The original pair as for a preview, and its first attempts: U1 onwards without a gap, each
//    closed except possibly the last, no root, pass, operation, claim or terminal decision.
//    Otherwise unavailable. Never repaired. Damaged attempts that all name this receipt no longer
//    stop the start of the rule host, which does not read them.
// 4. check_resume authorize and disclose for the pair, the decision and the asked unit. If no
//    such unit is stored, for the last one, empty when there is none.
// 5. Closed by kind 1 with this decision: repeated, without a write. The last unit and open:
//    kind 1 with decision_ref, resumed after a normally acknowledged COMMIT. Else wrong_target.
//    A lookup answers open or wrong_target.
// The rule host keeps the principal in its decision audit after that COMMIT, in memory only
// (#1112). A known rollback leaves the attempt open: write_failed. Transaction outcomes and the
// stop are those of the decision.
//
// Every text of a decision (Accept and Reject) or a Resume is complete valid UTF-8, checked before
// it is copied or read: references 1 to 4096 bytes, work_ref 1 to 226, a nonempty reason within
// the entry below.
//
// The record uses the #197 review tables (contribution-review-writer-v1) without its
// dispatcher: one normal entry, u32 length + bytes per field, big-endian integers.
// Key: installation, scope "review", ref "reviewed-credit:" + work_ref (1 to 226 bytes).
// SRW1: installation, scope, ref, u8 principal kind, principal, actor, u32 1, then u64 cid,
//   u64 receipt, u8 verb, "SRP1" + basis as one field, the empty normal options (10 zero
//   bytes), decision_ref, reason. Up to the count at most 4096 bytes, the entry at most 61440.
//   Never the proof.
// SRO1: u8 status, decision_ref, original plan ref, u64 1, u64 1 (2 for an Accept with either rate
//   choice), current head token, u64 cid,
//   u64 receipt, u8 0 (bundle), u32 n and u8 core blockers without the review ones, u8 0
//   (timer), u32 n and active ordinary holds (hold, version), u32 0 (closed), u8 0 (created).
// Rejected is status/kind 2/2 without an application link. Applied is 1/1 with a unique link to
// the operation of its unit, whose scope is the installation. Its SRO1 has u8 1, that scope and
// ref as the bundle, the head token before the work, no blockers and no holds.
// The reader is bounded and never repairs. unavailable: wrong framing, count, cursor, pair,
// actor, decision, plan, status, kind or link, or another terminal decision. For Rejected also a
// claim, operation or pass of the pair, or a contribution that is not rejected, unapplied and in
// phase 3. For Applied unless the contribution is accepted, applied and in phase 4, and exactly
// this claim, operation, chain plan revision 1, audit, root, capture, event, attempt and unit
// exist, with a pass that decodes to the stored effects, and the unit has no closure. For a tip
// also unless its settlement was accepted by the file or by exactly this decision and actor, and
// unless the credited state is that of the original plan revision 1 with only this review and
// choice added: a repeated Accept compares both. With a rate choice that state also has the value
// of the audited revision 2, which agrees with the chain plan, the contribution and the root: with
// its rates, or with its mark for a value entered by hand.
// SQLite copies no cell above its limit. The effects
// come from this history, never from a new check or today's totals. No product data uses this
// format until R2 opens a route. Until then it may still change.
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
// reasons, lifecycle, configurations, rights, rule outcomes, requests, debt, balances, score and
// crossings. With Settle::rate or Settle::manual also the exact value and what the owner sees of
// it. Exclude clock-only movement, absolute Main after, tokens, observations and timestamps.
// Passing time alone, including entry into Grace, cannot change consent. Recompute the Main
// addition and cap loss at the deciding check. A correction of the main time alone does not either.
using Basis = std::array<std::uint8_t, 32>;
// #1967: one rate as the owner entered it, a positive decimal in its original spelling. Units of
// the server file currency for one unit of the listed one, or the other way round if `inverse`.
struct Entered {
    bool inverse{};
    std::string decimal;
    bool operator==(const Entered &) const = default;
};
// The choices of the owner for the Accept of a tip.
struct Settle {
    bool paused{}, completion{}, rate{}; // rate: at the recorded rate in force now (#1576)
    std::optional<Entered> manual{};     // Never together with `rate`.
    bool operator==(const Settle &) const = default;
};
struct Request {
    ApplicationPrincipalBinding account;
    Selector subject;
    Intent intent;
    std::optional<Basis> previous{};
    Settle settle{};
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
// #1576: what the owner sees of a value at the chosen rate. Whole decimal digits, no rounding.
struct Fraction {
    std::string numerator, denominator;
};
struct RateSource {
    enum class Kind { fetched, pinned, temporary } kind;
    std::string provider_ref, day; // Empty if unknown, as always for the owner's own rate.
    bool operator==(const RateSource &) const = default;
};
struct Conversion {
    std::string currency; // of the server file
    Fraction rate, value;
    std::vector<RateSource> sources{}; // From the tip to the file currency, each once.
    std::optional<Entered> manual{};   // Instead of sources, for a rate entered by hand.
};
struct Preview {
    Status status{Status::inert};
    std::optional<Details> details{};
    std::optional<Basis> basis{};           // Ready only. Refusals precede stale comparison.
    std::optional<Conversion> conversion{}; // Only a ready Accept with a rate choice.
};

// The actor is account.principal_ref. No caller supplies another one, a grant or a stored proof.
struct DecisionRequest {
    ApplicationPrincipalBinding account;
    Selector subject;
    Intent intent;
    Basis basis; // Of the Ready preview the reviewer consented to.
    std::string work_ref, decision_ref, reason;
    Settle settle{};
};
struct StoredDecision {
    Selector subject;
    Intent intent;
    std::string actor, decision_ref, reason;
    std::vector<ApplicationEffect> effects; // Actually credited. Empty for Reject or no match.
};
enum class DecisionStatus {
    inert,
    applied,  // this call committed the first credit
    rejected, // this call committed the first decision
    repeated, // exact repeat of a stored decision
    conflict, // the key belongs to a different stored request
    stale,
    held,
    finished, // Accept only
    needs_resume,
    unsupported,
    denied,
    unavailable,
    write_failed,         // consent matched, known rollback, key free
    uncertain,            // unknown COMMIT or ROLLBACK
    committed_unavailable // known COMMIT, abnormal completion
};
struct DecisionReply {
    DecisionStatus status{DecisionStatus::inert};
    std::optional<StoredDecision> stored{}; // applied, rejected and repeated only
    std::optional<Details> details{};       // stale, held and finished only
    TransactionOutcome transaction{};       // the writer's own report
    WorkError error{};
};

// The account is also the audited principal. The unit is the one that review_attempt answered.
struct ResumeRequest {
    ApplicationPrincipalBinding account;
    Selector subject;
    std::string unit, decision_ref;
};
struct AttemptFacts {
    Selector subject;
    std::string unit;
    std::string decision_ref; // Empty for a lookup.
};
// None of these is a decision about the contribution.
enum class ResumeStatus {
    inert,
    open,         // lookup: this unit is open
    resumed,      // this call closed the unit
    repeated,     // exact repeat of a stored Resume
    wrong_target, // authorized, but this unit is not open or has another decision
    denied,
    unavailable,
    write_failed, // known rollback, still open
    uncertain,
    committed_unavailable
};
struct ResumeReply {
    ResumeStatus status{ResumeStatus::inert};
    std::optional<AttemptFacts> attempt{}; // open, resumed and repeated only
    TransactionOutcome transaction{};
    WorkError error{};
};

// Trusted server adapter only. Read on the borrowed session, never retain proof or session.
// admission checks current sign-in, explicit review permission and the scope over this
// installation's review keys before protected reads and before a key conflict is disclosed.
// authorize checks this verb, canonical subject, targets and prospective quantities.
// disclose checks visibility of every returned fact. Require a stable, nonempty authority
// revision across all three checks. Denied and unavailable return neither details nor basis.
// check_stored makes the authorize and disclose checks of a used key on the verified record,
// with its own subject and actual effects, never on the new request.
// check_resume makes all three checks of a Resume or its lookup, under the separate Resume
// permission. Its facts are absent at admission.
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
    virtual Decision check_stored(const SqliteWorkSession &, Check,
                                  const ApplicationPrincipalBinding &, const SessionLookupRequest &,
                                  const StoredDecision &) = 0;
    virtual Decision check_resume(const SqliteWorkSession &, Check,
                                  const ApplicationPrincipalBinding &, const SessionLookupRequest &,
                                  const AttemptFacts *) = 0;
};
} // namespace subathon::server::reviewed_credit
