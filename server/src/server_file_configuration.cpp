// SPDX-License-Identifier: GPL-3.0-or-later
// CONFIG (#1305): decode, validation and rules mapping of the server file, its retention and
// the production TimerStartSource. Contract: server_file_configuration.hpp.
#include <subathon/server/server_file_configuration.hpp>

#include "json_text.hpp"
#include "server_file_json.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>
#include <QUuid>
#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <subathon/core/exact_decimal.hpp>
#include <subathon/core/rule_selection.hpp>
#include <subathon/server/arrival_rule_configuration.hpp>
#include <utility>

namespace subathon::server {
namespace {
namespace json = server_file_json;
using json::Value;
using Kind = Value::Kind;
using Refusal = ServerFileRefusal;

constexpr qsizetype maximum_file_bytes = 262'144;
constexpr int maximum_depth = 16;
constexpr std::size_t maximum_targets = 4096;
constexpr std::size_t maximum_ref_bytes = 256;
constexpr std::size_t maximum_callback_bytes = 2048;
constexpr std::size_t maximum_name_bytes = 160;
constexpr std::int64_t int64_max = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t int64_min = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t uint32_max = std::numeric_limits<std::uint32_t>::max();

std::string join(const std::string &path, std::string_view key) {
    return path.empty() ? std::string(key) : path + "." + std::string(key);
}
std::string at_index(const std::string &path, std::size_t i) {
    return path + "[" + std::to_string(i) + "]";
}

// Steps 5-8 of the check order. Each step keeps its first finding in walk order.
enum class Step { unknown_key, missing_key, value, unsupported };

class Findings {
  public:
    void note(Step step, Refusal refusal, std::string path, std::string object = {}) {
        auto &slot = steps_[static_cast<std::size_t>(step)];
        if (!slot)
            slot = ServerFileUnresolved{refusal, std::move(path), std::move(object)};
    }
    void unknown(std::string path, std::string object) {
        note(Step::unknown_key, Refusal::unknown_key, std::move(path), std::move(object));
    }
    void missing(std::string path) {
        note(Step::missing_key, Refusal::missing_key, std::move(path));
    }
    void invalid(std::string path) { note(Step::value, Refusal::invalid_value, std::move(path)); }
    void unsupported(std::string path) {
        note(Step::unsupported, Refusal::unsupported_value, std::move(path));
    }
    [[nodiscard]] std::optional<ServerFileUnresolved> first() const {
        for (const auto &slot : steps_)
            if (slot)
                return slot;
        return std::nullopt;
    }

  private:
    std::array<std::optional<ServerFileUnresolved>, 4> steps_;
};

// An object of the key table: its own unknown keys (document order), then its missing keys
// (table order), are noted on construction. A value that is not an object is invalid_value
// and is not looked into.
class Object {
  public:
    Object(const Value *value, std::string path, Findings &findings,
           std::initializer_list<std::string_view> required,
           std::initializer_list<std::string_view> cut = {},
           std::initializer_list<std::string_view> optional = {})
        : path_(std::move(path)) {
        if (!value)
            return; // absent: noted by the parent
        if (value->kind != Kind::object) {
            findings.invalid(path_);
            return;
        }
        value_ = value;
        const auto named = [&](std::string_view key) {
            for (const auto list : {required, cut, optional})
                for (const auto known : list)
                    if (known == key)
                        return true;
            return false;
        };
        for (const auto &member : value->members)
            if (!named(member.key))
                findings.unknown(join(path_, member.key), path_);
        for (const auto key : required)
            if (!get(key))
                findings.missing(join(path_, key));
    }

    [[nodiscard]] bool present() const { return value_ != nullptr; }
    [[nodiscard]] const Value *get(std::string_view key) const {
        if (!value_)
            return nullptr;
        for (const auto &member : value_->members)
            if (member.key == key)
                return &member.value;
        return nullptr;
    }
    [[nodiscard]] std::string path(std::string_view key) const { return join(path_, key); }
    [[nodiscard]] const std::string &path() const { return path_; }

