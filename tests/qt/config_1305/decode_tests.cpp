// SPDX-License-Identifier: GPL-3.0-or-later
// CONFIG (#1305) decode rows: C1-C5, C17-C19, R1-R13 and R15 of the #1305 examples table. One
// method per row; no database. Expected values come from that table and from the contract
// header (server/include/subathon/server/server_file_configuration.hpp), never from the
// implementation.
#include "fixture.hpp"

#include <QDir>
#include <QTemporaryDir>
#include <subathon/core/contribution.hpp>

using namespace config_1305;
namespace {
using Refusal = ServerFileRefusal;

ServerFileResolution decode(const QByteArray &bytes) { return decode_server_file(bytes); }

// F with one rule action's delta replaced (the text of F's only delta object).
QByteArray with_delta(const QByteArray &delta) {
    return edit(f(),
                R"("delta": { "unit": "milliseconds", "target_ref": "main", "fixed": "60000" })",
                delta);
}

// A file at `path` with `bytes`.
void write_file(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
            "The temporary file is written");
}

// `count` arrays nested inside one another.
QByteArray nested_arrays(int count) { return QByteArray(count, '[') + QByteArray(count, ']'); }
} // namespace

class Config1305DecodeTests final : public QObject {
    Q_OBJECT
  private slots:
    // C1: F resolves; R and R2 are named by the digest of F's exact bytes; read_server_file of
    // the same file gives the same version.
    void c1FileResolvesWithContentRefs() {
        row([] {
            const auto bytes = f();
            const auto result = decode(bytes);
            const auto &file = resolved(result);
            require(file.configuration_ref == ref_of(f_digest), "R = server-file/1/ + digest");
            require(file.file_ref == ref_of(f_digest) + "/file", "R2 = R + /file");
            require(file.file_document == bytes, "The file document is F's exact bytes");
            require(file.currency == "EUR", "The one currency EUR");
            const auto read = read_server_file(fixture_path("f.json"));
            require(resolved(read).configuration_ref == ref_of(f_digest),
                    "read_server_file gives the same R");
        });
    }

    // C2: the rules document is the RCF1 of the hand-built rules of F under R.
    void c2RulesDocumentIsRcf1OfTheFileRules() {
        row([] {
            const auto result = decode(f());
            const auto &file = resolved(result);
            const auto expected = f_rules(ref_of(f_digest));
            require(same_rules(file.rules_document, expected),
                    "rules_document is RCF1 of F's rules");
            require(encode_rule_configuration(file.rules) == file.rules_document,
                    "The rules value is the same configuration");
            require(decode_rule_configuration(file.rules_document).data().configuration_ref ==
                        ref_of(f_digest),
                    "The RCF1 configuration_ref is R");
        });
    }

    // C3: the timer settings of F, and of F with a cap and a hard end.
    void c3TimerSettings() {
        row([] {
            const auto result = decode(f());
            const auto &timer = resolved(result).timer;
            require(timer.timer_ref == "main" && timer.initial_main_ms == 3'600'000 &&
                        !timer.maximum_main_ms.has_value(),
                    "Timer main, initial Main 3,600,000, no cap");
            require(same_config(timer.config, f_config()), "Grace, 120,000, fresh, no hard end");
            auto capped = edit(f(), R"("maximum_main_ms": null)", R"("maximum_main_ms": 7200000)");
            capped =
                edit(capped, R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 1800000000000)");
            const auto second = decode(capped);
            const auto &other = resolved(second).timer;
            require(other.maximum_main_ms == std::optional<std::int64_t>{7'200'000},
                    "Cap 7,200,000");
            require(other.config.hard_end_utc_ms == std::optional<std::int64_t>{1'800'000'000'000},
                    "Hard end 1,800,000,000,000");
        });
    }

