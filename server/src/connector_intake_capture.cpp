// SPDX-License-Identifier: GPL-3.0-or-later
// The retained arrival capture of one intake entry (AIC1, owner-private). The receipt
// phase binds it into the entry's capture column so that evidence, plan capture and
// application use the original arrival capture and never capture again on resume.
// AIC1\2 carries the default settlement admission; AIC1\3 (C1046-L) adds a settlement section
// after the gate and is written only for a non-default admission, so each value has one encoding.
#include "connector_intake_owner_p.hpp"

#include <QtEndian>
#include <subathon/server/sqlite_application_plans.hpp>

namespace subathon::server::connector_intake::owner {
namespace {

struct Invalid {};

class Writer {
  public:
    QByteArray bytes{"AIC1\2"};
    void tag(int value) { bytes.append(char(value)); }
    void integer(qint64 value) {
        const auto big = qToBigEndian(value);
        bytes.append(reinterpret_cast<const char *>(&big), sizeof(big));
    }
    void field(const QByteArray &value) {
        const auto size = qToBigEndian(quint32(value.size()));
        bytes.append(reinterpret_cast<const char *>(&size), sizeof(size));
        bytes.append(value);
    }
    void text(const std::string &value) { field(QByteArray::fromStdString(value)); }
    void text(const std::optional<std::string> &value) {
        tag(value.has_value());
        if (value)
            text(*value);
    }
    void number(const std::optional<std::int64_t> &value) {
        tag(value.has_value());
        if (value)
            integer(*value);
    }
    void money(const std::optional<core::ReceiptMoney> &value) {
        tag(value.has_value());
        if (value) {
            text(value->original_decimal);
            text(value->currency);
        }
    }
};

class Reader {
  public:
    explicit Reader(QByteArrayView input) : rest(input) {}
    QByteArrayView rest;
    QByteArrayView take(qsizetype size) {
        if (size < 0 || size > rest.size())
            throw Invalid{};
        const auto part = rest.first(size);
        rest = rest.sliced(size);
        return part;
    }
    int tag(int maximum) {
        const auto value = int(static_cast<unsigned char>(take(1).front()));
        if (value > maximum)
            throw Invalid{};
        return value;
    }
    bool flag() { return tag(1) == 1; }
    qint64 integer() { return qFromBigEndian<qint64>(take(8).data()); }
    QByteArray field() { return take(qFromBigEndian<quint32>(take(4).data())).toByteArray(); }
    std::string text() { return field().toStdString(); }
    std::optional<std::string> optional_text() {
        return flag() ? std::optional{text()} : std::nullopt;
    }
    std::optional<std::int64_t> number() {
        return flag() ? std::optional{integer()} : std::nullopt;
    }
    std::optional<core::ReceiptMoney> money() {
        if (!flag())
            return {};
        auto decimal = text();
        return core::ReceiptMoney{std::move(decimal), text()};
    }
};

bool default_settlement(const core::SettlementAdmission &a) {
    return a == core::SettlementAdmission{};
}

void write_conditions(Writer &w, const core::ContributionConditions &c) {
    w.tag(c.valuation.monetary);
    w.money(c.valuation.original_money);
    w.text(c.valuation.resolution_ref);
    w.tag(c.valuation.missing_rate);
    w.tag(int(c.review));
    w.tag(int(c.evidence_admission.policy));
    w.text(c.evidence_admission.policy_ref);
    const auto &decision = c.evidence_admission.review_decision;
    w.tag(decision.has_value());
    if (decision) {
        w.tag(int(decision->choice));
        w.text(decision->decision_ref);
        w.text(decision->actor_ref);
    }
    w.tag(int(c.application));
    w.tag(int(c.reversal));
    w.tag(int(c.settlement));
    const auto &s = c.settlement_admission;
    if (default_settlement(s))
        return;
    w.tag(int(s.policy));
    w.text(s.policy_ref);
    w.tag(int(s.reason));
    w.tag(s.review_decision.has_value());
    if (const auto &d = s.review_decision) {
        w.tag(int(d->choice));
        w.text(d->decision_ref);
        w.text(d->actor_ref);
    }
}

core::ContributionConditions read_conditions(Reader &r, bool settlement) {
    core::ContributionConditions c;
    c.valuation.monetary = r.flag();
    c.valuation.original_money = r.money();
    c.valuation.resolution_ref = r.optional_text();
    c.valuation.missing_rate = r.flag();
    c.review = core::ContributionReview(r.tag(3));
    c.evidence_admission.policy = core::EvidencePolicy(r.tag(2));
    c.evidence_admission.policy_ref = r.text();
    if (r.flag()) {
        core::EvidenceReviewDecision decision;
        decision.choice = core::EvidenceReviewChoice(r.tag(1));
        decision.decision_ref = r.text();
        decision.actor_ref = r.text();
        c.evidence_admission.review_decision = std::move(decision);
    }
    c.application = core::ContributionApplication(r.tag(1));
    c.reversal = core::ContributionReversal(r.tag(2));
    c.settlement = core::SettlementGate(r.tag(1));
    if (!settlement)
        return c;
    auto &s = c.settlement_admission;
    s.policy = core::SettlementPolicy(r.tag(2));
    s.policy_ref = r.text();
    s.reason = core::UnresolvedSettlementReason(r.tag(1));
    if (r.flag()) {
        core::SettlementReviewDecision decision;
        decision.choice = core::SettlementReviewChoice(r.tag(1));
        decision.decision_ref = r.text();
        decision.actor_ref = r.text();
        s.review_decision = std::move(decision);
    }
    if (default_settlement(s) ||
        (c.settlement == core::SettlementGate::clear &&
         s.reason == core::UnresolvedSettlementReason::refund_coverage_unverified))
        throw Invalid{};
    return c;
}

void write_valuation(Writer &w, const core::PlanValuation &v) {
    w.tag(int(v.state));
    w.tag(v.historical.has_value());
    if (const auto &h = v.historical) {
        w.text(h->resolution_ref);
        w.money(h->original_money);
        w.text(h->comparison_currency);
        w.text(h->effective_rate_decimal);
        w.text(h->fetched_rate_decimal);
        w.text(h->snapshot_ref);
        w.text(h->source_ref);
        w.number(h->rate_timestamp_utc_ms);
        w.number(h->fetch_timestamp_utc_ms);
        w.text(h->manual_decision_ref);
    }
}

core::PlanValuation read_valuation(Reader &r) {
    core::PlanValuation v{core::PlanValuationState(r.tag(2)), {}, std::nullopt};
    if (r.flag()) {
        core::HistoricalValuation h;
        h.resolution_ref = r.text();
        auto money = r.money();
        if (!money)
            throw Invalid{};
        h.original_money = std::move(*money);
        h.comparison_currency = r.text();
        h.effective_rate_decimal = r.text();
        h.fetched_rate_decimal = r.optional_text();
        h.snapshot_ref = r.text();
        h.source_ref = r.optional_text();
        h.rate_timestamp_utc_ms = r.number();
        h.fetch_timestamp_utc_ms = r.number();
        h.manual_decision_ref = r.optional_text();
        v.historical = std::move(h);
    }
    return v;
}

void write_request(Writer &w, const core::RequestedEffect &e) {
    w.text(e.action_ref);
    w.text(e.action_version_ref);
    w.text(e.rule_ref);
    w.text(e.target_ref);
    w.tag(int(e.unit));
    w.tag(e.requires_historical_valuation);
    const auto exact = encode_plan_exact(e.exact_requested_units);
    w.field(exact.numerator);
    w.field(exact.denominator);
    w.integer(e.requested_units);
    w.text(e.calculation_explanation);
    w.text(e.reversal_behavior_ref);
}

core::RequestedEffect read_request(Reader &r) {
    core::RequestedEffect e;
    e.action_ref = r.text();
    e.action_version_ref = r.text();
    e.rule_ref = r.text();
    e.target_ref = r.text();
    e.unit = core::RequestedUnit(r.tag(2));
    e.requires_historical_valuation = r.flag();
    auto numerator = r.field();
    e.exact_requested_units = decode_plan_exact({std::move(numerator), r.field()});
    e.requested_units = r.integer();
    e.calculation_explanation = r.text();
    e.reversal_behavior_ref = r.text();
    return e;
}
} // namespace

CapturedItem captured_item(const Item &item) {
    return {item.source_time,      item.evidence,          item.kind,
            item.award_class,      item.position,          item.aggregate_metric,
            item.membership_proof, item.disjointness_proof};
}

QByteArray encode_capture(const RetainedCapture &capture) {
    Writer w;
    if (!default_settlement(capture.support.conditions.settlement_admission))
        w.bytes = QByteArray("AIC1\3");
    const auto &item = capture.item;
    w.tag(int(item.source_time));
    w.tag(int(item.evidence));
    w.tag(int(item.kind));
    w.field(item.award_class);
    w.tag(item.aggregate_metric.has_value());
    if (item.aggregate_metric)
        w.field(*item.aggregate_metric);
    w.field(item.position);
    w.field(item.membership_proof);
    w.field(item.disjointness_proof);
    const auto &support = capture.support;
    w.integer(support.arrival.server_timestamp_utc_ms);
    w.text(support.arrival.connection_ref);
    w.text(support.arrival.configuration_ref);
    w.text(support.arrival.modifier_context_ref);
    write_conditions(w, support.conditions);
    write_valuation(w, support.valuation);
    w.integer(qint64(support.rules.size()));
    for (const auto &rule : support.rules) {
        w.text(rule.rule_ref);
        w.text(rule.version_ref);
        w.tag(rule.selected);
        w.text(rule.explanation);
    }
    w.integer(qint64(support.modifiers.size()));
    for (const auto &m : support.modifiers)
        for (const auto *value :
             {&m.definition_version_ref, &m.instance_revision_ref, &m.target_ref, &m.group_ref,
              &m.group_operator, &m.target_operator, &m.original_factor_decimal})
            w.text(*value);
    w.integer(qint64(support.requests.size()));
    for (const auto &request : support.requests)
        write_request(w, request);
    return w.bytes;
}

std::optional<RetainedCapture> decode_capture(const QByteArray &bytes) {
    constexpr qint64 element_limit = 1024;
    try {
        const bool settlement = bytes.startsWith(QByteArrayView("AIC1\3", 5));
        if (!settlement && !bytes.startsWith(QByteArrayView("AIC1\2", 5)))
            return {};
        Reader r(QByteArrayView(bytes).sliced(5));
        RetainedCapture capture;
        auto &item = capture.item;
        item.source_time = SourceTimeQuality(r.tag(2));
        item.evidence = core::PaymentEvidence(r.tag(3));
        item.kind = ContributionObservationKind(r.tag(1));
        item.award_class = r.field();
        if (r.flag())
            item.aggregate_metric = r.field();
        item.position = r.field();
        item.membership_proof = r.field();
        item.disjointness_proof = r.field();
        auto &support = capture.support;
        support.arrival.server_timestamp_utc_ms = r.integer();
        support.arrival.connection_ref = r.text();
        support.arrival.configuration_ref = r.text();
        support.arrival.modifier_context_ref = r.text();
        support.conditions = read_conditions(r, settlement);
        support.valuation = read_valuation(r);
        const auto count = [&] {
            const auto n = r.integer();
            if (n < 0 || n > element_limit)
                throw Invalid{};
            return n;
        };
        for (auto n = count(); n > 0; --n) {
            core::RuleSelection rule;
            rule.rule_ref = r.text();
            rule.version_ref = r.text();
            rule.selected = r.flag();
            rule.explanation = r.text();
            support.rules.push_back(std::move(rule));
        }
        for (auto n = count(); n > 0; --n) {
            core::ModifierSelection m;
            for (auto *value :
                 {&m.definition_version_ref, &m.instance_revision_ref, &m.target_ref, &m.group_ref,
                  &m.group_operator, &m.target_operator, &m.original_factor_decimal})
                *value = r.text();
            support.modifiers.push_back(std::move(m));
        }
        for (auto n = count(); n > 0; --n)
            support.requests.push_back(read_request(r));
        if (!r.rest.isEmpty())
            return {};
        return capture;
    } catch (const Invalid &) {
        return {};
    } catch (const std::invalid_argument &) {
        return {}; // A malformed exact component.
    }
}

} // namespace subathon::server::connector_intake::owner
