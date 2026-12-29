// SPDX-License-Identifier: GPL-3.0-or-later
#include "rule_chain_codec.hpp"

#include <QtEndian>
#include <bit>
#include <subathon/core/valuation_snapshot_codec.hpp>

namespace subathon::server::rule_chain_state::codec {
namespace {

constexpr QByteArrayView capture_magic{"RCC1"};
constexpr qsizetype snapshot_bytes = 32768; // The ceiling of an RSV1 document.
constexpr QByteArrayView pass_magic{"RCP1"};

[[noreturn]] void fail() { throw ChainDocumentFailure(); }
void require(bool condition) {
    if (!condition)
        fail();
}

// Big-endian framing: u8 tags, u32 lengths and counts, u64 numbers; strings are a u32 byte
// length then the bytes. Optional values are a u8 presence flag then the value.
class Writer {
  public:
    QByteArray data;
    void u8(unsigned value) { data.append(char(value & 0xff)); }
    void u32(std::uint64_t value) {
        require(value <= 0xffffffffu);
        const auto be = qToBigEndian(quint32(value));
        data.append(reinterpret_cast<const char *>(&be), 4);
    }
    void u64(std::uint64_t value) {
        const auto be = qToBigEndian(quint64(value));
        data.append(reinterpret_cast<const char *>(&be), 8);
    }
    void i64(std::int64_t value) { u64(std::bit_cast<std::uint64_t>(value)); }
    void str(const std::string &value) {
        u32(value.size());
        data.append(value.data(), qsizetype(value.size()));
    }
    template <class T, class F> void opt(const std::optional<T> &value, F write) {
        u8(value ? 1 : 0);
        if (value)
            write(*value);
    }
    template <class T, class F> void vec(const std::vector<T> &values, F write) {
        u32(values.size());
        for (const auto &value : values)
            write(value);
    }
};

class Reader {
  public:
    explicit Reader(QByteArrayView data) : rest_(data) {}
    QByteArrayView take(qsizetype size) {
        require(size >= 0 && size <= rest_.size());
        const auto out = rest_.first(size);
        rest_ = rest_.sliced(size);
        return out;
    }
    unsigned u8() { return static_cast<unsigned char>(take(1).front()); }
    template <class E> E tag(E max) {
        const auto value = u8();
        require(value <= unsigned(max));
        return static_cast<E>(value);
    }
    bool flag() { return tag<unsigned>(1u) == 1u; }
    std::uint32_t u32() { return qFromBigEndian<quint32>(take(4).data()); }
    std::uint64_t u64() { return qFromBigEndian<quint64>(take(8).data()); }
    std::int64_t i64() { return std::bit_cast<std::int64_t>(u64()); }
    std::string str() {
        const auto size = u32();
        const auto bytes = take(qsizetype(size));
        return std::string(bytes.data(), std::size_t(bytes.size()));
    }
    template <class T, class F> std::optional<T> opt(F read) {
        if (!flag())
            return std::nullopt;
        return read();
    }
    template <class T, class F> std::vector<T> vec(F read) {
        const auto count = u32();
        require(count <= std::size_t(rest_.size())); // Every element takes at least one byte.
        std::vector<T> out;
        out.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i)
            out.push_back(read());
        return out;
    }
    void magic(QByteArrayView value) { require(take(value.size()) == value); }
    void end() const { require(rest_.isEmpty()); }