  private:
    const Value *value_{nullptr};
    std::string path_;
};

// An integer token: no fraction, no exponent, within [low, high].
std::optional<std::int64_t> integer(const Value *v, const std::string &path, Findings &findings,
                                    std::int64_t low, std::int64_t high) {
    if (!v)
        return std::nullopt;
    std::int64_t out = 0;
    const auto *first = v->text.data();
    const auto *last = first + v->text.size();
    const auto [end, error] = std::from_chars(first, last, out);
    if (v->kind != Kind::number || error != std::errc{} || end != last || out < low || out > high) {
        findings.invalid(path);
        return std::nullopt;
    }
    return out;
}

std::optional<std::uint64_t> unsigned_integer(const Value *v, const std::string &path,
                                              Findings &findings) {
    if (!v)
        return std::nullopt;
    std::uint64_t out = 0;
    const auto *first = v->text.data();
    const auto *last = first + v->text.size();
    const auto [end, error] = std::from_chars(first, last, out);
    if (v->kind != Kind::number || v->text.starts_with('-') || error != std::errc{} ||
        end != last) {
        findings.invalid(path);
        return std::nullopt;
    }
    return out;
}

std::optional<std::string> text(const Value *v, const std::string &path, Findings &findings) {
    if (!v)
        return std::nullopt;
    if (v->kind != Kind::string) {
        findings.invalid(path);
        return std::nullopt;
    }
    return v->text;
}

// A reference of the key table: a string of 1-256 bytes.
std::optional<std::string> reference(const Value *v, const std::string &path, Findings &findings) {
    auto out = text(v, path, findings);
    if (out && (out->empty() || out->size() > maximum_ref_bytes)) {
        findings.invalid(path);
        return std::nullopt;
    }
    return out;
}

// milestones.targets[].name (revision 3): 1-160 bytes without a control character or a line
// separator, and not only spaces.
std::optional<std::string> milestone_name(const Value *v, const std::string &path,
                                          Findings &findings) {
    auto out = text(v, path, findings);
    // The strict syntax step has checked the UTF-8.
    if (!out || valid_milestone_name(*out))
        return out;
    findings.invalid(path);
    return std::nullopt;
}

// providers.twitch.installation_callback_url (revision 2): 1-2048 bytes, each 0x21-0x7E,
// "https://" and at least one byte after it.
std::optional<std::string> callback_url(const Value *v, const std::string &path,
                                        Findings &findings) {
    auto out = text(v, path, findings);
    constexpr std::string_view scheme = "https://";
    const auto visible = [](char c) { return c > 0x20 && c < 0x7f; };
    if (out && (out->size() <= scheme.size() || out->size() > maximum_callback_bytes ||
                !out->starts_with(scheme) || !std::all_of(out->begin(), out->end(), visible))) {
        findings.invalid(path);
        return std::nullopt;
    }
    return out;
}

std::optional<bool> flag(const Value *v, const std::string &path, Findings &findings) {
    if (!v)
        return std::nullopt;
    if (v->kind != Kind::boolean) {
        findings.invalid(path);
        return std::nullopt;
    }
    return v->boolean;
}

template <class Enum> struct Spelling {
    std::string_view text;
    Enum value;
};

// A known spelling; any other string or type is invalid_value.
template <class Enum, std::size_t N>
std::optional<Enum> spelling(const Value *v, const std::string &path, Findings &findings,
                             const std::array<Spelling<Enum>, N> &table) {
    const auto word = text(v, path, findings);
    if (!word)
        return std::nullopt;
    for (const auto &entry : table)
        if (entry.text == *word)
            return entry.value;
    findings.invalid(path);
    return std::nullopt;
}

using namespace core;

constexpr std::array<Spelling<RuleTriggerKind>, 15> trigger_kinds{{
    {"subscription", RuleTriggerKind::subscription},
    {"gift_bundle", RuleTriggerKind::gift_bundle},
    {"cheer", RuleTriggerKind::cheer},
    {"payment_received", RuleTriggerKind::payment_received},
    {"payment_confirmed", RuleTriggerKind::payment_confirmed},
    {"refund", RuleTriggerKind::refund},
    {"support_aggregate_change", RuleTriggerKind::support_aggregate_change},
    {"chat_command", RuleTriggerKind::chat_command},
    {"manual_adjustment", RuleTriggerKind::manual_adjustment},
    {"schedule", RuleTriggerKind::schedule},
    {"timer_expiry", RuleTriggerKind::timer_expiry},
    {"milestone_completion", RuleTriggerKind::milestone_completion},
    {"modifier_activation", RuleTriggerKind::modifier_activation},
    {"modifier_expiry", RuleTriggerKind::modifier_expiry},
    {"named_event", RuleTriggerKind::named_event},
}};
constexpr std::array<Spelling<RuleTextField>, 12> text_fields{{
    {"provider", RuleTextField::provider},
    {"source_account", RuleTextField::source_account},
    {"connection_ref", RuleTextField::connection_ref},
    {"actor_display_name", RuleTextField::actor_display_name},
    {"subscription_tier", RuleTextField::subscription_tier},
    {"subscription_classification", RuleTextField::subscription_classification},
    {"payment_kind", RuleTextField::payment_kind},
    {"command_ref", RuleTextField::command_ref},
    {"schedule_ref", RuleTextField::schedule_ref},
    {"milestone_ref", RuleTextField::milestone_ref},
    {"modifier_ref", RuleTextField::modifier_ref},
    {"event_name", RuleTextField::event_name},
}};
constexpr std::array<Spelling<RuleCountField>, 2> count_fields{{
    {"gift_count", RuleCountField::gift_count},
    {"bits", RuleCountField::bits},
}};
constexpr std::array<Spelling<RuleIntegerField>, 6> integer_fields{{
    {"source_utc_ms", RuleIntegerField::source_utc_ms},
    {"arrival_utc_ms", RuleIntegerField::arrival_utc_ms},
    {"main_remaining_ms", RuleIntegerField::main_remaining_ms},
    {"grace_remaining_ms", RuleIntegerField::grace_remaining_ms},
    {"score_micro_points", RuleIntegerField::score_micro_points},
    {"adjustment_ms", RuleIntegerField::adjustment_ms},
}};
constexpr std::array<Spelling<RuleFlagField>, 6> flag_fields{{
    {"paused", RuleFlagField::paused},
    {"chat_broadcaster", RuleFlagField::chat_broadcaster},
    {"chat_moderator", RuleFlagField::chat_moderator},
    {"chat_vip", RuleFlagField::chat_vip},
    {"chat_subscriber", RuleFlagField::chat_subscriber},
    {"chat_unsubscribed", RuleFlagField::chat_unsubscribed},
}};
constexpr std::array<Spelling<RuleMoneyField>, 3> money_fields{{
    {"source_amount", RuleMoneyField::source_amount},
    {"aggregate_amount", RuleMoneyField::aggregate_amount},
    {"subscription_valuation", RuleMoneyField::subscription_valuation},
}};
constexpr std::array<Spelling<RuleEquality>, 2> equalities{{
    {"equal", RuleEquality::equal},
    {"not_equal", RuleEquality::not_equal},
}};
constexpr std::array<Spelling<RuleOrder>, 6> orders{{
    {"equal", RuleOrder::equal},
    {"not_equal", RuleOrder::not_equal},
    {"less", RuleOrder::less},
    {"at_most", RuleOrder::at_most},
    {"greater", RuleOrder::greater},
    {"at_least", RuleOrder::at_least},
}};
constexpr std::array<Spelling<PaymentEvidence>, 4> evidences{{
    {"unknown", PaymentEvidence::unknown},
    {"unconfirmed", PaymentEvidence::unconfirmed},
    {"confirmed", PaymentEvidence::confirmed},
    {"not_applicable", PaymentEvidence::not_applicable},
}};
constexpr std::array<Spelling<TimerLifecycle>, 3> lifecycles{{
    {"ready", TimerLifecycle::Ready},
    {"active", TimerLifecycle::Active},
    {"finished", TimerLifecycle::Finished},
}};
constexpr std::array<Spelling<CountdownPhase>, 2> phases{{
    {"main", CountdownPhase::Main},
    {"grace", CountdownPhase::Grace},
}};
constexpr std::array<Spelling<TimerTransition>, 6> transitions{{
    {"main_expired", TimerTransition::MainExpired},
    {"grace_started", TimerTransition::GraceStarted},
    {"grace_expired", TimerTransition::GraceExpired},
    {"confirmation_required", TimerTransition::ConfirmationRequired},
    {"hard_end_reached", TimerTransition::HardEndReached},
    {"finished", TimerTransition::Finished},
}};
constexpr std::array<Spelling<GraceReuse>, 2> grace_reuses{{
    {"fresh", GraceReuse::Fresh},
    {"shared", GraceReuse::Shared},
}};
constexpr std::array<Spelling<SettlementPolicy>, 3> settlement_policies{{
    {"accept_provider_settlement", SettlementPolicy::accept_provider_settlement},
    {"require_settlement_review", SettlementPolicy::require_settlement_review},
    {"record_only", SettlementPolicy::record_only},
}};

constexpr std::initializer_list<std::string_view> node_keys{"all",
                                                            "any",
                                                            "not",
                                                            "text",
                                                            "count",
                                                            "integer",
                                                            "flag",
                                                            "money",
                                                            "actor",
                                                            "payment_evidence",
                                                            "timer_lifecycle",
                                                            "countdown_phase",
                                                            "timer_transition"};
// The optional keys of revision 2 (O1 draft, #1417); revision 1 names none of them.
constexpr std::initializer_list<std::string_view> no_keys{};
constexpr std::initializer_list<std::string_view> channel_key{"channel_id"};
constexpr std::initializer_list<std::string_view> twitch_key{"twitch"};
constexpr std::initializer_list<std::string_view> name_key{"name"};
constexpr std::initializer_list<std::string_view> callback_key{"installation_callback_url"};
constexpr std::initializer_list<std::string_view> cut_payloads{
    "activate_modifier", "extend_modifier", "terminate_modifier", "chat",     "announcement",
    "animation",         "timer_control",   "named_event",        "connector"};

// What the delta target check of 1305.3 compares against; absent when that key failed.
struct Targets {
    std::optional<std::string> timer_ref;
    std::optional<std::string> track_ref;
};

class Decoder {
  public:
    explicit Decoder(Findings &findings) : f_(findings) {}

    std::optional<std::string> currency(const Value *v, const std::string &path) {
        auto code = text(v, path, f_);
        if (!code)
            return std::nullopt;
        if (code->size() != 3 ||
            !std::all_of(code->begin(), code->end(), [](char c) { return c >= 'A' && c <= 'Z'; })) {
            f_.invalid(path);
            return std::nullopt;
        }
        return code;
    }

