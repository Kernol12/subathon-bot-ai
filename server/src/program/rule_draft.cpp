// SPDX-License-Identifier: GPL-3.0-or-later
#include "rule_draft.hpp"

#include "json_text.hpp"
#include "server_file_json.hpp"
#include "setup_trial.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <subathon/core/exact_decimal.hpp>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/rule_action_authority.hpp>

namespace subathon::server::program::rule_draft {
namespace {
namespace json = server_file_json;
using auth_body::BodyCause;
using json::Value;

constexpr qsizetype maximum_file_bytes = 262'144; // server_file_configuration.hpp, FILE
// The file reader allows 16 levels (`maximum_depth` in server_file_configuration.cpp). The file,
// `rules` and `definitions` are the three above a rule.
constexpr int maximum_depth = 16, maximum_rule_depth = maximum_depth - 3;

// The canonical decimal spelling of a T.
template <class T> std::optional<T> number(std::string_view text) noexcept {
    T value{};
    const auto *end = text.data() + text.size();
    const auto [at, error] = std::from_chars(text.data(), end, value);
    const bool zero = text.starts_with('0') || text.starts_with("-0");
    if (error != std::errc{} || at != end || (zero && text.size() > 1))
        return std::nullopt;
    return value;
}
bool hex(std::string_view text) noexcept {
    return !text.empty() && text.size() % 2 == 0 &&
           text.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

// Allocates only for `out`.
std::optional<BodyCause> read(std::span<const std::byte> body, bool saves, Request *out) {
    using namespace auth_body;
    enum Member { bits, reference, kind, index, to, operation, expected, scope, definition, all };
    constexpr MemberRule rules[all]{{"bits", 1024, 512},
                                    {"configuration_ref", 1024, 512},
                                    {"kind", 1024, 512},
                                    {"index", 1024, 512},
                                    {"to", 1024, 512},
                                    {"operation_id", 1024, 512},
                                    {"expected_revision", 1024, 512},
                                    {"scope", 1024, 512},
                                    {"definition", 4096, 4096}};
    MemberSlot slots[all];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    if (!root.object || root.unknown_member)
        return BodyCause::invalid_primitive;
    const auto text = [&](Member member, std::span<char> into) {
        const auto &slot = slots[member];
        return slot.present && slot.kind == ValueKind::string &&
               decode_string(body.subspan(slot.token_at, slot.token_size),
                             std::as_writable_bytes(into.first(slot.decoded_size)));
    };
    char buffers[definition][512];
    std::string_view values[definition];
    for (const auto member : {bits, reference, kind, index, to, operation, expected, scope}) {
        const bool known = saves ? member != bits : member != operation && member != expected;
        if (known && text(member, buffers[member]))
            values[member] = {buffers[member], slots[member].decoded_size};
        else if (slots[member].present || (known && member != to && member != scope))
            return BodyCause::invalid_primitive;
    }

    constexpr std::array<std::string_view, 4> kinds{"new", "replace", "remove", "move"};
    const auto form = std::ranges::find(kinds, values[kind]) - kinds.begin();
    const bool moves = form == 3, defines = form < 2;
    const auto &rule = slots[definition];
    const auto count = saves ? std::uint32_t{1} : number<std::uint32_t>(values[bits]);
    const auto revision = saves ? number<std::int64_t>(values[expected]) : std::int64_t{0};
    const auto from = number<std::uint32_t>(values[index]);
    const auto target = moves ? number<std::uint32_t>(values[to]) : std::uint32_t{0};
    const bool live = slots[scope].present;
    if ((live && values[scope] != "live") || form == 4 || slots[to].present != moves ||
        rule.present != defines || (defines && rule.kind != ValueKind::string) ||
        !hex(values[reference]) || !count || *count < 1 || *count > 1'000'000 || !from ||
        *from > 4096 || !target || *target > 4096 || !revision || *revision < 0 ||
        (saves && !hex(values[operation])))
        return BodyCause::invalid_primitive;
    if (!out)
        return {};
    const auto ref =
        QByteArray::fromHex({values[reference].data(), qsizetype(values[reference].size())});
    *out = {*count,     ref.toStdString(),
            Kind(form), *from,
            *target,    std::string(defines ? rule.decoded_size : 0, '\0'),
            *revision,  live};
    if (defines)
        (void)text(definition, out->definition);
    return {};
}

Value *member(Value &object, std::string_view key) {
    const auto found = std::ranges::find(object.members, key, &json::Member::key);
    return found == object.members.end() ? nullptr : &found->value;
}
std::string at(const std::string &path, std::size_t index) {
    return path + '[' + std::to_string(index) + ']';
}

// The values of a rule whose spelling in a request is not that of the file (§2). `shape` is the
// place in the rule without indices.
bool is_reference(std::string_view shape) {
    return shape == ".rule_ref" || shape == ".exclusive_group_ref" ||
           shape == ".excluded_rule_refs[]" || shape == ".actions[].action_ref" ||
           shape == ".actions[].delta.target_ref";
}
// A node index names a child in a condition. Node 0 is the root and never a child.
enum class Integer { none, any, natural, node_index };
Integer integer(std::string_view shape) {
    if (shape == ".priority")
        return Integer::any;
    for (const std::string_view nodes : {".common_condition[]", ".triggers[].condition[]"})
        if (shape.starts_with(nodes)) {
            const auto node = shape.substr(nodes.size());
            if (node == ".integer.value")
                return Integer::any;
            if (node == ".count.value")
                return Integer::natural;
            if (node == ".not" || node == ".all[]" || node == ".any[]")
                return Integer::node_index;
        }
    return Integer::none;
}
bool in_range(Integer type, std::string_view text) {
    if (type == Integer::any)
        return number<std::int64_t>(text).has_value();
    const auto natural = number<std::uint64_t>(text);
    return natural && (type == Integer::natural || (*natural >= 1 && *natural <= 4095));
}

// Gives every such value the spelling of the file. Returns the first place, in the order of the
// text, where that is impossible, or an empty text. The file reader judges everything else.
std::string convert(Value &value, const std::string &path, const std::string &shape) {
    using Kind = Value::Kind;
    if (is_reference(shape)) {
        if (value.kind == Kind::null && shape == ".exclusive_group_ref")
            return {};
        if (value.kind != Kind::string || !hex(value.text))
            return path;
        value.text = QByteArray::fromHex(QByteArray::fromStdString(value.text)).toStdString();
        // The reader of the file decides what is UTF-8.
        const auto valid = json::parse(quote(value.text), 1);
        return std::holds_alternative<Value>(valid) ? "" : path;
    }
    if (const auto type = integer(shape); type != Integer::none) {
        if (value.kind != Kind::string || !in_range(type, value.text))
            return path;
        value.kind = Kind::number;
        return {};
    }
    for (std::size_t i = 0; i != value.items.size(); ++i)
        if (auto wrong = convert(value.items[i], at(path, i), shape + "[]"); !wrong.empty())
            return wrong;
    for (auto &[key, inner] : value.members)
        // No known key has such a character, so a pasted one never looks like a place.
        if (key.find_first_of(".[") == std::string::npos)
            if (auto wrong = convert(inner, path + '.' + key, shape + '.' + key); !wrong.empty())
                return wrong;
    return {};
}

std::string compact(const Value &value) {
    std::string out;
    switch (value.kind) {
    case Value::Kind::null:
        return "null";
    case Value::Kind::boolean:
        return value.boolean ? "true" : "false";
    case Value::Kind::number:
        return value.text;
    case Value::Kind::string:
        return quote(value.text);
    case Value::Kind::array:
        for (const auto &item : value.items)
            out += (out.empty() ? "" : ",") + compact(item);
        return '[' + out + ']';
    case Value::Kind::object:
        for (const auto &[key, inner] : value.members)
            out += (out.empty() ? "" : ",") + quote(key) + ':' + compact(inner);
        return '{' + out + '}';
    }
    return out;
}

// §6.2: the first unused version of the next saved revision.
std::string next_version(const std::vector<core::RuleDefinition> &rules, std::int64_t revision) {
    for (std::size_t k = 0;; ++k) {
        const auto tag = "setup/" + std::to_string(revision + 1) + '/' + std::to_string(k);
        if (std::ranges::none_of(rules, [&](const auto &rule) {
                return rule.version_ref == tag ||
                       std::ranges::count(rule.actions, tag,
                                          &core::RuleActionDefinition::version_ref) != 0;
            }))
            return tag;
    }
}
// In place if there is one, otherwise last.
void stamp(Value &object, const std::string &version) {
    if (auto *old = member(object, "version_ref"))
        old->text = version;
    else if (object.kind == Value::Kind::object) {
        auto &added = object.members.emplace_back(json::Member{"version_ref", {}}).value;
        added.kind = Value::Kind::string;
        added.text = version;
    }
}
// §6.1: a delta that leaves out its target gets the only one that its unit can have,
// before `fixed` or last. Everything else is left to the file reader.
void aim(Value &action, const ServerFileConfiguration &current) {
    auto *delta = member(action, "delta");
    const auto *unit = delta ? member(*delta, "unit") : nullptr;
    if (!unit || unit->kind != Value::Kind::string || member(*delta, "target_ref"))
        return;
    const bool time = unit->text == "milliseconds";
    if (!time && unit->text != "micro_points")
        return;
    Value target;
    target.kind = Value::Kind::string;
    target.text = time ? current.timer.timer_ref : current.milestones.track_ref;
    const auto fixed = std::ranges::find(delta->members, "fixed", &json::Member::key);
    delta->members.insert(fixed, json::Member{"target_ref", std::move(target)});
}
} // namespace

std::optional<BodyCause> check_body(std::span<const std::byte> body) noexcept {
    return read(body, false, nullptr);
}
std::optional<BodyCause> check_save_body(std::span<const std::byte> body) noexcept {
    return read(body, true, nullptr);
}
std::optional<BodyCause> decode(std::span<const std::byte> body, bool saves, Request &out) {
    return read(body, saves, &out);
}

std::variant<Candidate, Refusal> build(const ServerFileConfiguration &current,
                                       const Request &request, std::int64_t revision) {
    const auto &rules = current.rules.data().rules;
    const bool inserts = request.kind == Kind::insert, moves = request.kind == Kind::move,
               defines = inserts || request.kind == Kind::replace;
    if (request.index >= rules.size() + (inserts ? 1 : 0))
        return Refusal{"invalid_value", "index"};
    if (moves && (request.to >= rules.size() || request.to == request.index))
        return Refusal{"invalid_value", "to"};

    Value rule;
    if (defines) {
        auto parsed = json::parse(request.definition, maximum_rule_depth);
        if (const auto *fault = std::get_if<json::Fault>(&parsed))
            return Refusal{*fault == json::Fault::depth ? "resource_limit" : "invalid_syntax",
                           "definition"};
        rule = std::move(std::get<Value>(parsed));
        if (rule.kind != Value::Kind::object)
            return Refusal{"invalid_value", "definition"};
        const auto path = at("rules.definitions", request.index);
        if (member(rule, "version_ref"))
            return Refusal{"unknown_key", path};
        auto *actions = member(rule, "actions");
        for (std::size_t j = 0; actions && j != actions->items.size(); ++j)
            if (member(actions->items[j], "version_ref"))
                return Refusal{"unknown_key", at(path + ".actions", j)};
        if (auto wrong = convert(rule, path, ""); !wrong.empty())
            return Refusal{"invalid_value", std::move(wrong)};
        if (const auto *ref = member(rule, "rule_ref");
            ref &&
            (inserts ? std::ranges::count(rules, ref->text, &core::RuleDefinition::rule_ref) != 0
                     : rules[request.index].rule_ref != ref->text))
            return Refusal{"invalid_value", path + ".rule_ref"};
    }

    // A validated file holds the key exactly once.
    const QByteArrayView bytes = current.file_document;
    json::Source source{"rules"};
    auto top = std::get<Value>(json::parse(bytes, maximum_depth, source));
    auto &section = *member(top, "rules");
    auto &list = member(section, "definitions")->items;
    const auto place = list.begin() + qsizetype(request.index);
    const auto version =
        request.kind == Kind::remove ? std::string() : next_version(rules, revision);
    if (defines) {
        stamp(rule, version);
        if (auto *actions = member(rule, "actions"))
            for (auto &action : actions->items) {
                stamp(action, version);
                aim(action, current);
            }
        if (inserts)
            list.insert(place, std::move(rule));
        else
            *place = std::move(rule);
    } else {
        rule = std::move(*place);
        list.erase(place);
        if (moves) {
            stamp(rule, version);
            list.insert(list.begin() + qsizetype(request.to), std::move(rule));
        }
    }

    const auto changed = QByteArray::fromStdString(compact(section));
    if (bytes.size() - (source.end - source.begin) + changed.size() > maximum_file_bytes)
        return Refusal{"resource_limit", "rules"};
    QByteArray file;
    file.append(bytes.first(source.begin)).append(changed).append(bytes.sliced(source.end));
    auto resolved = decode_server_file(file);
    if (auto *wrong = std::get_if<ServerFileUnresolved>(&resolved)) {
        constexpr std::array codes{"file_unavailable",  "resource_limit",    "invalid_syntax",
                                   "unknown_key",       "missing_key",       "invalid_value",
                                   "unsupported_value", "retention_conflict"};
        // The path of an unknown key ends with that key, so only its object is named.
        return Refusal{codes.at(std::size_t(wrong->refusal)),
                       wrong->refusal == ServerFileRefusal::unknown_key ? wrong->object_path
                                                                        : wrong->key_path,
                       wrong->detail};
    }
    auto &settings = std::get<ServerFileConfiguration>(resolved);
    if (encode_rules(settings).size() > setup::maximum_body_bytes)
        return Refusal{"resource_limit", "rules"};
    return Candidate{std::move(settings), version, changed};
}

bool check_rights(const SqliteWorkSession &session, const std::string &installation,
                  const std::string &author, const Candidate &candidate, std::size_t index,
                  std::optional<Refusal> &missing) {
    const auto &actions = candidate.settings.rules.data().rules.at(index).actions;
    if (actions.empty())
        return true;
    auto facts = PermissionGraphRuleAuthority(installation, combined_permission_graph_trust())
                     .facts(session, author, {});
    if (!facts)
        return false;
    core::PermissionAutomationInput input{author,
                                          std::move(facts->snapshot),
                                          std::move(facts->catalog),
                                          std::move(facts->owner),
                                          std::move(facts->use),
                                          std::move(facts->grant),
                                          {}};
    // The request that the rule host binds for each action, as one capability.
    for (const auto &action : actions) {
        const auto &delta = std::get<core::RuleDeltaAction>(action.payload);
        const std::string unit =
            delta.unit == core::RuleDeltaUnit::milliseconds ? "milliseconds" : "micro_points";
        const auto value =
            core::parse_decimal(std::get<core::RuleFixedDelta>(delta.delta).original_decimal)
                .value();
        const core::PermissionRational exact{boost::multiprecision::numerator(value).str(),
                                             boost::multiprecision::denominator(value).str()};
        input.actions.push_back(
            {"rule.delta." + unit,
             {{"target", core::PermissionResourceMode::allowed_set, {delta.target_ref}}},
             {{"amount", unit, core::PermissionQuantityMode::closed_interval, exact, exact}}});
    }
    try {
        const auto decision = core::authorize_permission_automation(input);
        for (std::size_t j = 0; j != decision.actions.size() && !missing; ++j) {
            const auto &[use, grant, disposition] = decision.actions[j];
            if (disposition != core::PermissionAutomationDisposition::authorized)
                missing =
                    Refusal{use == core::PermissionOutcome::permit ? "author_grant" : "author_use",
                            at(at("rules.definitions", index) + ".actions", j) + ".delta"};
        }
        return true;
    } catch (const core::EffectivePermissionFailure &) {
        return false;
    }
}
} // namespace subathon::server::program::rule_draft