  private:
    QByteArrayView rest_;
};

// ---- Facts (rule_definition.hpp RuleCapturedFact, in variant order). ----

void write_fact(Writer &w, const core::RuleCapturedFact &fact) {
    w.u8(unsigned(fact.index()));
    std::visit(
        [&](const auto &value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, core::RuleText>) {
                w.u8(unsigned(value.field));
                w.str(value.value);
            } else if constexpr (std::is_same_v<T, core::RuleCount>) {
                w.u8(unsigned(value.field));
                w.u64(value.value);
            } else if constexpr (std::is_same_v<T, core::RuleInteger>) {
                w.u8(unsigned(value.field));
                w.i64(value.value);
            } else if constexpr (std::is_same_v<T, core::RuleFlag>) {
                w.u8(unsigned(value.field));
                w.u8(value.value ? 1 : 0);
            } else if constexpr (std::is_same_v<T, core::RuleMoney>) {
                w.u8(unsigned(value.field));
                w.str(value.value.original_decimal);
                w.str(value.value.currency);
            } else if constexpr (std::is_same_v<T, core::RuleActor>) {
                w.str(value.scope.provider);
                w.str(value.scope.source_account);
                w.str(value.actor_id);
            } else {
                w.u8(unsigned(value)); // PaymentEvidence, TimerLifecycle, CountdownPhase, ...
            }
        },
        fact);
}

core::RuleCapturedFact read_fact(Reader &r) {
    switch (r.u8()) {
    case 0: {
        const auto field = r.tag(core::RuleTextField::event_name);
        return core::RuleText{field, r.str()};
    }
    case 1: {
        const auto field = r.tag(core::RuleCountField::bits);
        return core::RuleCount{field, r.u64()};
    }
    case 2: {
        const auto field = r.tag(core::RuleIntegerField::adjustment_ms);
        return core::RuleInteger{field, r.i64()};
    }
    case 3: {
        const auto field = r.tag(core::RuleFlagField::chat_unsubscribed);
        return core::RuleFlag{field, r.flag()};
    }
    case 4: {
        const auto field = r.tag(core::RuleMoneyField::subscription_valuation);
        auto decimal = r.str();
        return core::RuleMoney{field, {std::move(decimal), r.str()}};
    }
    case 5: {
        auto provider = r.str();
        auto account = r.str();
        return core::RuleActor{{std::move(provider), std::move(account)}, r.str()};
    }
    case 6:
        return r.tag(core::PaymentEvidence::not_applicable);
    case 7:
        return r.tag(core::TimerLifecycle::Finished);
    case 8:
        return r.tag(core::CountdownPhase::Grace);
    case 9:
        return r.tag(core::TimerTransition::Finished);
    default:
        fail();
    }
}

// ---- Pass (rule_actions.hpp). ----

void write_key(Writer &w, const core::RuleActionKey &key) {
    w.str(key.rule_ref);
    w.str(key.rule_version);
    w.str(key.action_ref);
    w.str(key.action_version);
    w.u64(key.position);
}
core::RuleActionKey read_key(Reader &r) {
    core::RuleActionKey key;
    key.rule_ref = r.str();
    key.rule_version = r.str();
    key.action_ref = r.str();
    key.action_version = r.str();
    key.position = std::size_t(r.u64());
    return key;
}
void write_rational(Writer &w, const core::PermissionRational &value) {
    w.str(value.numerator);
    w.str(value.denominator);
}
core::PermissionRational read_rational(Reader &r) {
    core::PermissionRational value;
    value.numerator = r.str();
    value.denominator = r.str();
    return value;
}