    std::optional<ServerFileTimer> timer(const Value *v, const std::string &path) {
        const Object o(v, path, f_,
                       {"timer_ref", "initial_main_ms", "maximum_main_ms", "end_mode",
                        "grace_duration_ms", "grace_reuse", "hard_end_utc_ms"});
        if (!o.present())
            return std::nullopt;
        bool ok = true;
        ServerFileTimer out;
        const auto keep = [&ok](auto value, auto &into) {
            if (value)
                into = *value;
            else
                ok = false;
        };
        keep(reference(o.get("timer_ref"), o.path("timer_ref"), f_), out.timer_ref);
        const auto initial =
            integer(o.get("initial_main_ms"), o.path("initial_main_ms"), f_, 1, int64_max);
        keep(initial, out.initial_main_ms);
        if (const auto *cap = o.get("maximum_main_ms"); cap && cap->kind != Kind::null) {
            const auto value =
                integer(cap, o.path("maximum_main_ms"), f_, initial.value_or(1), int64_max);
            ok = ok && value.has_value();
            out.maximum_main_ms = value;
        } else {
            ok = ok && cap != nullptr;
        }
        const auto *mode = o.get("end_mode");
        if (mode && mode->kind == Kind::string && mode->text == "confirmation") {
            f_.unsupported(o.path("end_mode"));
            ok = false;
        } else {
            constexpr std::array<Spelling<TimerEndMode>, 2> modes{{
                {"immediate", TimerEndMode::Immediate},
                {"grace", TimerEndMode::Grace},
            }};
            keep(spelling(mode, o.path("end_mode"), f_, modes), out.config.end_mode);
        }
        keep(integer(o.get("grace_duration_ms"), o.path("grace_duration_ms"), f_, 0, int64_max),
             out.config.grace_duration_ms);
        keep(spelling(o.get("grace_reuse"), o.path("grace_reuse"), f_, grace_reuses),
             out.config.grace_reuse);
        if (const auto *end = o.get("hard_end_utc_ms"); end && end->kind != Kind::null) {
            const auto value = integer(end, o.path("hard_end_utc_ms"), f_, 0, int64_max);
            ok = ok && value.has_value();
            out.config.hard_end_utc_ms = value;
        } else {
            ok = ok && end != nullptr;
        }
        return ok ? std::optional{out} : std::nullopt;
    }

    struct StreamElements {
        SettlementPolicy settlement;
        std::optional<std::string> channel_id; // revision 2, optional
    };
    std::optional<StreamElements> streamelements(const Value *v, const std::string &path,
                                                 bool revision2) {
        const Object o(v, path, f_, {"settlement_policy"}, {}, revision2 ? channel_key : no_keys);
        const auto settlement = spelling(o.get("settlement_policy"), o.path("settlement_policy"),
                                         f_, settlement_policies);
        auto channel =
            revision2 ? reference(o.get("channel_id"), o.path("channel_id"), f_) : std::nullopt;
        return settlement ? std::optional{StreamElements{*settlement, std::move(channel)}}
                          : std::nullopt;
    }
    struct Providers {
        StreamElements streamelements;
        std::optional<std::string> callback_url; // revision 2, optional
    };
    // Revision 1 names only the settlement policy; revision 2 and later add the optional channel_id
    // and providers.twitch, in that key-table order.
    std::optional<Providers> providers(const Value *v, const std::string &path, bool revision2) {
        const Object o(v, path, f_, {"streamelements"}, {}, revision2 ? twitch_key : no_keys);
        auto se = streamelements(o.get("streamelements"), o.path("streamelements"), revision2);
        if (!revision2)
            return se ? std::optional{Providers{std::move(*se), {}}} : std::nullopt;
        const Object twitch(o.get("twitch"), o.path("twitch"), f_, {}, {}, callback_key);
        auto callback = callback_url(twitch.get("installation_callback_url"),
                                     twitch.path("installation_callback_url"), f_);
        // An invalid optional value is a finding, so the file is refused before it is used.
        return se ? std::optional{Providers{std::move(*se), std::move(callback)}} : std::nullopt;
    }

    // Revision 3 adds the optional name of a target.
    std::optional<ServerFileMilestones> milestones(const Value *v, const std::string &path,
                                                   bool revision3) {
        const Object o(v, path, f_, {"track_ref", "targets"});
        if (!o.present())
            return std::nullopt;
        ServerFileMilestones out;
        auto track = reference(o.get("track_ref"), o.path("track_ref"), f_);
        bool ok = track.has_value();
        if (track)
            out.track_ref = *track;
        const auto *list = o.get("targets");
        const auto list_path = o.path("targets");
        if (!list)
            return std::nullopt;
        if (list->kind != Kind::array) {
            f_.invalid(list_path);
            return std::nullopt;
        }
        if (list->items.size() > maximum_targets) {
            f_.note(Step::value, Refusal::resource_limit, list_path);
            return std::nullopt;
        }
        std::optional<MilestoneTarget> previous;
        for (std::size_t i = 0; i != list->items.size(); ++i) {
            const auto element = at_index(list_path, i);
            const Object target(&list->items[i], element, f_, {"milestone_ref", "target_points"},
                                {}, revision3 ? name_key : no_keys);
            const auto ref =
                reference(target.get("milestone_ref"), target.path("milestone_ref"), f_);
            const auto points =
                micro_points(target.get("target_points"), target.path("target_points"));
            // As above: an invalid name is a finding, and the file is refused.
            const auto name = milestone_name(target.get("name"), target.path("name"), f_);
            if (!ref || !points) {
                ok = false;
                previous.reset();
                continue;
            }
            const MilestoneTarget current{*ref, *points};
            const auto duplicate = std::any_of(
                out.targets.begin(), out.targets.end(),
                [&](const MilestoneTarget &earlier) { return earlier.milestone_ref == *ref; });
            if (duplicate ||
                (previous && previous->target_micro_points >= current.target_micro_points)) {
                f_.invalid(element);
                ok = false;
            }
            out.targets.push_back(current);
            if (name)
                out.names.emplace(*ref, *name);
            previous = current;
        }
        return ok ? std::optional{out} : std::nullopt;
    }

    struct Rules {
        RuleGenerationLimits limits;
        std::vector<RuleDefinition> definitions;
    };
    std::optional<Rules> rules(const Value *v, const std::string &path, const Targets &targets) {
        const Object o(v, path, f_,
                       {"maximum_chain_depth", "maximum_generated_events", "definitions"});
        if (!o.present())
            return std::nullopt;
        Rules out;
        const auto depth =
            integer(o.get("maximum_chain_depth"), o.path("maximum_chain_depth"), f_, 1, uint32_max);
        const auto events = integer(o.get("maximum_generated_events"),
                                    o.path("maximum_generated_events"), f_, 1, uint32_max);
        bool ok = depth && events;
        if (ok)
            out.limits = {static_cast<std::uint32_t>(*depth), static_cast<std::uint32_t>(*events)};
        const auto list = array(o.get("definitions"), o.path("definitions"));
        if (!list)
            return std::nullopt;
        for (std::size_t i = 0; i != list->size(); ++i) {
            auto rule = definition(&(*list)[i], at_index(o.path("definitions"), i), targets);
            ok = ok && rule.has_value();
            if (rule)
                out.definitions.push_back(std::move(*rule));
        }
        return ok ? std::optional{std::move(out)} : std::nullopt;
    }

