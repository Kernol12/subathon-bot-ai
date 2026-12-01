// SPDX-License-Identifier: GPL-3.0-or-later
// API-036 (#944) RCF1 codec: the RuleConfiguration in force at arrival, retained as the
// receipt's configuration document. Contract r5 rules 6 and 7 (PR #950).
#include <subathon/server/arrival_rule_configuration.hpp>

#include "sqlite_connector_intake_private.hpp"

#include <QtEndian>
#include <algorithm>
#include <concepts>
#include <limits>
#include <type_traits>
#include <utility>

namespace subathon::server {
namespace {
namespace intake = connector_intake::detail;
namespace core = subathon::core;
using Error = RuleConfigurationCodecError;

// Rule 6: four configuration copies share the exact-closure page with the maximal
// frames, intake ref, input, provenance and the nine refs of one entry.
constexpr qsizetype page_term =
    (intake::page_limit - intake::response_frame_bytes - intake::entry_frame_bytes -
     intake::reference_limit - intake::item_limit - intake::document_limit -
     9 * intake::reference_limit) /
    4;
constexpr qsizetype limit = std::min(intake::item_limit, page_term);
// Pins the format maximum, not each input: moving it needs a reviewed RCF1 decision.
static_assert(limit == 32768, "The RCF1 limit is a format decision (API-036 r5 rule 6)");

[[noreturn]] void refuse(Error error) { throw RuleConfigurationCodecFailure(error); }

// Rule 7 framing. Every enum is one byte holding a declared value; last() names the
// highest declared value of each enum the rule types use.
constexpr auto last(core::RuleTriggerKind) { return core::RuleTriggerKind::named_event; }
constexpr auto last(core::RuleTextField) { return core::RuleTextField::event_name; }
constexpr auto last(core::RuleCountField) { return core::RuleCountField::bits; }
constexpr auto last(core::RuleIntegerField) { return core::RuleIntegerField::adjustment_ms; }
constexpr auto last(core::RuleFlagField) { return core::RuleFlagField::chat_unsubscribed; }
constexpr auto last(core::RuleMoneyField) { return core::RuleMoneyField::subscription_valuation; }
constexpr auto last(core::RuleEquality) { return core::RuleEquality::not_equal; }
constexpr auto last(core::RuleOrder) { return core::RuleOrder::at_least; }
constexpr auto last(core::PaymentEvidence) { return core::PaymentEvidence::not_applicable; }
constexpr auto last(core::TimerLifecycle) { return core::TimerLifecycle::Finished; }
constexpr auto last(core::CountdownPhase) { return core::CountdownPhase::Grace; }
constexpr auto last(core::TimerTransition) { return core::TimerTransition::Finished; }
constexpr auto last(core::RuleDeltaUnit) { return core::RuleDeltaUnit::whole_count; }
constexpr auto last(core::ModifierTriggerTiming) {
    return core::ModifierTriggerTiming::subsequent_only;
}
constexpr auto last(core::RuleChatSender) { return core::RuleChatSender::broadcaster; }

template <class T> constexpr bool is_optional = false;
template <class T> constexpr bool is_optional<std::optional<T>> = true;
template <class T> constexpr bool is_vector = false;
template <class T> constexpr bool is_vector<std::vector<T>> = true;
template <class T> constexpr bool is_variant = false;
template <class... T> constexpr bool is_variant<std::variant<T...>> = true;

template <class T> constexpr bool is_fact = false;
template <class F, class V> constexpr bool is_fact<core::RuleFact<F, V>> = true;
template <class T> constexpr bool is_comparison = false;
template <class F, class O> constexpr bool is_comparison<core::RuleComparison<F, O>> = true;
template <class T> constexpr bool is_enum_comparison = false;
template <class E> constexpr bool is_enum_comparison<core::RuleEnumComparison<E>> = true;

template <class V, class T>
concept Is = std::same_as<std::remove_const_t<V>, T>;

// Members of each rule type in declaration order. The Writer and the Reader below
// walk the same list, so encoding and decoding cannot drift apart. Child indices
// are std::size_t, which is the same type as std::uint64_t here, so they go
// through index()/indices() to stay u32 on the wire.
template <class S>
    requires is_fact<std::remove_const_t<S>>
void fields(auto &io, S &v) {
    io(v.field, v.value);
}
template <class S>
    requires is_comparison<std::remove_const_t<S>>
void fields(auto &io, S &v) {
    io(v.operand, v.op);
}
template <class S>
    requires is_enum_comparison<std::remove_const_t<S>>
void fields(auto &io, S &v) {
    io(v.value, v.op);
}
void fields(auto &io, Is<core::ReceiptMoney> auto &v) { io(v.original_decimal, v.currency); }
void fields(auto &io, Is<core::ReceiptOrigin> auto &v) { io(v.provider, v.source_account); }
void fields(auto &io, Is<core::RuleActor> auto &v) { io(v.scope, v.actor_id); }
void fields(auto &io, Is<core::RuleActorComparison> auto &v) { io(v.operand, v.op); }
void fields(auto &io, Is<core::RuleAll> auto &v) { io.indices(v.children); }
void fields(auto &io, Is<core::RuleAny> auto &v) { io.indices(v.children); }
void fields(auto &io, Is<core::RuleNot> auto &v) { io.index(v.child); }
void fields(auto &io, Is<core::RuleTrigger> auto &v) { io(v.kind, v.condition); }
void fields(auto &io, Is<core::RuleFixedDelta> auto &v) { io(v.original_decimal); }
void fields(auto &io, Is<core::RuleCalculation> auto &v) { io(v.calculation_version_ref); }
void fields(auto &io, Is<core::RuleDeltaAction> auto &v) { io(v.unit, v.target_ref, v.delta); }
void fields(auto &io, Is<core::RuleActivateModifier> auto &v) {
    io(v.definition_version_ref, v.timing);
}
void fields(auto &io, Is<core::RuleExtendModifier> auto &v) { io(v.modifier_ref, v.duration_ms); }
void fields(auto &io, Is<core::RuleTerminateModifier> auto &v) { io(v.modifier_ref); }
void fields(auto &io, Is<core::RuleChatAction> auto &v) {
    io(v.route_ref, v.sender, v.template_version_ref, v.fallback_policy_version_ref);
}
void fields(auto &io, Is<core::RuleAnnouncement> auto &v) { io(v.presentation_version_ref); }
void fields(auto &io, Is<core::RuleAnimation> auto &v) { io(v.animation_version_ref); }
void fields(auto &io, Is<core::RuleTimerControl> auto &v) {
    io(v.timer_ref, v.command_version_ref);
}
void fields(auto &io, Is<core::RuleNamedEvent> auto &v) {
    io(v.event_name, v.payload_version_ref);
}
void fields(auto &io, Is<core::RuleConnectorAction> auto &v) {
    io(v.connection_ref, v.operation_ref, v.parameters_version_ref);
}
void fields(auto &io, Is<core::RuleActionDefinition> auto &v) {
    io(v.action_ref, v.version_ref, v.payload);
}
void fields(auto &io, Is<core::RuleDefinition> auto &v) {
    io(v.rule_ref, v.version_ref, v.name, v.description, v.enabled, v.priority,
       v.exclusive_group_ref, v.excluded_rule_refs, v.common_condition, v.triggers, v.actions);
}
void fields(auto &io, Is<core::RuleGenerationLimits> auto &v) {
    io(v.maximum_depth, v.maximum_generated_events);
}
void fields(auto &io, Is<core::RuleConfigurationInput> auto &v) {
    io(v.configuration_ref, v.generation, v.rules);
}

// Big-endian rule 7 encoder: strings as u32 length plus bytes, lists as u32 count,
// variant alternatives, enums, bools and optional tags as one byte, 64-bit values
// as 8 B, generation limits and child indices as u32.
class Writer {
  public:
    QByteArray bytes{"RCF1"};

