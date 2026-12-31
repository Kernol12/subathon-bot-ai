// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <subathon/core/rate_snapshot.hpp>
#include <subathon/core/rule_chain.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <subathon/server/sqlite_migration_manifest.hpp>
#include <subathon/server/sqlite_writer.hpp>
#include <vector>

namespace subathon::server {
namespace program {
class RulePorts;
}
// Gate #944 (API-036 r5 rule 6): the RCF1 configuration document limit, derived in
// code and never a literal. Defined by API-036 in arrival_rule_configuration.cpp.
[[nodiscard]] qsizetype rule_configuration_document_limit() noexcept; // As #944 r5.
} // namespace subathon::server

// RULES-007 (#776) and RULES-008 (#1026): durable rule-chain state and host recovery. Contract
// docs/contracts/rule-chain-state-v1.md with corrections [1]-[62] (PR #938), 776.33-776.36 and
// [63]-[69] (rule-chain-state-v1-corrections.md). The host composes this owner on its single
// writer (API-009 #294).
namespace subathon::server::rule_chain_state {
namespace chain = core::rule_chain;

enum class ChainRefusal {
    none,
    not_implemented, // Tests-stage stubs only.
    conflict,
    resource_limit,
    history_unavailable,
    capacity_hold,
    unavailable,
    unsupported_version,
    invalid_manifest,
    not_offered,
};

// Compiled host profile and notice ceilings (776.5, 776.33-776.43). _configurations
// stores the receipt's RCF1 bytes, capped at rule_configuration_document_limit() (944.9).
// The captures bound is S + F*E + 2048*4100 (S = 262144, the captured input's string
// budget; F = 46, fixed by #944 r5 rule 7 and 944.10, 776.41). Each notice ceiling
// gives one audited notice when usage exceeds it, and enforces nothing (§4).
inline constexpr std::size_t capture_bound = 262144 + 46 * 4096 + 2048 * 4100;
struct ChainStoreLimits {
    chain::ChainProfile profile{{64, 1024}, 64, 65600, std::size_t{1} << 29};
    std::uint32_t held_pending_events = 65600;     // Notice only.
    std::size_t held_bytes = std::size_t{1} << 27; // Durable bytes; notice only.
    std::uint32_t closure_rows = 32;               // Per chain; notice only.
    std::size_t configuration_bytes = std::size_t(rule_configuration_document_limit());
    std::size_t capture_bytes = capture_bound;
    std::size_t pass_bytes = std::size_t{1} << 29; // pass_document; equals owned_bytes.
};

// One enum per table, so "kind 0" never needs its table named (C776-3).
enum class ClosureKind { rolled_back = 0, resumed = 1, abandoned = 2 };
enum class EndKind { operator_end = 0, capture_limit = 1 };
enum class CancellationKind { applied = 0, pending = 1, voided = 2 };
enum class OccurrenceDisposition { admitted = 0, skipped = 1, cutoff = 2, retained_policy = 3 };

// ---- Ports owned elsewhere. Tests supply test-only fakes. ----

// #943: guarded successor advance from the exactly authenticated predecessor head.
class SuccessorCatalogPort {
  public:
    virtual ~SuccessorCatalogPort() = default;
    [[nodiscard]] virtual ChainRefusal advance(SqliteWriter &, const MigrationStep &vn) = 0;
};

// Receipt intake plus #944: pending intakes and the arrival-time configuration.
struct Arrival {
    core::ReceiptId receipt;
    std::string root_ref;
    std::string normalized_occurrence;
    core::RuleTriggerKind kind;
    std::vector<core::RuleCapturedFact> facts;
    // The root's arrival-time modifier context, decoded by its owner (MODIFIER-005).
    std::vector<std::string> context_modifiers = {};
    // #1577, #1957: a converted StreamElements root, or one in the file currency that froze rates
    // for a comparison, supplies those of its receipt, also on each reopen. Other roots leave this
    // empty, and a child takes none. For a reviewed rate resolution only, the root takes the table
    // verified at confirmation. Publication must verify the held receipt against intake revision 1
    // and the confirmed child against revision 2 before credit. Children take no rates. A rate
    // entered by hand (#1967) is no table and leaves this empty.
    std::optional<core::EffectiveRateSnapshot> arrival_rates = {};
};
struct RootCapture {
    core::RuleConfiguration configuration;
    std::vector<std::string> authors;
};
// #944 r5 rule 5: missing_receipt maps to history_unavailable. A stored document that
// fails to read (invalid_stored_data) is thrown by the resolver and is not a C27 hold.
enum class Resolution { resolved, none_resolves, missing_receipt, not_implemented };
struct Resolved {
    Resolution status;
    std::optional<RootCapture> capture; // Present only when resolved.
};
// Every call only reads, on the host's session, and never ends it: no commit, rollback or
// cleanup (C776A-1, V776A-1, [66]). The host owns that session's end.
class ArrivalPort {
  public:
    virtual ~ArrivalPort() = default;
    // Intakes their owner has not ended. It may list one whose first unit already
    // committed; RULES-007 applies the §6 VerifiedNew rule to each.
    [[nodiscard]] virtual std::vector<Arrival> pending(const SqliteWorkSession &) = 0;
    [[nodiscard]] virtual Resolved resolve(const SqliteWorkSession &, core::ReceiptId) = 0;
    // The configuration in force at a child or release-unit admission ([16], [53]).
    [[nodiscard]] virtual std::optional<RootCapture> in_force(const SqliteWorkSession &) = 0;
};

// Application owners: apply one non-named action inside the unit's transaction,
// and report the modifier context at the authoritative cut of the turn [53].
struct ActionRequest {
    chain::EventBinding event;
    core::RuleActionKey key;
    core::RuleActionPayload payload;
    std::vector<std::string> context_modifiers; // The event receipt's retained context.
};
// [78] (1026.14): one of the owner's jobs still `queued`, with the chain and the committed unit
// that queued it.
struct UndispatchedJob {
    chain::ChainKey chain;
    std::string unit;
    std::string job_ref;
};
// #1121: the application effects of one unit's accepted actions. The host folds them into the
// unit's own operation (§5 step 3: "with the operation, effects and jobs"): the plan's
// requested_effects and the bundle's effects, transitions, advanced_before and after. Empty
// `requests` means the unit's operation has no effect; it still carries the cut when
// base_token is set (#1336).
struct UnitEffects {
    std::string base_token;                   // The head token the owner started from.
    ApplicationStateSnapshot advanced_before; // That head, advanced to the unit's cut.
    std::string advance_explanation;
    std::vector<core::RequestedEffect> requests; // Plan positions 1..N, in accepted order.
    std::vector<ApplicationEffect> effects;      // request_ordinal 1..N, same order.
    std::vector<core::TimerTransition> transitions;
    ApplicationStateSnapshot after; // Its token is set by the host.
    bool hold = false;              // #1336: the owner cannot give this unit's cut.
};
// Host (rule_chain_host.cpp write_operation):
// - hold: the unit rolls back as an owner numeric_hold does (advisor 1121.2): one automatic
//   retry, then automatic_attempts_stopped (cause writer_rollback), released by Resume.
// - base_token non-empty (a cut): base_token must equal the head it reads (else conflict); the
//   plan revision carries the requests (possibly none); the bundle carries advanced_before,
//   advance_explanation, effects, transitions and after. advanced_before keeps the head's
//   token when advance_explanation is empty, and is staged as token
//   "rule-chain.advanced:" + operation otherwise (application-service-api-v1.md l.575). after's
//   token is "rule-chain.state:" + operation; its envelope is the owner's, unchanged.
// - otherwise the operation is written as before #1121: advanced_before and after are the head,
//   after with token "rule-chain.state:" + operation and the head's envelope.
class ActionOwner {
  public:
    virtual ~ActionOwner() = default;
    [[nodiscard]] virtual core::RuleOwnerResult apply(const SqliteWorkSession &,
                                                      const ActionRequest &) = 0;
    [[nodiscard]] virtual std::vector<std::string> modifiers(const SqliteWorkSession &) = 0;
    // Outbound dispatch of a committed job; held under a restore marker [29]. [78] (1026.14): the
    // owner's jobs are delivery-store jobs, and dispatch makes the owner's exactly-once claim
    // (queued -> sending by expected revision, as dispatch_delivery_job). A job already claimed
    // is never dispatched again.
    virtual void dispatch(const std::string &job_ref) = 0;
    // [78] (1026.14): the recovery read. The owner's jobs still `queued`, in committed order;
    // `sending` and `outcome_unknown` jobs are not among them (they stay on recover()). nullopt
    // means the owner cannot answer: dispatch is held and listed in review(), never read as
    // "nothing to dispatch". The default answers nullopt.
    [[nodiscard]] virtual std::optional<std::vector<UndispatchedJob>>
    undispatched(const SqliteWorkSession &) {
        return std::nullopt;
    }
    // Owner-side checks of one bound action ([69], 1026.5), wired unchanged into the core's
    // RuleActionChecks and run before submission, after the author's authority. The execution
    // gate is the independent sender or execution-subject gate. An owner that does not answer
    // keeps these defaults, the core's own values for a missing check (1026.6): execution
    // unavailable, capability unavailable, and no target check unless checks_target() is true,
    // so the core gives unresolved_input; valid_target is consulted only then.
    [[nodiscard]] virtual core::RuleGate execution(const core::RuleBoundAction &,
                                                   std::string_view /*snapshot*/) {
        return core::RuleGate::unavailable;
    }
    [[nodiscard]] virtual bool checks_target() const { return false; }
    [[nodiscard]] virtual bool valid_target(const core::RuleBoundAction &) { return false; }
    [[nodiscard]] virtual core::RuleCapability capability(const core::RuleBoundAction &) {
        return core::RuleCapability::unavailable;
    }
    // #1121: called by the host at the start of every unit's work, before any apply(). The owner
    // drops whatever an earlier unit or attempt left; nothing carries across units.
    virtual void begin_unit(const SqliteWorkSession &) {}
    // #1783: whether a pause caused this unit's numeric_hold. The host asks inside the unit's work,
    // directly after a failed pass.
    [[nodiscard]] virtual bool paused_hold() const { return false; }
    // #1121: called by the host in write_operation, in the same work, after the last apply().
    // The default answers no effect.
    [[nodiscard]] virtual UnitEffects unit_effects(const SqliteWorkSession &) { return {}; }
};

// Milestone owners (#867 groups, MILE-07 reset): groups a source unit staged and
// their current decision state (milestone_group_decisions.cpp:88-114).
enum class GroupState { pending, released, skip, review, defer, stopped, reset };
struct StagedGroup {
    std::string occurrence_ref;
    std::string milestone_ref;
    std::uint32_t queue_order;
};
class MilestonePort {
  public:
    virtual ~MilestonePort() = default;
    // Stages the groups of `source`'s committed pass under its unit's own operation. The host
    // calls it inside the unit's transaction only after that operation and the `_units` row
    // exist (1026.12 Q1026-GRP, T1026b1-9); the host reads groups back only through staged().
    [[nodiscard]] virtual std::vector<StagedGroup> stage(const SqliteWorkSession &,
                                                         const chain::EventBinding &source) = 0;
    [[nodiscard]] virtual std::optional<GroupState> state(const SqliteWorkSession &,
                                                          const std::string &occurrence) = 0;
    // The groups a source unit staged, read from the group owner by that unit's operation, in
    // queue order (advisor 1026.12, Q1026-GRP). nullopt means the owner cannot answer: the chain
    // is held, never treated as having no groups. The default answers nullopt (fail closed).
    [[nodiscard]] virtual std::optional<std::vector<StagedGroup>>
    staged(const SqliteWorkSession &, const std::string & /*operation_scope*/,
           const std::string & /*operation_ref*/) {
        return std::nullopt;
    }
    // #1622: the roots of this installation that the owner does not certify, from one read on this
    // session. The owner certifies a root when every group of its event_pass units is one that
    // staged() would return and has an occurrence row with that source unit and occurrence_ref.
    // Every other root is in the answer, in any order, except those that an operator ended (`_ends`
    // kind 0): they need no groups (§6 step 3). An empty answer certifies all the remaining ones.
    // nullopt means the owner cannot tell: each chain is then read as without this method. It only
    // selects which chains a listing reads. Reading the groups of one unit still uses staged(),
    // also for a certified root. The default answers nullopt.
    [[nodiscard]] virtual std::optional<std::vector<std::string>>
    uncertified_roots(const SqliteWorkSession &, const std::string & /*installation_ref*/) {
        return std::nullopt;
    }
};

// ---- Durable read-back (Recovery review projection and tests). ----

struct UnitRow {
    std::string unit;
    std::uint32_t sequence;
    chain::UnitPurpose purpose;
    std::string anchor;
    core::ReceiptId receipt;
    std::string operation_ref;
    std::optional<core::RuleCommittedPass> pass; // Decoded pass_document (purpose 0).
};
struct AttemptRow {
    std::string unit;
    std::string anchor;
    std::optional<core::ReceiptId> receipt;
};
struct ClosureRow {
    std::string unit;
    ClosureKind kind;
    std::optional<std::string> decision;
};
struct EndRow {
    EndKind kind;
    std::optional<std::string> decision;
};
struct CancellationRow {
    std::string event;
    CancellationKind kind;
    std::optional<std::string> unit;
};
struct OccurrenceRow {
    chain::MilestoneOccurrence occurrence;
    OccurrenceDisposition disposition;
    std::optional<std::string> event;
};
struct EventRow {
    chain::AdmittedEvent event;
    core::ReceiptId receipt;
    std::vector<std::string> context_modifiers;
};
struct ChainRows {
    chain::ChainKey key;
    // Both come from the roots row and its root capture. A first unit without a roots row has
    // neither: they are then value-initialized and carry no meaning; read them only when
    // events is non-empty (R1026b1-6).
    chain::ChainProfile admitted_profile;
    core::RuleGenerationLimits limits;
    std::vector<EventRow> events; // Ordinal order.
    std::vector<UnitRow> units;   // Sequence order.
    std::vector<AttemptRow> attempts;
    std::vector<ClosureRow> closures;
    std::vector<EndRow> ends;
    std::vector<CancellationRow> cancellations;
    std::vector<OccurrenceRow> occurrences;
    std::optional<chain::Cutoff> cutoff;
    bool terminal = false;
};

enum class HoldReason {
    open_attempt,
    restore_marker,
    first_unit,
    no_root_capture,
    pending_cancellation,
    // [75] (1026.13 Q1026-HOLD): a conflict, a repeated writer rollback (I1026-RB) or an
    // unavailable owner stopped automatic attempts. Resume releases exactly one further attempt.
    automatic_attempts_stopped,
    // [76], [81]: the chain cannot be opened from its rows: its history does not read (C5), a
    // document is over its bound, or the core refuses it (capacity); listed per chain, with
    // HeldItem::load carrying load()'s answer (T1026b2-F5).
    history_unavailable,
    // [78] (1026.14): ActionOwner::undispatched could not answer, so dispatch is held. No chain,
    // no offers.
    dispatch_unavailable,
    // [84] (1026.24, 1026.28): the chain's rows read and nothing stopped, but
    // MilestonePort::staged() is unavailable (a typed nullopt) and blocks the chain's next work.
    // Listed only while that is the cause; offers end_chain only (a roots row and raw refs, as
    // [76]), never Resume.
    groups_unavailable
};
enum class Offer { resume, end_chain, apply_reset_cancellation };
// [80] (1026.17 Q1026-REL): why a unit's or first unit's automatic attempts stopped.
enum class StopCause {
    conflict,           // A core or owner conflict (§5 step 2, C17).
    writer_rollback,    // The same unit rolled back by the writer twice (I1026-RB).
    begin_unavailable,  // The core could not begin pending work (R1026b1-1).
    groups_unavailable, // The group owner could not answer inside a release unit (1026.12).
};
struct HeldItem {
    // Absent for a first unit without a roots row, and for dispatch_unavailable ([78]), whose
    // hold belongs to the owner's recovery read, not to a chain (T1026b2-W2).
    std::optional<chain::ChainKey> chain;
    std::optional<core::ReceiptId> receipt;
    HoldReason reason;
    std::vector<Offer> offers; // In Offer declaration order.
    std::string attempt_unit;
    std::vector<std::string> pending_events; // Held pending work by ordinal (§6 step 2).
    // [80]: for automatic_attempts_stopped, the cause of the stop.
    std::optional<StopCause> cause;
    // [81] (R1026b2-2): for history_unavailable, what load() answers for the chain
    // (history_unavailable, resource_limit or capacity_hold; unavailable when its rows do not
    // read at all, T1026b2-F6); `none` otherwise.
    ChainRefusal load = ChainRefusal::none;
};
enum class NoticeKind { cutoff, held_work_ceiling, closure_ceiling };
struct Notice {
    NoticeKind kind;
    std::optional<chain::ChainKey> chain;
    std::uint32_t ordinal = 0;
};
enum class AuditKind { cutoff, conflict, capture_limit, decision, late_replay, reset_cancellation };
struct Audit {
    AuditKind kind;
    std::optional<chain::ChainKey> chain;
    std::string ref;
    // [77] (1026.13 Q1026-PERM): a decision audit's Decision.principal. Memory-only until #1112
    // (I1026-AUD): a decision audit derived from rows after a restart has none.
    std::optional<std::string> principal;
    // [80] (1026.17 Q1026-REL): for the release of stopped automatic attempts, the stop's cause.
    std::optional<StopCause> cause;
    // [84] (1026.24, 1026.25): for an End chain decision, the HoldReason review() listed the chain
    // under at decision time; nullopt when review() listed no item for it.
    std::optional<HoldReason> reason;
};

struct Decision {
    std::string decision_ref;
    std::string principal;
};
struct ResetDecision {
    std::vector<std::string> milestones;
    std::string reset_ref;
    Decision decision;
    bool authorize_replay = false;
};

enum class TurnOutcome { idle, committed, rolled_back, conflict, held, stopped };
struct Turn {
    TurnOutcome outcome;
    std::optional<chain::ChainKey> chain;
    std::string anchor;
    chain::UnitPurpose purpose = chain::UnitPurpose::event_pass;
    bool reconciled = false; // Whether reconcile_unit was called (§5 step 4).
};

// The rule author's delegated automation authority (spec l.369-371, [69] I1026-AUTH): the facts
// for one bound action, read on the unit's session. An empty answer, or no port, gives
// authority_unavailable at that action's position; the host never supplies or widens facts.
// The production port is PermissionGraphRuleAuthority (rule_action_authority.hpp, #1113); until
// the server program composes it (#1306), production has no port.
class AuthorityPort {
  public:
    virtual ~AuthorityPort() = default;
    [[nodiscard]] virtual std::optional<core::RuleActionAuthorityFacts>
    facts(const SqliteWorkSession &, std::string_view author, const core::PermissionRequest &) = 0;
};

// A prepared reviewed first unit. Unless first_finished() says otherwise, it ends as rolled back.
struct FirstCredit;
// Result of preparing a reviewed first unit. No admission or attempt.
struct FirstTrial {
    enum class Result { unavailable, needs_resume, capacity, numeric, unsupported, prepared };
    Result result{Result::unavailable};
    bool recovery{};
    std::string last_resume;
    std::vector<std::string> snapshots;
    core::RuleStagedPass pass;
    std::uint32_t attempt{};             // Its number, "U" + this. Prepared only.
    std::shared_ptr<FirstCredit> credit; // Prepared with the caller's own attempt only.
};
// The verified first attempts of a receipt without a chain: U1 to U<count>, all closed except
// possibly the last (#1611).
struct FirstAttempts {
    std::uint32_t count{};
    bool open{};
    std::string last_resume;
};
// Why the server stopped the first automatic credit of a receipt without one (#1986).
enum class FirstStop {
    no_root_capture,
    capacity,
    conflict,
    begin_unavailable,
    paused,
    writer_rollback
};
struct HostPorts {
    ArrivalPort &arrivals;
    ActionOwner &actions;
    MilestonePort &milestones;
    AuthorityPort *authority = nullptr; // Absent: every rule action is authority_unavailable.
};

namespace testing {
class ChainStoreAccess;
}

// Composes the core chain, the vN repository and the ports on one writer. All
// calls run on the writer's owner thread, one queue turn at a time.
class RuleChainHost {
  public:
    RuleChainHost(SqliteWriter &, std::string installation_ref, HostPorts, ChainStoreLimits = {});
    ~RuleChainHost();
    RuleChainHost(const RuleChainHost &) = delete;
    RuleChainHost &operator=(const RuleChainHost &) = delete;