  private:
    // The micro-points of a decimal string: value times 1,000,000, whole, 1 .. 2^63-1.
    std::optional<std::int64_t> micro_points(const Value *v, const std::string &path) {
        const auto spelled = text(v, path, f_);
        if (!spelled)
            return std::nullopt;
        try {
            const Exact scaled = parse_decimal(*spelled).value() * 1'000'000;
            if (boost::multiprecision::denominator(scaled) == 1) {
                const auto whole = boost::multiprecision::numerator(scaled);
                if (whole >= 1 && whole <= int64_max)
                    return whole.convert_to<std::int64_t>();
            }
        } catch (const std::invalid_argument &) {
        } catch (const std::length_error &) {
        }
        f_.invalid(path);
        return std::nullopt;
    }

    const std::vector<Value> *array(const Value *v, const std::string &path) {
        if (!v)
            return nullptr;
        if (v->kind != Kind::array) {
            f_.invalid(path);
            return nullptr;
        }
        return &v->items;
    }

    std::optional<std::vector<std::string>> strings(const Value *v, const std::string &path) {
        const auto list = array(v, path);
        if (!list)
            return std::nullopt;
        std::vector<std::string> out;
        bool ok = true;
        for (std::size_t i = 0; i != list->size(); ++i) {
            auto one = text(&(*list)[i], at_index(path, i), f_);
            ok = ok && one.has_value();
            if (one)
                out.push_back(std::move(*one));
        }
        return ok ? std::optional{std::move(out)} : std::nullopt;
    }

    std::optional<std::vector<std::size_t>> indices(const Value *v, const std::string &path) {
        const auto list = array(v, path);
        if (!list)
            return std::nullopt;
        std::vector<std::size_t> out;
        bool ok = true;
        for (std::size_t i = 0; i != list->size(); ++i) {
            const auto one = unsigned_integer(&(*list)[i], at_index(path, i), f_);
            ok = ok && one.has_value();
            if (one)
                out.push_back(static_cast<std::size_t>(*one));
        }
        return ok ? std::optional{std::move(out)} : std::nullopt;
    }

    template <class Enum, std::size_t N>
    std::optional<RulePredicate> enum_predicate(const Value *v, const std::string &path,
                                                const std::array<Spelling<Enum>, N> &table) {
        const Object o(v, path, f_, {"value", "op"});
        const auto value = spelling(o.get("value"), o.path("value"), f_, table);
        const auto op = spelling(o.get("op"), o.path("op"), f_, equalities);
        if (!value || !op)
            return std::nullopt;
        return RulePredicate{RuleEnumComparison<Enum>{*value, *op}};
    }

    template <class Fact, class Op, class Field, std::size_t F, std::size_t O, class Read>
    std::optional<RulePredicate>
    comparison(const Value *v, const std::string &path,
               const std::array<Spelling<Field>, F> &fields, const std::array<Spelling<Op>, O> &ops,
               std::initializer_list<std::string_view> keys, Read read) {
        const Object o(v, path, f_, keys);
        const auto field = spelling(o.get("field"), o.path("field"), f_, fields);
        const auto op = spelling(o.get("op"), o.path("op"), f_, ops);
        auto value = read(o);
        if (!field || !op || !value)
            return std::nullopt;
        return RulePredicate{RuleComparison<Fact, Op>{{*field, std::move(*value)}, *op}};
    }

    std::optional<RuleConditionNode> node(const Value *v, const std::string &path) {
        const Object o(v, path, f_, {}, {}, node_keys);
        if (!o.present())
            return std::nullopt;
        if (v->members.size() != 1) {
            f_.invalid(path);
            return std::nullopt;
        }
        const auto &[key, value] = v->members.front();
        const auto at = o.path(key);
        if (key == "all" || key == "any") {
            auto children = indices(&value, at);
            if (!children)
                return std::nullopt;
            if (key == "all")
                return RuleAll{std::move(*children)};
            return RuleAny{std::move(*children)};
        }
        if (key == "not") {
            const auto child = unsigned_integer(&value, at, f_);
            if (!child)
                return std::nullopt;
            return RuleNot{static_cast<std::size_t>(*child)};
        }
        std::optional<RulePredicate> predicate;
        if (key == "text")
            predicate = comparison<RuleText, RuleEquality>(
                &value, at, text_fields, equalities, {"field", "op", "value"},
                [&](const Object &p) { return text(p.get("value"), p.path("value"), f_); });
        else if (key == "count")
            predicate = comparison<RuleCount, RuleOrder>(
                &value, at, count_fields, orders, {"field", "op", "value"}, [&](const Object &p) {
                    return unsigned_integer(p.get("value"), p.path("value"), f_);
                });
        else if (key == "integer")
            predicate = comparison<RuleInteger, RuleOrder>(
                &value, at, integer_fields, orders, {"field", "op", "value"}, [&](const Object &p) {
                    return integer(p.get("value"), p.path("value"), f_, int64_min, int64_max);
                });
        else if (key == "flag")
            predicate = comparison<RuleFlag, RuleEquality>(
                &value, at, flag_fields, equalities, {"field", "op", "value"},
                [&](const Object &p) { return flag(p.get("value"), p.path("value"), f_); });
        else if (key == "money")
            predicate = comparison<RuleMoney, RuleOrder>(
                &value, at, money_fields, orders, {"field", "op", "amount", "currency"},
                [&](const Object &p) -> std::optional<ReceiptMoney> {
                    auto amount = text(p.get("amount"), p.path("amount"), f_);
                    auto code = text(p.get("currency"), p.path("currency"), f_);
                    if (!amount || !code)
                        return std::nullopt;
                    return ReceiptMoney{std::move(*amount), std::move(*code)};
                });
        else if (key == "actor")
            predicate = actor(&value, at);
        else if (key == "payment_evidence")
            predicate = enum_predicate(&value, at, evidences);
        else if (key == "timer_lifecycle")
            predicate = enum_predicate(&value, at, lifecycles);
        else if (key == "countdown_phase")
            predicate = enum_predicate(&value, at, phases);
        else if (key == "timer_transition")
            predicate = enum_predicate(&value, at, transitions);
        else
            return std::nullopt; // an unknown key, noted by the Object
        if (!predicate)
            return std::nullopt;
        return RuleConditionNode{std::move(*predicate)};
    }

    std::optional<RulePredicate> actor(const Value *v, const std::string &path) {
        const Object o(v, path, f_, {"provider", "source_account", "actor_id", "op"});
        auto provider = text(o.get("provider"), o.path("provider"), f_);
        auto account = text(o.get("source_account"), o.path("source_account"), f_);
        auto id = text(o.get("actor_id"), o.path("actor_id"), f_);
        const auto op = spelling(o.get("op"), o.path("op"), f_, equalities);
        if (!provider || !account || !id || !op)
            return std::nullopt;
        return RulePredicate{RuleActorComparison{
            {{std::move(*provider), std::move(*account)}, std::move(*id)}, *op}};
    }

    std::optional<RuleCondition> condition(const Value *v, const std::string &path) {
        const auto list = array(v, path);
        if (!list)
            return std::nullopt;
        RuleCondition out;
        bool ok = true;
        for (std::size_t i = 0; i != list->size(); ++i) {
            auto one = node(&(*list)[i], at_index(path, i));
            ok = ok && one.has_value();
            if (one)
                out.push_back(std::move(*one));
        }
        return ok ? std::optional{std::move(out)} : std::nullopt;
    }

    std::optional<RuleTrigger> trigger(const Value *v, const std::string &path) {
        const Object o(v, path, f_, {"kind", "condition"});
        const auto kind = spelling(o.get("kind"), o.path("kind"), f_, trigger_kinds);
        auto tree = condition(o.get("condition"), o.path("condition"));
        if (!kind || !tree)
            return std::nullopt;
        return RuleTrigger{*kind, std::move(*tree)};
    }

