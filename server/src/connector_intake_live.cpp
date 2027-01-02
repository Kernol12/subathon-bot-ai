// SPDX-License-Identifier: GPL-3.0-or-later
// Live intake for the 175 A owner (#288): the item route, the Inspect projection and the
// phase units (receipt, evidence, capture, application, reconcile). Each unit is one writer
// transaction over the shipped STORAGE-026, ACCT-001/002/003 owners; the owner chain runs
// them in order. For #1466 the rule host alone may apply a marked original.
#include "rule_intake_p.hpp"
#include "sqlite_migration_inspection.hpp"
#include <subathon/server/connector_intake_start.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

#include "sqlite_connector_intake_holds.hpp"
#include "sqlite_connector_intake_private.hpp"
#include "sqlite_receipt_read.hpp"

#include <QDataStream>
#include <QIODevice>
#include <QtEndian>
#include <limits>
#include <subathon/core/exact_decimal.hpp>
#include <subathon/server/contribution_evidence.hpp>
#include <subathon/server/sqlite_application_plans.hpp>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_receipts.hpp>

namespace subathon::server::connector_intake {
namespace owner {
namespace {

using Status = IntakeStatus;

QByteArray frame(const QByteArray &bytes) {
    const auto size = qToBigEndian(quint32(bytes.size()));
    return QByteArray(reinterpret_cast<const char *>(&size), sizeof(size)) + bytes;
}

QList<QVariant> scope_values(const Scope &scope) {
    return {scope.installation, scope.provider, scope.account, scope.stream};
}

// #288 receipt identity: (stream, role, identifier namespace) length-prefixed, scoped to
// the provider account (r3 L98).
core::ReceiptIdentity receipt_identity(const Scope &scope, const Item &item) {
    return {
        {scope.provider.toStdString(), scope.account.toStdString()},
        (frame(scope.stream) + frame(item.role) + frame(item.identifier_namespace)).toStdString(),
        item.identifier.value_or(QByteArray{}).toStdString()};
}

// API-882 H9: a result's hold from its receipt's reason-0 row, read in the unit's transaction.
// Below v28 there is none and no SQL runs (CD-4).
std::optional<HoldReason> receipt_hold(const SqliteWorkSession &session, core::ReceiptId receipt) {
    if (holds::available(session) && holds::repeated(session, receipt))
        return HoldReason::repeated_payment_reference;
    return {};
}

// The H6-compared values of an identified Item with an amount, at `arrival` (H4: the capture's).
std::optional<holds::Overflow> item_overflow(const Scope &scope, const Item &item,
                                             const core::ReceiptArrival &arrival = {}) {
    if (!item.identifier || !item.facts.money)
        return {};
    return holds::Overflow{receipt_identity(scope, item), item.facts.payment_reference,
                           QByteArray::fromStdString(item.facts.money->currency),
                           QByteArray::fromStdString(item.facts.money->original_decimal), arrival};
}

Status authorized(const OwnerInputs &inputs, Action action, const Scope &scope) {
    if (!inputs.current_authority)
        return Status::unavailable;
    switch (inputs.current_authority(action, scope)) {
    case Authorization::allowed:
        return Status::committed;
    case Authorization::denied:
        return Status::denied;
    case Authorization::unavailable:
        break;
    }
    return Status::unavailable;
}

struct Head {
    Fence fence;
    std::optional<QByteArray> cut;
    QByteArray cursor;
};

std::optional<Head> read_head(const SqliteWorkSession &session, const Scope &scope) {
    const auto rows =
        session.execute({"SELECT epoch,revision,policy_revision,generation,cut,document FROM "
                         "main.subathon_intake_sources "
                         "WHERE installation=? AND provider=? AND account=? AND stream=?",
                         scope_values(scope)});
    if (rows.size() != 1)
        return {};
    const auto &r = rows.front();
    return Head{{r[0].toLongLong(), r[1].toLongLong(), r[2].toLongLong(), r[3].toByteArray()},
                r[4].isNull() ? std::nullopt : std::optional{r[4].toByteArray()},
                r[5].toByteArray()};
}

// The scope's member of the source's own policy revision.
struct Lane {
    bool aggregate, primary;
};

std::optional<Lane> read_lane(const SqliteWorkSession &session, const Scope &scope,
                              qint64 policy_revision) {
    auto args = QList<QVariant>{scope.installation, policy_revision};
    args.append({scope.provider, scope.account, scope.stream});
    const auto rows = session.execute(
        {"SELECT award_class,primary_slot FROM main.subathon_intake_members WHERE installation=? "
         "AND policy_revision=? AND provider=? AND account=? AND stream=?",
         args});
    if (rows.size() != 1)
        return {};
    return Lane{rows.front()[0].toByteArray() == "aggregate", !rows.front()[1].isNull()};
}

// The retained #811 policy document: frame(mode), frame(configuration), frame(decision)
// (connector_intake_start.cpp policy_document). Anything else is not a known mode.
struct RetainedPolicy {
    CatchUpMode mode;
    QByteArray decision;
};

std::optional<RetainedPolicy> read_policy(const SqliteWorkSession &session,
                                          const QByteArray &installation, qint64 revision) {
    const auto rows = session.execute(
        {"SELECT document FROM main.subathon_intake_policies WHERE installation=? AND revision=?",
         {installation, revision}});
    if (rows.size() != 1)
        return {};
    QByteArrayView rest(rows.front().front().toByteArray());
    QList<QByteArray> fields;
    while (rest.size() >= 4 && fields.size() < 3) {
        const auto size = qFromBigEndian<quint32>(rest.data());
        if (size > rest.size() - 4)
            return {};
        fields.append(rest.sliced(4, size).toByteArray());
        rest = rest.sliced(4 + size);
    }
    if (fields.size() != 3 || !rest.isEmpty())
        return {};
    const auto &mode = fields[0];
    if (mode == "review")
        return RetainedPolicy{CatchUpMode::review, fields[2]};
    if (mode == "automatic")
        return RetainedPolicy{CatchUpMode::automatic, fields[2]};
    if (mode == "record_without_credit")
        return RetainedPolicy{CatchUpMode::record_without_credit, fields[2]};
    return {};
}

// The purpose and policy revision of the operation that owns a history slot, if it is retained.
struct SlotOperation {
    bool imported;
    qint64 policy_revision;
};

std::optional<SlotOperation> read_slot_operation(const SqliteWorkSession &session,
                                                 const Scope &scope, const PageSlot &slot) {
    auto args = scope_values(scope);
    args.append(slot.operation);
    const auto rows = session.execute(
        {"SELECT purpose,policy_revision FROM main.subathon_intake_operations WHERE "
         "installation=? AND provider=? AND account=? AND stream=? AND operation_ref=?",
         args});
    if (rows.size() != 1)
        return {};
    return SlotOperation{rows.front()[0].toInt() == int(HistoryPurpose::import),
                         rows.front()[1].toLongLong()};
}

// Recovered support follows the retained catch-up mode (r3 L49, L136-139): a catch-up
// page item, or live support while its source has an open gap (r3 S8). Imported history
// always enters ordinary Review (r3 L48, L138). Otherwise the captured conditions stand.
// An undecodable retained policy fails closed as unavailable, as #811 does for its own
// retained policy (connector_intake_start.cpp:1238-1242).
Status effective_conditions(const SqliteWorkSession &session, const Scope &scope, const Head &head,
                            const std::optional<PageSlot> &slot,
                            core::ContributionConditions &conditions) {
    qint64 policy_revision = head.fence.policy_revision;
    if (slot) {
        const auto operation = read_slot_operation(session, scope, *slot);
        if (!operation)
            return Status::stale;
        if (operation->imported) {
            conditions.review = core::ContributionReview::pending;
            return Status::committed;
        }
        policy_revision = operation->policy_revision;
    } else if (session
                   .execute({"SELECT 1 FROM main.subathon_intake_gaps WHERE installation=? AND "
                             "provider=? AND account=? AND stream=? AND status=0",
                             scope_values(scope)})
                   .isEmpty()) {
        return Status::committed;
    }
    const auto policy = read_policy(session, scope.installation, policy_revision);
    if (!policy)
        return Status::unavailable;
    switch (policy->mode) {
    case CatchUpMode::review:
        conditions.review = core::ContributionReview::pending;
        break;
    case CatchUpMode::automatic:
        break;
    case CatchUpMode::record_without_credit:
        conditions.evidence_admission.policy = core::EvidencePolicy::record_only;
        conditions.evidence_admission.policy_ref = policy->decision.toStdString();
        break;
    }
    return Status::committed;
}

// Admission of an identified item against its lane and proofs; `receipt` is its own identity.
std::variant<IntakeAdmission, Status> classify(const Lane &lane, const Item &item,
                                               const core::ReceiptIdentity &receipt,
                                               const std::optional<SlotEvidence> &history) {
    if (item.kind == ContributionObservationKind::confirmation)
        return item.activity ? IntakeAdmission::confirmation_only : IntakeAdmission::audit_only;
    if (lane.aggregate || !lane.primary || item.award_class != "individual")
        return IntakeAdmission::audit_only;
    // A history slot is admitted only on its qualified membership and overlap evidence.
    if (history &&
        (history->membership != Membership::member || history->overlap == Overlap::unresolved ||
         (history->overlap == Overlap::verified_activity && history->activity != item.activity)))
        return IntakeAdmission::audit_only;
    if (!item.activity) {
        // A shared canonical receipt (r3 L71-72) is proved only by both identities of the slot
        // naming this receipt; the item's proof bytes play no part (#1079).
        if (history && history->overlap == Overlap::canonical_identity)
            return history->receipt_identity == receipt && history->canonical_identity == receipt
                       ? IntakeAdmission::creation_eligible_verified_support
                       : IntakeAdmission::audit_only;
        // Unresolved potential overlap holds (r3 S8); a proved disjoint partition uses its
        // own receipt identity (r3 L72-73, STORAGE-026 #993). For a live item the bytes are
        // only a candidate: receipt_unit admits it on the registered profile's verdict (#1002).
        if (item.disjointness_proof.isEmpty())
            return IntakeAdmission::audit_only;
    }
    return IntakeAdmission::creation_eligible_verified_support;
}

Status managed_status(ManagedStatus status) {
    switch (status) {
    case ManagedStatus::committed:
        return Status::committed;
    case ManagedStatus::exact_replay:
        return Status::exact_replay;
    case ManagedStatus::known_rollback:
        return Status::unavailable;
    case ManagedStatus::intake_limit:
        return Status::limit_exceeded;
    case ManagedStatus::stale:
        return Status::stale;
    case ManagedStatus::different_ordinal:
    case ManagedStatus::different_facts:
    case ManagedStatus::different_configuration:
    case ManagedStatus::different_context:
    case ManagedStatus::wrong_scope:
    case ManagedStatus::wrong_document_role:
    case ManagedStatus::conflict:
        return Status::conflict;
    }
    return Status::unavailable;
}

constexpr qint64 verified_support_code = 0, audit_only_code = 3, confirmation_only_code = 4;

// A retained entry and the managed input it was admitted with.
struct Entry {
    ManagedInput input;
    AttemptLocator attempt;
    core::ReceiptDisposition disposition;
    std::optional<core::ContributionId> contribution;
    std::optional<RetainedCapture> capture; // absent when it is not readable
};

std::optional<Entry> read_entry(const SqliteWorkSession &session, const Scope &scope,
                                const QByteArray &key, const Fence &current) {
    auto args = scope_values(scope);
    args.append(key);
    const auto rows = session.execute(
        {"SELECT receipt_id,attempt_ordinal,input,provenance,activity_namespace,activity_id,"
         "verification_ref,operation_ref,page_ordinal,item_ordinal,contribution_id,disposition "
         "FROM main.subathon_intake_entries WHERE installation=? AND provider=? AND account=? "
         "AND stream=? AND intake_ref=? AND receipt_id IS NOT NULL",
         args});
    if (rows.size() != 1)
        return {};
    const auto &r = rows.front();
    const AttemptLocator attempt{{decode_receipt_uint64(r[0].toByteArray())}, r[1].toLongLong()};
    const auto observed = read_receipt_observation(session, attempt.receipt, attempt.ordinal);
    if (!observed)
        return {};
    std::optional<IntakeAdmission> admission;
    switch (r[11].toLongLong()) {
    case verified_support_code:
        admission = IntakeAdmission::creation_eligible_verified_support;
        break;
    case audit_only_code:
        admission = IntakeAdmission::audit_only;
        break;
    case confirmation_only_code:
        admission = IntakeAdmission::confirmation_only;
        break;
    default:
        return {};
    }
    const auto &identity = observed->original.identity;
    std::optional<VerifiedActivityLink> activity;
    if (!r[5].isNull())
        activity = VerifiedActivityLink{
            {identity.origin, r[4].toByteArray().toStdString(), r[5].toByteArray().toStdString()},
            r[6].toByteArray().toStdString()};
    std::optional<PageSlot> slot;
    if (!r[7].isNull())
        slot = PageSlot{r[7].toByteArray(), r[8].toLongLong(), r[9].toLongLong()};
    return Entry{{scope,
                  key,
                  r[2].toByteArray(),
                  r[3].toByteArray(),
                  {identity, observed->attempt.observed_facts, observed->attempt.arrival},
                  activity,
                  *admission,
                  slot,
                  {},
                  {},
                  current,
                  {},
                  ManagedKind::readback_only}, // §2: a rebuild site only reads back
                 attempt,
                 observed->attempt.disposition,
                 r[10].isNull() ? std::nullopt
                                : std::optional{decode_contribution_id(r[10].toByteArray())},
                 load_capture(session, r[3].toByteArray(), &observed->attempt.observed_facts,
                              &observed->attempt.arrival)};
}

Status state_status(const core::ContributionState &state) {
    const auto blockers = core::assess_contribution_eligibility(state).blockers;
    if (blockers.contains(core::ContributionBlocker::review_pending))
        return Status::pending_review;
    // C1046-STATUS: pending_review takes precedence over settlement_record_only, as over
    // record_only_policy.
    if (blockers.contains(core::ContributionBlocker::record_only_policy) ||
        blockers.contains(core::ContributionBlocker::settlement_record_only))
        return Status::record_only;
    return Status::committed;
}

std::string plan_ref(const Scope &scope, const QByteArray &key) {
    return "api006.plan/" + (frame(scope.installation) + frame(scope.provider) +
                             frame(scope.account) + frame(scope.stream) + frame(key))
                                .toHex()
                                .toStdString();
}

// ACCT-002 commits its adopted session itself. The unit borrows its transaction so the
// intake disposition and the pre-COMMIT veto join the same writer transaction.
class Borrowed final : public ContributionTransaction {
  public:
    explicit Borrowed(ContributionTransaction &owner) : inner(owner) {}
    std::optional<ContributionEvidenceRecord> find_receipt(core::ReceiptId id) override {
        return inner.find_receipt(id);
    }
    std::optional<ContributionRecord> find_activity(const VerifiedActivityIdentity &k) override {
        return inner.find_activity(k);
    }
    std::vector<ContributionEvidenceRecord>
    unresolved_activity(const VerifiedActivityIdentity &k) override {
        return inner.unresolved_activity(k);
    }
    core::ContributionId create(const ContributionReceipt &support,
                                const std::optional<VerifiedActivityIdentity> &identity,
                                const core::ContributionState &state) override {
        return inner.create(support, identity, state);
    }
    void append_observation(const ContributionEvidenceRecord &record) override {
        inner.append_observation(record);
    }
    void link_observation(core::ReceiptId receipt, core::ContributionId cid) override {
        inner.link_observation(receipt, cid);
    }
    void update_state(core::ContributionId id, const core::ContributionState &state) override {
        inner.update_state(id, state);
    }
    void commit() override {} // The unit commits after its own staging.