    // §3.4: the vN step through the shared successor mechanism (C15).
    [[nodiscard]] ChainRefusal advance(SuccessorCatalogPort &);
    // §6 on one read-only session that is rolled back: step 1 (unsupported_version unless the
    // head is in [65]'s set {RULES-007, v26, v27, v28, v29, v30, v31, v32, v33, v34, v35, v36,
    // v37, v38}, last), step 2 (an uncleared restore marker holds generation and dispatch) and step
    // 3 (open the non-terminal chains with runnable work). Stored chain state is never a cause of
    // `unavailable` ([66]): it means only that startup did not complete, and no turn may run.
    // start() reads no ArrivalPort. It runs once per host: after a completed start, it returns
    // `unavailable` and changes nothing; only a restart (a new host) clears the stopped latch and
    // the holds (R1026b1-8).
    [[nodiscard]] ChainRefusal start();
    // One authoritative queue turn: a pending intake's first unit, a release
    // unit or an event pass in restart order (§6), or idle. Until start() has completed it runs
    // no turn and returns `stopped` ([66]).
    [[nodiscard]] Turn step();

    [[nodiscard]] chain::OwnerSelection select(core::ReceiptId) const;
    // Rows of a chain, including attempts and closures of a first unit without a roots row.
    [[nodiscard]] std::optional<ChainRows> rows(const chain::ChainKey &) const;
    // Preflighted read of one chain into the core (§4 Reads): none when it opens.
    [[nodiscard]] ChainRefusal load(const chain::ChainKey &) const;
    // Lists open chains without reading storage. A successful work selection removes chains it
    // proves complete. Use load() for a chain start() skipped as unreadable.
    [[nodiscard]] std::vector<chain::ChainKey> open_chains() const;
    // Recovery review, notices and audits (§4, §6). [73] (1026.10, 1026.13 Q1026-N): each
    // returns nullopt when its read fails, never a non-authoritative empty list. review() lists
    // the held work per chain or first unit; a chain whose history does not read is its own
    // history_unavailable item ([76]), so review() is nullopt only when the listing read fails.
    [[nodiscard]] std::optional<std::vector<HeldItem>> review() const;
    [[nodiscard]] std::optional<std::vector<Notice>> notices() const;
    [[nodiscard]] std::optional<std::vector<Audit>> audits() const;
    // Core view of one chain for duplicate and capacity checks (C38b, C40), on a scratch core
    // opened from the chain's rows; the live chain and the store are untouched. Mapping
    // (R1026b1-4): a chain that does not read is history_unavailable, or capacity_hold when its
    // scratch open is a capacity hold (as load()); an event not in the history is not_admitted;
    // a begin_event refusal is returned unchanged. [74] (1026.12 Q1026-BD): an event that could
    // begin is nullopt.
    [[nodiscard]] std::optional<chain::BeginDisposition>
    begin_disposition(const chain::ChainKey &, const std::string &event) const;