    std::optional<RuleDeltaAction> delta(const Value *v, const std::string &path,
                                         const Targets &targets) {
        const bool calculated =
            v && v->kind == Kind::object &&
            std::any_of(v->members.begin(), v->members.end(),
                        [](const json::Member &m) { return m.key == "calculation"; });
        const Object o(v, path, f_,
                       calculated
                           ? std::initializer_list<std::string_view>{"unit", "target_ref"}
                           : std::initializer_list<std::string_view>{"unit", "target_ref", "fixed"},
                       {"calculation"}, {"fixed"});
        const auto *unit_value = o.get("unit");
        std::optional<RuleDeltaUnit> unit;
        if (unit_value && unit_value->kind == Kind::string && unit_value->text == "milliseconds")
            unit = RuleDeltaUnit::milliseconds;
        else if (unit_value && unit_value->kind == Kind::string &&
                 unit_value->text == "micro_points")
            unit = RuleDeltaUnit::micro_points;
        else if (unit_value)
            f_.invalid(o.path("unit")); // whole_count (1305.3) and every other value
        auto target = text(o.get("target_ref"), o.path("target_ref"), f_);
        if (unit && target) {
            const auto &expected =
                *unit == RuleDeltaUnit::milliseconds ? targets.timer_ref : targets.track_ref;
            if (expected && *expected != *target) {
                f_.invalid(o.path("target_ref"));
                target.reset();
            }
        }
        auto fixed = text(o.get("fixed"), o.path("fixed"), f_);
        if (calculated) {
            f_.unsupported(o.path("calculation"));
            return std::nullopt;
        }
        if (!unit || !target || !fixed)
            return std::nullopt;
        if (*unit == RuleDeltaUnit::micro_points && fixed->starts_with('-')) {
            // Compare before rounding. Step 9 still classifies malformed and oversized decimals.
            try {
                if (parse_decimal(*fixed).value() < 0)
                    f_.unsupported(o.path("fixed"));
            } catch (const std::invalid_argument &) {
            } catch (const std::length_error &) {
            }
        }
        return RuleDeltaAction{*unit, std::move(*target), RuleFixedDelta{std::move(*fixed)}};
    }

    std::optional<RuleActionDefinition> action(const Value *v, const std::string &path,
                                               const Targets &targets) {
        const auto *cut = static_cast<const json::Member *>(nullptr);
        if (v && v->kind == Kind::object)
            for (const auto &member : v->members)
                for (const auto name : cut_payloads)
                    if (!cut && member.key == name)
                        cut = &member;
        const Object o(
            v, path, f_,
            cut ? std::initializer_list<std::string_view>{"action_ref", "version_ref"}
                : std::initializer_list<std::string_view>{"action_ref", "version_ref", "delta"},
            cut_payloads, {"delta"});
        auto action_ref = text(o.get("action_ref"), o.path("action_ref"), f_);
        auto version_ref = text(o.get("version_ref"), o.path("version_ref"), f_);
        std::optional<RuleDeltaAction> payload;
        if (const auto *d = o.get("delta"))
            payload = delta(d, o.path("delta"), targets);
        if (cut) {
            f_.unsupported(o.path(cut->key));
            return std::nullopt;
        }
        if (!action_ref || !version_ref || !payload)
            return std::nullopt;
        return RuleActionDefinition{std::move(*action_ref), std::move(*version_ref),
                                    std::move(*payload)};
    }

    std::optional<RuleDefinition> definition(const Value *v, const std::string &path,
                                             const Targets &targets) {
        const Object o(v, path, f_,
                       {"rule_ref", "version_ref", "name", "description", "enabled", "priority",
                        "exclusive_group_ref", "excluded_rule_refs", "common_condition", "triggers",
                        "actions"});
        if (!o.present())
            return std::nullopt;
        RuleDefinition out;
        bool ok = true;
        const auto keep = [&ok](auto value, auto &into) {
            if (value)
                into = std::move(*value);
            else
                ok = false;
        };
        keep(text(o.get("rule_ref"), o.path("rule_ref"), f_), out.rule_ref);
        keep(text(o.get("version_ref"), o.path("version_ref"), f_), out.version_ref);
        keep(text(o.get("name"), o.path("name"), f_), out.name);
        keep(text(o.get("description"), o.path("description"), f_), out.description);
        keep(flag(o.get("enabled"), o.path("enabled"), f_), out.enabled);
        keep(integer(o.get("priority"), o.path("priority"), f_, int64_min, int64_max),
             out.priority);
        if (const auto *group = o.get("exclusive_group_ref"); group && group->kind != Kind::null)
            keep(text(group, o.path("exclusive_group_ref"), f_), out.exclusive_group_ref);
        else
            ok = ok && group != nullptr;
        keep(strings(o.get("excluded_rule_refs"), o.path("excluded_rule_refs")),
             out.excluded_rule_refs);
        keep(condition(o.get("common_condition"), o.path("common_condition")),
             out.common_condition);
        if (const auto list = array(o.get("triggers"), o.path("triggers"))) {
            for (std::size_t i = 0; i != list->size(); ++i) {
                auto one = trigger(&(*list)[i], at_index(o.path("triggers"), i));
                ok = ok && one.has_value();
                if (one)
                    out.triggers.push_back(std::move(*one));
            }
        } else {
            ok = false;
        }
        if (const auto list = array(o.get("actions"), o.path("actions"))) {
            for (std::size_t i = 0; i != list->size(); ++i) {
                auto one = action(&(*list)[i], at_index(o.path("actions"), i), targets);
                ok = ok && one.has_value();
                if (one)
                    out.actions.push_back(std::move(*one));
            }
        } else {
            ok = false;
        }
        return ok ? std::optional{std::move(out)} : std::nullopt;
    }

