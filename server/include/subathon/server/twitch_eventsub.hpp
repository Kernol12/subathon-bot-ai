// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-002 (#335): offline normalizer for Twitch EventSub notification messages.
// Pure: no socket, credential, clock, Qt or durable state. #341 passes each text frame of
// an acknowledged WebSocket session; twitch_intake::to_item (#1348) maps an Event to
// connector_intake::Item (key, identifier namespace/identifier, facts, evidence, award_class,
// disjointness_proof, normalized). Deduplication, overlap and credit stay with connector
// intake (API-006).
//
// The member names below are contracted from Twitch's EventSub documentation (spec
// l.787-789, S1/S3) as read at plan time. They are not observed; #342 verifies them live.
// Envelope: metadata.{message_id, message_type, subscription_type, subscription_version};
// payload.subscription.{type, version, condition.broadcaster_user_id}; payload.event.
// Event members read (strings unless noted; user_* are null when anonymous):
//   channel.subscribe 1:            broadcaster_user_id, user_id, user_name, tier, is_gift (bool)
//   channel.subscription.gift 1:    broadcaster_user_id, user_id, user_name, tier, total (int),
//                                   is_anonymous (bool)
//   channel.subscription.message 1: broadcaster_user_id, user_id, user_name, tier, and the
//                                   optional cumulative_months, streak_months, duration_months
//   channel.cheer 1:                broadcaster_user_id, user_id, user_name, bits (int),
//                                   is_anonymous (bool)
// cumulative_months, streak_months and duration_months are kept in `normalized` as received:
// absent stays absent and nothing is invented. They produce no rule fact (D10).
// Not read or retained: logins, message text, emotes, message_timestamp, subscription.id.
#include <cstdint>
#include <string>
#include <string_view>
#include <subathon/core/contribution.hpp>
#include <subathon/core/rule_definition.hpp>
#include <variant>
#include <vector>

namespace subathon::server::twitch_eventsub {

// The one supported version (1) of each type. Any other type or version refuses.
enum class Type { subscribe, subscription_gift, subscription_message, cheer };

// subscribe: is_gift false -> new_subscription, true -> gift_recipient.
enum class Classification { new_subscription, gift_recipient, reported_resub, gift_bundle, cheer };

struct Route {
    std::string broadcaster_user_id; // the linked broadcaster's stable id (#333 grant)
};

// receipt.identity = {{"twitch", broadcaster_user_id}, "twitch.eventsub.message", message_id}.
// receipt.facts = {"twitch." + type text, 1, no source time, user_id, user_name, no money,
//                  no payment reference, no activity reference}; anonymous -> no actor.
// receipt.arrival = the caller's arrival, unchanged.
// core::ReceiptInput has no operator== (receipt.hpp), so Event has none either: compare
// its fields. `normalized` has no frozen encoding; read it only through rule_input.
struct Event {
    Type type;
    Classification classification;
    core::ReceiptInput receipt;
    std::string intake_key;         // "twitch.eventsub.message:" + message_id
    core::PaymentEvidence evidence; // always not_applicable: no cash is reported
    std::string award_class;        // "individual"; "gift_recipient" for gift_recipient
    std::string disjointness_proof; // "twitch.eventsub:" + type text + ".v1"
    std::string normalized;         // canonical, at most 32768 bytes; read by rule_input
};

enum class Refusal {
    malformed,        // not one strict JSON object, duplicate key, > 256 KiB, wrong kind;
                      // also kept members that would exceed the normalized bound
    not_notification, // welcome, keepalive, reconnect, revocation: #341's messages
    unsupported_type,
    unsupported_version,
    envelope_mismatch,      // metadata type/version differs from payload.subscription
    missing_identity,       // message_id missing or empty
    source_binding_failure, // event or condition broadcaster differs from the route
    missing_field,          // a member above missing, null where not allowed, or wrong kind
    invalid_count           // bits or total present but not a positive integer that fits uint64
};

[[nodiscard]] std::variant<Event, Refusal> normalize(std::string_view frame, const Route &route,
                                                     const core::ReceiptArrival &arrival);

// Branch-local rule facts only (rule_definition.hpp:32-36), in this order:
// subscription_tier as received ("1000", "2000", "3000"; omitted when any other text),
// then subscription_classification ("new" or "resub"), gift_count or bits. Common facts
// and subscription_valuation are not produced here: the ArrivalPort owner adds common
// facts from the receipt, and the configured valuation (never cash, spec l.474) comes
// from the server file.
struct RuleInput {
    core::RuleTriggerKind kind;
    std::vector<core::RuleCapturedFact> facts;
};
enum class RuleInputRefusal { not_credited, invalid_normalized }; // gift_recipient -> not_credited
[[nodiscard]] std::variant<RuleInput, RuleInputRefusal> rule_input(std::string_view normalized);

// Documented source limits (spec l.492) for #341's capability record.
enum class Capability { renewal_payments, prime_status, gap_replay };
enum class Support { incomplete, unknown, none };
[[nodiscard]] Support documented(Capability capability);

} // namespace subathon::server::twitch_eventsub