    // Permissioned, audited operator decisions (§6, [21], [40], [43], [60]). [77] (1026.13
    // Q1026-PERM), as milestone_group_decisions.hpp:8-9: the authoritative caller checks the
    // operator's current permission before calling (#294); a Decision confers no authority. The
    // host stores decision_ref durably and keeps the principal in the decision audit.
    // [79] (1026.17 Q1026-RES): resume names the held item, as review() lists it: its chain key,
    // or for a first unit without a roots row its receipt, and its attempt_unit. An item that
    // does not match a held one is not_offered; it never resolves to another chain.
    [[nodiscard]] ChainRefusal resume(const HeldItem &, const Decision &);
    [[nodiscard]] ChainRefusal end_chains(std::span<const chain::ChainKey>, const Decision &);
    [[nodiscard]] ChainRefusal apply_reset_cancellation(const chain::ChainKey &,
                                                        const std::string &event, const Decision &);
    [[nodiscard]] ChainRefusal clear_marker(const std::string &marker_ref, const Decision &);
    // The owner reports capacity: one 153B retry per held chain (C18).
    void capacity_reported();

    // Rows the restore and reset owners write through this repository.
    [[nodiscard]] ChainRefusal record_marker(const std::string &marker_ref);
    [[nodiscard]] ChainRefusal record_reset(const ResetDecision &);
    [[nodiscard]] ChainRefusal record_replay(const std::string &milestone,
                                             const std::string &reset_ref, const Decision &);