    Findings &f_;
};

ServerFileUnresolved refused(Refusal refusal, std::string path = {}) {
    return {refusal, std::move(path)};
}

// Step 9: each definition alone, then the whole list, then RCF1.
std::variant<std::pair<RuleConfiguration, QByteArray>, ServerFileUnresolved>
validate_rules(const std::string &reference, const Decoder::Rules &rules) {
    const auto refusal_of = [](const RuleDefinitionFailure &failure) {
        return failure.code() == RuleDefinitionError::resource_limit ? Refusal::resource_limit
                                                                     : Refusal::invalid_value;
    };
    for (std::size_t i = 0; i != rules.definitions.size(); ++i) {
        try {
            (void)validate_rule_configuration({reference, rules.limits, {rules.definitions[i]}});
        } catch (const RuleDefinitionFailure &failure) {
            return refused(refusal_of(failure), at_index("rules.definitions", i));
        }
    }
    try {
        auto configuration =
            validate_rule_configuration({reference, rules.limits, rules.definitions});
        try {
            auto document = encode_rule_configuration(configuration);
            return std::pair{std::move(configuration), std::move(document)};
        } catch (const RuleConfigurationCodecFailure &failure) {
            return refused(failure.code() == RuleConfigurationCodecError::resource_limit
                               ? Refusal::resource_limit
                               : Refusal::invalid_value,
                           "rules");
        }
    } catch (const RuleDefinitionFailure &failure) {
        return refused(refusal_of(failure), "rules.definitions");
    }
}

// Whether the core accepts every exclusion of the list (#1750). Only the core ranks the rules.
bool exclusions_accepted(const RuleConfiguration &configuration) {
    try {
        (void)validate_rule_selection(configuration);
        return true;
    } catch (const RuleDefinitionFailure &failure) {
        if (failure.code() != RuleDefinitionError::invalid_exclusion)
            throw;
        return false;
    }
}

// The last part of step 9: the first wrong exclusion in the order of the file. The core names no
// place, but it judges each exclusion alone, so it is asked again with one exclusion at a time.
std::optional<ServerFileUnresolved> wrong_exclusion(const RuleConfiguration &configuration) {
    if (exclusions_accepted(configuration))
        return std::nullopt;
    const std::string path = "rules.definitions";
    const auto &rules = configuration.data().rules;
    auto single = configuration.data();
    for (auto &rule : single.rules)
        rule.excluded_rule_refs.clear();
    for (std::size_t i = 0; i != rules.size(); ++i) {
        const auto &excluded = rules[i].excluded_rule_refs;
        for (std::size_t j = 0; j != excluded.size(); ++j) {
            single.rules[i].excluded_rule_refs = {excluded[j]};
            if (exclusions_accepted(validate_rule_configuration(single)))
                continue;
            auto out = refused(Refusal::invalid_value,
                               at_index(at_index(path, i) + ".excluded_rule_refs", j));
            const auto named = std::ranges::find(rules, excluded[j], &RuleDefinition::rule_ref);
            out.detail = named == rules.end()
                             ? "no such rule"
                             : at_index(path, static_cast<std::size_t>(named - rules.begin())) +
                                   " does not rank lower";
            return out;
        }
        single.rules[i].excluded_rule_refs.clear();
    }
    return refused(Refusal::invalid_value, path); // unreachable: one of them is wrong alone
}

// A stored section (sqlite-setup-sections-v1.md §3): one object, no deeper than inside the file.
// The reader allows whitespace around a document, but nothing may surround this object.
std::optional<Value> saved_object(QByteArrayView document) {
    auto parsed = json::parse(document, maximum_depth - 1);
    auto *value = std::get_if<Value>(&parsed);
    if (!value || !document.startsWith('{') || !document.endsWith('}'))
        return std::nullopt;
    return std::move(*value);
}

std::optional<ServerFileTimer> saved_timer(QByteArrayView document) {
    const auto value = saved_object(document);
    if (!value)
        return std::nullopt;
    Findings findings;
    auto timer = Decoder(findings).timer(&*value, "timer");
    return findings.first() ? std::nullopt : std::move(timer);
}

std::optional<ServerFileMilestones> saved_milestones(QByteArrayView document) {
    const auto value = saved_object(document);
    if (!value)
        return std::nullopt;
    Findings findings;
    auto milestones = Decoder(findings).milestones(&*value, "milestones", true);
    if (findings.first() || !milestones || milestones->targets.size() > maximum_saved_milestones)
        return std::nullopt;
    return milestones;
}

// Saved StreamElements settings always name their channel.
bool sound_streamelements(QByteArrayView document) {
    const auto value = saved_object(document);
    if (!value)
        return false;
    Findings findings;
    const auto saved = Decoder(findings).streamelements(&*value, "providers.streamelements", true);
    return saved && saved->channel_id && !findings.first();
}

// Whether some server file could hold these saved rules. Every reference R has the same length,
// so the limits are those of `reference`. Only the names of the timer and the track stay open.
bool sound_rules(QByteArrayView document, const std::string &reference) {
    const auto value = saved_object(document);
    if (!value)
        return false;
    Findings findings;
    const auto rules = Decoder(findings).rules(&*value, "rules", Targets{});
    if (!rules || findings.first())
        return false;
    const auto validated = validate_rules(reference, *rules);
    const auto *valid = std::get_if<std::pair<RuleConfiguration, QByteArray>>(&validated);
    if (!valid || wrong_exclusion(valid->first))
        return false;
    // One file has one timer and one track, each named by 1-256 bytes.
    Targets named;
    for (const auto &rule : rules->definitions)
        for (const auto &action : rule.actions) {
            const auto &[unit, target, fixed] = std::get<RuleDeltaAction>(action.payload);
            auto &one = unit == RuleDeltaUnit::milliseconds ? named.timer_ref : named.track_ref;
            if (target.empty() || target.size() > maximum_ref_bytes ||
                one.value_or(target) != target)
                return false;
            one = target;
        }
    return true;
}

// The rules reply (http-api-setup-rules-v1.md §2). It writes the values of a validated file, so
// every enum value is in its table and every action is a fixed delta.
template <class Enum, std::size_t N>
std::string spelled(Enum value, const std::array<Spelling<Enum>, N> &table) {
    return quote(std::ranges::find(table, value, &Spelling<Enum>::value)->text);
}
std::string number(auto value) { return quote(std::to_string(value)); }
std::string opaque(const std::string &ref) {
    return quote(QByteArray::fromStdString(ref).toHex().toStdString());
}
std::string list(const auto &items, auto encode) {
    std::string out;
    for (const auto &item : items)
        out += (out.empty() ? "" : ",") + encode(item);
    return '[' + out + ']';
}

template <class Fact, class Op, std::size_t F, std::size_t O>
std::string fact(const char *key, const RuleComparison<Fact, Op> &node,
                 const std::array<Spelling<decltype(Fact::field)>, F> &fields,
                 const std::array<Spelling<Op>, O> &ops, const std::string &value) {
    return std::string(R"({")") + key + R"(":{"field":)" + spelled(node.operand.field, fields) +
           R"(,"op":)" + spelled(node.op, ops) + R"(,"value":)" + value + "}}";
}
template <class Enum, std::size_t N>
std::string fact(const char *key, const RuleEnumComparison<Enum> &node,
                 const std::array<Spelling<Enum>, N> &table) {
    return std::string(R"({")") + key + R"(":{"value":)" + spelled(node.value, table) +
           R"(,"op":)" + spelled(node.op, equalities) + "}}";
}

struct NodeEncoder {
    std::string operator()(const RuleConditionNode &node) const { return std::visit(*this, node); }
    std::string operator()(const RulePredicate &node) const { return std::visit(*this, node); }
    std::string operator()(const RuleAll &node) const {
        return R"({"all":)" + indices(node.children) + '}';
    }
    std::string operator()(const RuleAny &node) const {
        return R"({"any":)" + indices(node.children) + '}';
    }
    std::string operator()(const RuleNot &node) const {
        return R"({"not":)" + number(node.child) + '}';
    }
    std::string operator()(const RuleComparison<RuleText, RuleEquality> &node) const {
        return fact("text", node, text_fields, equalities, quote(node.operand.value));
    }
    std::string operator()(const RuleComparison<RuleCount, RuleOrder> &node) const {
        return fact("count", node, count_fields, orders, number(node.operand.value));
    }
    std::string operator()(const RuleComparison<RuleInteger, RuleOrder> &node) const {
        return fact("integer", node, integer_fields, orders, number(node.operand.value));
    }
    std::string operator()(const RuleComparison<RuleFlag, RuleEquality> &node) const {
        return fact("flag", node, flag_fields, equalities, node.operand.value ? "true" : "false");
    }
    std::string operator()(const RuleComparison<RuleMoney, RuleOrder> &node) const {
        const auto &money = node.operand.value;
        return R"({"money":{"field":)" + spelled(node.operand.field, money_fields) + R"(,"op":)" +
               spelled(node.op, orders) + R"(,"amount":)" + quote(money.original_decimal) +
               R"(,"currency":)" + quote(money.currency) + "}}";
    }
    std::string operator()(const RuleActorComparison &node) const {
        const auto &[scope, actor_id] = node.operand;
        return R"({"actor":{"provider":)" + quote(scope.provider) + R"(,"source_account":)" +
               quote(scope.source_account) + R"(,"actor_id":)" + quote(actor_id) + R"(,"op":)" +
               spelled(node.op, equalities) + "}}";
    }
    std::string operator()(const RuleEnumComparison<PaymentEvidence> &node) const {
        return fact("payment_evidence", node, evidences);
    }
    std::string operator()(const RuleEnumComparison<TimerLifecycle> &node) const {
        return fact("timer_lifecycle", node, lifecycles);
    }
    std::string operator()(const RuleEnumComparison<CountdownPhase> &node) const {
        return fact("countdown_phase", node, phases);
    }
    std::string operator()(const RuleEnumComparison<TimerTransition> &node) const {
        return fact("timer_transition", node, transitions);
    }

  private:
    static std::string indices(const std::vector<std::size_t> &children) {
        return list(children, [](std::size_t child) { return number(child); });
    }
};

std::string encode(const RuleTrigger &trigger) {
    return R"({"kind":)" + spelled(trigger.kind, trigger_kinds) + R"(,"condition":)" +
           list(trigger.condition, NodeEncoder{}) + '}';
}
std::string encode(const RuleActionDefinition &action) {
    const auto &delta = std::get<RuleDeltaAction>(action.payload);
    const bool time = delta.unit == RuleDeltaUnit::milliseconds;
    return R"({"action_ref":)" + opaque(action.action_ref) + R"(,"version_ref":)" +
           opaque(action.version_ref) + R"(,"delta":{"unit":)" +
           (time ? R"("milliseconds")" : R"("micro_points")") + R"(,"target_ref":)" +
           opaque(delta.target_ref) + R"(,"fixed":)" +
           quote(std::get<RuleFixedDelta>(delta.delta).original_decimal) + "}}";
}
std::string encode(const RuleDefinition &rule) {
    const auto each = [](const auto &item) { return encode(item); };
    return R"({"rule_ref":)" + opaque(rule.rule_ref) + R"(,"version_ref":)" +
           opaque(rule.version_ref) + R"(,"name":)" + quote(rule.name) + R"(,"description":)" +
           quote(rule.description) + R"(,"enabled":)" + (rule.enabled ? "true" : "false") +
           R"(,"priority":)" + number(rule.priority) + R"(,"exclusive_group_ref":)" +
           (rule.exclusive_group_ref ? opaque(*rule.exclusive_group_ref) : "null") +
           R"(,"excluded_rule_refs":)" + list(rule.excluded_rule_refs, opaque) +
           R"(,"common_condition":)" + list(rule.common_condition, NodeEncoder{}) +
           R"(,"triggers":)" + list(rule.triggers, each) + R"(,"actions":)" +
           list(rule.actions, each) + '}';
}

} // namespace

bool valid_milestone_name(std::string_view name) {
    // A leading U+FEFF is text here.
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::ConvertInitialBom);
    const QString decoded = utf8(QByteArrayView(name));
    bool visible = false, refused = name.size() > maximum_name_bytes;
    for (const char32_t c : decoded.toUcs4()) {
        refused = refused || c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0x2028 || c == 0x2029;
        visible = visible || QChar::category(c) != QChar::Separator_Space;
    }
    return visible && !refused;
}

std::string encode_rules(const ServerFileConfiguration &file) {
    const auto &rules = file.rules.data();
    return R"({"configuration_ref":)" + opaque(file.configuration_ref) +
           R"(,"maximum_chain_depth":)" + number(rules.generation.maximum_depth) +
           R"(,"maximum_generated_events":)" + number(rules.generation.maximum_generated_events) +
           R"(,"definitions":)" +
           list(rules.rules, [](const RuleDefinition &rule) { return encode(rule); }) + '}';
}

std::string encode_streamelements(const ServerFileConfiguration &file, std::string_view channel) {
    return R"({"channel_id":)" + quote(std::string(channel)) + R"(,"settlement_policy":)" +
           spelled(file.streamelements_settlement, settlement_policies) + '}';
}

std::string server_file_fault(const ServerFileUnresolved &unresolved) {
    static constexpr std::array<std::string_view, 8> kinds{
        "file_unavailable", "resource_limit", "invalid_syntax",    "unknown_key",
        "missing_key",      "invalid_value",  "unsupported_value", "retention_conflict"};
    const std::string kind(kinds.at(static_cast<std::size_t>(unresolved.refusal)));
    if (unresolved.refusal == Refusal::unknown_key)
        return kind + (unresolved.object_path.empty() ? " at the top level"
                                                      : " in " + unresolved.object_path);
    return kind + (unresolved.key_path.empty() ? ", no key" : " at " + unresolved.key_path) +
           (unresolved.detail.empty() ? "" : ", " + unresolved.detail);
}

ServerFileResolution decode_server_file(QByteArrayView bytes) {
    if (bytes.size() > maximum_file_bytes)
        return refused(Refusal::resource_limit);
    auto parsed = json::parse(bytes, maximum_depth);
    if (const auto *fault = std::get_if<json::Fault>(&parsed))
        return refused(*fault == json::Fault::depth ? Refusal::resource_limit
                                                    : Refusal::invalid_syntax);
    const auto &top = std::get<Value>(parsed);

    // Step 4: the top level, format and revision.
    if (top.kind != Kind::object)
        return refused(Refusal::invalid_value);
    const auto member = [&top](std::string_view key) -> const Value * {
        for (const auto &m : top.members)
            if (m.key == key)
                return &m.value;
        return nullptr;
    };
    const auto *format = member("format");
    if (!format)
        return refused(Refusal::missing_key, "format");
    if (format->kind != Kind::string || format->text != "subathon-server-file")
        return refused(Refusal::invalid_value, "format");
    const auto *revision = member("revision");
    if (!revision)
        return refused(Refusal::missing_key, "revision");
    if (revision->kind != Kind::number || revision->text.find_first_of(".eE") != std::string::npos)
        return refused(Refusal::invalid_value, "revision");
    if (revision->text != "1" && revision->text != "2" && revision->text != "3")
        return refused(Refusal::unsupported_value, "revision");
    const bool revision3 = revision->text == "3", revision2 = revision3 || revision->text == "2";

    // Steps 5-8 over the whole file, in the order of the key table.
    Findings findings;
    Decoder decoder(findings);
    const Object root(
        &top, "", findings,
        {"format", "revision", "currency", "timer", "providers", "milestones", "rules"});
    const auto currency = decoder.currency(root.get("currency"), "currency");
    const auto timer = decoder.timer(root.get("timer"), "timer");
    auto providers = decoder.providers(root.get("providers"), "providers", revision2);
    const auto milestones = decoder.milestones(root.get("milestones"), "milestones", revision3);
    Targets targets;
    if (timer)
        targets.timer_ref = timer->timer_ref;
    if (milestones)
        targets.track_ref = milestones->track_ref;
    const auto rules = decoder.rules(root.get("rules"), "rules", targets);
    if (const auto first = findings.first())
        return *first;
    if (!currency || !timer || !providers || !milestones || !rules)
        return refused(Refusal::invalid_value); // unreachable: every gap is a finding

    // Step 9 under R = "server-file/" + revision + "/" + digest.
    const auto digest =
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
    const auto reference = "server-file/" + revision->text + "/" + digest;
    auto validated = validate_rules(reference, *rules);
    if (auto *unresolved = std::get_if<ServerFileUnresolved>(&validated))
        return std::move(*unresolved);
    auto &[configuration, document] = std::get<std::pair<RuleConfiguration, QByteArray>>(validated);
    if (auto wrong = wrong_exclusion(configuration))
        return std::move(*wrong);
    return ServerFileConfiguration{reference,
                                   reference + "/file",
                                   std::move(document),
                                   QByteArray(bytes.data(), bytes.size()),
                                   *currency,
                                   *timer,
                                   providers->streamelements.settlement,
                                   *milestones,
                                   configuration,
                                   std::move(providers->streamelements.channel_id),
                                   std::move(providers->callback_url)};
}

SavedSectionsResolution apply_saved_sections(const ServerFileConfiguration &file,
                                             QByteArrayView timer, QByteArrayView rules,
                                             QByteArrayView milestones,
                                             QByteArrayView streamelements) {
    const int sections =
        !timer.isEmpty() + !rules.isEmpty() + !milestones.isEmpty() + !streamelements.isEmpty();
    if (sections == 0)
        return file;
    // Damage of any section comes before a section that does not fit.
    std::optional<ServerFileTimer> saved;
    if (!timer.isEmpty() && !(saved = saved_timer(timer)))
        return SavedSectionDamaged{};
    if (!rules.isEmpty() && !sound_rules(rules, file.configuration_ref))
        return SavedSectionDamaged{};
    std::optional<ServerFileMilestones> goals;
    if (!milestones.isEmpty() && !(goals = saved_milestones(milestones)))
        return SavedSectionDamaged{};
    if (!streamelements.isEmpty() && !sound_streamelements(streamelements))
        return SavedSectionDamaged{};
    if (saved && saved->timer_ref != file.timer.timer_ref)
        return SavedSectionsUnfit{"saved timer",
                                  refused(Refusal::invalid_value, "timer.timer_ref")};
    if (goals && goals->track_ref != file.milestones.track_ref)
        return SavedSectionsUnfit{"saved milestones",
                                  refused(Refusal::invalid_value, "milestones.track_ref")};

    // A validated file holds each key exactly once. All are found in the original.
    const QByteArrayView bytes = file.file_document;
    const bool promoted = goals || !streamelements.isEmpty();
    std::array<std::pair<json::Source, QByteArrayView>, 5> places{
        {{{"timer"}, timer},
         {{"rules"}, rules},
         {{"milestones"}, milestones},
         {{"revision"}, promoted ? QByteArrayView("3") : QByteArrayView()},
         {{"providers"}, streamelements}}};
    for (auto &[source, document] : places)
        if (!document.isEmpty())
            (void)json::parse(bytes, maximum_depth, source);
    if (!streamelements.isEmpty()) { // only its own value inside `providers`
        auto &place = places.back().first;
        json::Source inner{"streamelements"};
        (void)json::parse(bytes.sliced(place.begin, place.end - place.begin), maximum_depth, inner);
        place.end = place.begin + inner.end;
        place.begin += inner.begin;
    }
    std::ranges::sort(places, {}, [](const auto &place) { return place.first.begin; });
    QByteArray effective;
    qsizetype copied = 0;
    for (const auto &[source, document] : places) {
        if (document.isEmpty())
            continue;
        effective.append(bytes.sliced(copied, source.begin - copied)).append(document);
        copied = source.end;
    }
    effective.append(bytes.sliced(copied));

    auto result = decode_server_file(effective);
    if (auto *resolved = std::get_if<ServerFileConfiguration>(&result))
        return std::move(*resolved);
    // Each section is sound, and the timer and the track have the file's names. So only the size
    // or, with saved rules, their targets are left.
    const bool several = sections > 1 && effective.size() > maximum_file_bytes;
    return SavedSectionsUnfit{several                 ? "saved sections"
                              : !rules.isEmpty()      ? "saved rules"
                              : !milestones.isEmpty() ? "saved milestones"
                              : !timer.isEmpty()      ? "saved timer"
                                                      : "saved streamelements",
                              std::get<ServerFileUnresolved>(std::move(result))};
}

SavedTimerResolution apply_saved_timer(const ServerFileConfiguration &file, QByteArrayView timer) {
    auto result = apply_saved_sections(file, timer, {}, {});
    if (auto *unfit = std::get_if<SavedSectionsUnfit>(&result))
        return std::move(unfit->fault);
    if (auto *effective = std::get_if<ServerFileConfiguration>(&result))
        return std::move(*effective);
    return SavedTimerDamaged{};
}

ServerFileResolution read_server_file(const QString &path) {
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly))
        return refused(Refusal::file_unavailable);
    const auto bytes = file.read(maximum_file_bytes + 1);
    if (file.error() != QFileDevice::NoError)
        return refused(Refusal::file_unavailable);
    return decode_server_file(bytes);
}

