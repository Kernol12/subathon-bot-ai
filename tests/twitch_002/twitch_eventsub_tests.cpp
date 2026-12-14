// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-002 (#335): one invocation per row of EXAMPLES.md (`twitch_eventsub_tests <row>`).
// Expected values come from the examples table. `normalized` is never pinned: it is checked
// only through rule_input, through equal/different relations and through its 32768-byte
// bound (advisor decision 335.1, option b). Synthetic values only.
#include <subathon/server/twitch_eventsub.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {
namespace core = subathon::core;
using namespace subathon::server::twitch_eventsub;
using Normalized = std::variant<Event, Refusal>;
using Rules = std::variant<RuleInput, RuleInputRefusal>;

int failures = 0;

void check(bool ok, std::string_view what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
}

const Route route{"1001"};
const core::ReceiptArrival arrival{1767323050100, "connection-1", "configuration-1", "modifiers-1"};

// One EventSub WebSocket notification frame; the envelope members follow the header.
std::string notification(std::string_view id, std::string_view type, std::string_view version,
                         std::string_view event) {
    std::string out = R"({"metadata":{"message_id":")";
    out += id;
    out +=
        R"(","message_type":"notification","message_timestamp":"2026-01-02T03:04:05.123456789Z",)";
    out += R"("subscription_type":")";
    out += type;
    out += R"(","subscription_version":")";
    out += version;
    out += R"("},"payload":{"subscription":{"id":"subscription-0001","status":"enabled","type":")";
    out += type;
    out += R"(","version":")";
    out += version;
    out += R"(","cost":0,"condition":{"broadcaster_user_id":"1001"},)";
    out += R"("transport":{"method":"websocket","session_id":"session-0001"},)";
    out += R"("created_at":"2026-01-02T03:00:00.000000000Z"},"event":)";
    out += event;
    out += "}}";
    return out;
}

constexpr std::string_view subscribe_event =
    R"({"user_id":"2001","user_login":"syntheticviewer","user_name":"SyntheticViewer",)"
    R"("broadcaster_user_id":"1001","broadcaster_user_login":"syntheticchannel",)"
    R"("broadcaster_user_name":"SyntheticChannel","tier":"1000","is_gift":false})";
constexpr std::string_view gift_event =
    R"({"user_id":"2002","user_login":"syntheticgifter","user_name":"SyntheticGifter",)"
    R"("broadcaster_user_id":"1001","broadcaster_user_login":"syntheticchannel",)"
    R"("broadcaster_user_name":"SyntheticChannel","total":5,"tier":"2000",)"
    R"("cumulative_total":null,"is_anonymous":false})";
constexpr std::string_view anonymous_gift_event =
    R"({"user_id":null,"user_login":null,"user_name":null,)"
    R"("broadcaster_user_id":"1001","broadcaster_user_login":"syntheticchannel",)"
    R"("broadcaster_user_name":"SyntheticChannel","total":3,"tier":"2000",)"
    R"("cumulative_total":null,"is_anonymous":true})";
constexpr std::string_view resub_event =
    R"({"user_id":"2001","user_login":"syntheticviewer","user_name":"SyntheticViewer",)"
    R"("broadcaster_user_id":"1001","broadcaster_user_login":"syntheticchannel",)"
    R"("broadcaster_user_name":"SyntheticChannel","tier":"3000",)"
    R"("message":{"text":"Synthetic resub text","emotes":[{"begin":0,"end":8,"id":"emote-1"}]},)"
    R"("cumulative_months":15,"streak_months":4,"duration_months":6})";
constexpr std::string_view cheer_event =
    R"({"is_anonymous":false,"user_id":"2001","user_login":"syntheticviewer",)"
    R"("user_name":"SyntheticViewer","broadcaster_user_id":"1001",)"
    R"("broadcaster_user_login":"syntheticchannel","broadcaster_user_name":"SyntheticChannel",)"
    R"("message":"Synthetic cheer text","bits":250})";
constexpr std::string_view anonymous_cheer_event =
    R"({"is_anonymous":true,"user_id":null,"user_login":null,"user_name":null,)"
    R"("broadcaster_user_id":"1001","broadcaster_user_login":"syntheticchannel",)"
    R"("broadcaster_user_name":"SyntheticChannel","message":"Synthetic cheer text","bits":250})";

