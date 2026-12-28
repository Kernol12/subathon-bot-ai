// SPDX-License-Identifier: GPL-3.0-or-later
// The retained arrival capture of one intake entry (AIC1, owner-private). The receipt
// phase binds it into the entry's capture column so that evidence, plan capture and
// application use the original arrival capture and never capture again on resume.
// AIC1\2 carries the default settlement admission; AIC1\3 (C1046-L) adds a settlement section
// after the gate and is written only for a non-default admission, so each value has one encoding.
// AIC1\4 (#1162, decision 1162.3) is written only for an exact valuation: after the gate a presence
// byte with the section of a non-default admission, then resolved and B(ERV1) in place of the state
// and the historical group. The whole document is an arrival context. Both capture columns hold its
// key, the version prefix and the SHA-256 of the document.
#include "connector_intake_owner_p.hpp"

#include <QCryptographicHash>
#include <QtEndian>
#include <limits>
#include <subathon/core/exact_valuation.hpp>
#include <subathon/server/sqlite_application_plans.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

namespace subathon::server::connector_intake::owner {
namespace {

struct Invalid {};
struct Full {}; // an exact capture above its allowance

constexpr QByteArrayView exact_prefix("AIC1\4", 5);
constexpr qint64 element_limit = 1024;
// The allowance of an exact capture without B(ERV1), and with the largest ERV1 (38,631 bytes).
constexpr qsizetype rest_limit = 16384, exact_document_limit = rest_limit + 4 + 38631;

class Writer {
  public:
    QByteArray bytes{"AIC1\2"};
    qsizetype limit{std::numeric_limits<qsizetype>::max()}; // set only for an exact capture
    void room(std::size_t size) const {
        if (size > std::size_t(limit - bytes.size()))
            throw Full{};
    }
    void tag(int value) {
        room(1);
        bytes.append(char(value));
    }
    void integer(qint64 value) {
        room(sizeof(value));
        const auto big = qToBigEndian(value);
        bytes.append(reinterpret_cast<const char *>(&big), sizeof(big));
    }
    void field(const QByteArray &value) {
        room(4 + std::size_t(value.size()));
        const auto size = qToBigEndian(quint32(value.size()));
        bytes.append(reinterpret_cast<const char *>(&size), sizeof(size));
        bytes.append(value);
    }
    void text(const std::string &value) {
        room(value.size()); // before the copy
        field(QByteArray::fromStdString(value));
    }
    void rate(const core::ExactRetainedValuation &value) {
        const auto document = core::encode_exact_retained_valuation(value).document;
        limit += 4 + qsizetype(document.size());
        text(document);
    }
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

void write_conditions(Writer &w, const core::ContributionConditions &c, bool exact) {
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
    if (exact)
        w.tag(!default_settlement(s));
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

core::ContributionConditions read_conditions(Reader &r, bool settlement, bool exact) {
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
    if (exact ? !r.flag() : !settlement)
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
    if (v.exact)
        return w.rate(*v.exact);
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

// The exact valuation of an AIC1\4 document of `size` bytes.
core::PlanValuation read_exact(Reader &r, qsizetype size) {
    if (r.tag(2) != int(core::PlanValuationState::resolved))
        throw Invalid{};
    const auto rate = r.field();
    if (size - 4 - rate.size() > rest_limit)
        throw Invalid{};
    return {core::PlanValuationState::resolved,
            {},
            core::decode_exact_retained_valuation(
                {"subathon.internal.exact-valuation.v1", rate.toStdString()})};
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

// exact-valuation-storage-v1 §2.
bool exact_agrees(const CapturedSupport &support, const std::optional<core::ReceiptMoney> &money) {
    const auto &valuation = support.valuation;
    if (!valuation.exact)
        return true;
    const auto &exact = valuation.exact->data();
    const auto &conditions = support.conditions.valuation;
    return valuation.state == core::PlanValuationState::resolved && !valuation.historical &&
           money == exact.original_money && conditions.monetary && !conditions.missing_rate &&
           conditions.original_money == exact.original_money &&
           conditions.resolution_ref == exact.resolution_ref;
}

QByteArray encode_capture(const RetainedCapture &capture) try {
    Writer w;
    const bool exact = capture.support.valuation.exact.has_value();
    if (!default_settlement(capture.support.conditions.settlement_admission))
        w.bytes = QByteArray("AIC1\3");
    if (exact) {
        w.bytes = exact_prefix.toByteArray();
        w.limit = rest_limit;
    }
    const auto count = [&](std::size_t size) {
        if (exact && size > std::size_t(element_limit))
            throw Full{};
        w.integer(qint64(size));
    };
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
    write_conditions(w, support.conditions, exact);
    write_valuation(w, support.valuation);
    count(support.rules.size());
    for (const auto &rule : support.rules) {
        w.text(rule.rule_ref);
        w.text(rule.version_ref);
        w.tag(rule.selected);
        w.text(rule.explanation);
    }
    count(support.modifiers.size());
    for (const auto &m : support.modifiers)
        for (const auto *value :
             {&m.definition_version_ref, &m.instance_revision_ref, &m.target_ref, &m.group_ref,
              &m.group_operator, &m.target_operator, &m.original_factor_decimal})
            w.text(*value);
    count(support.requests.size());
    for (const auto &request : support.requests)
        write_request(w, request);
    return w.bytes;
} catch (const Full &) {
    return {};
}

std::optional<RetainedCapture> decode_capture(const QByteArray &bytes) {
    try {
        const bool settlement = bytes.startsWith(QByteArrayView("AIC1\3", 5));
        const bool exact = bytes.startsWith(exact_prefix);
        if (exact && bytes.size() > exact_document_limit)
            return {};
        if (!settlement && !exact && !bytes.startsWith(QByteArrayView("AIC1\2", 5)))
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
        support.conditions = read_conditions(r, settlement, exact);
        support.valuation = exact ? read_exact(r, bytes.size()) : read_valuation(r);
        if (!exact_agrees(support, support.conditions.valuation.original_money))
            return {};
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
        return {}; // A malformed exact component or valuation.
    }
}

QByteArray capture_key(const QByteArray &document) {
    return exact_prefix.toByteArray() +
           QCryptographicHash::hash(document, QCryptographicHash::Sha256);
}

std::optional<RetainedCapture> load_capture(const SqliteWorkSession &session,
                                            const QByteArray &stored,
                                            const core::ReceiptFacts *facts,
                                            const core::ReceiptArrival *arrival) {
    if (!stored.startsWith(exact_prefix))
        return decode_capture(stored);
    if (stored.size() != exact_prefix.size() + 32)
        return {};
    const auto kept = SqliteRetainedContextStore(session).find(
        {RetainedKind::arrival_context, stored.toStdString()});
    if (!kept || !kept->configuration || !kept->document.startsWith(exact_prefix) ||
        kept->document.size() > exact_document_limit || capture_key(kept->document) != stored)
        return {};
    auto capture = decode_capture(kept->document);
    if (!capture || kept->configuration->reference != capture->support.arrival.configuration_ref ||
        (facts && !exact_agrees(capture->support, facts->money)) ||
        (arrival && capture->support.arrival != *arrival))
        return {};
    return capture;
}

} // namespace subathon::server::connector_intake::owner