std::optional<ServerFileRefusal> retain_server_file(const SqliteWorkSession &session,
                                                    const ServerFileConfiguration &file) {
    const SqliteRetainedContextStore store(session);
    for (const auto &[reference, document] :
         {std::pair{&file.configuration_ref, &file.rules_document},
          std::pair{&file.file_ref, &file.file_document}}) {
        const auto disposition =
            store.retain({{RetainedKind::configuration, *reference}, *document, std::nullopt});
        // Without a link, missing_reference cannot occur; anything but inserted or
        // already_present fails closed.
        if (disposition != RetainDisposition::inserted &&
            disposition != RetainDisposition::already_present)
            return Refusal::retention_conflict;
    }
    return std::nullopt;
}

std::optional<ApplicationUnavailable>
server_file_policy_check(const ServerFileConfiguration &file,
                         std::string_view started_configuration_ref) {
    if (file.configuration_ref == started_configuration_ref)
        return std::nullopt;
    return ApplicationUnavailable{"configuration.changed-after-start"};
}

ServerFileTimerStartSource::ServerFileTimerStartSource(const ServerFileResolution &resolution,
                                                       CurrentSessionClock &clock)
    : resolution_(resolution), clock_(clock) {}

std::optional<TimerStartFacts>
ServerFileTimerStartSource::facts(const ApplicationReferenceReadView &view) {
    const auto *file = std::get_if<ServerFileConfiguration>(&resolution_);
    if (!file)
        return std::nullopt;
    auto found = view.find_retained({RetainedKind::configuration, file->configuration_ref});
    if (!found || found->document != file->rules_document || found->configuration)
        return std::nullopt;
    const auto sample = clock_.sample_current();
    const auto *now = std::get_if<SessionClockSample>(&sample);
    if (!now)
        return std::nullopt;
    return TimerStartFacts{std::move(*found), file->timer.timer_ref, file->timer.config,
                           file->timer.initial_main_ms, now->now_utc_ms};
}

std::optional<std::string> ServerFileTimerStartSource::issue_lineage() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

SourceSettlementResolution resolve_source_settlement(const SqliteWorkSession &session,
                                                     const ServerFileResolution &file,
                                                     const core::ReceiptOrigin &origin) {
    const auto *settings = std::get_if<ServerFileConfiguration>(&file);
    if (!settings)
        return SourceSettlementRefusal::configuration_unavailable;
    // R2 must resolve to exactly this file (eligibility Correction 1), as facts() checks R.
    const auto found =
        SqliteRetainedContextStore(session).find({RetainedKind::configuration, settings->file_ref});
    if (!found || found->document != settings->file_document || found->configuration)
        return SourceSettlementRefusal::configuration_unavailable;
    if (origin.provider != "streamelements")
        return SourceSettlementRefusal::source_not_configured;
    return SourceSettlementSetting{settings->streamelements_settlement, settings->file_ref};
}

} // namespace subathon::server
