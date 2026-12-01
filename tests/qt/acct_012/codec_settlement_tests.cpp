// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2: T1/T2 for the capture codec and the review wire, TB for the review
// journal codec (sqlite-contributions-v1.md Correction 1 and C1046-K-W).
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
// True when the review wire refuses to encode the command (Encode require -> Invalid).
bool wire_refuses(const ReviewCommand &value) {
    try {
        (void)review::manifest(value);
    } catch (const review::Invalid &) {
        return true;
    }
    return false;
}

core::ContributionConditions legacy_default(core::SettlementGate gate) {
    auto c = conditions(acct_012::vectors()[0]);
    c.settlement = gate;
    c.settlement_admission = {};
    return c;
}

// A one-entry SRW1 manifest encoded by shipped main 004e76aa (manifest(command(c)) with
// legacy_default(clear)): a review command stored before Correction 1.
QByteArray legacy_manifest() {
    return QByteArray::fromHex(
        "5352573100000007696e7374616c6c00000006726576696577000000087265766965772d3100"
        "000000086f70657261746f72000000086f70657261746f720000000100000000000000010000"
        "000000000002000000000762617369732d310000000000000000000100000000000000010000"
        "0000076576656e742d3100000000076576656e742d3100000000000000020000001873796e74"
        "68657469632e73747265616d656c656d656e7473000000096368616e6e656c2d310000000674"
        "69702e7631000000057469702d310000000d73796e7468657469632e74697000000001000000"
        "0100000004342e32300000000355534400000000000000001f400000000a636f6e6e65637469"
        "6f6e00000003636667000000096172726976616c2d4c01000000000000000102010100000004"
        "342e323000000003555344010000000b76616c756174696f6e2d310001010000000f65766964"
        "656e63652d706f6c696379000000010000000000000000000000000000000000000a64656369"
        "73696f6e2d3100000008726561736f6e2d31"
    );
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

    // Control: empty evidence references survive the capture codec; V3 mirrors it (C1046-K-W).
    void captureEvidenceEmptyReferencesControl() {
        check([] {
            auto expected = conditions(acct_012::vectors()[0]);
            expected.settlement_admission = {};
            expected.evidence_admission = {core::EvidencePolicy::accept_provider_report, "",
                                           core::EvidenceReviewDecision{
                                               core::EvidenceReviewChoice::accept_labelled_report,
                                               "", ""}};
            const auto decoded = owner::decode_capture(owner::encode_capture(capture(expected)));
            require(decoded && decoded->support.conditions == expected,
                    "Capture codec keeps empty evidence references");
        });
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
            if (!acct_012::vectors()[size_t(i)].wire_refused)
                QTest::newRow(acct_012::vectors()[size_t(i)].name) << i;
        QTest::newRow("V5-ref") << 5; // V5's labelled completion with a non-empty policy_ref
    }

    // T1 (intended red): the review wire carries the proposal's contribution state. V3 and V5
    // are refused (C1046-K-W); V5-ref round-trips accept_labelled_completion.
    void t1ReviewWire() {
        QFETCH(int, vector);
        check([&] {
            const auto expected =
                conditions(vector == 5 ? acct_012::with_policy_ref(acct_012::vectors()[4], "sp-5")
                                       : acct_012::vectors()[size_t(vector)]);
            const auto decoded = review::decode_manifest(review::manifest(command(expected)));
            require(decoded.entries.size() == 1 && decoded.entries[0].intent.revision,
                    "The manifest decodes its entry");
            require(decoded.entries[0].intent.revision->captured.contribution_state.conditions ==
                        expected,
                    "Review wire round-trips the exact conditions with settlement admission");
        });
    }

    void wireRefusesEmptyReferences_data() {
        QTest::addColumn<bool>("settlement");
        QTest::addColumn<QByteArray>("decision");
        QTest::addColumn<QByteArray>("actor");
        for (const bool settlement : {false, true}) {
            const QByteArray side = settlement ? "settlement-" : "evidence-control-";
            QTest::newRow(side + "both-empty") << settlement << QByteArray() << QByteArray();
            QTest::newRow(side + "decision-empty") << settlement << QByteArray() << QByteArray("a");
            QTest::newRow(side + "actor-empty") << settlement << QByteArray("d") << QByteArray();
            QTest::newRow(side + "policy-empty") << settlement << QByteArray("d") << QByteArray("a");
        }
    }

    // Evidence rows are controls (Encode::ref requires each reference non-empty). Settlement
    // rows (intended red) are refused alike (C1046-K-W): both-empty is V3 with policy_ref sp-3,
    // so only the decision references can refuse it; policy-empty is V5 (record_only).
    void wireRefusesEmptyReferences() {
        QFETCH(bool, settlement);
        QFETCH(QByteArray, decision);
        QFETCH(QByteArray, actor);
        check([&] {
            const bool policy = QByteArray(QTest::currentDataTag()).endsWith("policy-empty");
            auto c = conditions(acct_012::with_policy_ref(
                acct_012::vectors()[policy ? 4 : 2], policy ? "" : "sp-3"));
            if (!settlement) { // as at 2c57cf50: legacy default, gate clear, policy-empty undecided
                c = legacy_default(core::SettlementGate::clear);
                if (policy)
                    c.evidence_admission.policy_ref.clear();
                else
                    c.evidence_admission.review_decision = core::EvidenceReviewDecision{
                        core::EvidenceReviewChoice::accept_labelled_report, decision.toStdString(),
                        actor.toStdString()};
            } else if (!policy) {
                c.settlement_admission.review_decision->decision_ref = decision.toStdString();
                c.settlement_admission.review_decision->actor_ref = actor.toStdString();
            }
            require(wire_refuses(command(c)), "The empty reference is refused on the wire");
        });
    }

    // Control: the legacy default is accepted on every carrier (C1046-K-W).
    void wireAcceptsLegacyDefaultControl() {
        check([] {
            const auto expected = legacy_default(core::SettlementGate::unresolved);
            const auto decoded = review::decode_manifest(review::manifest(command(expected)));
            require(decoded.entries.size() == 1 && decoded.entries[0].intent.revision &&
                        decoded.entries[0].intent.revision->captured.contribution_state
                                .conditions == expected,
                    "Legacy default settlement admission round-trips on the wire");
        });
    }

    // T2 (control): a manifest stored before Correction 1 reads the default admission.
    void t2LegacyManifestReadsAsDefault() {
        check([] {
            const auto decoded = review::decode_manifest(legacy_manifest());
            require(decoded.entries.size() == 1 && decoded.entries[0].intent.revision &&
                        decoded.entries[0].intent.revision->captured.contribution_state
                                .conditions == legacy_default(core::SettlementGate::clear),
                    "Legacy manifest reads the default settlement admission");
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
            require(review::outcome_doc(outcome(blockers)) == QByteArray::fromHex( // main 004e76aa
                        "53524f31050000000a6465636973696f6e2d3100000006706c616e2d31000000000000"
                        "00010000000000000001000000066c6976652d31000000000000000100000000000000"
                        "0200000000010900000000000000000000"),
                    "Journal bytes stay append-only: settlement_review_required keeps tag 9");
        });
    }
};

QTEST_GUILESS_MAIN(Acct012CodecSettlementTests)
#include "codec_settlement_tests.moc"