    template <class... T> void operator()(const T &...values) { (put(values), ...); }
    void indices(const std::vector<std::size_t> &values) {
        u32(values.size());
        for (const auto value : values)
            u32(value);
    }
    void index(std::size_t value) { u32(value); }

  private:
    void u32(std::uint64_t value) {
        // A validated configuration stays far below this; refuse rather than wrap.
        if (value > std::numeric_limits<std::uint32_t>::max())
            refuse(Error::resource_limit);
        char out[4];
        qToBigEndian(std::uint32_t(value), out);
        bytes.append(out, 4);
    }
    template <class T> void put(const T &value) {
        if constexpr (std::is_same_v<T, std::string>) {
            u32(value.size());
            bytes.append(value.data(), qsizetype(value.size()));
        } else if constexpr (std::is_same_v<T, bool>) {
            bytes.append(char(value ? 1 : 0));
        } else if constexpr (std::is_enum_v<T>) {
            bytes.append(char(static_cast<unsigned char>(value)));
        } else if constexpr (std::is_same_v<T, std::int64_t> || std::is_same_v<T, std::uint64_t>) {
            char out[8];
            qToBigEndian(value, out);
            bytes.append(out, 8);
        } else if constexpr (std::is_same_v<T, std::uint32_t>) {
            u32(value);
        } else if constexpr (is_optional<T>) {
            bytes.append(char(value ? 1 : 0));
            if (value)
                put(*value);
        } else if constexpr (is_vector<T>) {
            u32(value.size());
            for (const auto &element : value)
                put(element);
        } else if constexpr (is_variant<T>) {
            bytes.append(char(value.index()));
            std::visit([&](const auto &alternative) { put(alternative); }, value);
        } else {
            fields(*this, value);
        }
    }
};

// Strict rule 7 decoder: every refusal is invalid_document. Each list element takes
// at least one byte, so a hostile count stops at the end of the bounded input.
class Reader {
  public:
    explicit Reader(QByteArrayView input) : input_(input) {}

