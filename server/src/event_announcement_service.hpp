// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #832 contract stage C3 (advisor 832.55, 832.57): declarations of the durable management
// service and its storage port. Each item names existing contract text and adds no behaviour,
// order or outcome. Under docs/contracts at main bd8bea3c: C0 is
// event-announcement-management-v1.md, C1 event-announcement-storage-v1.md, C1x its
// -examples.md and C2 event-announcement-storage-sql-v1.md. "Side" is the #294 boundary of
// C0 832.3 and 832.4 (l.191–210): "#832" is owned here; "#294 input" is supplied by #294 or
// the catalog, synthetic or fake in tests.

#include "event_announcement_producer.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace subathon::server::event_announcement_owner {

// The seven durable result kinds. Side #832 (C1 l.14–16).
enum class DurableManagementOutcome {
    applied,       // C1 l.107, l.152–153; C0 l.157
    replay,        // C1 l.107, l.116–117 (S4); C1x E01
    stale,         // C1 l.101–103 (S3 step 6); C0 l.158
    denied,        // the component's refused: C1 l.81, l.96, l.119; C0 l.253, l.259, l.262
    invalid_input, // the component's refused: C1 l.86–87; C0 l.159, l.277–278
    conflict,      // C1 l.98; C0 l.216
    // C1 l.75, l.79, l.82, l.89, l.93, l.97, l.99–100, l.103, l.156, l.162, l.168, l.184
    unavailable
};

// The reply of one durable command. Side #832.
struct DurableManagementResult {
    DurableManagementOutcome outcome;
    // applied and replay only: the retained result bytes L1 holds (C1 l.38, l.116, l.152–153;
    // C2 l.121). Absent for every other kind: "no success payload" (C1 l.162, l.168, l.184).
    std::optional<std::string> retained_result;
};

// The canonical exact intent an operation ID binds (C1 S2 l.52–61; C2 l.108–110). Side #832.
// Omitted and explicit hold are one intent (C1 l.55–56); an absent expected next head is the
// explicit empty queue (C1 l.57–58). Actor and custody are not part of it (C1 l.62).
struct JournalIntent {
    // The echoed owner-observation reference (C1 l.59). Side #294 input (C0 l.286–289).
    std::string observed_owner;
    // The command kind with its exact fields (C1 l.54–59).
    std::variant<CancelStuckEventAnnouncement, ResumeEventAnnouncementQueue> command;
};

// The lookup's answers, S3 step 5 (C1 l.91–100; C2 l.179–187). Side #832.
// The read cannot complete (C1 l.93; C2 l.180), or a partial unit: no L1 while an L2 or L3
// names the ID, or a count above 1 (C1 l.228–230; C2 l.183; C1x E20d). Both are Unavailable.
struct JournalUnreadable {};
// No L1, L2 or L3 names the ID in a complete read: unused, run fresh; after a restart S6's
// "absent" (C1 l.94–95, l.198–200; C2 l.181–182).
struct JournalUnused {};
// What a used ID's records prove, after the disclosure check (C1 l.96–100; C2 l.184–187).
enum class JournalMatch {
    bounds_unproved, // intent or result-size bounds unproved: Unavailable (C1 l.97)
    changed,         // changed intent: Conflict (C1 l.98)
    exact_unproved,  // exact, but L2, L3 or the result bytes unproved: Unavailable (C1 l.99–100)
    exact            // exact and proved: replay (C1 l.99–100, l.116)
};
struct JournalUsed {
    // L1's retained authority custody, for S2's disclosure check (C1 l.38, l.62–66, l.96;
    // C2 l.184).
    std::string decision;
    JournalMatch match;
    // The retained result bytes, present when match is exact (C1 l.116; C2 l.186).
    std::optional<std::string> retained_result;
};
using JournalLookup = std::variant<JournalUnreadable, JournalUnused, JournalUsed>;

// L2's Hold result: new Hold issued, same Hold kept, or Hold cleared (C1 l.39; C2 l.66–67,
// l.137–138). Side #832.
enum class HoldResult { issued, kept, cleared };

// The records of one applied unit: L1, L2, L3 and the L4 change (C1 S1 l.38–41, l.104–105).
// Side #832.
struct AppliedUnit {
    std::string operation; // the operation ID (C1 l.38)
    JournalIntent intent;  // C1 l.38
    // Actor and authority custody (C1 l.38, l.40). Side #294 input (C0 l.200–202, l.204–205).
    std::string actor;
    std::string decision;
    HoldResult hold_result; // L2 (C1 l.39; C2 l.137–138)
    // The preview's, for L2 and L4 (C1 l.145–146; C2 l.137).
    std::optional<std::string> hold_after;
};