std::string e1(std::string_view id = "msg-0001") {
    return notification(id, "channel.subscribe", "1", subscribe_event);
}
std::string e6(std::string_view id = "msg-0006") {
    return notification(id, "channel.cheer", "1", cheer_event);
}
std::string e3() { return notification("msg-0003", "channel.subscription.gift", "1", gift_event); }
std::string e5(std::string_view id = "msg-0005") {
    return notification(id, "channel.subscription.message", "1", resub_event);
}

// Replace one exact fixture span; the span must occur exactly once.
std::string changed(std::string input, std::string_view old, std::string_view replacement) {
    const auto index = input.find(old);
    if (index == std::string::npos || input.find(old, index + old.size()) != std::string::npos) {
        std::cerr << "Fixture patch must match exactly once: " << old << '\n';
        std::exit(2);
    }
    input.replace(index, old.size(), replacement);
    return input;
}

core::ReceiptIdentity identity(std::string id) {
    return {{"twitch", "1001"}, "twitch.eventsub.message", std::move(id)};
}

core::ReceiptFacts facts(std::string event_type, std::optional<std::string> actor,
                         std::optional<std::string> display) {
    return {std::move(event_type), 1,
            std::nullopt,          std::move(actor),
            std::move(display),    std::nullopt,
            std::nullopt,          std::nullopt};
}

// Every Event field except `normalized`, which is held to its size bound only.
struct Expected {
    Type type;
    Classification classification;
    core::ReceiptIdentity identity;
    core::ReceiptFacts facts;
    std::string intake_key;
    std::string award_class;
    std::string disjointness_proof;
};

std::optional<Event> event_of(const Normalized &result, std::string_view label) {
    if (const auto *event = std::get_if<Event>(&result))
        return *event;
    check(false, std::string(label) + ": expected an Event, got a refusal");
    return std::nullopt;
}

std::optional<Event> expect_event(std::string_view frame, const Expected &want,
                                  std::string_view label) {
    const auto event = event_of(normalize(frame, route, arrival), label);
    if (!event)
        return event;
    const std::string at(label);
    check(event->type == want.type, at + ": type");
    check(event->classification == want.classification, at + ": classification");
    check(event->receipt.identity == want.identity, at + ": receipt identity");
    check(event->receipt.facts == want.facts, at + ": receipt facts");
    check(event->receipt.arrival == arrival, at + ": receipt arrival is the caller's");
    check(event->intake_key == want.intake_key, at + ": intake key");
    check(event->evidence == core::PaymentEvidence::not_applicable, at + ": payment evidence");
    check(event->award_class == want.award_class, at + ": award class");
    check(event->disjointness_proof == want.disjointness_proof, at + ": disjointness proof");
    check(event->normalized.size() <= 32768, at + ": normalized within 32768 bytes");
    return event;
}

void expect_refusal(std::string_view frame, Refusal want, std::string_view label) {
    const auto result = normalize(frame, route, arrival);
    const auto *refusal = std::get_if<Refusal>(&result);
    check(refusal && *refusal == want, std::string(label) + ": refusal");
}

// Whole Event equality, `normalized` included, for the equal-relation rows.
bool same_event(const Event &a, const Event &b) {
    return a.type == b.type && a.classification == b.classification &&
           a.receipt.identity == b.receipt.identity && a.receipt.facts == b.receipt.facts &&
           a.receipt.arrival == b.receipt.arrival && a.intake_key == b.intake_key &&
           a.evidence == b.evidence && a.award_class == b.award_class &&
           a.disjointness_proof == b.disjointness_proof && a.normalized == b.normalized;
}

using Fact = core::RuleCapturedFact;
Fact tier(std::string value) {
    return core::RuleText{core::RuleTextField::subscription_tier, std::move(value)};
}
Fact classification(std::string value) {
    return core::RuleText{core::RuleTextField::subscription_classification, std::move(value)};
}
Fact gift_count(std::uint64_t value) {
    return core::RuleCount{core::RuleCountField::gift_count, value};
}
Fact bits(std::uint64_t value) { return core::RuleCount{core::RuleCountField::bits, value}; }