void write_observed(Writer &w, const core::RuleOwnerObservation &observed) {
    w.u8(unsigned(observed.index()));
    if (const auto *effect = std::get_if<core::RuleEffectObservation>(&observed)) {
        w.str(effect->effect_ref);
        w.u8(unsigned(effect->change.index()));
        if (const auto *time = std::get_if<core::RuleTimeObservation>(&effect->change)) {
            for (const auto value : {time->requested_ms, time->main_change_ms, time->debt_change_ms,
                                     time->cap_loss_ms, time->main_after_ms})
                w.i64(value);
        } else if (const auto *quantity =
                       std::get_if<core::RuleQuantityObservation>(&effect->change)) {
            w.str(quantity->unit);
            write_rational(w, quantity->requested);
            write_rational(w, quantity->actual);
        }
    } else if (const auto *delivery = std::get_if<core::RuleDeliveryObservation>(&observed)) {
        w.str(delivery->job_ref);
        w.u8(unsigned(delivery->state));
        w.i64(delivery->revision);
        w.opt(delivery->attempt, [&](std::int64_t v) { w.i64(v); });
        w.opt(delivery->evidence_ref, [&](const std::string &v) { w.str(v); });
    } else if (const auto *lineage = std::get_if<core::RuleEventLineage>(&observed)) {
        w.str(lineage->event_ref);
        w.opt(lineage->parent_ref, [&](const std::string &v) { w.str(v); });
        w.str(lineage->root_ref);
        w.opt(lineage->cause, [&](const core::RuleActionKey &v) { write_key(w, v); });
    }
}
core::RuleOwnerObservation read_observed(Reader &r) {
    switch (r.u8()) {
    case 0:
        return std::monostate{};
    case 1: {
        core::RuleEffectObservation effect;
        effect.effect_ref = r.str();
        switch (r.u8()) {
        case 0:
            break;
        case 1: {
            core::RuleTimeObservation time{};
            time.requested_ms = r.i64();
            time.main_change_ms = r.i64();
            time.debt_change_ms = r.i64();
            time.cap_loss_ms = r.i64();
            time.main_after_ms = r.i64();
            effect.change = time;
            break;
        }
        case 2: {
            core::RuleQuantityObservation quantity;
            quantity.unit = r.str();
            quantity.requested = read_rational(r);
            quantity.actual = read_rational(r);
            effect.change = std::move(quantity);
            break;
        }
        default:
            fail();
        }
        return effect;
    }
    case 2: {
        core::RuleDeliveryObservation delivery;
        delivery.job_ref = r.str();
        delivery.state = r.tag(core::RuleDeliveryState::outcome_unknown);
        delivery.revision = r.i64();
        delivery.attempt = r.opt<std::int64_t>([&] { return r.i64(); });
        delivery.evidence_ref = r.opt<std::string>([&] { return r.str(); });
        return delivery;
    }
    case 3: {
        core::RuleEventLineage lineage;
        lineage.event_ref = r.str();
        lineage.parent_ref = r.opt<std::string>([&] { return r.str(); });
        lineage.root_ref = r.str();
        lineage.cause = r.opt<core::RuleActionKey>([&] { return read_key(r); });
        return lineage;
    }
    default:
        fail();
    }
}

void write_stop(Writer &w, const core::RuleStop &stop) {
    w.u64(stop.position);
    w.u8(unsigned(stop.refusal));
    w.opt(stop.detail, [&](const core::RuleStopDetail &d) {
        w.opt(d.author_decision, [&](const core::PermissionAutomationActionDecision &a) {
            w.u8(unsigned(a.use));
            w.u8(unsigned(a.grant));
            w.u8(unsigned(a.disposition));
        });
        w.opt(d.channel, [&](core::RuleAuthorityChannel c) { w.u8(unsigned(c)); });
        w.opt(d.limit, [&](const core::PermissionRational &v) { write_rational(w, v); });
        w.opt(d.authority_error, [&](core::EffectivePermissionError e) { w.u8(unsigned(e)); });
        w.opt(d.opaque_reason, [&](const std::string &v) { w.str(v); });
    });
}
core::RuleStop read_stop(Reader &r) {
    core::RuleStop stop{};
    stop.position = std::size_t(r.u64());
    stop.refusal = r.tag(core::RuleActionRefusal::handler_refusal);
    stop.detail = r.opt<core::RuleStopDetail>([&] {
        core::RuleStopDetail d;
        d.author_decision = r.opt<core::PermissionAutomationActionDecision>([&] {
            core::PermissionAutomationActionDecision a;
            a.use = r.tag(core::PermissionOutcome::permit);
            a.grant = r.tag(core::PermissionOutcome::permit);
            a.disposition = r.tag(core::PermissionAutomationDisposition::hold);
            return a;
        });
        d.channel = r.opt<core::RuleAuthorityChannel>(
            [&] { return r.tag(core::RuleAuthorityChannel::execution); });
        d.limit = r.opt<core::PermissionRational>([&] { return read_rational(r); });
        d.authority_error = r.opt<core::EffectivePermissionError>(
            [&] { return r.tag(core::EffectivePermissionError::allocation_failure); });
        d.opaque_reason = r.opt<std::string>([&] { return r.str(); });
        return d;
    });
    return stop;
}

} // namespace

