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
// Reads back the records put() writes. Any deviation, including trailing or
// missing bytes, makes the bytes invalid.
class Records {
  public:
    explicit Records(std::string_view bytes) : rest_(bytes) {}

    std::optional<std::string_view> next() {
        std::size_t length = 0;
        const auto *begin = rest_.data();
        const auto [stop, error] = std::from_chars(begin, begin + rest_.size(), length);
        const auto digits = static_cast<std::size_t>(stop - begin);
        if (error != std::errc{} || digits == 0 || (*begin == '0' && digits > 1))
            return std::nullopt;
        rest_.remove_prefix(digits);
        if (rest_.empty() || rest_.front() != ':')
            return std::nullopt;
        rest_.remove_prefix(1);
        if (length >= rest_.size() || rest_[length] != ',')
            return std::nullopt;
        const auto value = rest_.substr(0, length);
        rest_.remove_prefix(length + 1);
        return value;
    }

    // The value of the next record pair when its key is `key`.
    std::optional<std::string_view> field(std::string_view key) {
        const auto name = next();
        if (!name || *name != key)
            return std::nullopt;
        return next();
    }

    [[nodiscard]] bool done() const { return rest_.empty(); }

  private:
    std::string_view rest_;
};

std::optional<Classification> classification_of(std::string_view text) {
    for (const auto value :
         {Classification::new_subscription, Classification::gift_recipient,
          Classification::reported_resub, Classification::gift_bundle, Classification::cheer})
        if (classification_text(value) == text)
            return value;
    return std::nullopt;
}

// The canonical spelling put() writes for bits and total: a positive uint64.
std::optional<std::uint64_t> count_of(std::optional<std::string_view> text) {
    if (!text || text->empty() || text->front() == '0')
        return std::nullopt;
    std::uint64_t value = 0;
    const auto *end = text->data() + text->size();
    const auto [stop, error] = std::from_chars(text->data(), end, value);
    if (error != std::errc{} || stop != end)
        return std::nullopt;
    return value;
}

core::RuleCapturedFact text_fact(core::RuleTextField field, std::string_view value) {
    return core::RuleText{field, std::string(value)};
}

// Decode one normalized record; nullopt is invalid_normalized.
std::optional<std::variant<RuleInput, RuleInputRefusal>> decode(std::string_view bytes) {
    if (bytes.empty() || bytes.size() > normalized_limit)
        return std::nullopt;
    Records records{bytes};
    const auto magic = records.next();
    const auto type_value = records.next();
    const auto classification_value = records.next();
    if (!magic || *magic != normalized_magic || !type_value || !classification_value)
        return std::nullopt;
    const TypeName *name = nullptr;
    for (const auto &candidate : type_names)
        if (candidate.text == *type_value)
            name = &candidate;
    const auto classification = classification_of(*classification_value);
    if (!name || !classification)
        return std::nullopt;

    RuleInput input{core::RuleTriggerKind::subscription, {}};
    std::optional<std::string_view> tier;
    if (name->type != Type::cheer) {
        tier = records.field("tier");
        if (!tier)
            return std::nullopt;
        // Only the three known tiers become a fact; any other text stays unknown (D3).
        if (*tier == "1000" || *tier == "2000" || *tier == "3000")
            input.facts.push_back(text_fact(core::RuleTextField::subscription_tier, *tier));
    }
    switch (name->type) {
    case Type::subscribe:
        if (*classification != Classification::new_subscription &&
            *classification != Classification::gift_recipient)
            return std::nullopt;
        if (!records.done())
            return std::nullopt;
        if (*classification == Classification::gift_recipient)
            return RuleInputRefusal::not_credited; // D5: the gift bundle is credited
        input.facts.push_back(text_fact(core::RuleTextField::subscription_classification, "new"));
        return input;
    case Type::subscription_message: {
        if (*classification != Classification::reported_resub)
            return std::nullopt;
        // Month counts are optional, in member order, and produce no rule fact (D10).
        std::size_t next_month = 0;
        while (!records.done()) {
            const auto month = records.next();
            const auto value = records.next();
            if (!month || !value || value->empty())
                return std::nullopt;
            while (next_month < std::size(month_members) && month_members[next_month] != *month)
                ++next_month;
            if (next_month == std::size(month_members))
                return std::nullopt;
            ++next_month;
        }
        input.facts.push_back(text_fact(core::RuleTextField::subscription_classification, "resub"));
        return input;
    }
    case Type::subscription_gift: {
        const auto total = count_of(records.field("total"));
        if (*classification != Classification::gift_bundle || !total || !records.done())
            return std::nullopt;
        input.kind = core::RuleTriggerKind::gift_bundle;
        input.facts.push_back(core::RuleCount{core::RuleCountField::gift_count, *total});
        return input;
    }
    case Type::cheer: {
        const auto bits = count_of(records.field("bits"));
        if (*classification != Classification::cheer || !bits || !records.done())
            return std::nullopt;
        input.kind = core::RuleTriggerKind::cheer;
        input.facts.push_back(core::RuleCount{core::RuleCountField::bits, *bits});
        return input;
    }
    }
    return std::nullopt;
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

std::variant<RuleInput, RuleInputRefusal> rule_input(std::string_view normalized) {
    if (auto decoded = decode(normalized))
        return std::move(*decoded);
    return RuleInputRefusal::invalid_normalized;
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
