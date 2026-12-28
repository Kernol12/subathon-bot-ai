// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Private composition of the 175 A owner entry (#288). connector_intake_owner.cpp owns the
// accepted chain and its single completion; the live and history units supply the routes.
#include <subathon/server/application_service.hpp>
#include <subathon/server/connector_history_profile.hpp>

#include <functional>
#include <memory>

namespace subathon::server::connector_intake::owner {

// Writer acknowledgement of a normal turn: committed, no work error, a value.
[[nodiscard]] bool acknowledged(const SqliteWorkResult &);

// One accepted submission. It keeps the borrowed owner composition and the owned request
// snapshot until it completes exactly once on the owner thread. Routes advance it only
// through `turn` (one writer unit) and `later` (an owner-thread step with the queue idle),
// and end it with one of the finishing calls. Intermediate results stay private.
class Chain final : public std::enable_shared_from_this<Chain> {
  public:
    Chain(IntakeOwner composition, Selection selected, IntakeCompletion completion)
        : owner(composition), selection(std::move(selected)), complete(std::move(completion)) {}

    const IntakeOwner owner;
    const Selection selection;

    // Enqueues one writer unit. A normally acknowledged turn continues with `then`; every
    // other outcome (rollback or veto, COMMIT ack loss, post-COMMIT throw) ends the chain
    // with its actual completion and no result. An enqueue rejection ends it with that
    // admission error.
    void turn(SqliteWriter::Work body, std::function<void(SqliteWorkResult)> then);
    // Runs `step` on the owner thread from the event loop, never inside a writer callback.
    void later(std::function<void()> step);
    // Hands the chain to the original application service. A completion with acknowledged
    // COMMIT, no work error and no service failure continues with `then`; anything else
    // ends the chain with that completion and no result.
    void apply(const OriginalApplicationCommand &,
               std::function<void(ApplicationServiceCompletion)> then);

    // Publishes the selected result with the terminal unit that produced it.
    void finish(IntakeResult, std::optional<IntakeTerminal> terminal = {});
    // A typed refusal between turns: admission none, no terminal completion.
    void refuse(IntakeStatus);
    // An abnormal or unacknowledged terminal: no normal result.
    void stop(IntakeTerminal);
    void reject(StorageError admission);

    [[nodiscard]] bool done() const { return !complete; }

  private:
    void deliver(IntakeOutcome);
    IntakeCompletion complete;
};
using ChainPtr = std::shared_ptr<Chain>;

// The submitted item fields an entry keeps beyond its receipt (identity, facts) and entry
// (key, normalized bytes, activity), so an exact replay can bind every Item field.
struct CapturedItem {
    SourceTimeQuality source_time{SourceTimeQuality::absent};
    core::PaymentEvidence evidence{core::PaymentEvidence::unknown};
    ContributionObservationKind kind{ContributionObservationKind::support};
    QByteArray award_class, position;
    std::optional<QByteArray> aggregate_metric;
    QByteArray membership_proof, disjointness_proof;
    bool operator==(const CapturedItem &) const = default;
};
[[nodiscard]] CapturedItem captured_item(const Item &);
struct RetainedCapture {
    CapturedItem item;
    // Conditions already carry the effective catch-up or import Review/evidence policy.
    CapturedSupport support;
};
// connector_intake_capture.cpp. The whole document, empty if an exact capture without its rate is
// above 16,384 bytes. A document is never a key and a key is never a document.
[[nodiscard]] QByteArray encode_capture(const RetainedCapture &);
[[nodiscard]] std::optional<RetainedCapture> decode_capture(const QByteArray &);
// The 37-byte column value of a document with an exact valuation (#1162).
[[nodiscard]] QByteArray capture_key(const QByteArray &document);
// Reads a capture column: old bytes inline, a key through its retained arrival context. Nothing if
// any part is missing or damaged, or if an exact valuation contradicts the receipt's `facts` or
// belongs to another `arrival` than the receipt observed.
[[nodiscard]] std::optional<RetainedCapture> load_capture(const SqliteWorkSession &,
                                                          const QByteArray &stored,
                                                          const core::ReceiptFacts *facts = {},
                                                          const core::ReceiptArrival *arrival = {});
// Whether an exact valuation, if any, stands alone and matches its conditions and `money`.
[[nodiscard]] bool exact_agrees(const CapturedSupport &,
                                const std::optional<core::ReceiptMoney> &money);

// One intake phase in its own writer unit, shared by run_phase and the owner chain. Each
// begins and ends its transaction; an exception carries the real writer outcome. When the
// unit prepares an application command, `command` receives it.
struct PhaseInput {
    Selection selection;
    QByteArray key;
    std::optional<Item> received{};
    std::optional<PageSlot> slot{};
    std::function<bool()> before_commit{};
    std::optional<OriginalApplicationCommand> *command{};
    const ApplicationPrincipalBinding *principal{};
    // A capture the route already took for its pre-cut check; the receipt reuses it.
    std::optional<CapturedSupport> captured{};
    // The qualified #780 evidence of a history slot.
    std::optional<SlotEvidence> slot_evidence{};
    // An aggregate receipt reads its lane's prior total in the same turn.
    std::optional<core::ReceiptMoney> *prior{};
    // The route's action for a chain unit; absent for a selected resumption phase.
    std::optional<Action> action{};
};
[[nodiscard]] IntakeResult run_unit(const SqliteWorkContext &, const OwnerInputs &, Phase,
                                    const PhaseInput &); // connector_intake_live.cpp

// Runs one item's units in order (receipt, evidence, capture, application) and reports
// the last unit's result with its terminal completion. An aggregate lane reports its
// baseline or the exact increase over the prior total its receipt turn read.
using ItemDone = std::function<void(IntakeResult, IntakeTerminal)>;
void run_item_units(const ChainPtr &, Item, PhaseInput receipt, bool aggregate, ItemDone);

// Routes of the selected overload. Each runs after the owner has checked current
// authority for the command's action on the selected scope, and ends the chain.
void run_item(const ChainPtr &, Item);            // connector_intake_live.cpp
void run_inspect(const ChainPtr &, Inspect);      // connector_intake_live.cpp
void run_overflow(const ChainPtr &, AmountOverflow); // connector_intake_live.cpp (API-882)
void run_page(const ChainPtr &, Page);            // connector_intake_history.cpp
void run_history(const ChainPtr &, BeginHistory); // connector_intake_history.cpp
void run_gap(const ChainPtr &, OpenGap);          // connector_intake_history.cpp
void run_transition(const ChainPtr &, Baseline);  // connector_intake_history.cpp

} // namespace subathon::server::connector_intake::owner
