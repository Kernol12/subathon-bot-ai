// SPDX-License-Identifier: GPL-3.0-or-later
// API-036 (#944) codec rows of contract r5: X7 (decode), X11 and X13.
//
// Intended red (T944-3). Each row stops at the tests-stage encoder stub, which
// throws Api036NotImplemented, before its first contract assertion:
// - X7 (every document): inside invalid(), at its first rcf1(); decode is not reached.
// - X11: at rcf1() of the L-byte configuration; the limit assertion is not reached.
// - X13: after the comparator self-checks, which pass on main, at the first rcf1().
#include "fixture.hpp"
#include <limits>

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

RuleActionPayload &payload(RuleConfigurationInput &input, const std::string &action_ref) {
    for (auto &action : input.rules[0].actions)
        if (action.action_ref == action_ref)
            return action.payload;
    throw std::logic_error("X13 fixture has no action " + action_ref);
}

// Every predicate and action alternative, all/any/not, optional values both
// present and absent, a disabled rule, a signed fractional delta, empty
// conditions and user order that no canonical sort produces: rules z before a,
// triggers against kind order with one kind repeated, actions not grouped by
// alternative and exclusions unsorted. 64-bit values use their high halves with
// both signs, and the description holds multi-byte UTF-8 and a NUL. Validation
// bounds none of these values (rule_definition.cpp:83, :241-243, :373-387,
// :420-421, :434-442). Fields sit in valid trigger scopes.
RuleConfigurationInput everything() {
    using I64 = std::numeric_limits<std::int64_t>;
    auto first = rule("z", "v9",
                      std::string("Gr\xC3\xB6\xC3\x9F"
                                  "e") +
                          '\0' + "\xE2\x82\xAC");
    first.name = "Zed";
    first.enabled = false;
    first.priority = I64::min();
    first.exclusive_group_ref = "group";
    first.excluded_rule_refs = {"q", "a"};
    first.common_condition = {
        RuleAll{{1, 2, 3, 6, 8}},
        leaf(RuleComparison<RuleText, RuleEquality>{{RuleTextField::provider, "Twitch"},
                                                    RuleEquality::equal}),
        leaf(RuleComparison<RuleInteger, RuleOrder>{
            {RuleIntegerField::arrival_utc_ms, -1'800'000'000'000}, RuleOrder::at_least}),
        RuleAny{{4, 5}},
        leaf(RuleComparison<RuleFlag, RuleEquality>{{RuleFlagField::paused, false},
                                                    RuleEquality::not_equal}),
        leaf(RuleActorComparison{{{"P", "A"}, "user"}, RuleEquality::equal}),
        RuleNot{7},
        leaf(RuleEnumComparison<CountdownPhase>{CountdownPhase::Grace, RuleEquality::equal}),
        leaf(RuleEnumComparison<TimerLifecycle>{TimerLifecycle::Active, RuleEquality::not_equal})};
    first.triggers = {{RuleTriggerKind::named_event, {}},
                      {RuleTriggerKind::timer_expiry,
                       {leaf(RuleEnumComparison<TimerTransition>{TimerTransition::GraceExpired,
                                                                 RuleEquality::equal})}},
                      {RuleTriggerKind::payment_received,
                       {RuleAll{{1, 2}},
                        leaf(RuleComparison<RuleMoney, RuleOrder>{
                            {RuleMoneyField::source_amount, {"-1.50", "EUR"}}, RuleOrder::less}),
                        leaf(RuleEnumComparison<PaymentEvidence>{PaymentEvidence::confirmed,
                                                                 RuleEquality::equal})}},
                      {RuleTriggerKind::gift_bundle,
                       {leaf(RuleComparison<RuleCount, RuleOrder>{
                           {RuleCountField::gift_count, 0x1'0000'0003}, RuleOrder::greater})}},
                      {RuleTriggerKind::gift_bundle, {}}};
    first.actions = {
        {"connector", "v1", RuleConnectorAction{"connection", "operation", "parameters-v1"}},
        {"named", "v1", RuleNamedEvent{"event-name", "payload-v1"}},
        {"delta", "v1",
         RuleDeltaAction{RuleDeltaUnit::milliseconds, "timer", RuleFixedDelta{"-0.125"}}},
        {"chat", "v1",
         RuleChatAction{"route", RuleChatSender::broadcaster, "template-v1", "fallback-v1"}},
        {"animate", "v1", RuleAnimation{"animation-v1"}},
        {"calc", "v1",
         RuleDeltaAction{RuleDeltaUnit::micro_points, "score", RuleCalculation{"calc-v1"}}},
        {"activate", "v1",
         RuleActivateModifier{"modifier-v1", ModifierTriggerTiming::subsequent_only}},
        {"timer", "v1", RuleTimerControl{"timer", "command-v1"}},
        {"extend", "v1", RuleExtendModifier{"modifier", I64::max()}},
        {"announce", "v1", RuleAnnouncement{"presentation-v1"}},
        {"terminate", "v1", RuleTerminateModifier{"modifier"}}};
    auto second = rule("a");
    second.priority = I64::max();
    second.triggers = {{RuleTriggerKind::cheer,
                        {leaf(RuleComparison<RuleCount, RuleOrder>{
                            {RuleCountField::bits, std::numeric_limits<std::uint64_t>::max()},
                            RuleOrder::at_most})}}};
    second.actions = {
        {"chat-b", "v2",
         RuleChatAction{"route", RuleChatSender::configured_default, "template-v2", std::nullopt}}};
    return {"x13",
            {7, std::numeric_limits<std::uint32_t>::max()},
            {std::move(first), std::move(second)}};
}
} // namespace

class Api036CodecTests final : public QObject {
    Q_OBJECT
  private slots:
    // The X7 row's three documents, then three further strict-decode refusals
    // from the header: a non-canonical bool, a truncated body and wrong magic.
    void x7DecodeRefusesInvalid_data() {
        QTest::addColumn<int>("document");
        for (int kind = 0; kind < std::ssize(invalid_names); ++kind)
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
            const auto at_limit = sized("A", L);
            const auto encoded = rcf1(at_limit);
            require(encoded.size() == L && encoded.startsWith("RCF1"),
                    "A configuration framed at L encodes to exactly L bytes");
            require(same(decode_rule_configuration(encoded).data(), at_limit),
                    "The L-byte encoding round-trips");
            refuses(Error::resource_limit, [] { return rcf1(sized("A", L + 1)); });
            require(rule_configuration_document_limit() == L,
                    "L = min(32,768, 43,004) = 32,768 B on main (rule 6)");
        });
    }

    void x13LosslessRoundTrip() {
        check([] {
            // The comparator sees a change of order, spelling, optional presence
            // and variant alternative.
            auto reordered = everything();
            std::swap(reordered.rules[0], reordered.rules[1]);
            auto respelled = everything();
            std::get<RuleDeltaAction>(payload(respelled, "delta")).delta =
                RuleFixedDelta{"-0.1250"};
            auto without_fallback = everything();
            std::get<RuleChatAction>(payload(without_fallback, "chat"))
                .fallback_policy_version_ref.reset();
            auto calculated = everything();
            std::get<RuleDeltaAction>(payload(calculated, "delta")).delta =
                RuleCalculation{"-0.125"};
            require(same(everything(), everything()) && !same(reordered, everything()) &&
                        !same(respelled, everything()) && !same(without_fallback, everything()) &&
                        !same(calculated, everything()),
                    "The structural comparator distinguishes order, spelling, presence and "
                    "alternative");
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
