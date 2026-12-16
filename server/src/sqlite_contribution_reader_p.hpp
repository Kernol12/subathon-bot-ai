// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sqlite_row_values_p.hpp"

namespace subathon::server::sqlite_row_values {

// Shared contribution and support reads. The owning transaction can have a
// pending support anchor; bundle reads always require a durable match.
template <class Reader, class Reason> class ContributionReader {
    Reader &self() { return static_cast<Reader &>(*this); }

  public:
    // The guarded projection of one contribution observation row (C1).
    std::pair<guarded_sql::Projection, ObservationEntries> observation_projection() {
        auto p = guarded_sql::Projection::triples(self().bounds());
        auto e = observation_entries(p);
        return {std::move(p), e};
    }
    ContributionEvidenceRecord read_observation(const SqlRow &row, const ObservationEntries &e) {
        self().shape(row, 23);
        const core::ReceiptId receipt{self().id(row, e.receipt_id, true)};
        auto source = self().original(receipt);
        if (!source)
            self().fail(Reason::invalid_stored_data);
        std::optional<core::ContributionId> associated;
        if (!self().null(row, e.contribution_id))
            associated = core::ContributionId{self().id(row, e.contribution_id)};
        const auto kind =
            static_cast<ContributionObservationKind>(self().enumeration(row, e.kind, 1));
        const auto evidence =
            static_cast<core::PaymentEvidence>(self().enumeration(row, e.evidence, 3));
        auto activity = self().read_activity(row, e.activity);
        std::optional<VerifiedActivityLink> verified;
        if (activity) {
            if (activity->origin != source->identity.origin)
                self().fail(Reason::invalid_stored_data);
            verified = VerifiedActivityLink{std::move(*activity),
                                            self().string(row, e.verification_ref, true)};
        } else if (!self().null(row, e.verification_ref))
            self().fail(Reason::invalid_stored_data);
        std::optional<core::ContributionConditions> conditions;
        if (kind == ContributionObservationKind::support) {
            conditions = self().read_conditions(row, e.support);
            self().read_settlement("subathon_observation_settlements", "receipt_id=?",
                                   {self().receipt_key(receipt)}, *conditions);
        } else {
            if (evidence != core::PaymentEvidence::confirmed)
                self().fail(Reason::invalid_stored_data);
            // Presence of every support cell reads its typeof companion (C4).
            const auto &c = e.support;
            if (!self().null(row, c.monetary) || !self().null(row, c.original_decimal) ||
                !self().null(row, c.currency) || !self().null(row, c.resolution_ref) ||
                !self().null(row, c.missing_rate) || !self().null(row, c.review) ||
                !self().null(row, c.evidence_policy) || !self().null(row, c.policy_ref) ||
                !self().null(row, c.decision_choice) || !self().null(row, c.decision_ref) ||
                !self().null(row, c.decision_actor_ref) || !self().null(row, c.application) ||
                !self().null(row, c.reversal) || !self().null(row, c.settlement))
                self().fail(Reason::invalid_stored_data);
        }
        return {{std::move(*source), kind, evidence, std::move(verified), std::move(conditions)},
                associated};
    }

    bool compatible(const ContributionObservation &o, const ContributionRecord &c) const {
        if (o.verified_activity)
            return c.activity_identity ==
                   std::optional<VerifiedActivityIdentity>(o.verified_activity->identity);
        return !c.activity_identity && o.kind == ContributionObservationKind::support &&
               o.receipt.id == c.original_receipt_id;
    }

    bool anchor_matches(const ContributionRecord &c,
                        const std::optional<ContributionEvidenceRecord> &o) const {
        return o && o->contribution_id == std::optional<core::ContributionId>(c.id) &&
               o->observation.kind == ContributionObservationKind::support &&
               o->observation.support_conditions && compatible(o->observation, c) &&
               o->observation.receipt.id == c.original_receipt_id &&
               o->observation.receipt.facts == c.original_facts &&
               o->observation.receipt.arrival == c.original_arrival;
    }

    std::optional<ContributionRecord> contribution(const QString &where, QList<QVariant> bindings,
                                                   bool anchor = true) {
        auto p = guarded_sql::Projection::triples(self().bounds());
        const auto e = contribution_entries(p);
        const auto rows = self().execute(p.select(
            "FROM main.subathon_contributions WHERE " + where + " LIMIT 2", std::move(bindings)));
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        self().shape(row, 21);
        const core::ContributionId cid{self().id(row, e.contribution_id)};
        const core::ReceiptId rid{self().id(row, e.original_receipt_id, true)};
        auto key = self().read_activity(row, e.activity);
        auto receipt = self().original(rid);
        if (!receipt || (key && key->origin != receipt->identity.origin))
            self().fail(Reason::invalid_stored_data);
        core::ContributionState state{
            static_cast<core::PaymentEvidence>(self().enumeration(row, e.payment_evidence, 3)),
            self().read_conditions(row, e.conditions)};
        self().read_settlement("subathon_contribution_settlements", "contribution_id=?",
                               {encode_contribution_id(cid)}, state.conditions);
        ContributionRecord result{cid,
                                  std::move(key),
                                  rid,
                                  std::move(receipt->facts),
                                  std::move(receipt->arrival),
                                  std::move(state)};
        if (anchor) {
            const auto support = observation(rid, false);
            // Only the owning contribution unit may be awaiting its first support.
            if ((support || !self().pending_anchor(cid)) && !anchor_matches(result, support))
                self().fail(Reason::invalid_stored_data);
        }
        return result;
    }

    std::optional<ContributionRecord> contribution_by_id(core::ContributionId cid) {
        auto result = contribution("contribution_id=?", {encode_contribution_id(cid)});
        if (result && result->id != cid)
            self().fail(Reason::invalid_stored_data);
        return result;
    }

    std::optional<ContributionEvidenceRecord> observation(core::ReceiptId rid,
                                                          bool validate_association) {
        auto [p, e] = observation_projection();
        const auto rows = self().execute(
            p.select("FROM main.subathon_contribution_observations WHERE receipt_id=? LIMIT 2",
                     {self().receipt_key(rid)}));
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        auto result = read_observation(rows.front(), e);
        if (result.observation.receipt.id != rid)
            self().fail(Reason::invalid_stored_data);
        if (validate_association && result.contribution_id) {
            const auto target = contribution_by_id(*result.contribution_id);
            if (!target || !compatible(result.observation, *target))
                self().fail(Reason::invalid_stored_data);
        }
        return result;
    }
};

} // namespace subathon::server::sqlite_row_values