  private:
    ContributionTransaction &inner;
};

class UnitContributions final : public ContributionRepository {
  public:
    explicit UnitContributions(const SqliteWorkSession &session)
        : repository(adopt_active_contribution_session, session) {}
    std::unique_ptr<ContributionTransaction> begin() override {
        if (!owned)
            owned = repository.begin();
        return std::make_unique<Borrowed>(*owned);
    }
    ContributionTransaction &transaction() {
        if (!owned)
            owned = repository.begin();
        return *owned;
    }
    void commit() { transaction().commit(); }

  private:
    SqliteContributionRepository repository;
    std::unique_ptr<ContributionTransaction> owned;
};

// A definitive refusal before any write ends its unit as an acknowledged read-only turn
// (175 A L40-41); a veto or a failure after staging rolls the unit back.
IntakeResult refused(const SqliteWorkSession &session, Status status) {
    session.commit();
    return {status};
}
IntakeResult aborted(const SqliteWorkSession &session, Status status) {
    session.rollback();
    return {status};
}
// A result with its H9 hold.
IntakeResult with_hold(IntakeResult result, std::optional<HoldReason> hold) {
    result.hold = hold;
    return result;
}
constexpr HoldReason overflow_hold = HoldReason::numeric_overflow;

// The newest earlier total this aggregate lane retained for the same metric, read inside
// the receipt turn that admits the next one (bounded pages, newest first).
std::optional<core::ReceiptMoney> prior_total(const SqliteWorkSession &session, const Scope &scope,
                                              const Item &item) {
    QByteArray before = encode_receipt_uint64(std::numeric_limits<std::uint64_t>::max());
    for (;;) {
        auto args = scope_values(scope);
        args.append({item.key, before});
        const auto rows = session.execute(
            {"SELECT receipt_id,provenance FROM main.subathon_intake_entries WHERE installation=? "
             "AND provider=? AND account=? AND stream=? AND intake_ref<>? AND receipt_id<? "
             "ORDER BY receipt_id DESC LIMIT 64",
             args});
        for (const auto &row : rows) {
            const auto capture = load_capture(session, row[1].toByteArray());
            if (!capture || capture->item.award_class != "aggregate" ||
                capture->item.aggregate_metric != item.aggregate_metric)
                continue;
            const auto receipt =
                read_receipt(session, core::ReceiptId{decode_receipt_uint64(row[0].toByteArray())});
            return receipt ? receipt->original_facts.money : std::nullopt;
        }
        if (rows.size() < 64)
            return {};
        before = rows.back().front().toByteArray();
    }
}

bool custody_available(const SqliteWorkSession &s) {
    return server::detail::CatalogWriterAccess::verified_release(s) ||
           server::detail::CatalogWriterAccess::verified_v30(s) ||
           server::detail::CatalogWriterAccess::verified_v31(s) ||
           server::detail::CatalogWriterAccess::verified_v32(s) ||
           server::detail::CatalogWriterAccess::verified_v33(s) ||
           server::detail::CatalogWriterAccess::verified_v34(s) ||
           server::detail::CatalogWriterAccess::verified_v35(s) ||
           server::detail::CatalogWriterAccess::verified_v36(s) ||
           server::detail::CatalogWriterAccess::verified_v37(s) ||
           server::detail::CatalogWriterAccess::verified_v38(s);
}

// `stored` is set when this receipt is the original and gets its custody row.
bool stage_custody(const SqliteWorkSession &s, const ManagedInput &input,
                   const rule_intake::Cut &cut, bool &stored) {
    const auto evidence = select_evidence(s, input);
    if (evidence.status != EvidenceStatus::may_create)
        return evidence.status == EvidenceStatus::may_link ||
               evidence.status == EvidenceStatus::pending_original;
    const auto id = evidence.basis->receipt;
    const auto ref = rule_intake::context(id);
    // RI1: magic, one pause byte, remaining bytes are the single MVP author
    // (absent for an unknown author). The FK pins the original normalized entry.
    QByteArray document("RI1");
    document.append(char(cut.paused));
    if (cut.author)
        document.append(QByteArray::fromStdString(*cut.author));
    if (SqliteRetainedContextStore(s).retain(
            {{RetainedKind::arrival_context, ref},
             document,
             ConfigurationReference{input.receipt.arrival.configuration_ref}}) !=
        RetainDisposition::inserted)
        return false;
    (void)s.execute(
        {"INSERT INTO "
         "main.subathon_rule_intake(receipt_id,attempt_ordinal,installation,capture_ref,phase) "
         "VALUES(?,1,?,?,0)",
         {encode_receipt_uint64(id.value), input.scope.installation,
          QByteArray::fromStdString(ref)}});
    detail::require_changed_one(s);
    stored = true;
    return true;
}

// #1587: the received item in the form of an audit-only entry from before its profile had a proof.
// Custody beside such an entry is damage, so it then compares as it is.
std::optional<Item> recorded_form(const SqliteWorkSession &s, const OwnerInputs &inputs,
                                  const Entry &entry, const RetainedCapture &capture,
                                  const Item &item) {
    if (!inputs.recorded || entry.input.admission != IntakeAdmission::audit_only ||
        !capture.item.disjointness_proof.isEmpty() || !custody_available(s) ||
        !s.execute({"SELECT 1 FROM main.subathon_rule_intake WHERE receipt_id=?",
                    {encode_receipt_uint64(entry.attempt.receipt.value)}})
             .empty())
        return {};
    return inputs.recorded(entry.input.normalized, item);
}

IntakeResult receipt_unit(const SqliteWorkSession &session, const OwnerInputs &inputs,
                          const PhaseInput &request, const rule_intake::Capture &cut = {}) {
    const auto &scope = request.selection.scope;
    if (cut && !custody_available(session))
        return refused(session, Status::unavailable);
    if (!request.received || !request.received->identifier)
        return refused(session, Status::invalid_input);
    const auto &item = *request.received;
    const auto head = read_head(session, scope);
    if (!head || head->fence != request.selection.fence)
        return refused(session, Status::stale);
    const auto lane = read_lane(session, scope, head->fence.policy_revision);
    if (!lane)
        return refused(session, Status::stale);
    const auto classified =
        classify(*lane, item, receipt_identity(scope, item), request.slot_evidence);
    if (const auto *status = std::get_if<Status>(&classified))
        return refused(session, *status);
    auto admission = std::get<IntakeAdmission>(classified);
    // A shared receipt does not place an imported item outside the awards of an earlier path
    // (r3 L90-93), so on an import page it stays audit only (#1079, advisor decision 1079.2).
    if (admission == IntakeAdmission::creation_eligible_verified_support && !item.activity &&
        request.slot && request.slot_evidence &&
        request.slot_evidence->overlap == Overlap::canonical_identity) {
        const auto operation = read_slot_operation(session, scope, *request.slot);
        if (!operation)
            return refused(session, Status::stale);
        if (operation->imported)
            admission = IntakeAdmission::audit_only;
    }
    // #1002: live primary individual support without verified activity rests only on its
    // non-empty disjointness proof (classify holds empty bytes), which the registered
    // profile's validator decides. History slots keep their #780 evidence.
    const bool proof_dependent = !item.activity && !request.slot &&
                                 admission == IntakeAdmission::creation_eligible_verified_support;
    // An admitted key replays only with its complete immutable input: every Item field is
    // retained in the receipt (identity, facts), the entry (key, normalized bytes,
    // activity, slot, admission) or the AIC1 capture (the rest), and all must match. The
    // replay reads back the retained receipt and capture and never samples arrival again
    // (V288I-1, V288I-2, V288I-8). The entry is read before the validator, which is never
    // called for a retained key; its verdict is not compared, so a later profile revision
    // replays the retained admission or hold (#1002 R1002-1).
    if (const auto retained = read_entry(session, scope, request.key, head->fence)) {
        const auto &kept = retained->input;
        const auto &capture = retained->capture;
        const bool same_admission =
            kept.admission == admission ||
            (proof_dependent && kept.admission == IntakeAdmission::audit_only);
        const auto hold = receipt_hold(session, retained->attempt.receipt);
        const auto old =
            capture ? recorded_form(session, inputs, *retained, *capture, item) : std::nullopt;
        const auto &same = old ? *old : item;
        if (!capture || capture->item != captured_item(same) ||
            kept.normalized != same.normalized ||
            kept.receipt.identity != receipt_identity(scope, same) ||
            kept.receipt.facts != same.facts || kept.activity != same.activity ||
            kept.history != request.slot || !same_admission)
            return with_hold(refused(session, Status::conflict), hold);
        const auto replay = read_attempt(session, kept, retained->attempt);
        if (retained->attempt.ordinal == 1 && custody_available(session) &&
            credit_for(session, retained->attempt.receipt, scope.installation) ==
                Credit::inconsistent)
            return refused(session, Status::conflict);
        session.commit();
        return {managed_status(replay.status), retained->attempt, {}, {}, {}, {}, hold};
    }
    // API-882 H6 for the routes without run_item's routing read (history slots, run_phase,
    // order list A and B.3): a reason-1 hold owns the key, or the identity is held for overflow.
    const bool v28 = holds::available(session);
    const auto identity = receipt_identity(scope, item);
    if (v28 && holds::overflow_at(session, scope, request.key, nullptr) != holds::AtKey::free)
        return with_hold(refused(session, Status::conflict), overflow_hold);
    if (v28 && holds::identity_held(session, identity))
        return refused(session, Status::conflict);
    // A new history receipt without a verified activity needs its page's evidence. A slot alone,
    // as run_phase passes it, proves nothing, so nothing is written (#1079, decision 1079.4).
    if (request.slot && !request.slot_evidence && !item.activity)
        return refused(session, Status::unproved);
    if (proof_dependent) {
        // C-13 (288.19): live disjoint support without verified activity is admitted only
        // for the overlap set's current registered primary source under the installation's
        // current policy. The verdict below adds to this guard (R1002-3).
        const auto policies = session.execute(
            {"SELECT max(revision) FROM main.subathon_intake_policies WHERE installation=?",
             {scope.installation}});
        if (policies.size() != 1 ||
            policies.front().front().toLongLong() != head->fence.policy_revision)
            return refused(session, Status::held);
        // Only `proved` from the currently registered profile's validator admits; a refusal
        // or a profile without a validator holds the observation as audit only (r3 S8).
        if (!inputs.disjointness ||
            inputs.disjointness(request.selection, item) != DisjointnessVerdict::proved)
            admission = IntakeAdmission::audit_only;
    }
    auto support = request.captured ? *request.captured : inputs.capture(item);
    if (inputs.bind_arrival && !request.slot)
        inputs.bind_arrival(support.arrival);
    if (!exact_agrees(support, item.facts.money))
        return refused(session, Status::invalid_input);
    if (admission == IntakeAdmission::creation_eligible_verified_support) {
        if (const auto status =
                effective_conditions(session, scope, *head, request.slot, support.conditions);
            status != Status::committed)
            return refused(session, status);
        // API-882 H4 (order list A.5-A.9): only creation-eligible individual support is
        // classified; an overflow of an identity without a receipt is held (H5).
        if (const auto overflow = item_overflow(scope, item, support.arrival)) {
            switch (holds::classify(overflow->amount)) {
            case holds::Amount::too_long:
                return refused(session, Status::limit_exceeded);
            case holds::Amount::malformed:
                return refused(session, Status::invalid_input);
            case holds::Amount::ordinary:
                break;
            case holds::Amount::overflow:
                // Step 5: a received identity takes the ordinary conflict attempt below.
                if (holds::received(session, identity))
                    break;
                if (!v28)
                    return refused(session, Status::unavailable); // CD-4
                switch (holds::write_overflow(session, scope, request.key, *overflow)) {
                case holds::Write::limit:
                    return refused(session, Status::limit_exceeded);
                case holds::Write::conflict:
                    return refused(session, Status::conflict);
                case holds::Write::full:
                    return refused(session, Status::quarantine_full);
                case holds::Write::held:
                    break;
                }
                if (request.before_commit && !request.before_commit())
                    return aborted(session, Status::unavailable);
                session.commit();
                return {Status::held, {}, {}, {}, {}, {}, overflow_hold};
            }
        }
        // CD-4: below head 28 a new support receipt with a payment reference would need the
        // registry. It is unavailable before admission writes anything, so the chain reports
        // it; a refusal in the extension stage would roll the unit back without a result.
        if (!v28 && item.kind == ContributionObservationKind::support &&
            item.facts.payment_reference && !holds::received(session, identity))
            return refused(session, Status::unavailable);
    }
    std::optional<rule_intake::Cut> captured_cut;
    if (cut && admission == IntakeAdmission::creation_eligible_verified_support &&
        !holds::received(session, identity)) {
        captured_cut = cut(session);
        if (!captured_cut)
            return refused(session, Status::unavailable);
        if (captured_cut->author &&
            (captured_cut->author->empty() || captured_cut->author->size() > 4096))
            return refused(session, Status::invalid_input);
        if (captured_cut->paused)
            support.conditions.review = core::ContributionReview::pending;
        if (captured_cut->valuation) {
            captured_cut->valuation(session, item, support);
            if (!exact_agrees(support, item.facts.money))
                return refused(session, Status::invalid_input);
        }
    }
    const RetainedCapture capture{captured_item(item), std::move(support)};
    const auto document = encode_capture(capture);
    if (document.isEmpty())
        return refused(session, Status::limit_exceeded);
    const bool exact = capture.support.valuation.exact.has_value();
    const ManagedInput input{scope,
                             request.key,
                             item.normalized,
                             exact ? capture_key(document) : document,
                             {receipt_identity(scope, item), item.facts, capture.support.arrival},
                             item.activity,
                             admission,
                             request.slot,
                             {},
                             {},
                             head->fence,
                             {},
                             item.kind == ContributionObservationKind::confirmation
                                 ? ManagedKind::confirmation
                                 : ManagedKind::support}; // §2: Item::kind
    if (request.prior && lane->aggregate && item.award_class == "aggregate")
        *request.prior = prior_total(session, scope, item);
    bool held = false, custody = false;
    const auto stage = [&] {
        if (exact) {
            const auto kept = SqliteRetainedContextStore(session).retain(
                {{RetainedKind::arrival_context, input.capture.toStdString()},
                 document,
                 ConfigurationReference{input.receipt.arrival.configuration_ref}});
            if (kept != RetainDisposition::inserted && kept != RetainDisposition::already_present)
                return false;
        }
        if (captured_cut && !stage_custody(session, input, *captured_cut, custody))
            return false;
        return !request.before_commit || request.before_commit();
    };
    const auto managed = detail::admit_managed_held(session, input, stage, held);
    return {managed_status(managed.status),
            managed.attempt,
            {},
            {},
            {},
            {},
            held ? std::optional{HoldReason::repeated_payment_reference} : std::nullopt,
            custody && managed.status == ManagedStatus::committed};
}

// A held receipt (API-882 H3) creates its own contribution with review pending whatever the
// catch-up mode, so review blocks dispatch.
IntakeResult evidence_unit(const SqliteWorkSession &session, const Entry &entry,
                           const std::function<bool()> &before_commit, bool held,
                           const EvidenceSelection *preselected) {
    const auto &input = entry.input;
    const auto stage = [&](IntakeDisposition disposition) {
        const auto staged = stage_intake_disposition(session, input, entry.attempt, disposition);
        return staged == HistoryStatus::staged || staged == HistoryStatus::exact_replay;
    };
    const auto finish = [&](IntakeResult result, UnitContributions *contributions = nullptr) {
        if (before_commit && !before_commit())
            return aborted(session, Status::unavailable);
        if (contributions)
            contributions->commit();
        else
            session.commit();
        return result;
    };
    // A retry or conflicting attempt, or an audit-only entry, settles as observed only.
    if (input.admission == IntakeAdmission::audit_only ||
        entry.disposition != core::ReceiptDisposition::created) {
        const auto staged = stage_intake_disposition(session, input, entry.attempt,
                                                     IntakeDisposition::observed_only);
        if (staged != HistoryStatus::staged && staged != HistoryStatus::exact_replay)
            return aborted(session, Status::conflict);
        // An already settled entry replays exactly; a fresh settlement reports its class.
        const auto status =
            staged == HistoryStatus::exact_replay                     ? Status::exact_replay
            : entry.disposition == core::ReceiptDisposition::conflict ? Status::conflict
            : entry.disposition == core::ReceiptDisposition::retry    ? Status::exact_replay
                                                                      : Status::held;
        return finish({status, entry.attempt});
    }
    const auto &capture = entry.capture;
    if (!capture)
        return refused(session, Status::conflict);

    const bool confirmation = input.admission == IntakeAdmission::confirmation_only;
    if (!confirmation) {
        const auto selected = preselected ? *preselected : select_evidence(session, input);
        if (selected.status == EvidenceStatus::inconsistent_original)
            return refused(session, Status::conflict);
        if (selected.status == EvidenceStatus::pending_original) {
            if (!stage(IntakeDisposition::waiting_original))
                return aborted(session, Status::conflict);
            return finish({Status::pending_original, entry.attempt});
        }
    }
    const auto &receipt = input.receipt;
    auto conditions = capture->support.conditions;
    if (held)
        conditions.review = core::ContributionReview::pending;
    const ContributionObservation observation{
        {entry.attempt.receipt, receipt.identity, receipt.facts, receipt.arrival},
        confirmation ? ContributionObservationKind::confirmation
                     : ContributionObservationKind::support,
        capture->item.evidence,
        input.activity,
        confirmation ? std::nullopt : std::optional{conditions}};
    UnitContributions contributions(session);
    const auto linked = ContributionEvidenceService(contributions).observe(observation);
    if (preselected && !input.activity) {
        // Rule custody already verified this exact unkeyed original in this transaction.
        // Only the new observation and its CID need reconciliation after observe().
        if (linked.disposition != ContributionLinkDisposition::created || !linked.contribution_id)
            return aborted(session, Status::conflict);
        const auto cid = encode_contribution_id(*linked.contribution_id);
        const auto receipt_id = encode_receipt_uint64(entry.attempt.receipt.value);
        const auto updated = session.execute(
            {"UPDATE main.subathon_intake_entries SET phase=3,contribution_id=? "
             "WHERE receipt_id=? AND attempt_ordinal=1 AND phase IN (1,2) AND disposition=0 "
             "AND contribution_id IS NULL AND EXISTS ("
             "SELECT 1 FROM main.subathon_contribution_observations o "
             "JOIN main.subathon_contributions c USING(contribution_id) "
             "WHERE o.receipt_id=? AND o.contribution_id=? AND o.kind=0 "
             "AND o.activity_provider IS NULL AND c.activity_provider IS NULL "
             "AND c.original_receipt_id=o.receipt_id) RETURNING 1",
             {cid, receipt_id, receipt_id, cid}});
        if (updated.size() != 1)
            return aborted(session, Status::conflict);
    } else if (!stage(IntakeDisposition::evidence_committed))
        return aborted(session, Status::conflict);
    IntakeResult result{Status::linked, entry.attempt, linked.contribution_id};
    switch (linked.disposition) {
    case ContributionLinkDisposition::created:
        result.status = state_status({observation.evidence, conditions});
        break;
    case ContributionLinkDisposition::linked:
        break;
    case ContributionLinkDisposition::duplicate:
        result.status = Status::exact_replay;
        break;
    case ContributionLinkDisposition::unresolved:
        result.status = Status::pending_original;
        break;
    }
    return finish(result, &contributions);
}

IntakeResult evidence_unit(const SqliteWorkSession &session, const Entry &entry,
                           const std::function<bool()> &before_commit, bool held) {
    return evidence_unit(session, entry, before_commit, held, nullptr);
}

// The original's own entry retains one plan; a linked peer captures nothing.
IntakeResult capture_unit(const SqliteWorkSession &session, const Entry &entry,
                          const PhaseInput &request, bool marked = false) {
    const auto &input = entry.input;
    if (input.admission == IntakeAdmission::audit_only)
        return refused(session, Status::held);
    if (!entry.contribution)
        return refused(session, Status::pending_original);
    if (input.admission == IntakeAdmission::confirmation_only)
        return refused(session, Status::linked);
    const auto &capture = entry.capture;
    if (!capture)
        return refused(session, Status::conflict);
    UnitContributions contributions(session);
    auto &transaction = contributions.transaction();
    std::optional<ContributionRecord> record;
    if (input.activity) {
        record = transaction.find_activity(input.activity->identity);
    } else if (const auto own = transaction.find_receipt(entry.attempt.receipt)) {
        // Unkeyed support is its own original; nothing else links to it.
        const auto &observed = own->observation;
        if (own->contribution_id && observed.support_conditions)
            record = ContributionRecord{
                *own->contribution_id,    {},
                observed.receipt.id,      observed.receipt.facts,
                observed.receipt.arrival, {observed.evidence, *observed.support_conditions}};
    }
    if (!record || record->id != *entry.contribution)
        return refused(session, Status::conflict);
    IntakeResult result{state_status(record->state), entry.attempt, record->id};
    if (record->original_receipt_id != entry.attempt.receipt)
        return refused(session, Status::linked);

    const auto ref =
        marked ? rule_intake::plan(entry.attempt.receipt) : plan_ref(input.scope, input.intake_ref);
    const SqliteApplicationPlanStore plans(session);
    // A retained plan replays exactly; resumed application still uses its command.
    if (plans.find(ref))
        result.status = Status::exact_replay;
    else {
        const auto event = ref + "/event";
        const core::CapturedPlanRevision initial{1,
                                                 {},
                                                 {{event,
                                                   {},
                                                   event,
                                                   record->original_receipt_id,
                                                   input.receipt.identity,
                                                   record->original_facts,
                                                   record->original_arrival,
                                                   record->id},
                                                  record->state,
                                                  capture->support.valuation,
                                                  capture->support.requests},
                                                 capture->support.rules,
                                                 capture->support.modifiers,
                                                 {}};
        if (plans.retain_initial(ref, initial) != SqlitePlanInitialDisposition::inserted)
            return aborted(session, Status::conflict);
    }
    if (marked) {
        // An unkeyed observation records the arrival conditions. Read today's
        // contribution separately so a later independent blocker still wins.
        const SqliteApplicationBundleStore bundles(session);
        const auto current = bundles.read_inputs({ref, 1}, ApplicationSubjectKind::contribution);
        if (!current.inputs || !current.inputs->current_contribution)
            return aborted(session, Status::conflict);
        const auto &now = current.inputs->current_contribution->contribution;
        if (now.id != record->id || now.original_receipt_id != entry.attempt.receipt ||
            bundles.lookup_original_claim(
                {ApplicationSubjectKind::contribution, entry.attempt.receipt, record->id}))
            return aborted(session, Status::conflict);
        result.status = state_status(now.state);
        const bool eligible = core::assess_contribution_eligibility(now.state).blockers.empty();
        (void)session.execute(
            {"UPDATE main.subathon_rule_intake SET phase=? WHERE phase=1 AND receipt_id=? AND "
             "contribution_id=?",
             {eligible ? 2 : 3, encode_receipt_uint64(entry.attempt.receipt.value),
              encode_contribution_id(record->id)}});
        detail::require_changed_one(session);
    } else if (request.command && request.principal &&
               core::assess_contribution_eligibility(record->state).blockers.empty()) {
        OriginalApplicationCommand command;
        command.operation = {"api006.intake", ref};
        command.receipt_id = record->original_receipt_id;
        command.contribution_id = record->id;
        command.plan = {ref, 1};
        command.principal = *request.principal;
        *request.command = std::move(command);
    }
    if (request.before_commit && !request.before_commit())
        return aborted(session, Status::unavailable);
    contributions.commit();
    return result;
}
} // namespace

// Never infer successful credit just from phase 4. The tagged claim lookup validates
// the historical bundle, including its result, independently of today's head.
Credit credit_for(const SqliteWorkSession &s, core::ReceiptId id, const QByteArray &installation) {
    const auto receipt = encode_receipt_uint64(id.value);
    const auto rows =
        s.execute({"SELECT r.installation,r.contribution_id,e.contribution_id,e.installation "
                   "FROM main.subathon_rule_intake r LEFT JOIN main.subathon_intake_entries e "
                   "USING(receipt_id,attempt_ordinal) WHERE r.receipt_id=? AND r.phase=4",
                   {receipt}});
    if (rows.empty())
        return Credit::absent;
    const auto &row = rows.front();
    if (row[0].toByteArray() != installation || row[3].toByteArray() != installation ||
        row[1].toByteArray() != row[2].toByteArray())
        return Credit::inconsistent;
    const auto cid = decode_contribution_id(row[1].toByteArray());
    const auto claim = SqliteApplicationBundleStore(s).lookup_original_claim(
        {ApplicationSubjectKind::contribution, id, cid});
    if (!claim || claim->kind != SqliteOriginalClaimKind::subject)
        return Credit::inconsistent;
    const auto &intent = claim->existing.intent;
    const auto &op = intent.operation;
    const auto original = SqliteApplicationPlanStore(s).find_revision(rule_intake::plan(id), 1);
    const bool matches =
        original && original->revision.captured.event.receipt_id == id &&
        original->revision.captured.event.contribution_id == cid && intent.receipt_id == id &&
        intent.contribution_id == cid &&
        intent.subject_kind == ApplicationSubjectKind::contribution &&
        intent.kind == ApplicationOperationKind::original &&
        op.operation_scope == installation.toStdString() &&
        intent.plan.plan_ref == "rule-chain.plan:" + op.operation_ref &&
        claim->existing.result.format_ref == "rule-chain.unit-result.v1" &&
        s.execute(
             {"SELECT 1 FROM main.subathon_rule_chain_units u JOIN main.subathon_contributions "
              "c ON c.original_receipt_id=u.receipt_id WHERE u.installation_ref=? AND "
              "u.root_ref=? "
              "AND u.receipt_id=? AND u.operation_scope=? AND u.operation_ref=? "
              "AND u.pass_document IS NOT NULL AND c.contribution_id=? AND c.application=1",
              {installation, QByteArray::fromStdString(rule_intake::root(id)), receipt,
               QByteArray::fromStdString(op.operation_scope),
               QByteArray::fromStdString(op.operation_ref), encode_contribution_id(cid)}})
                .size() == 1;
    return matches ? Credit::committed : Credit::inconsistent;
}

IntakeResult advance_rule(const SqliteWorkContext &context, const IntakeOwner &owner) {
    const auto s = context.begin();
    const auto &installation = owner.startup.configuration.installation;
    if (!custody_available(s) || !detail::local_installation(s, installation))
        return refused(s, Status::unavailable);
    // Keep the cursor and scope exclusions local to this writer turn. A fresh drive
    // must see any regrant, including for an earlier receipt.
    SqlStatement candidates{
        "SELECT r.phase,r.receipt_id,e.provider,e.account,e.stream,e.intake_ref,"
        "e.epoch,e.policy_revision,e.generation,r.contribution_id,e.installation "
        "FROM main.subathon_rule_intake r INDEXED BY subathon_rule_intake_work "
        "LEFT JOIN main.subathon_intake_entries e USING(receipt_id,attempt_ordinal,installation) "
        "WHERE r.installation=? AND r.phase IN (0,1) AND (r.phase,r.receipt_id)>(?,?)",
        {installation, 0, encode_receipt_uint64(0)}};
    std::optional<Status> first;
    for (;;) {
        const auto pending = s.execute(
            {candidates.sql + " ORDER BY r.phase,r.receipt_id LIMIT 1", candidates.bindings});
        if (pending.empty())
            return refused(s, first.value_or(Status::committed));
        const auto &r = pending.front();
        if (r[10].toByteArray() != installation)
            return refused(s, Status::unavailable);
        candidates.bindings[1] = r[0];
        candidates.bindings[2] = r[1];

        const Scope scope{installation, r[2].toByteArray(), r[3].toByteArray(), r[4].toByteArray()};
        const auto access = authorized(owner.inputs, Action::resume, scope);
        if (access == Status::unavailable)
            return refused(s, access);
        const auto head = access == Status::denied ? std::nullopt : read_head(s, scope);
        if (!head || head->fence.epoch != r[6].toLongLong() ||
            head->fence.policy_revision != r[7].toLongLong() ||
            head->fence.generation != r[8].toByteArray()) {
            if (!first)
                first = access == Status::denied ? access : Status::stale;
            // Skip the whole denied scope in SQL. For a moved fence, keep its
            // current siblings. Neither costs a query per refused receipt.
            candidates.sql += " AND ((e.provider,e.account,e.stream) IS NOT (?,?,?)";
            candidates.bindings.append({scope.provider, scope.account, scope.stream});
            if (head) {
                candidates.sql += " OR (e.epoch,e.policy_revision,e.generation)=(?,?,?)";
                candidates.bindings.append(
                    {head->fence.epoch, head->fence.policy_revision, head->fence.generation});
            }
            candidates.sql += ")";
            continue;
        }

        const auto key = r[5].toByteArray();
        const auto receipt = r[1].toByteArray();
        const auto entry = read_entry(s, scope, key, head->fence);
        const bool evidence = r[0].toInt() == 0;
        // select_evidence checks exact replay and the retained original basis.
        // Only a pre-write conflict may pass. Once a unit starts, its result is final.
        if (!entry || entry->attempt.ordinal != 1 ||
            encode_receipt_uint64(entry->attempt.receipt.value) != receipt ||
            entry->disposition != core::ReceiptDisposition::created || entry->input.history ||
            entry->input.admission != IntakeAdmission::creation_eligible_verified_support ||
            !entry->capture) {
            if (!first)
                first = Status::conflict;
            continue;
        }
        const auto selected = select_evidence(s, entry->input);
        if (selected.basis != entry->attempt ||
            (evidence && (entry->contribution || selected.status != EvidenceStatus::may_create)) ||
            (!evidence && (!entry->contribution ||
                           encode_contribution_id(*entry->contribution) != r[9].toByteArray() ||
                           selected.status != EvidenceStatus::may_link ||
                           selected.original != entry->contribution))) {
            if (!first)
                first = Status::conflict;
            continue;
        }
        if (!evidence)
            return capture_unit(s, *entry, PhaseInput{{scope, head->fence, {}}, key}, true);
        // The evidence owner has staged the exact original CID by the time its
        // commit hook runs. A missing or linked original cannot advance custody.
        const auto stage = [&] {
            return s.execute({"UPDATE main.subathon_rule_intake SET phase=1,contribution_id=("
                              "SELECT e.contribution_id FROM main.subathon_intake_entries e "
                              "JOIN main.subathon_contributions c USING(contribution_id) WHERE "
                              "e.receipt_id=? "
                              "AND e.attempt_ordinal=1 AND e.phase=3 AND "
                              "c.original_receipt_id=e.receipt_id) "
                              "WHERE receipt_id=? AND phase=0 RETURNING 1",
                              {receipt, receipt}})
                       .size() == 1;
        };
        return evidence_unit(s, *entry, stage, receipt_hold(s, entry->attempt.receipt).has_value(),
                             &selected);
    }
}

IntakeResult run_unit(const SqliteWorkContext &context, const OwnerInputs &inputs, Phase phase,
                      const PhaseInput &request) {
    const auto session = context.begin();
    const auto &scope = request.selection.scope;
    // A unit of the owner chain runs under its route's action; a selected phase outside
    // the chain is a resumption and reacquires resume authority.
    const auto action = request.action            ? *request.action
                        : phase != Phase::receipt ? Action::resume
                        : request.slot            ? Action::page
                                                  : Action::live;
    if (const auto status = authorized(inputs, action, scope); status != Status::committed)
        return refused(session, status);
    if (phase == Phase::receipt)
        return receipt_unit(session, inputs, request);

    const auto head = read_head(session, scope);
    if (!head || head->fence != request.selection.fence)
        return refused(session, Status::stale);
    const auto entry = read_entry(session, scope, request.key, head->fence);
    if (!entry)
        return refused(session, Status::stale);
    // H9: every unit result past these checks carries its receipt's hold, except stale.
    const auto hold = receipt_hold(session, entry->attempt.receipt);
    // Custody survives redelivery through the legacy entry point. Only advance_rule
    // and the rule host may progress this original, even before its plan exists.
    if (custody_available(session) &&
        !session
             .execute(
                 {"SELECT 1 FROM main.subathon_rule_intake WHERE receipt_id=? AND "
                  "attempt_ordinal=?",
                  {encode_receipt_uint64(entry->attempt.receipt.value), entry->attempt.ordinal}})
             .empty()) {
        session.commit();
        return {Status::exact_replay, entry->attempt, {}, {}, {}, {}, hold};
    }
    IntakeResult result;
    switch (phase) {
    case Phase::evidence:
        result = evidence_unit(session, *entry, request.before_commit, hold.has_value());
        break;
    case Phase::capture:
        result = capture_unit(session, *entry, request);
        break;
    case Phase::application:
        // The original application service runs as its own unit of the owner chain; this
        // phase only confirms that the selected entry can supply its award subject.
        result = refused(session, entry->input.admission == IntakeAdmission::audit_only
                                      ? Status::held
                                      : Status::unavailable);
        break;
    case Phase::reconcile:
        session.rollback();
        result = {Status::exact_replay, entry->attempt, entry->contribution};
        break;
    case Phase::receipt:
        return refused(session, Status::invalid_input);
    }
    if (result.status != Status::stale)
        result.hold = hold;
    return result;
}

namespace {
// The exact non-negative difference of two decimal spellings in one currency.
std::optional<core::ReceiptMoney> increase(const core::ReceiptMoney &before,
                                           const core::ReceiptMoney &after) {
    if (before.currency != after.currency)
        return {};
    try {
        const auto a = core::parse_decimal(before.original_decimal);
        const auto b = core::parse_decimal(after.original_decimal);
        const auto scale_of = [](const std::string &text) {
            const auto dot = text.find('.');
            return dot == std::string::npos ? std::size_t{0} : text.size() - dot - 1;
        };
        const auto scale =
            std::max(scale_of(before.original_decimal), scale_of(after.original_decimal));
        if (b.value() <= a.value() || scale > core::maximum_decimal_digits)
            return {};
        boost::multiprecision::cpp_int power = 1;
        for (std::size_t i = 0; i < scale; ++i)
            power *= 10;
        const core::Exact scaled = (b.value() - a.value()) * power;
        if (denominator(scaled) != 1)
            return {};
        auto digits = numerator(scaled).str();
        if (digits.size() <= scale)
            digits.insert(0, scale + 1 - digits.size(), '0');
        if (scale)
            digits.insert(digits.size() - scale, ".");
        return core::ReceiptMoney{digits, after.currency};
    } catch (const std::exception &) {
        return {};
    }
}

struct LiveFacts {
    Status refusal{Status::committed};
    std::optional<Lane> lane;
    std::optional<QByteArray> cut;
    QByteArray cursor;
    // An admitted key's retained capture: a replay never samples arrival again.
    std::optional<CapturedSupport> retained;
    // A bound key: whether its stored input is an identified receipt or a quarantine slot.
    std::optional<bool> bound_identified;
    // API-882 H6: a reason-1 hold at the key (same: this Item's own overflow values) and the
    // item's identity held for overflow under any key.
    holds::AtKey held_key{holds::AtKey::free};
    bool held_identity{};
};

} // namespace

void run_item_units(const ChainPtr &chain, Item item, PhaseInput receipt, bool aggregate,
                    ItemDone done) {
    struct State {
        IntakeResult result;
        std::optional<OriginalApplicationCommand> command;
        std::optional<core::ReceiptMoney> prior;
    };
    auto state = std::make_shared<State>();
    const auto unit = [chain, state](Phase phase, PhaseInput request) {
        request.command = &state->command;
        request.principal = &chain->owner.execution;
        request.prior = &state->prior;
        request.action = request.slot ? Action::page : Action::live;
        return [chain, state, phase, request](SqliteWorkContext context) -> QVariant {
            state->result = run_unit(context, chain->owner.inputs, phase, request);
            return true;
        };
    };
    auto selected = receipt;
    selected.received.reset();
    selected.captured.reset();
    const auto selected_action = receipt.slot ? Action::page : Action::live;
    receipt.received = item;
    chain->turn(unit(Phase::receipt, receipt), [=](SqliteWorkResult receipt_work) {
        // An exact receipt replay continues from the retained receipt and capture, so an
        // interrupted item resumes its first unfinished unit (V288I-2).
        const bool replayed = state->result.status == Status::exact_replay;
        if (state->result.status != Status::committed && !replayed) {
            done(state->result, std::move(receipt_work));
            return;
        }
        const auto attempt = state->result.attempt;
        const auto done_item = [done, replayed](IntakeResult result, IntakeTerminal terminal) {
            if (replayed && result.status == Status::linked)
                result.status = Status::exact_replay;
            // API-882 H3: only the chain's final result reports a held receipt as held, after
            // capture in place of pending_review or after evidence in place of linked.
            if (result.hold == HoldReason::repeated_payment_reference &&
                (result.status == Status::pending_review || result.status == Status::linked))
                result.status = Status::held;
            done(std::move(result), std::move(terminal));
        };
        chain->turn(unit(Phase::evidence, selected), [=](SqliteWorkResult evidence_work) {
            auto result = state->result;
            if (aggregate && result.status == Status::held) {
                // An aggregate lane's first comparable total is its baseline (r3 L20).
                result = {Status::baseline_only, attempt};
                if (state->prior) {
                    result.aggregate_delta = increase(*state->prior, *item.facts.money);
                    result.status = result.aggregate_delta ? Status::committed : Status::unproved;
                }
            }
            const bool created =
                result.contribution &&
                (result.status == Status::committed || result.status == Status::pending_review ||
                 result.status == Status::record_only || result.status == Status::exact_replay);
            if (!created) {
                done_item(result, std::move(evidence_work));
                return;
            }
            chain->turn(unit(Phase::capture, selected), [=](SqliteWorkResult capture_work) {
                const auto captured = state->result;
                if (!state->command) {
                    done_item(captured, std::move(capture_work));
                    return;
                }
                // The application service reads the protected subject: current route
                // authority is reacquired right before it (288.20).
                if (const auto access =
                        authorized(chain->owner.inputs, selected_action, chain->selection.scope);
                    access != Status::committed) {
                    done_item({access, captured.attempt, captured.contribution},
                              std::move(capture_work));
                    return;
                }
                chain->apply(*state->command, [=](ApplicationServiceCompletion completion) {
                    auto applied = captured;
                    using D = ApplicationServiceDisposition;
                    switch (completion.response->disposition) {
                    case D::applied:
                        applied.status = Status::applied;
                        break;
                    case D::existing_operation:
                        applied.status = Status::exact_replay;
                        break;
                    case D::active_hold:
                    case D::held_numeric:
                    case D::held_policy:
                        applied.status = Status::held;
                        break;
                    default:
                        break; // The intake stays committed without an award.
                    }
                    done_item(applied, std::move(completion));
                });
            });
        });
    });
}

// The stored quarantine input of an unidentified live item: its reason and every typed
// Item field besides the key and the normalized bytes (kept in their own columns), so the
// shipped quarantine owner compares the complete input on a replay (r3 L131, V288I-11).
QByteArray quarantine_input(const Item &item) {
    QByteArray bytes("unidentified\n");
    QDataStream out(&bytes, QIODevice::Append);
    out.setVersion(QDataStream::Qt_6_0); // Stored, compared bytes never follow the build.
    // Each sub-field is its own length-framed element, optional ones behind a presence
    // flag, so no two inputs share an encoding (V288I-21).
    // Null and empty bytes are the same Item value, so both are written as empty (V288I-30).
    const auto field = [](const QByteArray &value) {
        return value.isNull() ? QByteArray("", 0) : value;
    };
    const auto text = [&](const std::optional<std::string> &value) {
        out << value.has_value() << field(QByteArray::fromStdString(value.value_or(std::string{})));
    };
    const auto link = [&](const std::optional<core::ReceiptLinkReference> &value) {
        text(value ? std::optional{value->identifier_namespace} : std::nullopt);
        text(value ? std::optional{value->opaque_id} : std::nullopt);
    };
    const auto &facts = item.facts;
    out << field(item.role) << field(item.identifier_namespace)
        << field(QByteArray::fromStdString(facts.event_type)) << quint32(facts.schema_version)
        << facts.source_timestamp_utc_ms.has_value()
        << qint64(facts.source_timestamp_utc_ms.value_or(0));
    text(facts.actor_id);
    text(facts.actor_display_name);
    text(facts.money ? std::optional{facts.money->original_decimal} : std::nullopt);
    text(facts.money ? std::optional{facts.money->currency} : std::nullopt);
    link(facts.payment_reference);
    link(facts.activity_reference);
    out << field(item.position) << field(item.membership_proof) << field(item.disjointness_proof);
    const auto &activity = item.activity;
    text(activity ? std::optional{activity->identity.origin.provider} : std::nullopt);
    text(activity ? std::optional{activity->identity.origin.source_account} : std::nullopt);
    text(activity ? std::optional{activity->identity.identifier_namespace} : std::nullopt);
    text(activity ? std::optional{activity->identity.opaque_id} : std::nullopt);
    text(activity ? std::optional{activity->verification_ref} : std::nullopt);
    out << int(item.source_time) << int(item.evidence) << int(item.kind) << field(item.award_class)
        << item.aggregate_metric.has_value() << field(item.aggregate_metric.value_or(QByteArray{}));
    return bytes;
}

// An unidentified live item takes a bounded quarantine slot under its local intake key
// (r3 L131); a resumed key keeps its retained arrival (V288I-5).
void quarantine_live(const ChainPtr &chain, const Item &item) {
    auto status = std::make_shared<Status>(Status::committed);
    chain->turn(
        [chain, item, status](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            const auto &scope = chain->selection.scope;
            *status = authorized(chain->owner.inputs, Action::live, scope);
            if (*status == Status::committed) {
                auto key = scope_values(scope);
                key.append(item.key);
                const auto retained = session.execute(
                    {"SELECT arrival_ms FROM main.subathon_intake_entries WHERE installation=? "
                     "AND provider=? AND account=? AND stream=? AND intake_ref=?",
                     key});
                switch (stage_quarantine(
                    session,
                    {scope, item.key, item.normalized, quarantine_input(item),
                     retained.size() == 1
                         ? retained.front().front().toLongLong()
                         : chain->owner.inputs.capture(item).arrival.server_timestamp_utc_ms,
                     chain->selection.fence})) {
                case QuarantineStatus::staged:
                    *status = Status::held;
                    break;
                case QuarantineStatus::exact_replay:
                    *status = Status::exact_replay;
                    break;
                case QuarantineStatus::quarantine_full:
                    *status = Status::quarantine_full;
                    break;
                case QuarantineStatus::intake_limit:
                    *status = Status::limit_exceeded;
                    break;
                case QuarantineStatus::stale:
                    *status = Status::stale;
                    break;
                case QuarantineStatus::invalid_authority:
                    *status = Status::denied;
                    break;
                case QuarantineStatus::wrong_scope:
                case QuarantineStatus::conflict:
                    *status = Status::conflict;
                    break;
                }
            }
            // A staged slot commits; a replay or refusal before any write is read-only.
            session.commit();
            return true;
        },
        [chain, status](SqliteWorkResult work) { chain->finish({*status}, std::move(work)); });
}

void receive_only(const ChainPtr &chain, const Item &item, PhaseInput request,
                  rule_intake::Capture cut) {
    request.received = item;
    auto result = std::make_shared<IntakeResult>();
    chain->turn(
        [chain, request = std::move(request), cut = std::move(cut),
         result](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            const auto &inputs = chain->owner.inputs;
            const auto status = authorized(inputs, Action::live, request.selection.scope);
            *result = status == Status::committed ? receipt_unit(s, inputs, request, cut)
                                                  : refused(s, status);
            return true;
        },
        [chain, result](SqliteWorkResult work) { chain->finish(*result, std::move(work)); });
}

void run_item(const ChainPtr &chain, Item item) { run_live(chain, std::move(item), {}); }

void run_live(const ChainPtr &chain, Item item, rule_intake::Capture cut) {
    auto facts = std::make_shared<LiveFacts>();
    const auto &selection = chain->selection;
    chain->turn(
        [chain, item, facts](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            const auto &scope = chain->selection.scope;
            // Current live authority is rechecked before the source readback.
            facts->refusal = authorized(chain->owner.inputs, Action::live, scope);
            const auto head =
                facts->refusal == Status::committed ? read_head(session, scope) : std::nullopt;
            if (facts->refusal == Status::committed &&
                (!head || head->fence != chain->selection.fence))
                facts->refusal = Status::stale;
            else if (facts->refusal == Status::committed &&
                     !(facts->lane = read_lane(session, scope, head->fence.policy_revision)))
                facts->refusal = Status::stale;
            if (head) {
                facts->cut = head->cut;
                facts->cursor = head->cursor;
                auto key = scope_values(scope);
                key.append(item.key);
                const auto rows = session.execute(
                    {"SELECT provenance,receipt_id IS NOT NULL FROM main.subathon_intake_entries "
                     "WHERE installation=? AND provider=? AND account=? AND stream=? AND "
                     "intake_ref=?",
                     key});
                if (rows.size() == 1)
                    facts->bound_identified = rows.front()[1].toBool();
                if (rows.size() == 1 && rows.front()[1].toBool())
                    if (const auto capture =
                            load_capture(session, rows.front().front().toByteArray()))
                        facts->retained = capture->support;
                if (holds::available(session)) {
                    const auto overflow = item_overflow(scope, item);
                    facts->held_key = holds::overflow_at(session, scope, item.key,
                                                         overflow ? &*overflow : nullptr);
                    facts->held_identity =
                        item.identifier &&
                        holds::identity_held(session, receipt_identity(scope, item));
                }
            }
            session.commit();
            return true;
        },
        [chain, item, facts, selection, cut](SqliteWorkResult work) {
            if (facts->refusal != Status::committed) {
                chain->finish({facts->refusal}, std::move(work));
                return;
            }
            const auto &lane = *facts->lane;
            // Bind the request's selection to the registered profile as #780 does: scope,
            // profile revision, cursor contract, generation and the current registry entry
            // (connector_history_profile.cpp:120, 175 A L37). It runs before the bound-key
            // branch, so a new key, a replay and a resumption all refuse `stale` on a
            // mismatch (V288I-3, V288I-20).
            const auto *profile =
                chain->owner.history ? chain->owner.history(selection.scope) : nullptr;
            const auto snapshot = profile ? profile->snapshot : nullptr;
            if (!snapshot || snapshot->scope != selection.scope ||
                snapshot->profile_revision != selection.profile ||
                snapshot->cursor_contract != facts->cursor ||
                snapshot->generation != selection.fence.generation ||
                profile->registry.select(selection.scope, selection.profile, facts->cursor) !=
                    snapshot) {
                chain->finish({Status::stale}, std::move(work));
                return;
            }
            // API-882 H6 (order list A.2a): a reason-1 hold owns the key. Only that overflow's
            // own identical Item replays; anything else conflicts, before any routing.
            if (facts->held_key != holds::AtKey::free) {
                chain->finish({facts->held_key == holds::AtKey::same ? Status::exact_replay
                                                                     : Status::conflict,
                               {},
                               {},
                               {},
                               {},
                               {},
                               overflow_hold},
                              std::move(work));
                return;
            }
            // A bound key compares with its stored input before any lane, aggregate, proof
            // or cut classification (288.27). Identified against quarantined input, or the
            // reverse, is a changed field: an acknowledged read-only conflict (V288I-17).
            if (facts->bound_identified) {
                if (*facts->bound_identified != item.identifier.has_value()) {
                    chain->finish({Status::conflict}, std::move(work));
                } else if (!item.identifier) {
                    quarantine_live(chain, item);
                } else {
                    PhaseInput receipt{selection, item.key};
                    receipt.captured = facts->retained;
                    if (cut) {
                        receive_only(chain, item, std::move(receipt), cut);
                        return;
                    }
                    run_item_units(chain, item, std::move(receipt), lane.aggregate,
                                   [chain](IntakeResult result, IntakeTerminal terminal) {
                                       chain->finish(std::move(result), std::move(terminal));
                                   });
                }
                return;
            }
            // API-882 H6 (A.3): at a free key an identity held for overflow conflicts, whatever
            // its routing would be.
            if (facts->held_identity) {
                chain->finish({Status::conflict}, std::move(work));
                return;
            }
            // An aggregate total needs the lane's own aggregate grant (r3 L20, S5).
            if (lane.aggregate != (item.award_class == "aggregate") ||
                (lane.aggregate && (!item.aggregate_metric || !item.facts.money))) {
                chain->finish({Status::held}, std::move(work));
                return;
            }
            if (!item.identifier) {
                quarantine_live(chain, item);
                return;
            }
            auto support = facts->retained ? *facts->retained : chain->owner.inputs.capture(item);
            // Only a primary or aggregate lane's own cut separates baseline-only input.
            if (lane.primary || lane.aggregate) {
                if (!snapshot->qualify_live_item) {
                    chain->finish({Status::stale}, std::move(work));
                    return;
                }
                const auto relation =
                    facts->cut ? snapshot->qualify_live_item(
                                     *facts->cut, {selection,
                                                   item.position,
                                                   {{selection.scope.provider.toStdString(),
                                                     selection.scope.account.toStdString()},
                                                    support.arrival,
                                                    item.facts,
                                                    item.evidence,
                                                    {}},
                                                   item.normalized})
                               : StartupPreCutRelation::Unknown;
                if (relation != StartupPreCutRelation::NewSide) {
                    chain->finish({relation == StartupPreCutRelation::BeforeCut
                                       ? Status::baseline_only
                                       : Status::unproved},
                                  std::move(work));
                    return;
                }
            }
            PhaseInput receipt{selection, item.key};
            receipt.captured = std::move(support);
            if (cut) {
                receive_only(chain, item, std::move(receipt), cut);
                return;
            }
            run_item_units(chain, item, std::move(receipt), lane.aggregate,
                           [chain](IntakeResult result, IntakeTerminal terminal) {
                               chain->finish(std::move(result), std::move(terminal));
                           });
        });
}

namespace {
// API-882 (connector-intake-holds-v1.md H4-H7, order list A): one AmountOverflow in one writer
// unit. No refusal writes; only the reason-1 row (H5) and its registry row commit.
IntakeResult overflow_unit(const SqliteWorkSession &session, const OwnerInputs &inputs,
                           const Selection &selection, const AmountOverflow &input) {
    const auto &scope = selection.scope;
    // A.1: live authority, source head and fence, lane, then scope (reported as conflict).
    if (const auto status = authorized(inputs, Action::live, scope); status != Status::committed)
        return refused(session, status);
    const auto head = read_head(session, scope);
    if (!head || head->fence != selection.fence)
        return refused(session, Status::stale);
    const auto lane = read_lane(session, scope, head->fence.policy_revision);
    if (!lane)
        return refused(session, Status::stale);
    if (!recovery::detail::matches_scope(scope, input.identity))
        return refused(session, Status::conflict);
    if (!holds::available(session))
        return refused(session, Status::unavailable); // CD-4: no hold below v28
    holds::Overflow overflow{input.identity, input.payment, input.currency, input.amount,
                             input.arrival};
    // A.2: key ownership; only this overflow's equal values replay, keeping the first arrival.
    switch (holds::overflow_at(session, scope, input.key, &overflow)) {
    case holds::AtKey::free:
        break;
    case holds::AtKey::same:
        return with_hold(refused(session, Status::exact_replay), overflow_hold);
    case holds::AtKey::other:
        return with_hold(refused(session, Status::conflict), overflow_hold);
    }
    // A.2b, A.3: an entry owns the key, or the identity is held under another key.
    if (holds::entry_at(session, scope, input.key) || holds::identity_held(session, input.identity))
        return refused(session, Status::conflict);
    // A.4 (owner item I2: A): a non-primary or aggregate lane refuses as held, no cut check.
    if (!lane->primary || lane->aggregate)
        return refused(session, Status::held);
    // A.5: H4 steps 1-3; an AmountOverflow that does not overflow is invalid input.
    switch (holds::classify(input.amount)) {
    case holds::Amount::too_long:
        return refused(session, Status::limit_exceeded);
    case holds::Amount::malformed:
    case holds::Amount::ordinary:
        return refused(session, Status::invalid_input);
    case holds::Amount::overflow:
        break;
    }
    // A.6: H4 step 5, a received identity.
    if (holds::received(session, input.identity))
        return refused(session, Status::conflict);
    if (inputs.bind_arrival)
        inputs.bind_arrival(overflow.arrival);
    switch (holds::write_overflow(session, scope, input.key, overflow)) {
    case holds::Write::limit:
        return refused(session, Status::limit_exceeded);
    case holds::Write::conflict:
        return refused(session, Status::conflict);
    case holds::Write::full:
        return refused(session, Status::quarantine_full);
    case holds::Write::held:
        break;
    }
    session.commit();
    return {Status::held, {}, {}, {}, {}, {}, overflow_hold};
}

// Authoritative verified record-only (r3 L228-231): the effective record-only policy with
// confirmed evidence, or proved nonpayment support with legitimately not-applicable
// evidence; unknown or unconfirmed evidence never qualifies.
bool verified_record_only(core::PaymentEvidence evidence, int policy, bool monetary) {
    return policy == int(core::EvidencePolicy::record_only) &&
           (evidence == core::PaymentEvidence::confirmed ||
            (evidence == core::PaymentEvidence::not_applicable && !monetary));
}

} // namespace

void run_overflow(const ChainPtr &chain, AmountOverflow overflow) {
    auto result = std::make_shared<IntakeResult>();
    chain->turn(
        [chain, overflow, result](SqliteWorkContext context) -> QVariant {
            *result =
                overflow_unit(context.begin(), chain->owner.inputs, chain->selection, overflow);
            return true;
        },
        [chain, result](SqliteWorkResult work) { chain->finish(*result, std::move(work)); });
}

void run_inspect(const ChainPtr &chain, Inspect inspect) {
    auto result = std::make_shared<IntakeResult>(IntakeResult{Status::committed});
    chain->turn(
        [chain, inspect, result](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            const auto &scope = chain->selection.scope;
            // Current Inspect authority is rechecked before any readback.
            const auto access = authorized(chain->owner.inputs, Action::inspect, scope);
            const auto head =
                access == Status::committed ? read_head(session, scope) : std::nullopt;
            if (access != Status::committed) {
                result->status = access;
            } else if (!head || head->fence != chain->selection.fence) {
                result->status = Status::stale;
            } else if (inspect.intake_key && holds::available(session) &&
                       holds::overflow_at(session, scope, *inspect.intake_key, nullptr) !=
                           holds::AtKey::free) {
                // API-882 H9: a reason-1 hold answers held with its reason and nothing else.
                result->status = Status::held;
                result->hold = overflow_hold;
            } else if (inspect.intake_key) {
                const auto entry = read_entry(session, scope, *inspect.intake_key, head->fence);
                if (entry && entry->contribution)
                    result->projection = [&]() -> std::optional<IntakeProjection> {
                        const auto cid = encode_contribution_id(*entry->contribution);
                        const auto rows = session.execute(
                            {"SELECT original_receipt_id,payment_evidence,evidence_policy,monetary "
                             "FROM "
                             "main.subathon_contributions WHERE contribution_id=?",
                             {cid}});
                        if (rows.size() != 1)
                            return {};
                        const core::ReceiptId original{
                            decode_receipt_uint64(rows.front()[0].toByteArray())};
                        const auto receipt = read_receipt(session, original);
                        // The source-time quality is the original arrival capture's.
                        const auto captures = session.execute(
                            {"SELECT provenance FROM main.subathon_intake_entries WHERE "
                             "receipt_id=? AND attempt_ordinal=1",
                             {rows.front()[0]}});
                        const auto capture =
                            captures.size() == 1
                                ? load_capture(session, captures[0][0].toByteArray(),
                                               receipt ? &receipt->original_facts : nullptr,
                                               receipt ? &receipt->original_arrival : nullptr)
                                : std::nullopt;
                        if (!receipt || !capture)
                            return {};
                        const auto credited = [&](ApplicationComponentKind kind) {
                            const auto sum = session.execute(
                                {"SELECT coalesce(sum(c.units),0) FROM "
                                 "main.subathon_app_components c "
                                 "JOIN main.subathon_app_operations o "
                                 "USING(operation_scope,operation_ref) WHERE o.receipt_id=? AND "
                                 "c.component_kind=?",
                                 {rows.front()[0], int(kind)}});
                            return sum.front().front().toLongLong();
                        };
                        const auto evidence = core::PaymentEvidence(rows.front()[1].toInt());
                        return IntakeProjection{*entry->contribution,
                                                original,
                                                evidence,
                                                capture->item.source_time,
                                                receipt->original_facts.source_timestamp_utc_ms,
                                                receipt->original_arrival.server_timestamp_utc_ms,
                                                credited(ApplicationComponentKind::main_delta),
                                                credited(ApplicationComponentKind::score),
                                                credited(ApplicationComponentKind::whole_count),
                                                verified_record_only(evidence,
                                                                     rows.front()[2].toInt(),
                                                                     rows.front()[3].toInt() != 0)};
                    }();
                if (entry) {
                    result->attempt = entry->attempt;
                    result->contribution = entry->contribution;
                    result->hold = receipt_hold(session, entry->attempt.receipt);
                }
            }
            session.commit();
            return true;
        },
        [chain, result](SqliteWorkResult work) { chain->finish(*result, std::move(work)); });
}
} // namespace owner

IntakeResult run_phase(const SqliteWorkContext &context, const OwnerInputs &inputs,
                       const PhaseRequest &request, const std::function<bool()> &before_commit) {
    return owner::run_unit(
        context, inputs, request.phase,
        {request.source, request.key, request.received, request.history, before_commit});
}

} // namespace subathon::server::connector_intake
