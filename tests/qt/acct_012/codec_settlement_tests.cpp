// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2: T1/T2 capture codec and review wire, TB journal codec (Correction 1).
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

// A capture stored before Correction 1, written literally in the AIC1 layout of main 004e76aa.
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

// SRW1 manifest of command(legacy_default(clear)) encoded by shipped main 004e76aa.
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

// PR-I2 (C1046-L): one settlement section, written literally in the evidence admission's own
// field order: policy u8, policy_ref (u32 BE length + bytes), reason u8, decision u8 and, when
// present, choice u8, decision_ref, actor_ref. AIC1\3 carries it after the gate; SRW1 appends
// one per entry as its trailing section.
QByteArray section(int policy, const QByteArray &ref, int reason, int choice = -1,
                   const QByteArray &decision_ref = {}, const QByteArray &actor = {}) {
    QByteArray b;
    const auto field = [&](const QByteArray &v) {
        const auto size = qToBigEndian(quint32(v.size()));
        b.append(reinterpret_cast<const char *>(&size), 4);
        b.append(v);
    };
    b.append(char(policy));
    field(ref);
    b.append(char(reason));
    b.append(char(choice >= 0));
    if (choice >= 0) {
        b.append(char(choice));
        field(decision_ref);
        field(actor);
    }
    return b;
}

// The capture of legacy_capture() at gate `gate`, as AIC1\3 with `settlement` after the gate.
QByteArray capture_v3(int gate, const QByteArray &settlement) {
    QByteArray b("AIC1\3");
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
    tag(0), tag(2), tag(0);
    field("individual"), tag(0), field("12");
    field("member"), field("");
    integer(8000), field("connection"), field("cfg"), field("arrival-L");
    tag(1), tag(1), field("4.20"), field("USD");
    tag(1), field("valuation-1"), tag(0);
    tag(1), tag(1), field("evidence-policy"), tag(0);
    tag(0), tag(0), tag(gate);
    b.append(settlement);
    tag(0), tag(0);
    integer(0), integer(0), integer(0);
    return b;
}

// SE-accept (examples.md shorthand): the #1103 file policy with a synthetic R2-shaped ref.
const QByteArray r2 = "server-file/1/" + QByteArray(64, '0') + "/file";
core::ContributionConditions se_accept(core::SettlementGate gate) {
    auto c = conditions(acct_012::vectors()[0]);
    c.settlement = gate;
    c.settlement_admission = {core::SettlementPolicy::accept_provider_settlement,
                              r2.toStdString(),
                              core::UnresolvedSettlementReason::refund_coverage_unverified,
                              {}};
    return c;
}

// #1162 (decision 1162.3 B): the capture of legacy_capture() at gate `gate` as AIC1\4, written
// literally: the presence byte with its section after the gate, then resolved and B(ERV1) in
// place of the state and the historical group.
QByteArray framed(const QList<QByteArray> &values) {
    QByteArray b;
    for (const auto &v : values) {
        const auto size = qToBigEndian(quint32(v.size()));
        b.append(reinterpret_cast<const char *>(&size), 4);
        b.append(v);
    }
    return b;
}
QByteArray capture_v4(int gate, const QByteArray &presence, const QByteArray &rate) {
    auto b = capture_v3(gate, presence);
    b[4] = 4;
    b.chop(2 + 3 * 8); // the two valuation tags and the three zero counts
    return b + '\2' + framed({rate}) + QByteArray(3 * 8, '\0');
}

bool wire_decode_refuses(const QByteArray &doc) {
    try {
        (void)review::decode_manifest(doc);
    } catch (const review::Invalid &) {
        return true;
    }
    return false;
}

