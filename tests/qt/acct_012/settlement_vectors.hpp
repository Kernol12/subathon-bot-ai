// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ACCT-012 (#1046) T1 vectors (PR #1047 storage row T1; sqlite-contributions-v1.md
// Correction 1). Every policy and choice, both reasons, coverage only with an unresolved
// gate, an absent decision and a present decision with empty references, and both an
// empty and a non-empty policy_ref.
#include <array>
#include <subathon/core/contribution.hpp>

namespace acct_012 {
namespace core = subathon::core;
using core::SettlementPolicy;
using core::SettlementReviewChoice;
using core::UnresolvedSettlementReason;

struct SettlementVector {
    const char *name;
    core::SettlementGate gate;
    core::SettlementAdmission admission;
    bool empty_refs; // carriers that refuse empty evidence references refuse these (C1046-K-W)
};

inline core::SettlementReviewDecision decision(SettlementReviewChoice choice, const char *ref,
                                               const char *actor) {
    return {choice, ref, actor};
}

inline const std::array<SettlementVector, 5> &vectors() {
    using G = core::SettlementGate;
    static const std::array<SettlementVector, 5> all{{
        {"V1", G::unresolved,
         {SettlementPolicy::accept_provider_settlement, "settlement-policy-1",
          UnresolvedSettlementReason::refund_coverage_unverified, {}},
         false},
        {"V2", G::unresolved,
         {SettlementPolicy::require_settlement_review, "settlement-policy-2",
          UnresolvedSettlementReason::refund_coverage_unverified,
          decision(SettlementReviewChoice::await_settlement, "decision-2", "actor-2")},
         false},
        {"V3", G::unresolved,
         {SettlementPolicy::require_settlement_review, "",
          UnresolvedSettlementReason::refund_coverage_unverified,
          decision(SettlementReviewChoice::accept_labelled_completion, "", "")},
         true},
        {"V4", G::unresolved,
         {SettlementPolicy::record_only, "settlement-policy-4",
          UnresolvedSettlementReason::unclassified, {}},
         false},
        {"V5", G::clear,
         {SettlementPolicy::record_only, "", UnresolvedSettlementReason::unclassified,
          decision(SettlementReviewChoice::accept_labelled_completion, "decision-5", "actor-5")},
         true},
    }};
    return all;
}
} // namespace acct_012
