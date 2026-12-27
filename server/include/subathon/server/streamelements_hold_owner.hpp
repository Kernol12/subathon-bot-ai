// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STREAMELEMENTS-002b (#1392), revision 1. Q1–Q4 refer to advisor decision 1392.1.
// H refers to connector-intake-holds-v1.md. Intake owns all bounds, holds and writes.

#include <subathon/server/connector_intake.hpp>
#include <subathon/server/rule_intake_handover.hpp>
#include <subathon/server/streamelements_payment.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace subathon::server::streamelements_intake {

// Q3. The composer binds one delivery to the selected installation and origin. Snapshot
// these values for that call. The file setting is independent of the evidence policy.
struct DeliveryContext {
    connector_intake::Selection source;
    core::ReceiptArrival arrival;
    core::EvidencePolicy policy;
    std::string evidence_policy_ref;
    streamelements_astro::SourceAuthority authority;
    std::optional<streamelements_astro::SettlementSetting> settlement;
};

// Q3. Both the trusted plan producer and the bound hook use the existing owner port.
using ItemCapture = decltype(connector_intake::OwnerInputs::capture);

// Q3, H §2, H4, H8. Bind an immutable context and plan producer by value. Return an
// empty hook for a missing producer or evidence policy reference. When intake calls
// the hook, take identity namespace, ID, facts, evidence and source-time quality from
// the Item, origin from the checked scope, arrival and policy from the context.
// Leave moderation unknown and provider label and delivery ID absent.
// Use #371 capture_support and set its conditions.settlement_admission with #371
// settlement_admission. A refused setting (nullopt) or empty setting reference gives
// zero admission. The gate stays unresolved. Keep all other projected conditions
// except for the trusted valuation resolution or missing-rate state.
// The producer must supply a matching plan without side effects, even before the cut.
// Preserve exact Item money, valuation, rules, modifiers and requests. For an overflowing
// Item return the arrival without calling the producer, valuing the amount or throwing.
[[nodiscard]] ItemCapture bind_capture(DeliveryContext context, ItemCapture plan);

// Q2. Remember which private HoldOwner call produced the command until its final result.
// `receive` is an ordinary tip of deliver_live().
enum class HoldCall { submit, retain_overflow, receive };

// Q1–Q2. Deliver the complete original outcome even when Astro has no matching verdict.
struct DeliveryOutcome {
    connector_intake::IntakeOutcome intake;
    std::optional<streamelements_astro::Status> verdict;
};

// Q2, H §1(c), H3, H9. Project only a final result with successful admission and an
// acknowledged terminal (commit, no work error, writer value or successful service
// response). A typed refusal may lack a terminal. Preserve all hold fields.
// Both calls map exact_replay to retry (a duplicate, never an instruction) and conflict
// to conflict, even with a reason. Only final held maps to held, and only for the pair
// retain_overflow + numeric_overflow or submit + repeated_payment_reference.
// On submit, held without a reason but with an observed audit receipt attempt maps to
// recorded, as does record_only. Map pending_review to pending_review and applied to
// admitted on submit. Leave every other verdict empty. Never synthesize a gap.
// #1587, on receive: committed with custody is admitted, or held for a repeated payment reference.
// Committed without custody is recorded. Admitted names no contribution and no credit.
[[nodiscard]] DeliveryOutcome project(HoldCall call, connector_intake::IntakeOutcome outcome);

// Q1. Only an accepted command calls this once, later on the writer's Qt owner thread.
using DeliveryCompletion = std::function<void(DeliveryOutcome)>;

// Q1. A synchronous Astro status ends the call. StorageError::none means only that a
// command was queued. Every other StorageError ends the call without a callback.
using DeliveryAdmission = std::variant<StorageError, streamelements_astro::Status>;

// Q1–Q2. Require a completion (invalid_work) and the writer thread (wrong_thread).
// Borrow frame, route and journal only during synchronous #369 ingest. Its private,
// single-use HoldOwner returns admitted only to ingest, never to the caller. With no
// handoff return ingest's actual status and preserve its journal action. Before mapping
// either input check installation, Astro stream, provider and canonical account against
// the selected scope. A mismatch ends the call with source_binding_failure. Connection
// generation is independent of the intake fence.
//
// Q2, Q4. Use #1078 to_item unchanged. Ordinary tips remain audit-only even on repeated
// payment references. No proof, activity or validator is added. For retain_overflow use
// AmountOverflow with the same key streamelements.tip:<opaque ID>. Frame the stored
// namespace as stream, support, streamelements.tip, each prefixed by its BE32 byte length.
// Keep origin, opaque ID, payment reference, raw decimal, currency and arrival verbatim.
// Overflow bypasses Item capture. Only an eligible synthetic control can demonstrate a
// repeat hold and contribution here.
//
// Q1, Q3. Use bind_capture with owner.inputs.capture for submit. Missing current authority
// or a required but empty hook gives invalid_work before dispatch. Own the command and
// per-call OwnerInputs through completion, preserving all other bindings. Never mutate
// shared inputs or resample retained capture.
// Call selected connector_intake::submit once with the unchanged selection, return its
// admission and use project on completion. No waiting, nested loop, SQL or automatic retry.
// The composer keeps borrowed services alive until all calls finish and rebuilds the
// owner after writer reopen.
[[nodiscard]] DeliveryAdmission
deliver(connector_intake::IntakeOwner &owner, DeliveryContext context, std::string_view frame,
        std::uint64_t generation, const streamelements_astro::AcknowledgedRoute &route,
        streamelements_astro::CoverageJournal &journal, DeliveryCompletion completion);

// #1587, docs/contracts/streamelements-live-tips-v1.md: the same delivery for the rules. An
// ordinary tip becomes live_item() and goes once to rule_intake::receive with `cut`, which the
// writer calls in the transaction of the receipt. An overflow keeps the route of deliver(). An
// empty cut gives invalid_work before anything is read.
[[nodiscard]] DeliveryAdmission
deliver_live(connector_intake::IntakeOwner &owner, DeliveryContext context, std::string_view frame,
             std::uint64_t generation, const streamelements_astro::AcknowledgedRoute &route,
             streamelements_astro::CoverageJournal &journal, rule_intake::Capture cut,
             DeliveryCompletion completion);

} // namespace subathon::server::streamelements_intake