// #1162 (decision 1162.6 A): legacy_manifest() with other valuation bytes. State and body tag are
// its offsets 357 and 358; three empty counts, no override, decision and reason follow (39 bytes).
QByteArray wire_document(int state, int tag, const QByteArray &body = {}) {
    return legacy_manifest().replace(357, 2, QByteArray(1, char(state)) + char(tag) + body);
}
// The literal ERV1 of 4.20 USD: identity, or USD to CHF entered by hand as 2.
QByteArray wire_rate(bool manual) {
    return "ERV1" +
           framed({"valuation-1", "4.20", "USD", manual ? "CHF" : "USD", manual ? "2" : "1", "1"}) +
           (manual ? '\2' + framed({"USD", "CHF", "2", "d", "a", "x"}) + '\0'
                   : QByteArray(1, '\0'));
}
core::PlanValuation wire_valuation(bool manual) {
    core::ExactRetainedValuationInput input{
        "valuation-1", {"4.20", "USD"}, manual ? "CHF" : "USD", manual ? "2" : "1", "1", {}};
    if (manual)
        input.basis = core::ManualValuationBasis{"USD", "CHF", "2", "d", "a", "x", {}};
    return {core::PlanValuationState::resolved, {}, core::make_exact_retained_valuation(input)};
}
void wire_keeps(
    const core::PlanValuation &valuation, const QByteArray &document, qsizetype size,
    const core::ContributionConditions &c = legacy_default(core::SettlementGate::clear)) {
    require(document.size() == size, "The literal manifest has its calculated size");
    auto expected = command(c);
    auto &entry = expected.entries[0];
    entry.intent.revision->captured.valuation = valuation;
    require(review::manifest(expected) == document, "The command encodes the whole literal bytes");
    const auto decoded = review::decode_manifest(document);
    require(decoded.entries.size() == 1 && review::same(decoded.key, expected.key) &&
                review::same(decoded.principal, expected.principal) &&
                decoded.actor == expected.actor &&
                decoded.entries[0].intent.selector == entry.intent.selector &&
                decoded.entries[0].intent.revision == entry.intent.revision &&
                decoded.entries[0].basis == entry.basis &&
                decoded.entries[0].decision_ref == entry.decision_ref &&
                decoded.entries[0].reason == entry.reason,
            "The literal bytes decode to the whole command");
}

