// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <subathon/core/application_plan.hpp>
#include <subathon/server/application_service.hpp>
#include <subathon/server/sqlite_connector_intake.hpp>

#include <QDate>
#include <variant>

namespace subathon::server::connector_intake {

enum class CatchUpMode { review, automatic, record_without_credit };
enum class SourceTimeQuality { reliable, unreliable, absent };
enum class CutPurpose { first_connect, import_upper, gap_upper, new_only_handoff, legacy_adoption };
enum class Authorization { allowed, denied, unavailable };
enum class Action { baseline, import, gap, catch_up, live, page, inspect, resume };
enum class IntakeStatus {
    not_implemented,
    committed,
    exact_replay,
    baseline_only,
    pending_review,
    record_only,
    pending_original,
    linked,
    held,
    applied,
    denied,
    unavailable,
    invalid_input,
    stale,
    conflict,
    busy,
    unproved,
    unsupported,
    invalid_import_date,
    limit_exceeded,
    quarantine_full
};

struct Selection {
    Scope scope;
    Fence fence;
    QByteArray profile;
};

struct CutRequest {
    Selection source;
    CutPurpose purpose;
    std::optional<QByteArray> prior_frontier;
};

struct CutObservation {
    CutRequest request;
    QualifiedCut cut;
    Endpoint boundary;
};

enum class HistoryFailure { unknown_capability, unsupported, temporarily_unavailable, unproved };
using CutResult = std::variant<CutObservation, HistoryFailure>;

struct BeginHistory {
    QByteArray key;
    HistoryPurpose purpose;
    std::optional<QByteArray> gap;
    std::optional<QDate> local_date;
    QByteArray zone_id, zone_basis;
};

struct Item {
    QByteArray key, role, identifier_namespace;
    std::optional<QByteArray> identifier;
    core::ReceiptFacts facts;
    QByteArray position, membership_proof, disjointness_proof;
    std::optional<VerifiedActivityLink> activity;
    SourceTimeQuality source_time;
    core::PaymentEvidence evidence;
    ContributionObservationKind kind{ContributionObservationKind::support};
    QByteArray award_class{"individual"};
    std::optional<QByteArray> aggregate_metric{};
    QByteArray normalized;
};

struct HistoryRequest {
    Selection source;
    QByteArray operation;
    qint64 ordinal;
    std::optional<QByteArray> continuation, frontier;
    HistoryInterval interval;
    QualifiedCut upper;
    std::optional<qint64> resolved_start_ms;
};

struct RangeProof {
    Coverage meaning;
    QByteArray lower, upper, proof, loss_reason;
};

struct Page {
    HistoryRequest request;
    QList<Item> items;
    std::optional<QByteArray> next;
    std::optional<RangeProof> coverage;
};

class ConnectorHistoryAdapter {
  public:
    virtual ~ConnectorHistoryAdapter() = default;
    virtual CutResult observe_cut(const CutRequest &) = 0;
    virtual std::variant<Page, HistoryFailure> fetch_page(const HistoryRequest &) = 0;
};

struct Baseline {
    CutPurpose purpose;
    QList<PolicyMember> members;
    CatchUpMode mode;
    std::optional<Selection> previous;
};

struct OpenGap {
    QByteArray key;
    std::optional<qint64> observed_utc_ms;
};

struct Inspect {
    std::optional<QByteArray> intake_key;
};

struct IntakeProjection {
    core::ContributionId contribution;
    core::ReceiptId original;
    core::PaymentEvidence evidence;
    SourceTimeQuality source_time;
    std::optional<qint64> source_utc_ms;
    qint64 arrival_utc_ms, credited_time_ms, credited_score, credited_progression;
    bool authoritative_verified_record_only;
};

// API-882 (connector-intake-holds-v1.md §2): the reason of a retained review hold. Both
// reasons report the existing IntakeStatus::held.
enum class HoldReason { repeated_payment_reference, numeric_overflow };

struct IntakeResult {
    IntakeStatus status{IntakeStatus::not_implemented};
    std::optional<AttemptLocator> attempt{};
    std::optional<core::ContributionId> contribution{};
    std::optional<qint64> resolved_utc_start{};
    std::optional<IntakeProjection> projection{};
    std::optional<core::ReceiptMoney> aggregate_delta{};
    // Set when the result's receipt has a reason-0 hold row or its key a reason-1 row, except
    // on denied and stale; otherwise empty (H9).
    std::optional<HoldReason> hold{};
    // #1587: this call wrote the receipt together with its rule custody. False on every replay and
    // on a committed receipt that is audit only.
    bool custody{};
};

// An identified support tip whose amount overflowed before facts could be built (369.25: Astro
// passes the raw token, bounded only by its 256 KiB body limit). The owner bounds it.
struct AmountOverflow {
    QByteArray key;                                     // intake_ref, 1..4096 bytes
    core::ReceiptIdentity identity;                     // must lie in the selection's scope
    std::optional<core::ReceiptLinkReference> payment;  // exact transaction reference
    QByteArray amount;                                  // raw token
    QByteArray currency;                                // 1..4096 bytes, as received
    core::ReceiptArrival arrival;                       // retained refs must resolve
};

using Command = std::variant<Baseline, OpenGap, BeginHistory, Item, Page, Inspect, AmountOverflow>;

// Resumption selects an exact intake key. It cannot select a receipt, plan or
// claim independently. A recovery request reacquires current authority.
enum class Phase { receipt, evidence, capture, application, reconcile };
struct PhaseRequest {
    Selection source;
    QByteArray key;
    Phase phase;
    std::optional<Item> received{};
    std::optional<PageSlot> history{};
};

using CurrentAuthority = std::function<Authorization(Action, const Scope &)>;

struct CapturedSupport {
    core::ReceiptArrival arrival;
    core::ContributionConditions conditions;
    core::PlanValuation valuation;
    std::vector<core::RuleSelection> rules;
    std::vector<core::ModifierSelection> modifiers;
    std::vector<core::RequestedEffect> requests;
};

struct ZoneTransition {
    qint64 utc_ms;
    int offset_after_seconds;
};

struct ZoneBasis {
    int initial_offset_seconds;
    QList<ZoneTransition> transitions;
};

// The registered provider profile's verdict on a live item's opaque disjointness proof
// (#1002; r3 L71-73, C-13). Raw IDs or equal names, amounts and times are never proof.
enum class DisjointnessVerdict { proved, unproved };
// Classification consults it only for a new live observation of primary individual support
// without a verified activity link and with non-empty proof bytes. The owner composes it
// from the profile currently registered for the selection's scope, so a later revision
// decides from then on. Only `proved` admits; `unproved` or a null validator holds the
// item as audit only (r3 S8). An exact retry or recovery returns the retained disposition
// without calling it again.
using DisjointnessValidator = std::function<DisjointnessVerdict(const Selection &, const Item &)>;

struct OwnerInputs {
    CurrentAuthority current_authority;
    ConnectorHistoryAdapter &history;
    std::function<CapturedSupport(const Item &)> capture;
    std::function<std::optional<ZoneBasis>(const QByteArray &, const QByteArray &, QDate)> zone;
    DisjointnessValidator disjointness{};
    // #1587: a profile that changed its live format gives the item in the form of an earlier entry.
    // Asked only for an audit-only entry without a proof and without rule custody, with the entry's
    // normalized bytes. Every field of the returned item is compared. None: compare `item` itself.
    std::function<std::optional<Item>(const QByteArray &normalized, const Item &item)> recorded{};
    // #1944: binds a captured arrival to the rules in force, in the transaction that stores it.
    // Asked once for a new attempt of live support and for a new overflow hold, after every check
    // for a repeat. It changes only the configuration and the modifier context, both together. Not
    // for a history page. None: the captured arrival stands.
    std::function<void(core::ReceiptArrival &)> bind_arrival{};
};

// One selected intake phase inside the caller's writer unit. It begins and ends its own
// transaction; its result is tentative until normal writer completion, and no phase
// publishes, recovers authority, or advances a suffix after an uncertain or abnormal
// completion. A fixture may veto the owning transaction immediately before COMMIT.
[[nodiscard]] IntakeResult run_phase(const SqliteWorkContext &, const OwnerInputs &,
                                     const PhaseRequest &, const std::function<bool()> & = {});

// Owner decision 175 A amended owner entry (connector_intake_owner.cpp). #811 owns
// StartupOwner and ActivateRequest, #780 the profile and witness types.
class StartupOwner;
struct ActivateRequest;
struct HistoryProfile;
struct GapInvocation;
struct GapEvidence;
struct HandoffValidators;

// Owner composition for one admitted writer. It borrows the #811 startup owner (registry,
// configuration, startup authority and binding), the scoped intake producers, the selected
// #780 profiles and witnesses, and the original application service ports with the
// configured execution principal. Requests carry no authority, clock or witness handle.
// Rebuild it against the newly admitted writer after every reopen.
struct IntakeOwner {
    SqliteWriter &writer;
    StartupOwner &startup;
    const OwnerInputs &inputs;
    // The registered #780 profile for the scope's current binding, or null.
    std::function<const HistoryProfile *(const Scope &)> history;
    // The approved successor generation for a transition from this source fence, if any.
    std::function<std::optional<QByteArray>(const Scope &, const Fence &)> successor;
    std::function<std::optional<GapEvidence>(const GapInvocation &)> gap;
    std::function<bool(quint64, const CutObservation &)> cut;
    const HandoffValidators &handoff;
    ApplicationServicePorts &application;
    ApplicationPrincipalBinding execution;
};

// The terminal unit of an accepted chain: a writer turn or the application service.
using IntakeTerminal = std::variant<SqliteWorkResult, ApplicationServiceCompletion>;
struct IntakeOutcome {
    StorageError admission{StorageError::none};
    std::optional<IntakeTerminal> completion{};
    std::optional<IntakeResult> result{};
};
// Called exactly once on the owner thread for an accepted submission.
using IntakeCompletion = std::function<void(IntakeOutcome)>;

// First-connect activation through #811. Registration and checkpoint stay separate #811
// calls; the observable baseline result comes from Activate.
[[nodiscard]] StorageError submit(IntakeOwner &, ActivateRequest, IntakeCompletion);
// Every other command, including handoff and adoption. Selection and command are echoes:
// the owner revalidates scope, authority, the full fence and the retained intent. A
// first-connect Baseline here is invalid input.
[[nodiscard]] StorageError submit(IntakeOwner &, Selection, Command, IntakeCompletion);

} // namespace subathon::server::connector_intake
