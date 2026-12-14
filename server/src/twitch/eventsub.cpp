// SPDX-License-Identifier: GPL-3.0-or-later
#include <charconv>
#include <subathon/server/twitch_eventsub.hpp>

#include "../exchange_rate_api_json.hpp"

namespace subathon::server::twitch_eventsub {
namespace {
namespace wire = exchange_rate_api::detail;

constexpr std::size_t frame_limit = 256 * 1024;
constexpr std::size_t normalized_limit = 32768;
constexpr std::string_view normalized_magic = "twitch.eventsub.normalized.v1";

struct TypeName {
    Type type;
    std::string_view text;
};
constexpr TypeName type_names[]{{Type::subscribe, "channel.subscribe"},
                                {Type::subscription_gift, "channel.subscription.gift"},
                                {Type::subscription_message, "channel.subscription.message"},
                                {Type::cheer, "channel.cheer"}};

std::string_view classification_text(Classification classification) {
    switch (classification) {
    case Classification::new_subscription:
        return "new_subscription";
    case Classification::gift_recipient:
        return "gift_recipient";
    case Classification::reported_resub:
        return "reported_resub";
    case Classification::gift_bundle:
        return "gift_bundle";
    case Classification::cheer:
        return "cheer";
    }
    return {};
}

// The month members of channel.subscription.message, kept as received (D10).
constexpr std::string_view month_members[]{"cumulative_months", "streak_months", "duration_months"};

// Refusals unwind to normalize() as thrown Refusal values.
[[noreturn]] void refuse(Refusal reason) { throw reason; }

wire::JsonFields members(std::string_view object) {
    try {
        return wire::ReplyJson{object}.read_members();
    } catch (const exchange_rate_api::FailureKind &) {
        refuse(Refusal::malformed);
    }
}

const wire::JsonField *find(const wire::JsonFields &fields, std::string_view key) {
    const auto it = fields.find(key);
    return it == fields.end() ? nullptr : &it->second;
}

// Envelope members: a missing or wrong-kind member is a malformed message.
wire::JsonFields envelope_object(const wire::JsonFields &fields, std::string_view key) {
    const auto *field = find(fields, key);
    if (!field || field->kind != wire::JsonKind::object)
        refuse(Refusal::malformed);
    return members(field->token);
}

std::string envelope_text(const wire::JsonFields &fields, std::string_view key) {
    const auto *field = find(fields, key);
    if (!field || field->kind != wire::JsonKind::string)
        refuse(Refusal::malformed);
    return field->text;
}

// Event members: missing, null or wrong kind is missing_field.
std::string event_text(const wire::JsonFields &fields, std::string_view key) {
    const auto *field = find(fields, key);
    if (!field || field->kind != wire::JsonKind::string)
        refuse(Refusal::missing_field);
    return field->text;
}

bool event_flag(const wire::JsonFields &fields, std::string_view key) {
    const auto *field = find(fields, key);
    if (field && field->token == "true")
        return true;
    if (field && field->token == "false")
        return false;
    refuse(Refusal::missing_field);
}

// bits or total: missing or null is missing_field; anything else that is not a
// positive integer fitting uint64 is invalid_count.
std::uint64_t event_count(const wire::JsonFields &fields, std::string_view key) {
    const auto *field = find(fields, key);
    if (!field || field->token == "null")
        refuse(Refusal::missing_field);
    const auto token = field->token;
    std::uint64_t value = 0;
    const auto *end = token.data() + token.size();
    const auto [stop, error] = std::from_chars(token.data(), end, value);
    if (field->kind != wire::JsonKind::number || token.empty() || !wire::digit(token.front()) ||
        error != std::errc{} || stop != end || value == 0)
        refuse(Refusal::invalid_count);
    return value;
}

// Netstring-style canonical record: "<length>:<bytes>," per value.
void put(std::string &out, std::string_view value) {
    out += std::to_string(value.size());
    out += ':';
    out += value;
    out += ',';
}

std::variant<Event, Refusal> normalize_or_throw(std::string_view frame, const Route &route,
                                                const core::ReceiptArrival &arrival) {
    if (frame.size() > frame_limit)
        refuse(Refusal::malformed);
    const auto top = members(frame);
    const auto metadata = envelope_object(top, "metadata");
    if (envelope_text(metadata, "message_type") != "notification")
        refuse(Refusal::not_notification);
    const auto *id = find(metadata, "message_id");
    if (!id)
        refuse(Refusal::missing_identity);
    if (id->kind != wire::JsonKind::string)
        refuse(Refusal::malformed);
    if (id->text.empty())
        refuse(Refusal::missing_identity);
    const auto message_id = id->text;

    const auto metadata_type = envelope_text(metadata, "subscription_type");
    const auto metadata_version = envelope_text(metadata, "subscription_version");
    const auto payload = envelope_object(top, "payload");
    const auto subscription = envelope_object(payload, "subscription");
    const auto subscription_type = envelope_text(subscription, "type");
    const auto subscription_version = envelope_text(subscription, "version");
    if (metadata_type != subscription_type || metadata_version != subscription_version)
        refuse(Refusal::envelope_mismatch);
    const TypeName *name = nullptr;
    for (const auto &candidate : type_names)
        if (candidate.text == subscription_type)
            name = &candidate;
    if (!name)
        refuse(Refusal::unsupported_type);
    if (subscription_version != "1")
        refuse(Refusal::unsupported_version);

    const auto condition = envelope_object(subscription, "condition");
    const auto condition_broadcaster = envelope_text(condition, "broadcaster_user_id");
    const auto event = envelope_object(payload, "event");
    const auto event_broadcaster = event_text(event, "broadcaster_user_id");
    if (condition_broadcaster != route.broadcaster_user_id ||
        event_broadcaster != route.broadcaster_user_id)
        refuse(Refusal::source_binding_failure);

    const bool anonymous = (name->type == Type::subscription_gift || name->type == Type::cheer) &&
                           event_flag(event, "is_anonymous");
    std::optional<std::string> actor_id;
    std::optional<std::string> actor_name;
    if (!anonymous) {
        actor_id = event_text(event, "user_id");
        actor_name = event_text(event, "user_name");
    }

    Classification classification = Classification::cheer;
    std::string normalized;
    put(normalized, normalized_magic);
    put(normalized, name->text);
    std::string kept;
    switch (name->type) {
    case Type::subscribe: {
        const auto tier = event_text(event, "tier");
        classification = event_flag(event, "is_gift") ? Classification::gift_recipient
                                                      : Classification::new_subscription;
        put(kept, "tier");
        put(kept, tier);
        break;
    }
    case Type::subscription_gift: {
        const auto tier = event_text(event, "tier");
        const auto total = event_count(event, "total");
        classification = Classification::gift_bundle;
        put(kept, "tier");
        put(kept, tier);
        put(kept, "total");
        put(kept, std::to_string(total));
        break;
    }
    case Type::subscription_message: {
        const auto tier = event_text(event, "tier");
        classification = Classification::reported_resub;
        put(kept, "tier");
        put(kept, tier);
        for (const auto month : month_members) {
            if (const auto *field = find(event, month)) {
                put(kept, month);
                put(kept, field->token);
            }
        }
        break;
    }
    case Type::cheer: {
        const auto bits = event_count(event, "bits");
        classification = Classification::cheer;
        put(kept, "bits");
        put(kept, std::to_string(bits));
        break;
    }
    }
    put(normalized, classification_text(classification));
    normalized += kept;
    if (normalized.size() > normalized_limit)
        refuse(Refusal::malformed);

    std::string event_type = "twitch.";
    event_type += name->text;
    std::string proof = "twitch.eventsub:";
    proof += name->text;
    proof += ".v1";
    return Event{name->type,
                 classification,
                 {{{"twitch", route.broadcaster_user_id}, "twitch.eventsub.message", message_id},
                  {std::move(event_type), 1, std::nullopt, std::move(actor_id),
                   std::move(actor_name), std::nullopt, std::nullopt, std::nullopt},
                  arrival},
                 "twitch.eventsub.message:" + message_id,
                 core::PaymentEvidence::not_applicable,
                 classification == Classification::gift_recipient ? "gift_recipient" : "individual",
                 std::move(proof),
                 std::move(normalized)};
}
} // namespace

std::variant<Event, Refusal> normalize(std::string_view frame, const Route &route,
                                       const core::ReceiptArrival &arrival) {
    try {
        return normalize_or_throw(frame, route, arrival);
    } catch (Refusal reason) {
        return reason;
    }
}

// Tests-commit stub until the rule-fact decoder commit.
std::variant<RuleInput, RuleInputRefusal> rule_input(std::string_view) {
    return RuleInput{core::RuleTriggerKind::named_event, {}};
}

Support documented(Capability capability) {
    switch (capability) {
    case Capability::renewal_payments:
        return Support::incomplete;
    case Capability::prime_status:
        return Support::unknown;
    case Capability::gap_replay:
        return Support::none;
    }
    return Support::unknown;
}

} // namespace subathon::server::twitch_eventsub