    // C4: milestone targets in micro-points, file order: "100" and "250.5" points.
    void c4MilestoneTargetsInMicroPoints() {
        row([] {
            const auto result = decode(f());
            const auto &milestones = resolved(result).milestones;
            require(milestones.track_ref == "track", "Track track");
            require(milestones.targets.size() == 2, "Two targets");
            require(milestones.targets[0].milestone_ref == "m1" &&
                        milestones.targets[0].target_micro_points == 100'000'000,
                    "m1 = 100 points = 100,000,000 micro-points");
            require(milestones.targets[1].milestone_ref == "m2" &&
                        milestones.targets[1].target_micro_points == 250'500'000,
                    "m2 = 250.5 points = 250,500,000 micro-points");
        });
    }

    // C5 (CY = A): each settlement spelling maps to its policy; F carries the owner's choice.
    void c5SettlementPolicySpellings() {
        row([] {
            const QByteArray accept = R"("settlement_policy": "accept_provider_settlement")";
            const std::pair<QByteArray, core::SettlementPolicy> cases[] = {
                {accept, core::SettlementPolicy::accept_provider_settlement},
                {R"("settlement_policy": "require_settlement_review")",
                 core::SettlementPolicy::require_settlement_review},
                {R"("settlement_policy": "record_only")", core::SettlementPolicy::record_only}};
            for (const auto &[text, policy] : cases) {
                const auto result = decode(edit(f(), accept, text));
                require(resolved(result).streamelements_settlement == policy,
                        "Settlement policy for " + text.toStdString());
            }
        });
    }

    // C17 (CY = A): a completed StreamElements tip in USD under F, whose currency is EUR and
    // which holds no rate: the consumer sets missing_rate, and the tip is held by it alone.
    void c17ForeignCurrencyTipIsHeld() {
        row([] {
            const auto result = decode(f());
            const auto &file = resolved(result);
            const core::ReceiptMoney money{"5.00", "USD"};
            core::ContributionState state;
            state.payment_evidence = core::PaymentEvidence::confirmed;
            state.conditions.valuation = {true, money, std::nullopt,
                                          money.currency != file.currency};
            state.conditions.review = core::ContributionReview::not_required;
            state.conditions.settlement = core::SettlementGate::unresolved;
            state.conditions.settlement_admission = {
                file.streamelements_settlement, file.file_ref,
                core::UnresolvedSettlementReason::refund_coverage_unverified, std::nullopt};
            const auto eligibility = core::assess_contribution_eligibility(state);
            require(
                eligibility.blockers ==
                    std::set<core::ContributionBlocker>{core::ContributionBlocker::missing_rate},
                "Held by missing_rate only: no time");
        });
    }

    // C18 (1305.2 D11): the policy binds R only while R is the started state's version; a
    // changed file is unavailable as configuration.changed-after-start.
    void c18FileChangedAfterStartFailsClosed() {
        row([] {
            const auto first = decode(f());
            const auto &file = resolved(first);
            require(!server_file_policy_check(file, ref_of(f_digest)).has_value(),
                    "The started version binds");
            const auto changed = decode(f() + "\n");
            const auto &later = resolved(changed);
            require(later.configuration_ref == ref_of(f_newline_digest), "The changed file is R'");
            const auto refused = server_file_policy_check(later, ref_of(f_digest));
            require(refused.has_value() &&
                        refused->reason_ref == "configuration.changed-after-start",
                    "A changed file after Start is configuration.changed-after-start");
            const auto back = server_file_policy_check(file, ref_of(f_newline_digest));
            require(back.has_value() && back->reason_ref == "configuration.changed-after-start",
                    "Any other started version is refused the same way");
        });
    }