// The unit body's view of its one writer transaction (C1 l.70–72, l.104–111). Side #832.
// Either call may throw; the body then ends through the writer's terminal outcome
// (C1 l.108–111; C2 l.148–151).
class AnnouncementUnitSession {
  public:
    virtual ~AnnouncementUnitSession() = default;
    // The journal lookup by installation and operation ID (C1 l.91–100; C2 l.155). After a
    // process restart and S7 recovery it is also S6's exact readback (C1 l.192–194;
    // C2 l.155–156).
    [[nodiscard]] virtual JournalLookup lookup(std::string_view operation,
                                               const JournalIntent &intent) = 0;
    // Stages L1, L2, L3 and the L4 change for an applied preview (C1 l.104–105, l.144–146;
    // C2 l.136–151) and returns the retained result bytes L1 holds (C1 l.152–153; C2 l.121).
    [[nodiscard]] virtual std::string stage(const AppliedUnit &unit) = 0;
};

// The writer's terminal outcome of one unit, as C1 S5 and S6 decide on it (C1 l.148–167). Side
// #832. Mapping the writer's outcome (server/include/subathon/server/sqlite_writer.hpp:106–111)
// and admission StorageError onto UnitOutcome and WorkAdmission belongs to the later production
// adapter, so this header needs no Qt.
enum class UnitOutcome {
    committed,            // confirmed `committed`, `none`, value present (C1 l.127, l.148)
    committed_with_error, // `committed` with `work_exception` or a protocol error (C1 l.160–167)
    // `rolled_back`, `not_started`, or a known-uncommitted error (C1 l.154–158; C2 l.150)
    known_rollback,
    outcome_unknown // the S6 fence (C1 l.159, l.183–187; C2 l.150)
};
// Whether the writer admitted a run_unit or read_recovery work: "an admitted writer or reader"
// (C1 l.214–215), or "a rejected enqueue_work admission" (C1 l.73–76). Side #832.
enum class WorkAdmission { admitted, rejected };
// value is the body's returned disposition, present only after a normal body return and an
// acknowledged commit (C1 l.148; server/include/subathon/server/sqlite_writer.hpp:109). Side #832.
struct UnitResult {
    UnitOutcome outcome;
    std::optional<DurableManagementResult> value;
};

// The recovery read's answers, S7 (C1 l.210–246; C2 l.219–237). Side #832.
struct RecoveryUnauthenticated {}; // C1 l.214–219; C2 l.223–224
struct RecoveredState {
    // L4's exact Hold, adopted as is; nullopt is no Hold (C1 l.244–246; C2 l.235–236).
    std::optional<std::string> hold;
    // The arrivals that a committed cancel L2 removed, as indices into the arrivals given to
    // read_recovery (C1 l.211–213; C2 l.234–235).
    std::vector<std::size_t> removed;
};
using RecoveryRead = std::variant<RecoveryUnauthenticated, RecoveredState>;

// One installation's announcement storage port: "per installation" (C1 l.41–42), resolved
// from the trusted current owner (C0 l.200). Side #832; its SQL adapter binds on #832's
// migration turn (C2 l.298–299). A fake in tests scripts its outcomes (advisor 832.53).
class AnnouncementStore {
  public:
    using UnitBody = std::function<DurableManagementResult(AnnouncementUnitSession &)>;

    virtual ~AnnouncementStore() = default;
    // One enqueue_work item with one transaction attempt (C1 l.124–126). A body that returns
    // normally on a usable transaction ends with `commit()`, read-only when nothing was staged.
    // Sticky failures and exceptions end through the writer's terminal outcome (C1 l.105–111).
    // On `rejected`, neither body nor completion runs (C1 l.73–76, writer-transactions-v1
    // l.77–81). For admitted work, completion reports the terminal outcome on the owner turn
    // (C1 l.71–72, l.148).
    [[nodiscard]] virtual WorkAdmission run_unit(UnitBody body,
                                                 std::function<void(UnitResult)> completion) = 0;
    // The exact committed read of L4, L5 and the committed L2 removed heads against the supplied
    // arrivals, in read-only works (C1 l.210–215; C2 l.191–196). `rejected`, as a failed work,
    // is unauthenticated (C1 l.216–219; C2 l.223–224).
    [[nodiscard]] virtual WorkAdmission
    read_recovery(std::vector<EventAnnouncementAction> arrivals,
                  std::function<void(RecoveryRead)> completion) = 0;
};

// The retained arrivals for Producer::restart after process loss (C1 S0 l.26–30). Side: its
// production supplier is #1194, unowned (C1 l.28–30); a fake in tests. nullopt means none
// supplied, so recovery is unauthenticated (C1 l.214–215; C1x E12).
class RetainedArrivals {
  public:
    virtual ~RetainedArrivals() = default;
    [[nodiscard]] virtual std::optional<std::vector<RetainedAnnouncement>> retained() = 0;
};