// Text and count facts are the only alternatives rule_input may produce.
bool same_fact(const Fact &a, const Fact &b) {
    if (const auto *x = std::get_if<core::RuleText>(&a)) {
        const auto *y = std::get_if<core::RuleText>(&b);
        return y && x->field == y->field && x->value == y->value;
    }
    if (const auto *x = std::get_if<core::RuleCount>(&a)) {
        const auto *y = std::get_if<core::RuleCount>(&b);
        return y && x->field == y->field && x->value == y->value;
    }
    return false;
}

bool same_rules(const Rules &result, core::RuleTriggerKind kind, const std::vector<Fact> &want) {
    const auto *input = std::get_if<RuleInput>(&result);
    if (!input || input->kind != kind || input->facts.size() != want.size())
        return false;
    for (std::size_t i = 0; i < want.size(); ++i)
        if (!same_fact(input->facts[i], want[i]))
            return false;
    return true;
}

void expect_rules(const Event &event, core::RuleTriggerKind kind, const std::vector<Fact> &want,
                  std::string_view label) {
    check(same_rules(rule_input(event.normalized), kind, want),
          std::string(label) + ": rule_input");
}

void expect_rule_refusal(std::string_view normalized, RuleInputRefusal want,
                         std::string_view label) {
    const auto result = rule_input(normalized);
    const auto *refusal = std::get_if<RuleInputRefusal>(&result);
    check(refusal && *refusal == want, std::string(label) + ": rule_input refusal");
}

Expected new_subscription(std::string id) {
    return {Type::subscribe,
            Classification::new_subscription,
            identity(id),
            facts("twitch.channel.subscribe", "2001", "SyntheticViewer"),
            "twitch.eventsub.message:" + id,
            "individual",
            "twitch.eventsub:channel.subscribe.v1"};
}

Expected cheer(std::string id) {
    return {Type::cheer,
            Classification::cheer,
            identity(id),
            facts("twitch.channel.cheer", "2001", "SyntheticViewer"),
            "twitch.eventsub.message:" + id,
            "individual",
            "twitch.eventsub:channel.cheer.v1"};
}

Expected resub(std::string id) {
    return {Type::subscription_message,
            Classification::reported_resub,
            identity(id),
            facts("twitch.channel.subscription.message", "2001", "SyntheticViewer"),
            "twitch.eventsub.message:" + id,
            "individual",
            "twitch.eventsub:channel.subscription.message.v1"};
}

std::string e2() { return changed(e1("msg-0002"), R"("is_gift":false)", R"("is_gift":true)"); }
Expected e2_expected() {
    return {Type::subscribe,
            Classification::gift_recipient,
            identity("msg-0002"),
            facts("twitch.channel.subscribe", "2001", "SyntheticViewer"),
            "twitch.eventsub.message:msg-0002",
            "gift_recipient",
            "twitch.eventsub:channel.subscribe.v1"};
}
Expected e3_expected() {
    return {Type::subscription_gift,
            Classification::gift_bundle,
            identity("msg-0003"),
            facts("twitch.channel.subscription.gift", "2002", "SyntheticGifter"),
            "twitch.eventsub.message:msg-0003",
            "individual",
            "twitch.eventsub:channel.subscription.gift.v1"};
}
std::string e4() {
    return notification("msg-0004", "channel.subscription.gift", "1", anonymous_gift_event);
}
Expected e4_expected() {
    return {Type::subscription_gift,
            Classification::gift_bundle,
            identity("msg-0004"),
            facts("twitch.channel.subscription.gift", std::nullopt, std::nullopt),
            "twitch.eventsub.message:msg-0004",
            "individual",
            "twitch.eventsub:channel.subscription.gift.v1"};
}
std::string e7() { return notification("msg-0007", "channel.cheer", "1", anonymous_cheer_event); }
Expected e7_expected() {
    return {Type::cheer,
            Classification::cheer,
            identity("msg-0007"),
            facts("twitch.channel.cheer", std::nullopt, std::nullopt),
            "twitch.eventsub.message:msg-0007",
            "individual",
            "twitch.eventsub:channel.cheer.v1"};
}

using core::RuleTriggerKind;

void e1_new_subscription() {
    if (const auto event = expect_event(e1(), new_subscription("msg-0001"), "E1"))
        expect_rules(*event, RuleTriggerKind::subscription, {tier("1000"), classification("new")},
                     "E1");
}

