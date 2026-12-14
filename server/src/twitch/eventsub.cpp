// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-commit stub (#335): every function returns a fixed wrong value.
#include <subathon/server/twitch_eventsub.hpp>

namespace subathon::server::twitch_eventsub {

std::variant<Event, Refusal> normalize(std::string_view, const Route &,
                                       const core::ReceiptArrival &) {
    return Event{Type::subscribe,
                 Classification::new_subscription,
                 {{{"", ""}, "", ""}, {"", 0, {}, {}, {}, {}, {}, {}}, {0, "", "", ""}},
                 "",
                 core::PaymentEvidence::unknown,
                 "",
                 "",
                 ""};
}

std::variant<RuleInput, RuleInputRefusal> rule_input(std::string_view) {
    return RuleInput{core::RuleTriggerKind::named_event, {}};
}

Support documented(Capability) { return Support::incomplete; }

} // namespace subathon::server::twitch_eventsub
