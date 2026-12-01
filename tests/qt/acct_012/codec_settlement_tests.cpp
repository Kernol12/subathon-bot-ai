// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) tests stage, PR2: the byte carriers named by sqlite-contributions-v1.md
// Correction 1. T1 round-trips the settlement admission through the capture codec
// (connector_intake_capture.cpp) and the review wire (contribution_review_wire.hpp); T2 reads
// a capture stored before the correction; TB round-trips the appended blocker through the
// review journal codec (contribution_review_journal.hpp).
#include "../../../server/src/connector_intake_owner_p.hpp"
#include "../../../server/src/contribution_review_journal.hpp"
#include "../support/sqlite_test_support.hpp"
#include "settlement_vectors.hpp"
#include <QtEndian>

namespace {
namespace core = subathon::core;
using namespace subathon::server;
using qt_test_support::require;
using acct_012::SettlementVector;
namespace owner = connector_intake::owner;
namespace review = review_detail;

template <class Scenario> void check(Scenario scenario) {
    try {
        scenario();
    } catch (const std::exception &error) {
        QFAIL(error.what());
    } catch (...) {
        QFAIL("Codec refused the value (non-standard exception)");
    }
}

core::ContributionConditions conditions(const SettlementVector &v) {
    core::ContributionConditions c;
    c.valuation = {true, core::ReceiptMoney{"4.20", "USD"}, "valuation-1", false};
    c.review = core::ContributionReview::not_required;
    c.evidence_admission = {core::EvidencePolicy::accept_provider_report, "evidence-policy", {}};
    c.settlement = v.gate;
    c.settlement_admission = v.admission;
    return c;
}

owner::RetainedCapture capture(const core::ContributionConditions &c) {
    owner::RetainedCapture value;
    value.item = {connector_intake::SourceTimeQuality::reliable, core::PaymentEvidence::confirmed,
                  ContributionObservationKind::support, "individual", "12", {}, "member", ""};
    value.support = {{8000, "connection", "cfg", "arrival-L"},
                     c,
                     {core::PlanValuationState::not_applicable, {}},
                     {},
                     {},
                     {}};
    return value;
}

// Shipped AIC1 layout at origin/main 004e76aa (connector_intake_capture.cpp encode_capture),
// written literally: a capture stored before Correction 1.
QByteArray legacy_capture() {
    QByteArray b("AIC1\2");
    const auto tag = [&](int v) { b.append(char(v)); };
    const auto field = [&](QByteArray v) {
        const auto size = qToBigEndian(quint32(v.size()));
        b.append(reinterpret_cast<const char *>(&size), 4);
        b.append(v);
    };
    const auto integer = [&](qint64 v) {
        const auto big = qToBigEndian(v);
        b.append(reinterpret_cast<const char *>(&big), 8);
    };
    tag(0), tag(2), tag(0);                   // reliable, confirmed, support
    field("individual"), tag(0), field("12"); // award class, no aggregate, position
    field("member"), field("");               // membership and disjointness proofs
    integer(8000), field("connection"), field("cfg"), field("arrival-L");
    tag(1), tag(1), field("4.20"), field("USD"); // monetary, money present
    tag(1), field("valuation-1"), tag(0);         // resolution present, missing rate false
    tag(1), tag(1), field("evidence-policy"), tag(0); // not_required, accept report, no decision
    tag(0), tag(0), tag(1);                           // not_applied, no reversal, clear
    tag(0), tag(0);                                   // valuation not_applicable, no historical
    integer(0), integer(0), integer(0);               // no rules, modifiers, requests
    return b;
}

review::StoredOutcome outcome(std::vector<core::ContributionBlocker> blockers) {
    review::StoredOutcome data;
    data.outcome = {ReviewStatus::ineligible,
                    ReviewOutcomeFacts{ReviewSelector{{1}, {2}}, {}, std::move(blockers), {}}};
    data.decision_ref = "decision-1";
    data.plan = "plan-1";
    data.original_revision = 1;
    data.selected_revision = 1;
    data.live = "live-1";
    return data;
}

ReviewCommand command(const core::ContributionConditions &c) {
    core::CapturedPlanRevision revision{
        1,
        {},
        {{"event-1",
          {},
          "event-1",
          core::ReceiptId{2},
          {{"synthetic.streamelements", "channel-1"}, "tip.v1", "tip-1"},
          {"synthetic.tip", 1, {}, {}, {}, core::ReceiptMoney{"4.20", "USD"}, {}, {}},
          {8000, "connection", "cfg", "arrival-L"},
          core::ContributionId{1}},
         {core::PaymentEvidence::confirmed, c},
         {core::PlanValuationState::not_applicable, {}},
         {}},
        {},
        {},
        {}};
    ReviewEntry entry;
    entry.intent.selector = {{1}, {2}};
    entry.intent.revision = std::move(revision);
    entry.basis = "basis-1";
    entry.decision_ref = "decision-1";
    entry.reason = "reason-1";
    return {{"review", "review-1"},
            {ApplicationPrincipalKind::account, "install", "operator"},
            "operator",
            {entry}};
}
} // namespace