void e2_gift_recipient() {
    if (const auto event = expect_event(e2(), e2_expected(), "E2"))
        expect_rule_refusal(event->normalized, RuleInputRefusal::not_credited, "E2");
}

void e3_gift_bundle() {
    if (const auto event = expect_event(e3(), e3_expected(), "E3"))
        expect_rules(*event, RuleTriggerKind::gift_bundle, {tier("2000"), gift_count(5)}, "E3");
}

void e4_anonymous_gift() {
    if (const auto event = expect_event(e4(), e4_expected(), "E4"))
        expect_rules(*event, RuleTriggerKind::gift_bundle, {tier("2000"), gift_count(3)}, "E4");
}

void e5_resub() {
    if (const auto event = expect_event(e5(), resub("msg-0005"), "E5"))
        expect_rules(*event, RuleTriggerKind::subscription, {tier("3000"), classification("resub")},
                     "E5");
}

void e6_cheer() {
    if (const auto event = expect_event(e6(), cheer("msg-0006"), "E6"))
        expect_rules(*event, RuleTriggerKind::cheer, {bits(250)}, "E6");
}

void e7_anonymous_cheer() {
    if (const auto event = expect_event(e7(), e7_expected(), "E7"))
        expect_rules(*event, RuleTriggerKind::cheer, {bits(250)}, "E7");
}

void e8_no_gift_double_count() {
    const auto bundle =
        notification("msg-0081", "channel.subscription.gift", "1",
                     changed(changed(std::string(gift_event), R"("total":5)", R"("total":2)"),
                             R"("tier":"2000")", R"("tier":"1000")"));
    const auto first = changed(e1("msg-0082"), R"("is_gift":false)", R"("is_gift":true)");
    const auto second =
        changed(changed(changed(first, R"("msg-0082")", R"("msg-0083")"), R"("user_id":"2001")",
                        R"("user_id":"2003")"),
                R"("user_name":"SyntheticViewer")", R"("user_name":"SyntheticRecipient")");
    const std::vector<std::string> frames{bundle, first, second};
    const std::vector<std::vector<std::size_t>> orders{{0, 1, 2}, {1, 2, 0}};
    std::vector<std::vector<std::optional<Event>>> seen(orders.size(),
                                                        std::vector<std::optional<Event>>(3));
    for (std::size_t o = 0; o < orders.size(); ++o) {
        int credited = 0;
        for (const auto index : orders[o]) {
            const auto event = event_of(normalize(frames[index], route, arrival), "E8 frame");
            if (!event)
                continue;
            seen[o][index] = event;
            const auto rules = rule_input(event->normalized);
            if (std::holds_alternative<RuleInput>(rules)) {
                ++credited;
                check(index == 0 && same_rules(rules, RuleTriggerKind::gift_bundle,
                                               {tier("1000"), gift_count(2)}),
                      "E8: the only rule input is the bundle's gift_count 2");
            } else {
                check(std::get<RuleInputRefusal>(rules) == RuleInputRefusal::not_credited,
                      "E8: a recipient is not credited");
            }
        }
        check(credited == 1, "E8: exactly one rule input per order");
    }
    for (std::size_t index = 0; index < frames.size(); ++index)
        check(seen[0][index] && seen[1][index] && same_event(*seen[0][index], *seen[1][index]),
              "E8: each message gives the same Event in both orders");
    if (seen[0][1] && seen[0][2])
        check(seen[0][1]->award_class == "gift_recipient" &&
                  seen[0][2]->award_class == "gift_recipient" &&
                  seen[0][1]->classification == Classification::gift_recipient &&
                  seen[0][2]->classification == Classification::gift_recipient,
              "E8: recipients are gift_recipient");
    if (seen[0][0])
        check(seen[0][0]->award_class == "individual" &&
                  seen[0][0]->classification == Classification::gift_bundle,
              "E8: the bundle is individual gift_bundle");
}

void e9_duplicate_delivery() {
    const auto first = expect_event(e6(), cheer("msg-0006"), "E9 first");
    const auto second = expect_event(e6(), cheer("msg-0006"), "E9 second");
    check(first && second && same_event(*first, *second),
          "E9: the same frame gives equal Events, normalized included (receipt retry)");
}

