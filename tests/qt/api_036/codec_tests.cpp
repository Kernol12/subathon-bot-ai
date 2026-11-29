// SPDX-License-Identifier: GPL-3.0-or-later
// API-036 (#944) codec rows of contract r5: X7 (decode), X11 and X13.
//
// Intended red (T944-3): every row stops at the tests-stage codec stub, which
// throws Api036NotImplemented from encode and decode. X13 first checks that its
// comparator is not vacuous, which passes on main.
#include "fixture.hpp"

namespace {
using namespace api036;
using namespace subathon::server;
using namespace subathon::core;
using Error = RuleConfigurationCodecError;

template <class Call> void refuses(Error expected, Call call) {
    try {
        (void)call();
    } catch (const RuleConfigurationCodecFailure &failure) {
        require(failure.code() == expected, "The codec refusal has the expected typed code");
        return;
    }
    require(false, "The codec refuses the input");
}

template <class Predicate> RuleConditionNode leaf(Predicate predicate) {
    return RulePredicate{std::move(predicate)};
}

// Every predicate and action alternative, all/any/not, optional values both
// present and absent, a disabled rule, a signed fractional delta, an empty
// condition and user rule order (z before a). Fields sit in valid trigger scopes.
RuleConfigurationInput everything() {
    auto first = rule("z", "v9", "described");
    first.name = "Zed";
    first.enabled = false;
    first.priority = -7;
    first.exclusive_group_ref = "group";
    first.excluded_rule_refs = {"a"};
    first.common_condition = {
        RuleAll{{1, 2, 3, 6, 8}},
        leaf(RuleComparison<RuleText, RuleEquality>{{RuleTextField::provider, "Twitch"},
                                                    RuleEquality::equal}),
        leaf(RuleComparison<RuleInteger, RuleOrder>{{RuleIntegerField::arrival_utc_ms, -5},
                                                    RuleOrder::at_least}),
        RuleAny{{4, 5}},
        leaf(RuleComparison<RuleFlag, RuleEquality>{{RuleFlagField::paused, false},
                                                    RuleEquality::not_equal}),
        leaf(RuleActorComparison{{{"P", "A"}, "user"}, RuleEquality::equal}),
        RuleNot{7},
        leaf(RuleEnumComparison<CountdownPhase>{CountdownPhase::Grace, RuleEquality::equal}),
        leaf(RuleEnumComparison<TimerLifecycle>{TimerLifecycle::Active, RuleEquality::not_equal})};
    first.triggers = {{RuleTriggerKind::gift_bundle,
                       {leaf(RuleComparison<RuleCount, RuleOrder>{{RuleCountField::gift_count, 3},
                                                                  RuleOrder::greater})}},
                      {RuleTriggerKind::payment_received,
                       {RuleAll{{1, 2}},
                        leaf(RuleComparison<RuleMoney, RuleOrder>{
                            {RuleMoneyField::source_amount, {"-1.50", "EUR"}}, RuleOrder::less}),
                        leaf(RuleEnumComparison<PaymentEvidence>{PaymentEvidence::confirmed,
                                                                 RuleEquality::equal})}},
                      {RuleTriggerKind::timer_expiry,
                       {leaf(RuleEnumComparison<TimerTransition>{TimerTransition::GraceExpired,
                                                                 RuleEquality::equal})}},
                      {RuleTriggerKind::named_event, {}}};
    first.actions = {
        {"delta", "v1",
         RuleDeltaAction{RuleDeltaUnit::milliseconds, "timer", RuleFixedDelta{"-0.125"}}},
        {"calc", "v1",
         RuleDeltaAction{RuleDeltaUnit::micro_points, "score", RuleCalculation{"calc-v1"}}},
        {"activate", "v1",
         RuleActivateModifier{"modifier-v1", ModifierTriggerTiming::subsequent_only}},
        {"extend", "v1", RuleExtendModifier{"modifier", 1500}},
        {"terminate", "v1", RuleTerminateModifier{"modifier"}},
        {"chat", "v1",
         RuleChatAction{"route", RuleChatSender::broadcaster, "template-v1", "fallback-v1"}},
        {"announce", "v1", RuleAnnouncement{"presentation-v1"}},
        {"animate", "v1", RuleAnimation{"animation-v1"}},
        {"timer", "v1", RuleTimerControl{"timer", "command-v1"}},
        {"named", "v1", RuleNamedEvent{"event-name", "payload-v1"}},
        {"connector", "v1", RuleConnectorAction{"connection", "operation", "parameters-v1"}}};
    auto second = rule("a");
    second.triggers = {{RuleTriggerKind::cheer,
                        {leaf(RuleComparison<RuleCount, RuleOrder>{{RuleCountField::bits, 100},
                                                                   RuleOrder::at_most})}}};
    second.actions = {
        {"chat-b", "v2",
         RuleChatAction{"route", RuleChatSender::configured_default, "template-v2", std::nullopt}}};
    return {"x13", {7, 99}, {std::move(first), std::move(second)}};
}
} // namespace

class Api036CodecTests final : public QObject {
    Q_OBJECT
  private slots:
    void x7DecodeRefusesInvalid_data() {
        QTest::addColumn<int>("document");
        for (int kind = 0; kind < 3; ++kind)
            QTest::newRow(invalid_names[kind]) << kind;
    }
    void x7DecodeRefusesInvalid() {
        QFETCH(int, document);
        check([&] {
            const auto bytes = invalid(Invalid(document), "A");
            refuses(Error::invalid_document, [&] { return decode_rule_configuration(bytes); });
        });
    }

    void x11LimitIsExact() {
        check([] {
            const auto at_limit = sized("A", 32768);
            const auto encoded = rcf1(at_limit);
            require(encoded.size() == 32768 && encoded.startsWith("RCF1"),
                    "A configuration framed at L encodes to exactly L bytes");
            require(same(decode_rule_configuration(encoded).data(), at_limit),
                    "The L-byte encoding round-trips");
            refuses(Error::resource_limit, [] { return rcf1(sized("A", 32769)); });
            require(rule_configuration_document_limit() == 32768,
                    "L = min(32,768, 43,004) = 32,768 B on main (rule 6)");
        });
    }

    void x13LosslessRoundTrip() {
        check([] {
            // The comparator sees a change of rule order or of a delta spelling.
            auto reordered = everything();
            std::swap(reordered.rules[0], reordered.rules[1]);
            auto respelled = everything();
            std::get<RuleDeltaAction>(respelled.rules[0].actions[0].payload).delta =
                RuleFixedDelta{"-0.1250"};
            require(same(everything(), everything()) && !same(reordered, everything()) &&
                        !same(respelled, everything()),
                    "The structural comparator distinguishes order and spelling");
            for (const auto &input : {everything(), RuleConfigurationInput{"empty", {1, 1}, {}}}) {
                const auto encoded = rcf1(input);
                const auto decoded = decode_rule_configuration(encoded);
                require(same(decoded.data(), input), "decode(encode(c)) equals c in every member");
                require(encode_rule_configuration(decoded) == encoded,
                        "Encoding the decoded configuration gives the same canonical bytes");
            }
        });
    }
};

QTEST_GUILESS_MAIN(Api036CodecTests)
#include "codec_tests.moc"