class Acct012CodecSettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void t1CaptureCodec_data() {
        QTest::addColumn<int>("vector");
        for (int i = 0; i < int(acct_012::vectors().size()); ++i)
            QTest::newRow(acct_012::vectors()[size_t(i)].name) << i;
    }

    // T1 (intended red): the retained arrival capture keeps the exact settlement admission.
    void t1CaptureCodec() {
        QFETCH(int, vector);
        check([&] {
            const auto expected = conditions(acct_012::vectors()[size_t(vector)]);
            const auto decoded = owner::decode_capture(owner::encode_capture(capture(expected)));
            require(decoded.has_value(), "The capture decodes");
            require(decoded->support.conditions == expected,
                    "Capture codec round-trips the exact conditions with settlement admission");
        });
    }

    // T2 (control): a capture stored before Correction 1 reads as require_settlement_review,
    // no decision, empty policy_ref and unclassified (Correction 1, legacy reading).
    void t2LegacyCaptureReadsAsDefault() {
        check([] {
            const auto decoded = owner::decode_capture(legacy_capture());
            require(decoded.has_value(), "A pre-correction capture still decodes");
            const auto &c = decoded->support.conditions;
            require(c.settlement == core::SettlementGate::clear &&
                        c.settlement_admission == core::SettlementAdmission{} &&
                        c.evidence_admission.policy_ref == "evidence-policy",
                    "Legacy capture reads the default settlement admission");
        });
    }

    void t1ReviewWire_data() {
        QTest::addColumn<int>("vector");
        for (int i = 0; i < int(acct_012::vectors().size()); ++i)
            if (!acct_012::vectors()[size_t(i)].empty_refs)
                QTest::newRow(acct_012::vectors()[size_t(i)].name) << i;
    }

    // T1 (intended red): the review wire carries the proposal's contribution state. Vectors
    // with empty references are left out: the wire refuses empty references (K-W, PR body).
    void t1ReviewWire() {
        QFETCH(int, vector);
        check([&] {
            const auto expected = conditions(acct_012::vectors()[size_t(vector)]);
            const auto decoded = review::decode_manifest(review::manifest(command(expected)));
            require(decoded.entries.size() == 1 && decoded.entries[0].intent.revision,
                    "The manifest decodes its entry");
            require(decoded.entries[0].intent.revision->captured.contribution_state.conditions ==
                        expected,
                    "Review wire round-trips the exact conditions with settlement admission");
        });
    }

    // TB (intended red): the journal codec keeps settlement_record_only after
    // settlement_review_required (Correction 1 code table).
    void tbJournalBlockerCodec() {
        check([] {
            using B = core::ContributionBlocker;
            const std::vector blockers{B::settlement_review_required, B::settlement_record_only};
            std::optional<review::StoredOutcome> decoded;
            try {
                decoded = review::parse_outcome(review::outcome_doc(outcome(blockers)));
            } catch (const review::Invalid &) {
            }
            require(decoded && decoded->outcome.facts &&
                        decoded->outcome.facts->blockers == blockers,
                    "Journal codec round-trips settlement_record_only");
        });
    }

    // TB control: the existing last blocker still round-trips.
    void tbJournalExistingBlockerControl() {
        check([] {
            const std::vector blockers{core::ContributionBlocker::settlement_review_required};
            const auto decoded = review::parse_outcome(review::outcome_doc(outcome(blockers)));
            require(decoded.outcome.facts && decoded.outcome.facts->blockers == blockers,
                    "Journal codec round-trips settlement_review_required");
        });
    }
};

QTEST_GUILESS_MAIN(Acct012CodecSettlementTests)
#include "codec_settlement_tests.moc"