void e10_same_id_other_content() {
    const auto first = expect_event(e6(), cheer("msg-0006"), "E10 bits 250");
    const auto second = expect_event(changed(e6(), R"("bits":250)", R"("bits":300)"),
                                     cheer("msg-0006"), "E10 bits 300");
    if (!first || !second)
        return;
    check(first->receipt.identity == second->receipt.identity, "E10: identities equal");
    check(first->normalized != second->normalized, "E10: normalized differs (intake conflict)");
    expect_rules(*first, RuleTriggerKind::cheer, {bits(250)}, "E10 bits 250");
    expect_rules(*second, RuleTriggerKind::cheer, {bits(300)}, "E10 bits 300");
}

void e11_no_correlation() {
    const auto first = expect_event(e1("msg-0011"), new_subscription("msg-0011"), "E11 first");
    const auto second = expect_event(e1("msg-0012"), new_subscription("msg-0012"), "E11 second");
    if (!first || !second)
        return;
    check(first->receipt.identity != second->receipt.identity, "E11: identities distinct");
    check(first->intake_key != second->intake_key, "E11: intake keys distinct");
    check(first->type == second->type && first->classification == second->classification &&
              first->receipt.facts == second->receipt.facts &&
              first->receipt.arrival == second->receipt.arrival &&
              first->evidence == second->evidence && first->award_class == second->award_class &&
              first->disjointness_proof == second->disjointness_proof,
          "E11: all other fields equal");
}

void e12_no_cash() {
    const std::vector<std::string> frames{e1(), e2(), e3(), e4(), e5(), e6(), e7()};
    for (const auto &frame : frames) {
        const auto event = event_of(normalize(frame, route, arrival), "E12");
        if (!event)
            continue;
        check(!event->receipt.facts.money, "E12: facts.money absent");
        const auto rules = rule_input(event->normalized);
        if (const auto *input = std::get_if<RuleInput>(&rules))
            for (const auto &fact : input->facts)
                check(!std::holds_alternative<core::RuleMoney>(fact), "E12: no RuleMoney fact");
    }
}

void e13_unknown_tier_kept() {
    const auto frame = changed(e1("msg-0013"), R"("tier":"1000")", R"("tier":"4000")");
    if (const auto event = expect_event(frame, new_subscription("msg-0013"), "E13"))
        expect_rules(*event, RuleTriggerKind::subscription, {classification("new")}, "E13");
}

void e14_documented_limits() {
    check(documented(Capability::renewal_payments) == Support::incomplete, "E14: renewals");
    check(documented(Capability::prime_status) == Support::unknown, "E14: prime status");
    check(documented(Capability::gap_replay) == Support::none, "E14: gap replay");
}

// D10: the month counts are kept as received, so only a month change still differs.
void e15_same_id_other_months() {
    const auto base = expect_event(e5("msg-0015"), resub("msg-0015"), "E15 base");
    const auto without_duration = changed(e5("msg-0015"), R"(,"duration_months":6)", "");
    const auto duration_one =
        changed(e5("msg-0015"), R"("duration_months":6)", R"("duration_months":1)");
    const std::vector<std::pair<std::string, std::string>> pairs{
        {e5("msg-0015"),
         changed(e5("msg-0015"), R"("cumulative_months":15)", R"("cumulative_months":16)")},
        {e5("msg-0015"), changed(e5("msg-0015"), R"("streak_months":4)", R"("streak_months":5)")},
        {e5("msg-0015"),
         changed(e5("msg-0015"), R"("duration_months":6)", R"("duration_months":7)")},
        {duration_one, without_duration}};
    if (!base)
        return;
    for (const auto &[left, right] : pairs) {
        const auto a = expect_event(left, resub("msg-0015"), "E15 left");
        const auto b = expect_event(right, resub("msg-0015"), "E15 right");
        if (!a || !b)
            continue;
        check(a->receipt.identity == b->receipt.identity && a->receipt.facts == b->receipt.facts,
              "E15: identity and facts equal");
        check(a->normalized != b->normalized, "E15: normalized differs (intake conflict)");
        expect_rules(*b, RuleTriggerKind::subscription, {tier("3000"), classification("resub")},
                     "E15");
    }
}