    // C19 (D9): every condition node and predicate kind, both delta units and the other timer
    // and settlement spellings map 1:1 onto core values (fixture G).
    void c19RulesMappingCoversEveryNodeAndPredicate() {
        row([] {
            const auto result = decode(fixture("g.json"));
            const auto &file = resolved(result);
            require(file.configuration_ref == ref_of(g_digest), "R of G");
            require(same_rules(file.rules_document, g_rules(ref_of(g_digest))),
                    "rules_document is RCF1 of G's hand-built rules");
            require(file.timer.maximum_main_ms == std::optional<std::int64_t>{7'200'000},
                    "Cap 7,200,000");
            require(same_config(file.timer.config, {core::TimerEndMode::Immediate, 0,
                                                    core::GraceReuse::Shared, 1'800'000'000'000}),
                    "Immediate, grace 0, shared, hard end 1,800,000,000,000");
            require(file.streamelements_settlement ==
                        core::SettlementPolicy::require_settlement_review,
                    "require_settlement_review");
            require(file.milestones.track_ref == "track" && file.milestones.targets.empty(),
                    "An empty target list is valid");
        });
    }

    // R1: a missing path and a directory are file_unavailable.
    void r1MissingOrNonRegularFile() {
        row([] {
            QTemporaryDir dir;
            require(dir.isValid(), "A temporary directory");
            expect_unresolved(read_server_file(dir.filePath("absent.json")),
                              Refusal::file_unavailable, "");
            expect_unresolved(read_server_file(dir.path()), Refusal::file_unavailable, "");
        });
    }

