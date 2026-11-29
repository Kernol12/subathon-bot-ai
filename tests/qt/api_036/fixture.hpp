// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../support/sqlite_test_support.hpp"
#include <algorithm>
#include <subathon/server/arrival_rule_configuration.hpp>
#include <tuple>
#include <variant>

// Shared API-036 (#944) fixtures: the X13 structural comparator, valid rule
// configurations and malformed RCF1 documents, all derived from contract r5.
namespace api036 {
namespace core = subathon::core;
using qt_test_support::require;

template <class Body> void check(Body body) {
    try {
        body();
    } catch (const std::exception &failure) {
        QFAIL(failure.what());
    }
}

// L, the RCF1 limit on main: r5 rule 6, min(32,768, 43,004) = 32,768 B, pinned by
// a static_assert. A literal, so a moved constant cannot shift the oracle.
inline constexpr qsizetype L = 32768;

// X13 oracle (R944-12): main has no operator== for the rule types, and
// rule_definition.hpp stays unchanged. members() names every member of each rule
// type in declaration order; same() compares them recursively, including the
// active variant alternative, optional presence, list order and exact bytes.
// Read completeness only; a later member is not caught here. Under T944-2 any
// change to the rule types' shapes needs a new reviewed codec revision.
template <class T> bool same(const T &, const T &);
template <class T> bool same(const std::vector<T> &, const std::vector<T> &);
template <class T> bool same(const std::optional<T> &, const std::optional<T> &);
template <class... T> bool same(const std::variant<T...> &, const std::variant<T...> &);

template <class F, class V> auto members(const core::RuleFact<F, V> &v) {
    return std::tie(v.field, v.value);
}
template <class F, class O> auto members(const core::RuleComparison<F, O> &v) {
    return std::tie(v.operand, v.op);
}
template <class E> auto members(const core::RuleEnumComparison<E> &v) {
    return std::tie(v.value, v.op);
}
inline auto members(const core::RuleActor &v) { return std::tie(v.scope, v.actor_id); }
inline auto members(const core::RuleActorComparison &v) { return std::tie(v.operand, v.op); }
inline auto members(const core::RuleAll &v) { return std::tie(v.children); }
inline auto members(const core::RuleAny &v) { return std::tie(v.children); }
inline auto members(const core::RuleNot &v) { return std::tie(v.child); }
inline auto members(const core::RuleTrigger &v) { return std::tie(v.kind, v.condition); }
inline auto members(const core::RuleFixedDelta &v) { return std::tie(v.original_decimal); }
inline auto members(const core::RuleCalculation &v) { return std::tie(v.calculation_version_ref); }
inline auto members(const core::RuleDeltaAction &v) {
    return std::tie(v.unit, v.target_ref, v.delta);
}
inline auto members(const core::RuleActivateModifier &v) {
    return std::tie(v.definition_version_ref, v.timing);
}
inline auto members(const core::RuleExtendModifier &v) {
    return std::tie(v.modifier_ref, v.duration_ms);
}
inline auto members(const core::RuleTerminateModifier &v) { return std::tie(v.modifier_ref); }
inline auto members(const core::RuleChatAction &v) {
    return std::tie(v.route_ref, v.sender, v.template_version_ref, v.fallback_policy_version_ref);
}
inline auto members(const core::RuleAnnouncement &v) {
    return std::tie(v.presentation_version_ref);
}
inline auto members(const core::RuleAnimation &v) { return std::tie(v.animation_version_ref); }
inline auto members(const core::RuleTimerControl &v) {
    return std::tie(v.timer_ref, v.command_version_ref);
}
inline auto members(const core::RuleNamedEvent &v) {
    return std::tie(v.event_name, v.payload_version_ref);
}
inline auto members(const core::RuleConnectorAction &v) {
    return std::tie(v.connection_ref, v.operation_ref, v.parameters_version_ref);
}
inline auto members(const core::RuleActionDefinition &v) {
    return std::tie(v.action_ref, v.version_ref, v.payload);
}
inline auto members(const core::RuleDefinition &v) {
    return std::tie(v.rule_ref, v.version_ref, v.name, v.description, v.enabled, v.priority,
                    v.exclusive_group_ref, v.excluded_rule_refs, v.common_condition, v.triggers,
                    v.actions);
}
inline auto members(const core::RuleGenerationLimits &v) {
    return std::tie(v.maximum_depth, v.maximum_generated_events);
}
inline auto members(const core::RuleConfigurationInput &v) {
    return std::tie(v.configuration_ref, v.generation, v.rules);
}

template <class T> bool same(const T &a, const T &b) {
    if constexpr (requires { members(a); }) {
        return std::apply(
            [&](const auto &...x) {
                return std::apply([&](const auto &...y) { return (same(x, y) && ...); },
                                  members(b));
            },
            members(a));
    } else {
        return a == b; // Enums, integers, bool, std::string and the receipt.hpp values.
    }
}
template <class T> bool same(const std::vector<T> &a, const std::vector<T> &b) {
    return std::ranges::equal(a, b, [](const T &x, const T &y) { return same(x, y); });
}
template <class T> bool same(const std::optional<T> &a, const std::optional<T> &b) {
    return a.has_value() == b.has_value() && (!a || same(*a, *b));
}
template <class... T> bool same(const std::variant<T...> &a, const std::variant<T...> &b) {
    return a.index() == b.index() && std::visit(
                                         [&](const auto &x) {
                                             using X = std::decay_t<decltype(x)>;
                                             return same(x, std::get<X>(b));
                                         },
                                         a);
}

// A valid rule with one bare subscription trigger and no actions.
inline core::RuleDefinition rule(std::string ref, std::string version = "v1",
                                 std::string description = {}) {
    return {.rule_ref = std::move(ref),
            .version_ref = std::move(version),
            .name = "n",
            .description = std::move(description),
            .exclusive_group_ref = std::nullopt,
            .excluded_rule_refs = {},
            .common_condition = {},
            .triggers = {{core::RuleTriggerKind::subscription, {}}},
            .actions = {}};
}
inline core::RuleConfigurationInput
configuration(std::string ref, std::vector<core::RuleDefinition> rules = {rule("T")}) {
    return {std::move(ref), {}, std::move(rules)};
}
inline QByteArray rcf1(const core::RuleConfigurationInput &input) {
    return subathon::server::encode_rule_configuration(core::validate_rule_configuration(input));
}

// Rule 7 fixes the encoded size without fixing field order: a 20 B header plus
// the ref; per rule 42 B (four strings, enabled, priority, group tag and four
// list counts, no group) plus its string bytes; a bare trigger 5 B. Eight rules
// with one-byte ref, version and name take 400 B; descriptions fill the rest.
inline core::RuleConfigurationInput sized(std::string ref, qsizetype bytes) {
    auto left = bytes - 20 - qsizetype(ref.size()) - 8 * 50;
    core::RuleConfigurationInput input{std::move(ref), {}, {}};
    for (const char name : std::string("abcdefgh")) {
        const auto take = std::min<qsizetype>(left, 4096);
        left -= take;
        input.rules.push_back(rule(std::string(1, name), "v", std::string(take, 'd')));
    }
    require(left == 0, "Eight descriptions of at most 4,096 B reach the requested size");
    return input;
}

// Rule 7 gives each string a u32 length and each list a u32 count, big-endian.
// The fixture also reads a list's elements as directly following its count; the
// builders below require the bytes they rely on, so a different layout fails
// there instead of producing a document with another defect. Under that reading,
// the first byte where two encodings differ is the low byte of the count or
// length that changed, whatever the field order.
inline qsizetype first_difference(const QByteArray &a, const QByteArray &b) {
    qsizetype at = 0;
    while (at < a.size() && at < b.size() && a[at] == b[at])
        ++at;
    return at;
}

// X7 and X16 documents, each starting with RCF1 except wrong_magic, and each
// refused by a strict decoder. X7 names the first three.
enum class Invalid {
    trailing_byte,
    no_trigger,
    over_limit,
    bool_two,
    truncated,
    wrong_magic,
    unknown_trigger_kind
};
inline const char *const invalid_names[]{
    "trailing-byte", "no-trigger", "over-limit",          "bool-two",
    "truncated",     "magic-RCF2", "unknown-trigger-kind"};
inline QByteArray invalid(Invalid kind, const std::string &ref) {
    auto bytes = rcf1(configuration(ref));
    switch (kind) {
    case Invalid::trailing_byte:
        return bytes + QByteArray(1, '\0');
    case Invalid::truncated:
        return bytes.chopped(1);
    case Invalid::wrong_magic:
        require(bytes.startsWith("RCF1"), "The encoding starts with the RCF1 magic");
        return bytes.replace(0, 4, "RCF2");
    case Invalid::bool_two: {
        // Non-canonical bool: the enabled byte 1 written as 2.
        auto disabled = rule("T");
        disabled.enabled = false;
        const auto at = first_difference(bytes, rcf1(configuration(ref, {disabled})));
        require(at < bytes.size() && bytes[at] == '\1',
                "The enabled byte is 1 for an enabled rule");
        bytes[at] = '\2';
        return bytes;
    }
    case Invalid::no_trigger: {
        // A second bare trigger raises the trigger count; zero it and drop the
        // one bare trigger (kind subscription 0, empty condition count) after it.
        auto twice = rule("T");
        twice.triggers.push_back(twice.triggers.front());
        const auto at = first_difference(bytes, rcf1(configuration(ref, {twice})));
        require(at >= 3 && bytes.mid(at - 3, 4) == QByteArray::fromHex("00000001") &&
                    bytes.mid(at + 1, 5) == QByteArray(5, '\0'),
                "A big-endian count of 1 is followed by the 5 B bare trigger");
        bytes[at] = '\0';
        return bytes.remove(at + 1, 5);
    }
    case Invalid::unknown_trigger_kind: {
        // RuleTriggerKind declares 0 (subscription) to 14 (named_event); write 15.
        auto named = rule("T");
        named.triggers.front().kind = core::RuleTriggerKind::named_event;
        const auto at = first_difference(bytes, rcf1(configuration(ref, {named})));
        require(at < bytes.size() && bytes[at] == '\0',
                "The trigger kind byte is 0 for subscription");
        bytes[at] = '\x0f';
        return bytes;
    }
    case Invalid::over_limit:
        break;
    }
    // A canonical L + 1 byte encoding, which no encoder returns: lengthen the
    // last description of an L-byte encoding by one byte. With a one-byte ref
    // that description is L - 421 - 7 * 4,096 = 3,675 B (0x0E5B).
    require(ref.size() == 1, "The over-limit document uses a one-byte ref");
    auto longer = rcf1(sized(ref, L));
    const auto at = first_difference(rcf1(sized(ref, L - 1)), longer);
    require(at >= 3 && longer.mid(at - 3, 4) == QByteArray::fromHex("00000e5b"),
            "The last description has the big-endian length 3,675");
    longer[at] = char(longer[at] + 1);
    return longer.insert(at + 1, 'd');
}
} // namespace api036