  private:
    friend class program::RulePorts;
    // #1783 (§4): the intake first units whose stop a pause caused, in this host's memory only.
    // release_paused() gives each one further attempt, in receipt order. The caller has an unpaused
    // cut. It is no operator decision and writes nothing.
    [[nodiscard]] bool has_paused() const;
    void release_paused();
    // `own` is the number of the caller's acknowledged attempt, which must be the open last one.
    // Without it any open attempt is needs_resume. `by_hand` is the one conversion of the root that
    // the owner entered (#1967), instead of arrival rates.
    FirstTrial trial(const SqliteWorkSession &, const Arrival &, const RootCapture &, ActionOwner &,
                     std::uint32_t own = 0,
                     const core::RuleExplicitValuation *by_hand = nullptr) const;
    // Empty for a rooted, credited or stopped receipt and for rows outside the format.
    std::optional<FirstAttempts> first_attempts(const SqliteWorkSession &, const Arrival &) const;
    // Started, and not stopped until a restart.
    [[nodiscard]] bool running() const;
    // The known stop of an automatic original, only for the owner's list (#1986). It proves the
    // history as first_attempts() does, also of a stopped receipt. Empty with an open attempt or
    // without a stop. Throws on an unproved history or cause. Changes nothing.
    [[nodiscard]] std::optional<FirstStop> first_stop(const SqliteWorkSession &,
                                                      const Arrival &) const;
    // The rows of a prepared unit in the transaction of its trial, from the actions of that trial.
    // The contribution is accepted. Any throw rolls the whole work back.
    void publish_first(const SqliteWorkSession &, const FirstCredit &, ActionOwner &) const;
    // #1576: the same for a tip that this work has valued. `child` is the confirmed revision 2 of
    // its plan, stored before this call. Either rate choice selects intake revision 2 in SRO1. The
    // linked chain plan remains revision 1. A value entered by hand (#1967) must be exactly the one
    // of the trial.
    void publish_valued(const SqliteWorkSession &, const FirstCredit &, ActionOwner &,
                        const core::CapturedPlanRevision &child) const;
    // Once, with the writer's report of that transaction. An unknown outcome finishes nothing.
    // True only for a finished unit. A committed one that cannot finish stops the host.
    [[nodiscard]] bool first_finished(FirstCredit &, TransactionOutcome);
    void publish(const SqliteWorkSession &, const FirstCredit &, ActionOwner &,
                 const core::CapturedPlanRevision *child) const;
    // load() in the caller's transaction, as if no other chain were open. It does not read attempts
    // and closures: the caller has verified them with find_record in the same transaction.
    [[nodiscard]] ChainRefusal stored_answer(const SqliteWorkSession &,
                                             const chain::ChainKey &) const;
    // Only after the acknowledged COMMIT of a reviewed attempt's closure. `closures` is the
    // chain's row count in that transaction. The decision is that of a Resume.
    void first_closed(const chain::ChainKey &, std::uint32_t closures,
                      const Decision *resume = nullptr);
    struct State;
    std::unique_ptr<State> state_;
    friend class testing::ChainStoreAccess; // Acceptance-only seam (testing/).
};

} // namespace subathon::server::rule_chain_state