    template <class... T> void operator()(T &...values) { (get(values), ...); }
    void indices(std::vector<std::size_t> &values) {
        for (auto count = u32(); count > 0; --count)
            values.push_back(u32());
    }
    void index(std::size_t &value) { value = u32(); }
    [[nodiscard]] bool empty() const { return input_.isEmpty(); }

  private:
    QByteArrayView input_;

    QByteArrayView take(qsizetype count) {
        if (count > input_.size())
            refuse(Error::invalid_document);
        const auto part = input_.first(count);
        input_ = input_.sliced(count);
        return part;
    }
    unsigned byte(unsigned maximum) {
        const auto value = static_cast<unsigned char>(take(1).front());
        if (value > maximum)
            refuse(Error::invalid_document);
        return value;
    }
    std::uint32_t u32() { return qFromBigEndian<std::uint32_t>(take(4).data()); }
    template <class V, std::size_t... I>
    void alternative(V &value, unsigned selected, std::index_sequence<I...>) {
        ((selected == I ? get(value.template emplace<I>()) : void()), ...);
    }
    template <class T> void get(T &value) {
        if constexpr (std::is_same_v<T, std::string>) {
            const auto bytes = take(u32());
            value.assign(bytes.data(), size_t(bytes.size()));
        } else if constexpr (std::is_same_v<T, bool>) {
            value = byte(1) == 1;
        } else if constexpr (std::is_enum_v<T>) {
            value = static_cast<T>(byte(static_cast<unsigned>(last(T{}))));
        } else if constexpr (std::is_same_v<T, std::int64_t> || std::is_same_v<T, std::uint64_t>) {
            value = qFromBigEndian<T>(take(8).data());
        } else if constexpr (std::is_same_v<T, std::uint32_t>) {
            value = u32();
        } else if constexpr (is_optional<T>) {
            if (byte(1) == 1)
                get(value.emplace());
            else
                value.reset();
        } else if constexpr (is_vector<T>) {
            for (auto count = u32(); count > 0; --count)
                get(value.emplace_back());
        } else if constexpr (is_variant<T>) {
            constexpr auto size = std::variant_size_v<T>;
            alternative(value, byte(size - 1), std::make_index_sequence<size>{});
        } else {
            fields(*this, value);
        }
    }
};
} // namespace

qsizetype rule_configuration_document_limit() noexcept { return limit; }

RuleConfigurationCodecFailure::RuleConfigurationCodecFailure(
    RuleConfigurationCodecError code) noexcept
    : code_(code) {}
RuleConfigurationCodecError RuleConfigurationCodecFailure::code() const noexcept { return code_; }
const char *RuleConfigurationCodecFailure::what() const noexcept {
    return code_ == Error::resource_limit ? "RCF1 rule configuration exceeds its document limit"
                                          : "Invalid RCF1 rule configuration document";
}

// Header: magic, configuration_ref, the two generation limits, then the rules.
QByteArray encode_rule_configuration(const core::RuleConfiguration &configuration) {
    Writer writer;
    writer(configuration.data());
    if (writer.bytes.size() > limit)
        refuse(Error::resource_limit);
    return writer.bytes;
}

core::RuleConfiguration decode_rule_configuration(QByteArrayView document) {
    if (document.size() > limit || !document.startsWith("RCF1"))
        refuse(Error::invalid_document);
    core::RuleConfigurationInput input;
    Reader reader(document.sliced(4));
    reader(input);
    if (!reader.empty())
        refuse(Error::invalid_document);
    try {
        return core::validate_rule_configuration(input);
    } catch (const core::RuleDefinitionFailure &) {
        refuse(Error::invalid_document);
    }
}
} // namespace subathon::server
