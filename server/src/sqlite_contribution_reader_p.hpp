// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sqlite_row_values_p.hpp"

namespace subathon::server::sqlite_row_values {

// Shared contribution and support reads. The owning transaction can have a
// pending support anchor; bundle reads always require a durable match.
template <class Reader, class Reason> class ContributionReader {
    Reader &self() { return static_cast<Reader &>(*this); }

  public:
    ContributionEvidenceRecord read_observation(const SqlRow &row) {
        self().shape(row, 23);
        const core::ReceiptId receipt{self().id(row, 0, true)};
        auto source = self().original(receipt);
        if (!source)
            self().fail(Reason::invalid_stored_data);
        std::optional<core::ContributionId> associated;
        if (!self().null(row, 1))
            associated = core::ContributionId{self().id(row, 1)};
        const auto kind = static_cast<ContributionObservationKind>(self().enumeration(row, 2, 1));
        const auto evidence = static_cast<core::PaymentEvidence>(self().enumeration(row, 3, 3));
        auto activity = self().read_activity(row, 4);
        std::optional<VerifiedActivityLink> verified;
        if (activity) {
            if (activity->origin != source->identity.origin)
                self().fail(Reason::invalid_stored_data);
            verified = VerifiedActivityLink{
                std::move(*activity), self().string(row, 8, self().limits_.reference_bytes, true)};
        } else if (!self().null(row, 8))
            self().fail(Reason::invalid_stored_data);
        std::optional<core::ContributionConditions> conditions;
        if (kind == ContributionObservationKind::support)
            conditions = self().read_conditions(row, 9);
        else {
            if (evidence != core::PaymentEvidence::confirmed)
                self().fail(Reason::invalid_stored_data);
            for (qsizetype i = 9; i < 23; ++i)
                if (!self().null(row, i))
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
        const auto rows =
            self().execute({"SELECT " + projection(contribution_columns()) +
                                " FROM main.subathon_contributions WHERE " + where + " LIMIT 2",
                            std::move(bindings)});
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        self().shape(row, 21);
        const core::ContributionId cid{self().id(row, 0)};
        const core::ReceiptId rid{self().id(row, 1, true)};
        auto key = self().read_activity(row, 2);
        auto receipt = self().original(rid);
        if (!receipt || (key && key->origin != receipt->identity.origin))
            self().fail(Reason::invalid_stored_data);
        core::ContributionState state{
            static_cast<core::PaymentEvidence>(self().enumeration(row, 6, 3)),
            self().read_conditions(row, 7)};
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
        const auto rows = self().execute(
            {"SELECT " + projection(observation_columns()) +
                 " FROM main.subathon_contribution_observations WHERE receipt_id=? LIMIT 2",
             {self().receipt_key(rid)}});
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        auto result = read_observation(rows.front());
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
