// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// CONFIG (#1305) fixture: the synthetic server files F (fixtures/f.json) and G (fixtures/g.json),
// exact single-occurrence edits of F, and the expected values of the #1305 examples table.
// Expected values come from the contract header and the fixture bytes, never from the
// implementation: the digests are `sha256sum` of the fixture files, micro-points are computed
// by hand, and the expected rules are hand-built core values compared through the reviewed
// RCF1 codec (canonical, so equal values give equal bytes).
#include "../support/sqlite_test_support.hpp"

#include <QFile>
#include <QTest>
#include <string>
#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/server_file_configuration.hpp>
#include <utility>

namespace config_1305 {
using namespace subathon::server;
namespace core = subathon::core;
using qt_test_support::require;

// sha256sum of fixtures/f.json, of f.json plus one "\n", and of fixtures/g.json.
inline constexpr auto f_digest = "e2b2a43b17bf798f29c5b10a9fc7cbef7aa93cea354f24e0566fc4e02c48f58b";
inline constexpr auto f_newline_digest =
    "aa06999c91526244c742455647d9793fcdbd5ed555a5d27579af5178784ef3aa";
inline constexpr auto g_digest = "755189d54fda5e5fc3a0bbdfcfec522d3025a8f8158509f6ad96739f76f611a9";

inline std::string ref_of(const char *digest) { return std::string("server-file/1/") + digest; }

// Runs one row; a failed check, or an exception from the unit under test, fails the row.
template <class Body> void row(Body body) {
    try {
        body();
    } catch (const std::exception &error) {
        QTest::qFail(error.what(), __FILE__, __LINE__);
    }
}

inline QString fixture_path(const char *name) {
    return QStringLiteral(CONFIG_1305_FIXTURES "/") + QString::fromUtf8(name);
}
inline QByteArray fixture(const char *name) {
    QFile file(fixture_path(name));
    require(file.open(QIODevice::ReadOnly), "The fixture file opens");
    return file.readAll();
}
inline QByteArray f() { return fixture("f.json"); }

// `bytes` with the one occurrence of `from` replaced by `to`.
inline QByteArray edit(QByteArray bytes, const QByteArray &from, const QByteArray &to) {
    require(bytes.count(from) == 1, "The edited text occurs exactly once: " + from.toStdString());
    return bytes.replace(from, to);
}

inline QString refusal_text(const ServerFileResolution &resolution) {
    if (const auto *unresolved = std::get_if<ServerFileUnresolved>(&resolution))
        return QString("unresolved %1 at '%2'")
            .arg(static_cast<int>(unresolved->refusal))
            .arg(QString::fromStdString(unresolved->key_path));
    return QStringLiteral("resolved");
}

inline const ServerFileConfiguration &resolved(const ServerFileResolution &resolution) {
    const auto *file = std::get_if<ServerFileConfiguration>(&resolution);
    require(file != nullptr, "Expected a resolved file, got " + refusal_text(resolution));
    return *file;
}

inline void expect_unresolved(const ServerFileResolution &resolution, ServerFileRefusal refusal,
                              const std::string &key_path) {
    const auto *unresolved = std::get_if<ServerFileUnresolved>(&resolution);
    require(unresolved != nullptr, "Expected a refusal, got a resolved file");
    require(unresolved->refusal == refusal && unresolved->key_path == key_path,
            QString("Expected refusal %1 at '%2', got %3")
                .arg(static_cast<int>(refusal))
                .arg(QString::fromStdString(key_path))
                .arg(refusal_text(resolution)));
}

// True when `document` is the RCF1 of `expected` (the codec is canonical and lossless).
inline bool same_rules(const QByteArray &document, const core::RuleConfigurationInput &expected) {
    return encode_rule_configuration(core::validate_rule_configuration(expected)) == document;
}

// The rules of F: rule `sub`, a subscription adds 60,000 ms to timer `main`.
inline core::RuleConfigurationInput f_rules(const std::string &configuration_ref) {
    core::RuleDefinition sub;
    sub.rule_ref = "sub";
    sub.version_ref = "1";
    sub.name = "Subscription";
    sub.description = "One minute per subscription";
    sub.enabled = true;
    sub.priority = 0;
    sub.triggers = {{core::RuleTriggerKind::subscription, {}}};
    sub.actions = {{"add", "1",
                    core::RuleDeltaAction{core::RuleDeltaUnit::milliseconds, "main",
                                          core::RuleFixedDelta{"60000"}}}};
    return {configuration_ref, {32, 256}, {sub}};
}

template <class Predicate> core::RuleConditionNode node(Predicate predicate) {
    return core::RulePredicate{std::move(predicate)};
}

// The rules of G: every condition node and predicate kind once, both delta units.
inline core::RuleConfigurationInput g_rules(const std::string &configuration_ref) {
    using namespace core;
    RuleDefinition tip;
    tip.rule_ref = "tip";
    tip.version_ref = "7";
    tip.name = "Tip";
    tip.description = "";
    tip.enabled = false;
    tip.priority = -5;
    tip.exclusive_group_ref = "money";
    tip.excluded_rule_refs = {"other"};
    tip.common_condition = {RuleAny{{1, 2}},
                            node(RuleComparison<RuleText, RuleEquality>{
                                {RuleTextField::provider, "streamelements"}, RuleEquality::equal}),
                            RuleNot{3},
                            node(RuleComparison<RuleFlag, RuleEquality>{
                                {RuleFlagField::paused, true}, RuleEquality::equal})};
    RuleTrigger payment{
        RuleTriggerKind::payment_received,
        {RuleAll{{1, 2, 3, 4, 5, 6}},
         node(RuleComparison<RuleMoney, RuleOrder>{
             {RuleMoneyField::source_amount, ReceiptMoney{"5.00", "EUR"}}, RuleOrder::at_least}),
         node(RuleEnumComparison<PaymentEvidence>{PaymentEvidence::confirmed, RuleEquality::equal}),
         node(RuleComparison<RuleInteger, RuleOrder>{{RuleIntegerField::main_remaining_ms, -1},
                                                     RuleOrder::less}),
         node(RuleActorComparison{{{"streamelements", "acct"}, "fan"}, RuleEquality::not_equal}),
         node(RuleEnumComparison<TimerLifecycle>{TimerLifecycle::Active, RuleEquality::equal}),
         node(RuleEnumComparison<CountdownPhase>{CountdownPhase::Grace, RuleEquality::not_equal})}};
    RuleTrigger cheer{
        RuleTriggerKind::cheer,
        {node(RuleComparison<RuleCount, RuleOrder>{
            {RuleCountField::bits, 18'446'744'073'709'551'615ULL}, RuleOrder::greater})}};
    RuleTrigger expiry{RuleTriggerKind::timer_expiry,
                       {node(RuleEnumComparison<TimerTransition>{TimerTransition::HardEndReached,
                                                                 RuleEquality::equal})}};
    tip.triggers = {payment, cheer, expiry};
    tip.actions = {
        {"time", "1", RuleDeltaAction{RuleDeltaUnit::milliseconds, "main", RuleFixedDelta{"-1.5"}}},
        {"points", "1",
         RuleDeltaAction{RuleDeltaUnit::micro_points, "track", RuleFixedDelta{"2500000"}}}};
    RuleDefinition other; // The lower-ranked rule that `tip` excludes (#1750).
    other.rule_ref = "other";
    other.version_ref = "1";
    other.name = "Other";
    other.description = "";
    other.enabled = true;
    other.priority = -6;
    other.triggers = {{RuleTriggerKind::subscription, {}}};
    return {configuration_ref, {4'294'967'295U, 1}, {tip, other}};
}

inline bool same_config(const core::TimerConfig &a, const core::TimerConfig &b) {
    return a.end_mode == b.end_mode && a.grace_duration_ms == b.grace_duration_ms &&
           a.grace_reuse == b.grace_reuse && a.hard_end_utc_ms == b.hard_end_utc_ms;
}

// F's timer settings: Grace, 120,000 ms, fresh, no hard end.
inline core::TimerConfig f_config() {
    return {core::TimerEndMode::Grace, 120'000, core::GraceReuse::Fresh, std::nullopt};
}

} // namespace config_1305