// Non-canonical or unknown settlement sections (C1046-L; SQL Correction 1 "the matching typed
// decode failure in the other codecs"). The gate is the capture's; the wire keeps
// legacy_manifest()'s clear.
void refused_sections() {
    QTest::addColumn<int>("gate");
    QTest::addColumn<QByteArray>("settlement");
    QTest::newRow("default-section") << 0 << section(0, "", 0);
    QTest::newRow("unknown-policy-3") << 0 << section(3, "sp-1", 0);
    QTest::newRow("unknown-choice-2") << 0 << section(0, "sp-1", 0, 2, "d", "a");
    QTest::newRow("unknown-reason-2") << 0 << section(1, "sp-1", 2);
    QTest::newRow("clear-with-coverage") << 1 << section(1, "sp-1", 1);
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

    // T2 (control): a pre-correction capture reads the default admission (legacy reading).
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

    // T1 (intended red): V3/V5 are refused (C1046-K-W); V5-ref round-trips a labelled decision.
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

    // Evidence rows: controls (Encode::ref). Settlement rows (intended red), C1046-K-W: both-empty
    // is V3 with policy_ref sp-3, so only its decision refs can refuse; policy-empty is V5.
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

    // TB (intended red): settlement_record_only follows settlement_review_required.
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

    // Control (C1046-L): a default admission keeps the AIC1\2 bytes of main.
    void captureDefaultKeepsV2Control() {
        check([] {
            auto c = conditions(acct_012::vectors()[0]);
            c.settlement = core::SettlementGate::clear;
            c.settlement_admission = {};
            require(owner::encode_capture(capture(c)) == legacy_capture(),
                    "A default admission encodes the legacy AIC1\\2 bytes");
        });
    }

    void captureSettlementSectionCanonical_data() { refused_sections(); }

    // R1/R3/R4 (intended red): AIC1\3 is written only for a non-default admission, so a section
    // that encodes the default, an unknown code or clear with refund_coverage_unverified is
    // refused. Near-miss anchor: the canonical SE-accept section of the same capture decodes.
    void captureSettlementSectionCanonical() {
        QFETCH(int, gate);
        QFETCH(QByteArray, settlement);
        check([&] {
            const auto expected = se_accept(core::SettlementGate::unresolved);
            const auto canonical = capture_v3(0, section(1, r2, 1));
            require(owner::encode_capture(capture(expected)) == canonical,
                    "SE-accept encodes as AIC1\\3 with its settlement section after the gate");
            const auto decoded = owner::decode_capture(canonical);
            require(decoded && decoded->support.conditions == expected,
                    "The canonical AIC1\\3 capture decodes to the exact SE-accept conditions");
            require(!owner::decode_capture(capture_v3(gate, settlement)),
                    "The non-canonical or unknown settlement section is refused");
        });
    }

    void exactCapture_data() {
        QTest::addColumn<int>("row");
        for (int row = 1; row <= 3; ++row)
            QTest::addRow("C%d", row) << row;
    }

    // C1-C3 (#1162, intended red): an exact valuation is kept in full as AIC1\4. C1 has the default
    // settlement and the identity rate, C2 a settlement section and a manual rate.
    void exactCapture() {
        QFETCH(int, row);
        check([&] {
            const bool manual = row == 2;
            const auto rate = "ERV1" +
                              framed({"valuation-1", "4.20", "USD", manual ? "CHF" : "USD",
                                      manual ? "2" : "1", "1"}) +
                              (manual ? '\2' + framed({"USD", "CHF", "2", "d", "a", "x"}) + '\0'
                                      : QByteArray(1, '\0'));
            require(rate.size() == (manual ? 87 : 52), "The literal ERV1 has its calculated size");
            const auto document = manual ? capture_v4(0, '\1' + section(1, r2, 1), rate)
                                         : capture_v4(1, QByteArray(1, '\0'), rate);
            auto expected = capture(manual ? se_accept(core::SettlementGate::unresolved)
                                           : legacy_default(core::SettlementGate::clear));
            core::ExactRetainedValuationInput input{"valuation-1",
                                                    {"4.20", "USD"},
                                                    manual ? "CHF" : "USD",
                                                    manual ? "2" : "1",
                                                    "1",
                                                    {}};
            if (manual)
                input.basis = core::ManualValuationBasis{"USD", "CHF", "2", "d", "a", "x", {}};
            expected.support.valuation = {
                core::PlanValuationState::resolved, {}, core::make_exact_retained_valuation(input)};
            if (row < 3)
                require(owner::encode_capture(expected) == document,
                        "An exact valuation encodes the whole literal AIC1\\4 document");
            const auto decoded = owner::decode_capture(document);
            require(decoded && decoded->item == expected.item &&
                        decoded->support.arrival == expected.support.arrival &&
                        decoded->support.conditions == expected.support.conditions &&
                        decoded->support.valuation == expected.support.valuation &&
                        decoded->support.rules.empty() && decoded->support.modifiers.empty() &&
                        decoded->support.requests.empty(),
                    "The literal document decodes to the complete capture");
            if (row < 3)
                return;
            // Presence 2, state 1, ERV1 magic, 4.21 against the conditions, one byte too long.
            const auto at = document.indexOf("ERV1"), amount = document.indexOf("4.20", at) + 3;
            for (const auto &[offset, value] : {std::pair{at - 6, 2},
                                                {at - 5, 1},
                                                {at + 3, int('2')},
                                                {amount, int('1')},
                                                {at - 1, 53}}) {
                auto bad = document;
                bad[offset] = char(value);
                require(!owner::decode_capture(bad), "One changed part refuses the document");
            }
            require(!owner::decode_capture(document.chopped(1)) &&
                        !owner::decode_capture(document + '\0'),
                    "Truncation and a suffix refuse the document");
        });
    }

    void exactWire_data() {
        QTest::addColumn<int>("row");
        for (int row = 0; row <= 6; ++row)
            QTest::addRow("T%d", row) << row;
    }

    // T0-T6 (#1162): body tag 0 has no body, 1 the historical fields and 2 the framed ERV1. T0,
    // T1, T4 and T5 are controls; T2, T3 and T6 are intended red.
    void exactWire() {
        QFETCH(int, row);
        check([&] {
            using State = core::PlanValuationState;
            const core::PlanValuation historical{
                State::resolved,
                core::HistoricalValuation{
                    "valuation-1", {"4.20", "USD"}, "CHF", "2.00", {}, "S", {}, {}, {}, {}},
                {}};
            const auto old = wire_document(2, 1,
                                           framed({"valuation-1", "4.20", "USD", "CHF", "2.00"}) +
                                               '\0' + framed({"S"}) + QByteArray(4, '\0'));
            const auto rate = wire_rate(false);
            if (row == 0) {
                wire_keeps({State::not_applicable, {}, {}}, wire_document(0, 0), 398);
                wire_keeps({State::missing_historical, {}, {}}, wire_document(1, 0), 398);
            } else if (row == 1) {
                wire_keeps(historical, old, 453);
            } else if (row == 2) {
                wire_keeps(wire_valuation(false), wire_document(2, 2, framed({rate})), 454);
            } else if (row == 3) {
                auto c = legacy_default(core::SettlementGate::clear);
                c.settlement_admission = {core::SettlementPolicy::accept_provider_settlement,
                                          "sp-1",
                                          core::UnresolvedSettlementReason::unclassified,
                                          {}};
                wire_keeps(wire_valuation(true),
                           wire_document(2, 2, framed({wire_rate(true)})) + section(1, "sp-1", 0),
                           500, c);
            } else if (row == 4) {
                for (auto document : {wire_document(0, 0), wire_document(1, 0), old})
                    for (const char tag : {'\3', '\xff'}) {
                        document[358] = tag;
                        require(wire_decode_refuses(document), "Another body tag is refused");
                    }
            } else if (row == 5) {
                const auto exact = [](const QByteArray &body) {
                    return wire_document(2, 2, framed({body}));
                };
                auto length = exact(rate), magic = rate, amount = rate;
                length[362] = 53;
                magic[3] = '2';
                amount[amount.indexOf("4.20") + 3] = '1';
                for (const auto &document :
                     {wire_document(1, 2, framed({rate})), length, exact(magic),
                      exact(rate.chopped(1)), exact(amount), exact(rate + '\0')})
                    require(wire_decode_refuses(document), "One changed part is refused");
            } else {
                auto value = command(legacy_default(core::SettlementGate::clear));
                auto &valuation = value.entries[0].intent.revision->captured.valuation;
                valuation = historical;
                valuation.exact = wire_valuation(false).exact;
                const bool both = wire_refuses(value);
                valuation = wire_valuation(false);
                valuation.state = State::missing_historical;
                require(both && wire_refuses(value),
                        "Two bodies, or a body without the resolved state, are not written");
            }
        });
    }

    void wireSettlementSectionCanonical_data() { refused_sections(); }

    // R2 and the wire's unknown-code and clear/coverage refusals (intended red): SRW1's trailing
    // settlement section is written only when an entry is non-default. Near-miss anchor: the
    // canonical section after legacy_manifest() decodes to its non-default admission.
    void wireSettlementSectionCanonical() {
        QFETCH(QByteArray, settlement);
        check([&] {
            auto expected = legacy_default(core::SettlementGate::clear);
            expected.settlement_admission = {core::SettlementPolicy::accept_provider_settlement,
                                             "sp-1",
                                             core::UnresolvedSettlementReason::unclassified,
                                             {}};
            const auto canonical = legacy_manifest() + section(1, "sp-1", 0);
            require(review::manifest(command(expected)) == canonical,
                    "A non-default entry appends its trailing settlement section");
            const auto decoded = review::decode_manifest(canonical);
            require(
                decoded.entries.size() == 1 && decoded.entries[0].intent.revision &&
                    decoded.entries[0].intent.revision->captured.contribution_state.conditions ==
                        expected,
                "The canonical trailing section decodes to the exact admission");
            require(wire_decode_refuses(legacy_manifest() + settlement),
                    "The non-canonical or unknown trailing section is refused");
        });
    }
};

QTEST_GUILESS_MAIN(Acct012CodecSettlementTests)
#include "codec_settlement_tests.moc"