    // R2: more than 262,144 bytes and depth 17 are resource_limit; 262,144 bytes and depth 16
    // are within the bounds.
    void r2SizeAndDepthBounds() {
        row([] {
            const auto bytes = f();
            const auto at_limit = bytes + QByteArray(262'144 - bytes.size(), ' ');
            require(at_limit.size() == 262'144, "262,144 bytes");
            require(std::holds_alternative<ServerFileConfiguration>(decode(at_limit)),
                    "262,144 bytes resolve");
            const auto over = at_limit + " ";
            expect_unresolved(decode(over), Refusal::resource_limit, "");
            QTemporaryDir dir;
            require(dir.isValid(), "A temporary directory");
            write_file(dir.filePath("big.json"), over + QByteArray(40'000, ' '));
            expect_unresolved(read_server_file(dir.filePath("big.json")), Refusal::resource_limit,
                              "");
            const QByteArray currency = R"("currency": "EUR",)";
            // The top-level object is depth 1: 15 nested arrays reach depth 16, 16 reach 17.
            expect_unresolved(
                decode(edit(bytes, currency, currency + R"( "x": )" + nested_arrays(15) + ",")),
                Refusal::unknown_key, "x");
            expect_unresolved(
                decode(edit(bytes, currency, currency + R"( "x": )" + nested_arrays(16) + ",")),
                Refusal::resource_limit, "");
        });
    }

    // R3: a duplicated key is invalid_syntax (QJsonDocument would keep the last one).
    void r3DuplicateKeyIsInvalidSyntax() {
        row([] {
            const QByteArray currency = R"("currency": "EUR",)";
            expect_unresolved(decode(edit(f(), currency, currency + R"( "currency": "EUR",)")),
                              Refusal::invalid_syntax, "");
        });
    }

    // R4: trailing data, a comment, a lone surrogate, a BOM and invalid UTF-8 are
    // invalid_syntax; a valid surrogate pair resolves.
    void r4StrictJsonFaults() {
        row([] {
            const QByteArray name = R"("name": "Subscription")";
            const QByteArray faults[] = {
                f() + "x", edit(f(), "{\n  \"format\"", "{\n  // comment\n  \"format\""),
                edit(f(), name, R"("name": "\ud800")"), QByteArray("\xEF\xBB\xBF") + f(),
                edit(f(), name, QByteArray("\"name\": \"Sub\xFFscription\""))};
            for (const auto &bytes : faults)
                expect_unresolved(decode(bytes), Refusal::invalid_syntax, "");
            require(std::holds_alternative<ServerFileConfiguration>(
                        decode(edit(f(), name, R"("name": "😀")"))),
                    "A valid surrogate pair resolves");
        });
    }

    // R5: a wrong format is invalid_value and revision 3 unsupported_value, both checked
    // right after syntax (before an unknown key elsewhere).
    void r5FormatAndRevision() {
        row([] {
            expect_unresolved(decode(edit(f(), R"("subathon-server-file")", R"("other")")),
                              Refusal::invalid_value, "format");
            const auto revision_3 = edit(f(), R"("revision": 1)", R"("revision": 3)");
            expect_unresolved(decode(revision_3), Refusal::unsupported_value, "revision");
            expect_unresolved(decode(edit(revision_3, R"("currency": "EUR",)",
                                          R"("currency": "EUR", "rates": {},)")),
                              Refusal::unsupported_value, "revision");
        });
    }

    // R6: keys the revision does not name are unknown_key with their path.
    void r6UnknownKeys() {
        row([] {
            expect_unresolved(
                decode(edit(f(), R"("currency": "EUR",)", R"("currency": "EUR", "rates": {},)")),
                Refusal::unknown_key, "rates");
            expect_unresolved(decode(edit(f(), R"("timer_ref": "main",)",
                                          R"("timer_ref": "main", "downtime_policy": "freeze",)")),
                              Refusal::unknown_key, "timer.downtime_policy");
        });
    }

    // R7: an absent required key is missing_key; no default is filled in.
    void r7MissingKeys() {
        row([] {
            expect_unresolved(decode(edit(f(), ",\n    \"hard_end_utc_ms\": null", "")),
                              Refusal::missing_key, "timer.hard_end_utc_ms");
            expect_unresolved(
                decode(edit(f(), R"("settlement_policy": "accept_provider_settlement")", "")),
                Refusal::missing_key, "providers.streamelements.settlement_policy");
        });
    }

    // R8: Main 0, a string, an exponent, a fraction and a cap below Main are invalid_value.
    void r8TimerIntegerValues() {
        row([] {
            const QByteArray initial = R"("initial_main_ms": 3600000)";
            for (const QByteArray value : {"0", "\"60000\"", "1e3", "1.0"})
                expect_unresolved(decode(edit(f(), initial, "\"initial_main_ms\": " + value)),
                                  Refusal::invalid_value, "timer.initial_main_ms");
            expect_unresolved(
                decode(edit(f(), R"("maximum_main_ms": null)", R"("maximum_main_ms": 3599999)")),
                Refusal::invalid_value, "timer.maximum_main_ms");
        });
    }

    // R9: unknown enum spellings and a lower-case currency are invalid_value.
    void r9EnumSpellingsAndCurrency() {
        row([] {
            expect_unresolved(decode(edit(f(), R"("accept_provider_settlement")", R"("accept")")),
                              Refusal::invalid_value, "providers.streamelements.settlement_policy");
            expect_unresolved(decode(edit(f(), R"("end_mode": "grace")", R"("end_mode": "Grace")")),
                              Refusal::invalid_value, "timer.end_mode");
            expect_unresolved(decode(edit(f(), R"("currency": "EUR")", R"("currency": "eur")")),
                              Refusal::invalid_value, "currency");
        });
    }

    // R10: descending targets, a duplicate ref, zero points and a value below one
    // micro-point are invalid_value.
    void r10MilestoneTargetValues() {
        row([] {
            const QByteArray m2 = R"({ "milestone_ref": "m2", "target_points": "250.5" })";
            const QByteArray m1_points = R"("milestone_ref": "m1", "target_points": "100")";
            expect_unresolved(
                decode(edit(f(), m2, R"({ "milestone_ref": "m2", "target_points": "50" })")),
                Refusal::invalid_value, "milestones.targets[1]");
            expect_unresolved(
                decode(edit(f(), m2, R"({ "milestone_ref": "m1", "target_points": "250.5" })")),
                Refusal::invalid_value, "milestones.targets[1]");
            expect_unresolved(
                decode(edit(f(), m1_points, R"("milestone_ref": "m1", "target_points": "0")")),
                Refusal::invalid_value, "milestones.targets[0].target_points");
            expect_unresolved(
                decode(
                    edit(f(), m1_points, R"("milestone_ref": "m1", "target_points": "1.0000001")")),
                Refusal::invalid_value, "milestones.targets[0].target_points");
        });
    }

    // R11: a rule without triggers is refused by rule validation at its definition.
    void r11RuleWithoutTriggers() {
        row([] {
            expect_unresolved(
                decode(edit(f(), R"([ { "kind": "subscription", "condition": [] } ])", "[]")),
                Refusal::invalid_value, "rules.definitions[0]");
        });
    }

    // R12 (1305.2 D8): confirmation, a non-delta action and a calculation delta are
    // unsupported_value at their key.
    void r12CutValuesAreUnsupported() {
        row([] {
            expect_unresolved(
                decode(edit(f(), R"("end_mode": "grace")", R"("end_mode": "confirmation")")),
                Refusal::unsupported_value, "timer.end_mode");
            expect_unresolved(decode(with_delta(R"("chat": {})")), Refusal::unsupported_value,
                              "rules.definitions[0].actions[0].chat");
            expect_unresolved(
                decode(with_delta(
                    R"("delta": { "unit": "milliseconds", "target_ref": "main", "calculation": "c1" })")),
                Refusal::unsupported_value, "rules.definitions[0].actions[0].delta.calculation");
        });
    }

    // R13: rules whose RCF1 exceeds 32,768 bytes are resource_limit at "rules".
    void r13RulesDocumentOverLimit() {
        row([] {
            QByteArray definitions = "[";
            for (int i = 0; i != 9; ++i) {
                if (i != 0)
                    definitions += ",";
                definitions += R"({ "rule_ref": "r)" + QByteArray::number(i) +
                               R"(", "version_ref": "1", "name": "Rule", "description": ")" +
                               QByteArray(4000, 'd') +
                               R"(", "enabled": true, "priority": 0, "exclusive_group_ref": null,
                               "excluded_rule_refs": [], "common_condition": [],
                               "triggers": [ { "kind": "subscription", "condition": [] } ],
                               "actions": [ { "action_ref": "add", "version_ref": "1",
                               "delta": { "unit": "milliseconds", "target_ref": "main", "fixed": "1" } } ] })";
            }
            definitions += "]";
            auto bytes = f();
            const auto start = bytes.indexOf(R"("definitions": [)") + 15;
            const auto end = bytes.lastIndexOf("]\n  }\n}") + 1;
            require(start > 15 && end > start, "F's definitions array is found");
            bytes.replace(start, end - start, definitions);
            expect_unresolved(decode(bytes), Refusal::resource_limit, "rules");
        });
    }

    // R15 (1305.3 D10): a milliseconds delta must target timer.timer_ref and a micro-points
    // delta milestones.track_ref; whole_count is invalid_value.
    void r15DeltaTargets() {
        row([] {
            const std::string action = "rules.definitions[0].actions[0].delta.";
            expect_unresolved(
                decode(with_delta(
                    R"("delta": { "unit": "milliseconds", "target_ref": "other", "fixed": "60000" })")),
                Refusal::invalid_value, action + "target_ref");
            expect_unresolved(
                decode(with_delta(
                    R"("delta": { "unit": "micro_points", "target_ref": "main", "fixed": "60000" })")),
                Refusal::invalid_value, action + "target_ref");
            expect_unresolved(
                decode(with_delta(
                    R"("delta": { "unit": "whole_count", "target_ref": "main", "fixed": "1" })")),
                Refusal::invalid_value, action + "unit");
            require(
                std::holds_alternative<ServerFileConfiguration>(decode(with_delta(
                    R"("delta": { "unit": "micro_points", "target_ref": "track", "fixed": "60000" })"))),
                "A micro-points delta on the track resolves");
        });
    }
};

QTEST_GUILESS_MAIN(Config1305DecodeTests)
#include "decode_tests.moc"