void x1_malformed() {
    expect_refusal("not json", Refusal::malformed, "X1 not JSON");
    expect_refusal(changed(e6(), R"("bits":250)", R"("bits":250,"bits":250)"), Refusal::malformed,
                   "X1 duplicate key in event");
    auto large = e6();
    large.append(262145 - large.size(), ' ');
    expect_refusal(large, Refusal::malformed, "X1 256 KiB + 1 byte");
    expect_refusal(
        notification("msg-0006", "channel.cheer", "1", "[" + std::string(cheer_event) + "]"),
        Refusal::malformed, "X1 event is an array");
}

void x2_not_notification() {
    expect_refusal(R"({"metadata":{"message_id":"msg-0021","message_type":"session_keepalive",)"
                   R"("message_timestamp":"2026-01-02T03:04:05.123456789Z"},"payload":{}})",
                   Refusal::not_notification, "X2 keepalive");
    expect_refusal(R"({"metadata":{"message_id":"msg-0022","message_type":"session_welcome",)"
                   R"("message_timestamp":"2026-01-02T03:04:05.123456789Z"},)"
                   R"("payload":{"session":{"id":"session-0001","status":"connected",)"
                   R"("connected_at":"2026-01-02T03:04:05.000000000Z",)"
                   R"("keepalive_timeout_seconds":10,"reconnect_url":null}}})",
                   Refusal::not_notification, "X2 welcome");
    expect_refusal(R"({"metadata":{"message_id":"msg-0023","message_type":"revocation",)"
                   R"("message_timestamp":"2026-01-02T03:04:05.123456789Z",)"
                   R"("subscription_type":"channel.cheer","subscription_version":"1"},)"
                   R"("payload":{"subscription":{"id":"subscription-0001",)"
                   R"("status":"authorization_revoked","type":"channel.cheer","version":"1",)"
                   R"("cost":0,"condition":{"broadcaster_user_id":"1001"},)"
                   R"("transport":{"method":"websocket","session_id":"session-0001"},)"
                   R"("created_at":"2026-01-02T03:00:00.000000000Z"}}})",
                   Refusal::not_notification, "X2 revocation");
}

void x3_unsupported_type() {
    expect_refusal(notification("msg-0031", "channel.follow", "2",
                                R"({"user_id":"2001","user_login":"syntheticviewer",)"
                                R"("user_name":"SyntheticViewer","broadcaster_user_id":"1001",)"
                                R"("broadcaster_user_login":"syntheticchannel",)"
                                R"("broadcaster_user_name":"SyntheticChannel",)"
                                R"("followed_at":"2026-01-02T03:04:05.000000000Z"})"),
                   Refusal::unsupported_type, "X3 channel.follow v2");
    expect_refusal(notification("msg-0032", "channel.bits.use", "1",
                                R"({"user_id":"2001","user_login":"syntheticviewer",)"
                                R"("user_name":"SyntheticViewer","broadcaster_user_id":"1001",)"
                                R"("broadcaster_user_login":"syntheticchannel",)"
                                R"("broadcaster_user_name":"SyntheticChannel","bits":250,)"
                                R"("type":"cheer","power_up":null,)"
                                R"("message":{"text":"Synthetic cheer text","fragments":[]}})"),
                   Refusal::unsupported_type, "X3 channel.bits.use v1");
}

void x4_unsupported_version() {
    expect_refusal(notification("msg-0041", "channel.cheer", "2", cheer_event),
                   Refusal::unsupported_version, "X4 channel.cheer v2");
    expect_refusal(notification("msg-0042", "channel.subscribe", "2", subscribe_event),
                   Refusal::unsupported_version, "X4 channel.subscribe v2");
}

void x5_envelope_mismatch() {
    expect_refusal(changed(e1(), R"("subscription_type":"channel.subscribe")",
                           R"("subscription_type":"channel.cheer")"),
                   Refusal::envelope_mismatch, "X5 metadata cheer, payload subscribe");
}

void x6_missing_identity() {
    expect_refusal(changed(e6(), R"("message_id":"msg-0006",)", ""), Refusal::missing_identity,
                   "X6 message_id missing");
    expect_refusal(changed(e6(), R"("message_id":"msg-0006")", R"("message_id":"")"),
                   Refusal::missing_identity, "X6 message_id empty");
}

