// SPDX-License-Identifier: GPL-3.0-or-later
// STREAMELEMENTS-002 (#371) contract revision 1. Each row runs synthetic
// channel.tips frames through the merged #369 ingest seam and checks the
// capture against values derived from spec v0.45 §3.2-3.3 and §14, advisor
// decisions 369.1-369.5 and docs/contracts/contribution-eligibility-v1.md.
// #882 owns the repeated-reference hold; no row exercises it.
#include "payment_contract_api.hpp"

#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace payment_fixture;
namespace core = subathon::core;
using Blocker = core::ContributionBlocker;

constexpr std::string_view base = R"json({
  "id":"delivery-1", "ts":"2026-01-02T03:04:06Z",
  "type":"message", "topic":"channel.tips", "room":"synthetic-room",
  "data":{
    "_id":"tip-1", "channel":"synthetic-room", "transactionId":"transaction-1",
    "provider":"synthetic-payment-provider", "status":"success", "approved":"allowed",
    "createdAt":"2026-01-02T04:04:05.123+01:00", "updatedAt":"2026-01-02T03:04:06Z",
    "donation":{"amount":4.2, "currency":"USD",
                "user":{"username":"Synthetic Donor"}}
  }
})json";

constexpr AcknowledgedRoute route{"synthetic-room", 1, "installation-1", "stream-1"};
constexpr AcknowledgedRoute other_room{"synthetic-room-2", 1, "installation-1", "stream-1"};
const core::ReceiptArrival arrival{1767323050100, "connection-1", "configuration-1", "modifiers-1"};
constexpr std::string_view policy_ref = "synthetic-policy-r1";