// The durable command's admission: the checked turn plus the custody L1 and L3 bind.
// Side #294 input for every field (C0 l.200–208).
struct DurableManagementTurn {
    // Owner admission, both grants and the OwnerTurn (C1 l.78–85; C0 l.162, l.253–256).
    CheckedManagementTurn checked;
    std::string actor;    // C1 l.38, l.40
    std::string decision; // the authority decision reference (C1 l.38)
    // Whether current disclosure authority qualifies a retained decision (C1 l.62–66, l.96),
    // as the sibling's CommandAuthority::discloses_retained
    // (server/include/subathon/server/sqlite_milestone_interruption.hpp:119–122).
    std::function<bool(std::string_view retained_decision)> discloses_retained;
};

// One installation's durable management owner (C1 l.14–16). Side #832. Its callers (routing,
// command registration, serialized owner turns) are #294's, synthetic in tests (C0 l.204–208;
// C1 l.17–20). Use only on the serialized owner thread.
class AnnouncementService {
  public:
    AnnouncementService(Producer &producer, AnnouncementManagement &management,
                        AnnouncementStore &store, RetainedArrivals &arrivals);
    AnnouncementService(const AnnouncementService &) = delete;
    AnnouncementService &operator=(const AnnouncementService &) = delete;

    // Durable Cancel and Resume, C1 S3 (l.68–112) with S4–S6. reply runs once: from the unit's
    // terminal outcome on the completion's owner turn (C1 l.72, l.112), or at once on a rejected
    // admission (C1 l.73–76). operation is the operation ID (C1 l.52); observed_owner is the
    // echoed reference (C1 l.59; side #294 input, C0 l.286–289).
    // current_turn: resolve the trusted owner, checked turn, actor and authority custody in the
    // admitted unit body at S3 steps 1–2. Use that same turn for the preview and checked
    // completion. It is called once, there (C1 l.70, l.78–85; C0 l.43, l.117, l.251–256), and
    // never on a rejected admission, since no body runs (C1 l.73–76; writer-transactions-v1
    // l.77–81). It is synchronous on the body's thread: no waiting, no event pumping, no network
    // (writer-transactions-v1 l.70–74). Its supplier is side #294 (C0 l.200–208); a fake in tests.
    void cancel(std::string operation, std::string observed_owner,
                CancelStuckEventAnnouncement request,
                std::function<DurableManagementTurn()> current_turn,
                std::function<void(DurableManagementResult)> reply);
    void resume(std::string operation, std::string observed_owner,
                ResumeEventAnnouncementQueue request,
                std::function<DurableManagementTurn()> current_turn,
                std::function<void(DurableManagementResult)> reply);

    // The authorized management view (C0 l.49–54, l.99–104). Disclosure is decided first
    // (C0 l.99–101); an authorized read is Unavailable while an S6 fence or the S7 unrecovered
    // state holds (C1 l.169–171, l.185–187, l.216–218; C0 l.270–271).
    [[nodiscard]] ObservedAnnouncementManagement read(CommandAuthority disclosure) const;

    // S7 recovery after process loss (C1 l.210–246) from retained() and read_recovery, into the
    // Producer::restart overload with the remaining arrivals and the stored Hold (advisor 832.57
    // Q3). Until it authenticates, an authorized read is Unavailable, Cancel and Resume are
    // Unavailable at S3 step 4 after authority and shape (C1 l.88–90; C1x E12), and progression
    // is blocked (C1 l.216–219; C0 l.270–273). new_lifetime: side #294 input (C0 l.141–143,
    // l.205–206).
    void recover(std::string new_lifetime);

    // The owner operations that C1 fences (C1 l.141–144, l.169–171, l.185–187, l.216–219): the
    // existing Producer::admit, restart and resolve and
    // AnnouncementManagement::advance_and_capture. Side #832. Their OwnerTurn and lifetime are
    // #294 inputs (C0 l.141–143, l.204–208); their arrivals and recovery evidence keep their
    // existing owners (C0 l.209–210; C1 l.26–30), synthetic in tests.
    void admit(std::span<const Admission> arrivals);
    void advance_and_capture(OwnerTurn turn);
    void restart(std::string_view new_lifetime, std::span<const RetainedAnnouncement> arrivals);
    void resolve(const EventAnnouncementAction &action, RecoveryDisposition evidence);

  private:
    struct State;
    // Owned only here; unit bodies and completions hold it weakly (event_announcement_service.cpp).
    std::shared_ptr<State> state_;
};

} // namespace subathon::server::event_announcement_owner