void x7_wrong_broadcaster() {
    expect_refusal(changed(e6(), R"("broadcaster_user_id":"1001","broadcaster_user_login")",
                           R"("broadcaster_user_id":"1999","broadcaster_user_login")"),
                   Refusal::source_binding_failure, "X7 event broadcaster 1999");
    expect_refusal(changed(e6(), R"("condition":{"broadcaster_user_id":"1001"})",
                           R"("condition":{"broadcaster_user_id":"1999"})"),
                   Refusal::source_binding_failure, "X7 condition broadcaster 1999");
}

void x8_missing_field() {
    expect_refusal(changed(e6(), R"(,"bits":250)", ""), Refusal::missing_field,
                   "X8 cheer without bits");
    expect_refusal(changed(e3(), R"("total":5,)", ""), Refusal::missing_field,
                   "X8 gift without total");
    expect_refusal(changed(e1(), R"("tier":"1000",)", ""), Refusal::missing_field,
                   "X8 subscribe without tier");
    expect_refusal(changed(e1(), R"(,"is_gift":false)", ""), Refusal::missing_field,
                   "X8 subscribe without is_gift");
    expect_refusal(changed(e6(), R"("user_id":"2001")", R"("user_id":null)"),
                   Refusal::missing_field, "X8 non-anonymous cheer with null user_id");
}

void x9_invalid_count() {
    for (const std::string_view value : {"0", "-5", "2.5", R"("250")", "18446744073709551616"})
        expect_refusal(changed(e6(), R"("bits":250)", R"("bits":)" + std::string(value)),
                       Refusal::invalid_count, "X9 bits " + std::string(value));
    expect_refusal(changed(e3(), R"("total":5)", R"("total":0)"), Refusal::invalid_count,
                   "X9 total 0");
}

void x10_bad_normalized() {
    expect_rule_refusal("", RuleInputRefusal::invalid_normalized, "X10 empty bytes");
    const auto event = event_of(normalize(e6(), route, arrival), "X10 E6");
    if (!event)
        return;
    check(!event->normalized.empty(), "X10: E6 normalized is not empty");
    if (event->normalized.empty())
        return;
    const auto truncated =
        std::string_view(event->normalized).substr(0, event->normalized.size() - 1);
    expect_rule_refusal(truncated, RuleInputRefusal::invalid_normalized, "X10 E6 minus one byte");
}

struct Row {
    std::string_view name;
    void (*run)();
};

constexpr Row rows[]{
    {"e1-new-subscription", e1_new_subscription},
    {"e2-gift-recipient", e2_gift_recipient},
    {"e3-gift-bundle", e3_gift_bundle},
    {"e4-anonymous-gift", e4_anonymous_gift},
    {"e5-resub", e5_resub},
    {"e6-cheer", e6_cheer},
    {"e7-anonymous-cheer", e7_anonymous_cheer},
    {"e8-no-gift-double-count", e8_no_gift_double_count},
    {"e9-duplicate-delivery", e9_duplicate_delivery},
    {"e10-same-id-other-content", e10_same_id_other_content},
    {"e11-no-correlation", e11_no_correlation},
    {"e12-no-cash", e12_no_cash},
    {"e13-unknown-tier-kept", e13_unknown_tier_kept},
    {"e14-documented-limits", e14_documented_limits},
    {"e15-same-id-other-months", e15_same_id_other_months},
    {"x1-malformed", x1_malformed},
    {"x2-not-notification", x2_not_notification},
    {"x3-unsupported-type", x3_unsupported_type},
    {"x4-unsupported-version", x4_unsupported_version},
    {"x5-envelope-mismatch", x5_envelope_mismatch},
    {"x6-missing-identity", x6_missing_identity},
    {"x7-wrong-broadcaster", x7_wrong_broadcaster},
    {"x8-missing-field", x8_missing_field},
    {"x9-invalid-count", x9_invalid_count},
    {"x10-bad-normalized", x10_bad_normalized},
};
} // namespace

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const std::string_view name(argv[1]);
    for (const auto &row : rows) {
        if (row.name == name) {
            row.run();
            return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    return 2;
}