void require(bool ok, const char *message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

class RecordingOwner final : public HoldOwner, public CoverageJournal {
  public:
    explicit RecordingOwner(Status verdict) : verdict_(verdict) {}
    Status submit(Attempt attempt) override {
        calls.push_back(std::move(attempt));
        return verdict_;
    }
    Status retain_overflow(NumericOverflow) override { return Status::held; }
    void record(Gap) override { ++gaps; }

    std::vector<Attempt> calls;
    int gaps{};

  private:
    Status verdict_;
};

std::string changed(std::string input, std::string_view old, std::string_view replacement) {
    const auto index = input.find(old);
    require(index != std::string::npos && input.find(old, index + old.size()) == std::string::npos,
            "Fixture patch must match exactly once");
    input.replace(index, old.size(), replacement);
    return input;
}

// Setup through the merged #369 seam: one frame, one forwarded attempt.
Attempt forwarded(std::string_view frame, core::EvidencePolicy policy,
                  const AcknowledgedRoute &at = route, Status verdict = Status::admitted) {
    RecordingOwner owner(verdict);
    require(ingest(frame, at.generation, at, arrival, policy, owner, owner) == verdict &&
                owner.calls.size() == 1 && owner.gaps == 0,
            "Setup: the synthetic frame reaches the owner exactly once");
    return owner.calls.front();
}

// Independently written expectations.
PaymentKey key(std::string_view room, std::string_view transaction,
               std::string_view provider = "streamelements") {
    return {{std::string{provider}, std::string{room}},
            {"streamelements.transaction", std::string{transaction}}};
}

core::ContributionConditions conditions(core::ContributionReview review,
                                        core::EvidencePolicy policy,
                                        std::string_view amount = "4.2") {
    core::ContributionConditions c;
    c.valuation = {true, core::ReceiptMoney{std::string{amount}, "USD"}, std::nullopt, false};
    c.review = review;
    c.evidence_admission = {policy, std::string{policy_ref}, std::nullopt};
    c.application = core::ContributionApplication::not_applied;
    c.reversal = core::ContributionReversal::none;
    c.settlement = core::SettlementGate::unresolved;
    return c;
}

std::set<Blocker> blockers(const SupportCapture &capture) {
    return core::assess_contribution_eligibility({capture.evidence, capture.conditions}).blockers;
}

const auto accept = core::EvidencePolicy::accept_provider_report;
const auto not_required = core::ContributionReview::not_required;

// AC1/AC2: complete documented tip on the selected source.
void authoritative_confirmed() {
    const auto capture =
        capture_support(forwarded(base, accept), SourceAuthority::authoritative, policy_ref);
    require(capture.payment == key("synthetic-room", "transaction-1"),
            "The payment key is the exact origin plus the transaction reference");
    require(
        capture == SupportCapture{key("synthetic-room", "transaction-1"),
                                  core::PaymentEvidence::confirmed,
                                  conditions(not_required, accept)},
        "Documented success is confirmed evidence; the selected source needs no ordinary review");
    require(blockers(capture) ==
                std::set{Blocker::valuation_unresolved, Blocker::settlement_review_required},
            "Only the later valuation and settlement gates remain");
}

// AC1: redelivery with changed attempt metadata keeps one stable key.
void redelivery_same_key() {
    const auto first =
        capture_support(forwarded(base, accept), SourceAuthority::authoritative, policy_ref);
    auto next = changed(std::string(base), "delivery-1", "delivery-2");
    next = changed(std::move(next), R"("approved":"allowed")", R"("approved":"pending")");
    next = changed(std::move(next), R"("updatedAt":"2026-01-02T03:04:06Z")",
                   R"("updatedAt":"2026-01-02T03:04:10Z")");
    next = changed(std::move(next), "synthetic-payment-provider", "synthetic-relabelled-provider");
    const auto second =
        capture_support(forwarded(next, accept), SourceAuthority::authoritative, policy_ref);
    require(first.payment && second.payment && *first.payment == *second.payment &&
                *second.payment == key("synthetic-room", "transaction-1"),
            "Delivery ID, update time, moderation and provider label leave the key unchanged");
    require(second == SupportCapture{key("synthetic-room", "transaction-1"),
                                     core::PaymentEvidence::confirmed,
                                     conditions(not_required, accept)},
            "Pending moderation changes neither evidence nor review");
}

// AC1: a distinct tip repeating the transaction yields the same key, whatever its label.
void provider_label_excluded() {
    const auto first =
        capture_support(forwarded(base, accept), SourceAuthority::authoritative, policy_ref);
    auto next = changed(std::string(base), R"("_id":"tip-1")", R"("_id":"tip-2")");
    next = changed(std::move(next), "synthetic-payment-provider", "synthetic-other-label");
    const auto attempt = forwarded(next, accept);
    const auto second = capture_support(attempt, SourceAuthority::authoritative, policy_ref);
    require(first.payment && second.payment && *first.payment == *second.payment,
            "The provider label never splits one scoped transaction into two keys");
    require(attempt.receipt.identity.opaque_id == "tip-2" &&
                *second.payment == key("synthetic-room", "transaction-1"),
            "The key does not absorb the distinct receipt identity");
}

// AC1/AC4: the same transaction ID in another canonical room is another payment.
void room_scoped_key() {
    const auto here =
        capture_support(forwarded(base, accept), SourceAuthority::authoritative, policy_ref);
    auto frame =
        changed(std::string(base), R"("room":"synthetic-room")", R"("room":"synthetic-room-2")");
    frame = changed(std::move(frame), R"("channel":"synthetic-room")",
                    R"("channel":"synthetic-room-2")");
    const auto there = capture_support(forwarded(frame, accept, other_room),
                                       SourceAuthority::authoritative, policy_ref);
    require(here.payment && there.payment && *here.payment != *there.payment &&
                *there.payment == key("synthetic-room-2", "transaction-1"),
            "Equal transaction IDs under different origins stay distinct keys");
}

// AC4: equal name, amount, currency and source time never merge two payments.
void equal_facts_distinct_payments() {
    const auto first =
        capture_support(forwarded(base, accept), SourceAuthority::authoritative, policy_ref);
    auto frame = changed(std::string(base), R"("_id":"tip-1")", R"("_id":"tip-9")");
    frame = changed(std::move(frame), "transaction-1", "transaction-9");
    frame = changed(std::move(frame), "delivery-1", "delivery-9");
    const auto attempt = forwarded(frame, accept);
    const auto second = capture_support(attempt, SourceAuthority::authoritative, policy_ref);
    require(first.payment && second.payment && *first.payment != *second.payment &&
                *second.payment == key("synthetic-room", "transaction-9"),
            "Identical donor, amount and time with another transaction are another payment");
    require(second.conditions == first.conditions,
            "Equal facts yield equal conditions and no shared key");
}

// AC4: an identical copy under another provider origin is never the same payment.
void cross_provider_origin() {
    const auto attempt = forwarded(base, accept);
    auto copy = attempt;
    copy.receipt.identity.origin = {"synthetic-other-service", "synthetic-room"};
    const auto own = capture_support(attempt, SourceAuthority::authoritative, policy_ref);
    const auto other = capture_support(copy, SourceAuthority::authoritative, policy_ref);
    require(own.payment && other.payment && *own.payment != *other.payment &&
                *other.payment == key("synthetic-room", "transaction-1", "synthetic-other-service"),
            "Equal transaction text, donor, amount and time across providers stay distinct");
}

// AC5 at this seam: on one receipt identity, each attempt keeps its own reference
// (C1 never substitutes the original). Retaining both attempts is the merged
// receipt-intake-v1 conflict path, not this pure capture.
void transaction_conflict_diagnostic() {
    const auto original = forwarded(base, accept);
    auto frame = changed(std::string(base), "delivery-1", "delivery-2");
    frame = changed(std::move(frame), "transaction-1", "transaction-2");
    const auto conflicting = forwarded(frame, accept, route, Status::conflict);
    require(conflicting.receipt.identity == original.receipt.identity,
            "Setup: both attempts carry the one receipt identity");
    const auto first = capture_support(original, SourceAuthority::authoritative, policy_ref);
    const auto second = capture_support(conflicting, SourceAuthority::authoritative, policy_ref);
    require(first.payment && second.payment &&
                *first.payment == key("synthetic-room", "transaction-1") &&
                *second.payment == key("synthetic-room", "transaction-2"),
            "Each attempt on one receipt keeps its own transaction in its key");
}

// C1: a hand-edited attempt without a reference gets no key; nothing else changes.
void missing_reference() {
    auto attempt = forwarded(base, accept);
    attempt.receipt.facts.payment_reference.reset();
    const auto capture = capture_support(attempt, SourceAuthority::authoritative, policy_ref);
    require(capture == SupportCapture{std::nullopt, core::PaymentEvidence::confirmed,
                                      conditions(not_required, accept)},
            "No reference means no key, never one made from other fields");
}

// AC2: rejected moderation never lowers documented payment evidence.
void moderation_rejected_confirmed() {
    const auto frame =
        changed(std::string(base), R"("approved":"allowed")", R"("approved":"rejected")");
    const auto capture =
        capture_support(forwarded(frame, accept), SourceAuthority::authoritative, policy_ref);
    require(capture.evidence == core::PaymentEvidence::confirmed,
            "Payment evidence follows status alone, not rejected moderation");
    require(capture == SupportCapture{key("synthetic-room", "transaction-1"),
                                      core::PaymentEvidence::confirmed,
                                      conditions(not_required, accept)},
            "Rejected moderation neither rejects review nor changes any other dimension");
}

// AC2: allowed moderation never stands in for missing payment evidence.
void moderation_allowed_unknown() {
    const auto frame = changed(std::string(base), R"("status":"success", )", "");
    const auto capture =
        capture_support(forwarded(frame, accept), SourceAuthority::authoritative, policy_ref);
    require(capture.evidence == core::PaymentEvidence::unknown &&
                capture.conditions.review == not_required &&
                !capture.conditions.evidence_admission.review_decision,
            "Allowed moderation is neither payment evidence nor a review decision");
    require(capture == SupportCapture{key("synthetic-room", "transaction-1"),
                                      core::PaymentEvidence::unknown,
                                      conditions(not_required, accept)},
            "Absent status stays unknown in the capture");
}

// AC3: unknown status reaches each configured §14 policy with its label.
void unknown_policy(core::EvidencePolicy policy, std::set<Blocker> expected) {
    const auto frame = changed(std::string(base), "success", "vendor-future-status");
    const auto capture =
        capture_support(forwarded(frame, policy), SourceAuthority::authoritative, policy_ref);
    require(capture.conditions.evidence_admission ==
                core::EvidenceAdmission{policy, std::string{policy_ref}, std::nullopt},
            "The configured evidence policy and its reference are captured unchanged");
    require(capture == SupportCapture{key("synthetic-room", "transaction-1"),
                                      core::PaymentEvidence::unknown,
                                      conditions(not_required, policy)},
            "Unknown status stays unknown under every policy");
    require(blockers(capture) == expected,
            "Eligibility follows the contribution-eligibility table");
}

// AC3: a mirrored source is recorded without progression and keeps its evidence.
void mirror_record_only() {
    const auto capture =
        capture_support(forwarded(base, accept), SourceAuthority::mirror, policy_ref);
    require(capture.conditions.evidence_admission ==
                core::EvidenceAdmission{core::EvidencePolicy::record_only, std::string{policy_ref},
                                        std::nullopt},
            "A non-selected mirror is recorded without credit");
    require(capture == SupportCapture{key("synthetic-room", "transaction-1"),
                                      core::PaymentEvidence::confirmed,
                                      conditions(not_required, core::EvidencePolicy::record_only)},
            "The mirror keeps its payment key and confirmed label for diagnostics");
    require(blockers(capture) == std::set{Blocker::record_only_policy,
                                          Blocker::valuation_unresolved,
                                          Blocker::settlement_review_required},
            "Record-only blocks progression even with confirmed evidence");
}

// AC3: with no selected source the input is exposed to ordinary review.
void unselected_review() {
    const auto capture =
        capture_support(forwarded(base, accept), SourceAuthority::unselected, policy_ref);
    require(capture.conditions.review == core::ContributionReview::pending &&
                capture.conditions.evidence_admission.policy == accept,
            "An unselected source goes to review and keeps the configured evidence policy");
    require(capture == SupportCapture{key("synthetic-room", "transaction-1"),
                                      core::PaymentEvidence::confirmed,
                                      conditions(core::ContributionReview::pending, accept)},
            "Only the review dimension reflects the missing source selection");
    require(blockers(capture) == std::set{Blocker::review_pending, Blocker::valuation_unresolved,
                                          Blocker::settlement_review_required},
            "Review is pending alongside the later valuation and settlement gates");
}

// AC3: an unselected source keeps a stricter configured policy; unknown evidence
// then needs both ordinary review and the evidence review.
void unselected_evidence_review() {
    const auto review = core::EvidencePolicy::require_evidence_review;
    const auto frame = changed(std::string(base), "success", "vendor-future-status");
    const auto capture =
        capture_support(forwarded(frame, review), SourceAuthority::unselected, policy_ref);
    require(capture.conditions.evidence_admission ==
                    core::EvidenceAdmission{review, std::string{policy_ref}, std::nullopt} &&
                capture.conditions.review == core::ContributionReview::pending,
            "An unselected source never relaxes the configured evidence policy");
    require(capture == SupportCapture{key("synthetic-room", "transaction-1"),
                                      core::PaymentEvidence::unknown,
                                      conditions(core::ContributionReview::pending, review)},
            "Unknown evidence stays unknown on an unselected source");
    require(blockers(capture) ==
                std::set{Blocker::review_pending, Blocker::evidence_review_required,
                         Blocker::valuation_unresolved, Blocker::settlement_review_required},
            "Ordinary review and evidence review are both required");
}

// §3.5: the original amount lexeme reaches valuation unchanged.
void exact_money_lexeme() {
    const auto frame = changed(std::string(base), R"("amount":4.2)", R"("amount":4.20)");
    const auto capture =
        capture_support(forwarded(frame, accept), SourceAuthority::authoritative, policy_ref);
    require(capture.conditions.valuation ==
                core::ContributionValuation{true, core::ReceiptMoney{"4.20", "USD"}, std::nullopt,
                                            false},
            "Valuation keeps the exact source lexeme, needs a rate and records no resolution");
}

// Revision 2 (advisor 371.6 Q1, Q4): settlement admission, eligibility Correction 1,
// I371-SETTLE-1/2. The expected admissions and blockers are written out from those.
using Policy = core::SettlementPolicy;
using Reason = core::UnresolvedSettlementReason;
constexpr std::string_view settlement_ref = "synthetic-file-r2";

SettlementSetting setting(Policy policy, std::string_view ref = settlement_ref) {
    return {policy, std::string{ref}};
}

core::SettlementAdmission admission(Policy policy, Reason reason) {
    return {policy, std::string{settlement_ref}, reason, std::nullopt};
}

// The composer's step: the capture carries the projected admission.
std::set<Blocker> composed_blockers(const Attempt &attempt,
                                    const std::optional<SettlementSetting> &resolved) {
    auto capture = capture_support(attempt, SourceAuthority::authoritative, policy_ref);
    capture.conditions.settlement_admission = settlement_admission(attempt, resolved);
    return blockers(capture);
}

// I371-SETTLE-2: a documented success is completed with refund coverage unverified.
void settle_completed(Policy policy, const std::set<Blocker> &expected) {
    const auto attempt = forwarded(base, accept);
    require(settlement_admission(attempt, setting(policy)) ==
                admission(policy, Reason::refund_coverage_unverified),
            "Documented success under a resolved setting is completed, refund coverage unverified");
    require(composed_blockers(attempt, setting(policy)) == expected,
            "Eligibility follows the Correction 1 table");
}

// I371-SETTLE-1, 371.6 Q4: a status the caller cannot classify stays unclassified and held.
void settle_unclassified(std::string_view frame) {
    const auto attempt = forwarded(frame, accept);
    require(attempt.evidence == core::PaymentEvidence::unknown,
            "Setup: the status is not a documented success");
    require(settlement_admission(attempt, setting(Policy::accept_provider_settlement)) ==
                admission(Policy::accept_provider_settlement, Reason::unclassified),
            "An unclassifiable status keeps the setting and stays unclassified");
    require(composed_blockers(attempt, setting(Policy::accept_provider_settlement)) ==
                std::set{Blocker::valuation_unresolved, Blocker::settlement_review_required},
            "Accepting provider settlement never admits an unclassified reason");
}

// 1103.1 Q3: a refused resolution claims no file policy.
void settle_refused() {
    const auto attempt = forwarded(base, accept);
    require(
        settlement_admission(attempt, std::nullopt) == core::SettlementAdmission{} &&
            settlement_admission(attempt, setting(Policy::accept_provider_settlement)) ==
                admission(Policy::accept_provider_settlement, Reason::refund_coverage_unverified),
        "A refused resolution gives the zero state where a resolved setting is admitted");
    require(composed_blockers(attempt, std::nullopt) ==
                std::set{Blocker::valuation_unresolved, Blocker::settlement_review_required},
            "The refused source stays held for settlement review");
}

// 371.6 Q1: an empty reference fails closed under every policy.
void settle_empty_ref() {
    const auto attempt = forwarded(base, accept);
    for (const auto policy : {Policy::require_settlement_review, Policy::accept_provider_settlement,
                              Policy::record_only})
        require(settlement_admission(attempt, setting(policy, "")) == core::SettlementAdmission{} &&
                    settlement_admission(attempt, setting(policy)) ==
                        admission(policy, Reason::refund_coverage_unverified),
                "An empty policy reference gives the zero state where a reference is admitted");
}

// 371.3, §14 l.496: rejected moderation does not touch settlement.
void settle_moderation_rejected() {
    const auto frame =
        changed(std::string(base), R"("approved":"allowed")", R"("approved":"rejected")");
    require(settlement_admission(forwarded(frame, accept),
                                 setting(Policy::accept_provider_settlement)) ==
                admission(Policy::accept_provider_settlement, Reason::refund_coverage_unverified),
            "Rejected moderation leaves a documented success completed, coverage unverified");
}

// C002SE-1: the caller's references and the source currency are captured, never fixed values.
void varied_policy_ref_currency() {
    const auto frame = changed(std::string(base), R"("currency":"USD")", R"("currency":"EUR")");
    const auto attempt = forwarded(frame, accept);
    auto capture = capture_support(attempt, SourceAuthority::authoritative, "synthetic-policy-r2");
    auto expected =
        SupportCapture{key("synthetic-room", "transaction-1"), core::PaymentEvidence::confirmed,
                       conditions(not_required, accept)};
    expected.conditions.valuation = {true, core::ReceiptMoney{"4.2", "EUR"}, std::nullopt, false};
    expected.conditions.evidence_admission = {accept, "synthetic-policy-r2", std::nullopt};
    require(capture == expected, "Another policy reference and currency are captured unchanged");
    capture.conditions.settlement_admission = settlement_admission(
        attempt, setting(Policy::require_settlement_review, "synthetic-file-r3"));
    expected.conditions.settlement_admission = {Policy::require_settlement_review,
                                                "synthetic-file-r3",
                                                Reason::refund_coverage_unverified, std::nullopt};
    require(capture == expected,
            "The composed capture carries the admission with its own reference");
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const std::string_view row(argv[1]);
    const auto gates = std::set{Blocker::valuation_unresolved, Blocker::settlement_review_required};
    if (row == "authoritative-confirmed")
        authoritative_confirmed();
    else if (row == "redelivery-same-key")
        redelivery_same_key();
    else if (row == "provider-label-excluded")
        provider_label_excluded();
    else if (row == "room-scoped-key")
        room_scoped_key();
    else if (row == "equal-facts-distinct-payments")
        equal_facts_distinct_payments();
    else if (row == "cross-provider-origin")
        cross_provider_origin();
    else if (row == "transaction-conflict-diagnostic")
        transaction_conflict_diagnostic();
    else if (row == "moderation-rejected-confirmed")
        moderation_rejected_confirmed();
    else if (row == "moderation-allowed-unknown")
        moderation_allowed_unknown();
    else if (row == "unknown-accept-labelled")
        unknown_policy(accept, gates);
    else if (row == "unknown-evidence-review")
        unknown_policy(core::EvidencePolicy::require_evidence_review,
                       std::set{Blocker::evidence_review_required, Blocker::valuation_unresolved,
                                Blocker::settlement_review_required});
    else if (row == "unknown-record-only")
        unknown_policy(core::EvidencePolicy::record_only,
                       std::set{Blocker::record_only_policy, Blocker::valuation_unresolved,
                                Blocker::settlement_review_required});
    else if (row == "mirror-record-only")
        mirror_record_only();
    else if (row == "unselected-review")
        unselected_review();
    else if (row == "unselected-evidence-review")
        unselected_evidence_review();
    else if (row == "missing-reference")
        missing_reference();
    else if (row == "exact-money-lexeme")
        exact_money_lexeme();
    else if (row == "settle-completed-accept")
        settle_completed(Policy::accept_provider_settlement,
                         std::set{Blocker::valuation_unresolved});
    else if (row == "settle-completed-review")
        settle_completed(Policy::require_settlement_review, gates);
    else if (row == "settle-completed-record")
        settle_completed(Policy::record_only,
                         std::set{Blocker::valuation_unresolved, Blocker::settlement_record_only,
                                  Blocker::settlement_review_required});
    else if (row == "settle-unknown-accept")
        settle_unclassified(changed(std::string(base), "success", "vendor-future-status"));
    else if (row == "settle-absent-status-accept")
        settle_unclassified(changed(std::string(base), R"("status":"success", )", ""));
    else if (row == "settle-refused")
        settle_refused();
    else if (row == "settle-empty-ref")
        settle_empty_ref();
    else if (row == "settle-moderation-rejected")
        settle_moderation_rejected();
    else if (row == "varied-policy-ref-currency")
        varied_policy_ref_currency();
    else
        return 2;
    return EXIT_SUCCESS;
}