QByteArray encode_capture(const CaptureDocument &document) {
    require((!document.arrival_rates && !document.by_hand) ||
            (document.kind == core::RuleTriggerKind::payment_received &&
             !(document.arrival_rates && document.by_hand)));
    Writer w;
    w.data.append(document.by_hand         ? by_hand_magic
                  : document.arrival_rates ? converted_magic
                                           : capture_magic);
    w.u8(unsigned(document.kind));
    w.vec(document.facts, [&](const core::RuleCapturedFact &f) { write_fact(w, f); });
    w.vec(document.authors, [&](const std::string &v) { w.str(v); });
    w.vec(document.context_modifiers, [&](const std::string &v) { w.str(v); });
    if (document.arrival_rates)
        w.str(core::encode_valuation_snapshot(*document.arrival_rates).document);
    return w.data;
}

CaptureDocument decode_capture(QByteArrayView bytes) {
    Reader r(bytes);
    const auto magic = r.take(capture_magic.size());
    const bool converted = magic == converted_magic;
    CaptureDocument document;
    document.by_hand = magic == by_hand_magic;
    require(converted || document.by_hand || magic == capture_magic);
    document.kind = r.tag(core::RuleTriggerKind::named_event);
    document.facts = r.vec<core::RuleCapturedFact>([&] { return read_fact(r); });
    document.authors = r.vec<std::string>([&] { return r.str(); });
    document.context_modifiers = r.vec<std::string>([&] { return r.str(); });
    require(!document.by_hand || document.kind == core::RuleTriggerKind::payment_received);
    if (converted) {
        const auto size = qsizetype(r.u32());
        require(document.kind == core::RuleTriggerKind::payment_received && size <= snapshot_bytes);
        const auto rates = r.take(size);
        try {
            document.arrival_rates = core::decode_valuation_snapshot(
                core::valuation_snapshot_format_ref, {rates.data(), std::size_t(size)});
        } catch (const core::ExactValuationFailure &) {
            fail();
        }
    }
    r.end();
    return document;
}

QByteArray encode_pass(const PassDocument &document) {
    Writer w;
    w.data.append(pass_magic.data(), pass_magic.size());
    w.vec(document.pass.rules, [&](const core::RuleConsumedActions &rule) {
        w.u64(rule.captured_index);
        w.vec(rule.accepted, [&](const core::RuleAcceptedAction &a) {
            write_key(w, a.key);
            write_observed(w, a.observed);
        });
        w.opt(rule.stop, [&](const core::RuleStop &s) { write_stop(w, s); });
    });
    w.vec(document.suppressions, [&](const SuppressionRecord &s) {
        write_key(w, s.action);
        w.u8(s.policy_exceeds_profile ? 1 : 0);
    });
    return w.data;
}

PassDocument decode_pass(QByteArrayView bytes) {
    Reader r(bytes);
    r.magic(pass_magic);
    PassDocument document;
    document.pass.rules = r.vec<core::RuleConsumedActions>([&] {
        core::RuleConsumedActions rule;
        rule.captured_index = std::size_t(r.u64());
        rule.accepted = r.vec<core::RuleAcceptedAction>([&] {
            auto key = read_key(r);
            return core::RuleAcceptedAction{std::move(key), read_observed(r)};
        });
        rule.stop = r.opt<core::RuleStop>([&] { return read_stop(r); });
        return rule;
    });
    document.suppressions = r.vec<SuppressionRecord>([&] {
        auto action = read_key(r);
        return SuppressionRecord{std::move(action), r.flag()};
    });
    r.end();
    return document;
}

} // namespace subathon::server::rule_chain_state::codec
