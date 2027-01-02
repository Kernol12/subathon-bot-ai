// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// CONFIG (#1305): the MVP server file (short-cut S5, #1303). Contract: this header plus the
// examples table of the #1305 PR. Binding inputs: owner answer CY = A (1305.1), advisor note
// 1297.1, advisor decisions 1305.2 and 1305.3.
//
// One owner-edited JSON file holds the rules, the StreamElements settlement setting, the one
// currency, the milestone targets and the timer settings. It is read once at server start;
// a changed file needs a restart. Nothing here edits the file, and no connector supplies or
// changes any value. A timer that the owner saves before the first Start replaces the file's
// timer value, at once (#1678) and at every later start (#1682); saved rules replace its rules
// value (#1774), saved milestones its milestones value and its revision (#1834), and a saved
// channel its StreamElements settings and its revision (#1817, apply_saved_sections below). The
// file itself stays as it is.
//
// FILE (revisions 1, 2 and 3): strict RFC 8259 JSON, UTF-8 without BOM, at most 262,144 bytes,
// nesting depth at most 16 (the top-level object is depth 1). Every key below is required at
// its level unless marked "(revision N, optional)": such a key may be absent from revision N
// on and is unknown_key in an earlier one. Every other key at any level is unknown_key. `null`
// is a value, not absence. No default is filled in. Integers are JSON integer tokens (no
// fraction or exponent) within the stated range. Decimals are JSON strings in
// core::parse_decimal grammar. Enum values are the exact lower-case spellings listed.
//   format            "subathon-server-file"
//   revision          1, 2 or 3 (#1793: 2 with the optional milestone names)
//   currency          three letters A-Z: the subathon's one currency (S3)
//   timer.timer_ref           string, 1-256 bytes
//   timer.initial_main_ms     integer, 1 .. 2^63-1: absolute Main at the first Start
//   timer.maximum_main_ms     integer >= initial_main_ms, or null (no cap)
//   timer.end_mode            "immediate" | "grace"   ("confirmation" is unsupported_value)
//   timer.grace_duration_ms   integer, 0 .. 2^63-1
//   timer.grace_reuse         "fresh" | "shared"
//   timer.hard_end_utc_ms     integer, 0 .. 2^63-1, or null (no hard end)
//   providers.streamelements.settlement_policy
//                             "accept_provider_settlement" | "require_settlement_review" |
//                             "record_only"   (CY = A: the owner's file sets the first one)
//   providers.streamelements.channel_id   (revision 2, optional)
//                             string, 1-256 bytes, kept byte-exactly (no trimming, case
//                             folding or shape check). Absent: StreamElements intake has no
//                             configured channel (streamelements_astro_session.hpp l.163-164,
//                             l.196)
//   providers.twitch          (revision 2, optional) object; its only key is the one below.
//                             Absent: as if installation_callback_url were absent
//   providers.twitch.installation_callback_url   (revision 2, optional)
//                             string, 1-2048 bytes, each byte 0x21-0x7E, "https://" and at
//                             least one byte after it. #977 owns its meaning. Absent: stays absent
//                             in the file. A checked deployment supplies the address on every
//                             launch (#1844). Without both: #333's callback_unconfigured
//                             (977.4 point 5)
//   milestones.track_ref      string, 1-256 bytes
//   milestones.targets[]      at most 4096 of { "milestone_ref": string 1-256 bytes,
//                             "target_points": decimal string whose value times 1,000,000 is
//                             a whole number in 1 .. 2^63-1 (the micro-points) };
//                             strictly ascending, unique refs; [] is valid. Every revision
//                             decodes up to 4,096 targets. Before the first Start the server
//                             accepts at most 64 targets, including those still unreached. An
//                             empty list is valid. The server never shortens the list. With a
//                             stored application head the existing configuration binding
//                             applies. (#1781, sqlite-setup-sections-v1.md §4)
//   milestones.targets[].name (revision 3, optional)
//                             string, 1-160 bytes of UTF-8, kept byte-exactly with outer
//                             spaces or a leading U+FEFF. No C0 or C1 control, U+007F, U+2028
//                             or U+2029, and not only spaces (Unicode category Zs). Plain
//                             text for the milestone read, never logged. Absent: unnamed
//   rules.maximum_chain_depth         integer 1 .. 2^32-1
//   rules.maximum_generated_events    integer 1 .. 2^32-1
//   rules.definitions[]       core::RuleDefinition, mapped as below
//
// RULES (one JSON object per core value, every key required; snake-case enum spellings):
//   definition  { rule_ref, version_ref, name, description: string; enabled: bool;
//                 priority: integer (int64); exclusive_group_ref: string or null;
//                 excluded_rule_refs: [string]; common_condition: [node]; triggers: [trigger];
//                 actions: [action] }
//   trigger     { kind: RuleTriggerKind; condition: [node] }
//   node        exactly one key, the array index is the node index (node 0 is the root):
//               "all": [index], "any": [index], "not": index (integers >= 0), or a predicate:
//               "text" { field, op: RuleEquality, value: string }
//               "count" { field, op: RuleOrder, value: integer 0 .. 2^64-1 }
//               "integer" { field, op: RuleOrder, value: integer (int64) }
//               "flag" { field, op: RuleEquality, value: bool }
//               "money" { field, op: RuleOrder, amount: decimal string, currency: string }
//               "actor" { provider, source_account, actor_id: string; op: RuleEquality }
//               "payment_evidence" | "timer_lifecycle" | "countdown_phase" |
//               "timer_transition" { value: that enum, op: RuleEquality }
//   action      { action_ref, version_ref: string; and one payload key }
//               "delta" { unit: "milliseconds" | "micro_points", target_ref: string,
//                         fixed: decimal string }   (RuleFixedDelta)
//   Delta targets (1305.3): milliseconds must target timer.timer_ref and micro_points
//   milestones.track_ref, else invalid_value at target_ref; "whole_count" is invalid_value
//   at unit. A micro_points delta below zero before rounding is unsupported_value at
//   fixed. Signed zero and negative milliseconds are allowed.
//   A "calculation" delta (1305.2 D8) and the payload keys activate_modifier,
//   extend_modifier, terminate_modifier, chat, announcement, animation, timer_control,
//   named_event and connector are unsupported_value at that key; delta is then not required.
//   Each rule, then the whole list, then RCF1 go through core::validate_rule_configuration
//   and encode_rule_configuration (arrival_rule_configuration.hpp). Then every exclusion, also
//   of or to a rule that is off, must name a rule of this file that ranks lower:
//   core::validate_rule_selection (#1750).
//
// NOT IN THE FILE: credentials, exchange rates, modifiers, chat, announcements, schedules,
// downtime and disconnect policies, refund policies. Their keys are unknown_key.
//
// VERSION. digest = lower-case hex SHA-256 of the exact file bytes; n = the file's revision
// (1, 2 or 3). With saved sections, "file bytes" here and below are the effective bytes: the file
// with its timer, rules, milestones or providers.streamelements value replaced. Each of the last
// two makes its revision 3.
//   R  = "server-file/" + n + "/" + digest            the configuration version: retained
//        kind configuration, document = RCF1 of the rules with configuration_ref R
//   R2 = "server-file/" + n + "/" + digest + "/file"  retained kind configuration, document =
//        the exact file bytes; the per-source settings (#1103) resolve here
// Both are retained in ONE writer work the caller owns and commits (#1306 composes it).
// Until that commit, and after a conflict or any writer failure, the file is unresolved:
// Start finds no R. A credit keeps the receipt's recorded arrival configuration_ref, R as the
// bound policy's configuration_ref and R2 as its settlement policy_ref
// (contribution-eligibility Correction 1). CY = A: a StreamElements tip in another currency
// has no rate in this file, so it carries missing_rate and stays held.

#include <subathon/core/contribution.hpp>
#include <subathon/core/milestone_progression.hpp>
#include <subathon/core/rule_definition.hpp>
#include <subathon/core/timer_lifecycle.hpp>
#include <subathon/server/application_service.hpp>
#include <subathon/server/session_resolution.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <subathon/server/timer_command_authority.hpp>

#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace subathon::server {

struct ServerFileTimer {
    std::string timer_ref;
    std::int64_t initial_main_ms{0};
    std::optional<std::int64_t> maximum_main_ms; // absent: the file says null (no cap)
    core::TimerConfig config;                    // hard_end_utc_ms absent: the file says null
};
struct ServerFileMilestones {
    std::string track_ref;
    std::vector<core::MilestoneTarget> targets; // micro-points, strictly ascending, > 0
    std::map<std::string, std::string> names;   // revision 3, by milestone_ref; absent: unnamed
};
// A validated file. Values only; it grants nothing and is not yet retained.
struct ServerFileConfiguration {
    std::string configuration_ref; // R
    std::string file_ref;          // R2
    QByteArray rules_document;     // RCF1, configuration_ref R, at most 32,768 bytes
    QByteArray file_document;      // the exact file bytes, or the effective ones
    std::string currency;
    ServerFileTimer timer;
    core::SettlementPolicy streamelements_settlement;
    ServerFileMilestones milestones;
    core::RuleConfiguration rules;
    std::optional<std::string> streamelements_channel_id;        // revision 2; absent: none
    std::optional<std::string> twitch_installation_callback_url; // revision 2; absent: none
};

enum class ServerFileRefusal : std::uint8_t {
    file_unavailable = 0,  // missing, unreadable or not a regular file
    resource_limit = 1,    // a size, depth, count or RCF1 bound above
    invalid_syntax = 2,    // not strict JSON: duplicate key, trailing data, comment, BOM,
                           // lone surrogate, invalid UTF-8, empty input
    unknown_key = 3,       // a key the revision does not name, at any level
    missing_key = 4,       // a required key is absent
    invalid_value = 5,     // wrong type, unknown enum spelling, out of range, nonascending or
                           // duplicate targets, a delta target, a rule core refuses
    unsupported_value = 6, // a known value this revision cuts: revision other than 1 to 3,
                           // end_mode "confirmation", a non-delta action, a calculation delta,
                           // or a negative micro_points delta
    retention_conflict = 7 // R or R2 already retained with other bytes
};
// Check order, the first failing step wins:
//   1. read (file_unavailable); 2. more than 262,144 bytes (resource_limit, empty path);
//   3. syntax, where depth > 16 is resource_limit and every other fault invalid_syntax, the
//      first in the bytes wins (empty path); 4. the top level is an object (else invalid_value,
//      empty path), then format (missing_key, invalid_value), then revision (missing_key,
//      invalid_value for a non-integer, unsupported_value for an integer other than 1 to 3);
//   5. unknown_key, 6. missing_key, 7. invalid_value (more than 4096 targets is
//      resource_limit here), 8. unsupported_value: each over the whole file, keys taken in
//      the order of the key table above, an object's own unknown and missing keys before its
//      members, array elements in index order; a member of the wrong type is not looked into;
//   9. rules: each definition alone (invalid_value, or resource_limit for a core bound, at
//      "rules.definitions[i]"), then the whole list ("rules.definitions"), then RCF1 over
//      32,768 bytes (resource_limit at "rules"), then the exclusions (invalid_value at
//      "rules.definitions[i].excluded_rule_refs[j]", the first in the order of the file).
// Paths join keys with "." and array indices as "[i]", e.g. "timer.end_mode",
// "milestones.targets[1].target_points". Ascending order and unique refs name the later
// element, e.g. "milestones.targets[1]".
struct ServerFileUnresolved {
    ServerFileRefusal refusal;
    // Empty for file-level refusals. For unknown_key it ends with a name from the file, which may
    // be a pasted secret: never show or log it, use server_file_fault.
    std::string key_path;
    std::string object_path{}; // unknown_key only: the object with that key, empty at the top level
    std::string detail{};      // exclusions only (#1750): why, in fixed words and paths
};
// #1700: the refusal as the start shows it, without any text from the file:
// "invalid_value at timer.initial_main_ms", "invalid_syntax, no key", "unknown_key in timer" or
// "unknown_key at the top level". An exclusion (#1750) adds the reason:
// "invalid_value at rules.definitions[1].excluded_rule_refs[0], no such rule" or
// "invalid_value at rules.definitions[1].excluded_rule_refs[0], rules.definitions[0] does not
// rank lower" (one line).
[[nodiscard]] std::string server_file_fault(const ServerFileUnresolved &unresolved);
using ServerFileResolution = std::variant<ServerFileConfiguration, ServerFileUnresolved>;

// Pure: decode and validate the bytes (no file, no SQL). Never file_unavailable or
// retention_conflict. std::bad_alloc propagates.
[[nodiscard]] ServerFileResolution decode_server_file(QByteArrayView bytes);
// The rule of a `name` above, for valid UTF-8.
[[nodiscard]] bool valid_milestone_name(std::string_view name);
// Saved milestones hold at most this many targets (#1834), as a new event does (#1781).
inline constexpr std::size_t maximum_saved_milestones = 64;
// #1682, #1774, #1834 and #1817, sqlite-setup-sections-v1.md §3. The effective configuration of a
// validated file and the stored documents of its newest saved timer, rules, milestones and
// StreamElements settings; an empty view means never saved, and four of them return `file`. A
// document must be one such object as in FILE, the last two as in revision 3 and the last with its
// channel_id, without outer bytes and valid in some file, else SavedSectionDamaged. All replace the
// values of their keys byte for byte in one step, the last two also make the revision 3, and the
// result goes through decode_server_file.
struct SavedSectionDamaged {};
// Sound sections do not fit this file, in this order: another timer_ref or another track_ref
// (invalid_value), all together exceed the size limit (resource_limit), or another target of a rule
// (invalid_value).
struct SavedSectionsUnfit {
    // "saved timer", "saved milestones", "saved rules", "saved streamelements" or, for the size of
    // more than one, "saved sections"
    std::string_view section;
    ServerFileUnresolved fault;
};
using SavedSectionsResolution =
    std::variant<ServerFileConfiguration, SavedSectionDamaged, SavedSectionsUnfit>;
[[nodiscard]] SavedSectionsResolution apply_saved_sections(const ServerFileConfiguration &file,
                                                           QByteArrayView timer,
                                                           QByteArrayView rules,
                                                           QByteArrayView milestones,
                                                           QByteArrayView streamelements = {});
// The same for a timer alone (#1682), for the save of a timer.
using SavedTimerDamaged = SavedSectionDamaged;
using SavedTimerResolution =
    std::variant<ServerFileConfiguration, SavedTimerDamaged, ServerFileUnresolved>;
[[nodiscard]] SavedTimerResolution apply_saved_timer(const ServerFileConfiguration &file,
                                                     QByteArrayView timer);
// Reads at most 262,145 bytes of the regular file at `path`, then decode_server_file.
[[nodiscard]] ServerFileResolution read_server_file(const QString &path);
// #1729, http-api-setup-rules-v1.md §2: the body of the rules reply, as large as the rules need.
[[nodiscard]] std::string encode_rules(const ServerFileConfiguration &file);
// #1817: the StreamElements settings to save, with this channel and the settlement policy of
// `file`.
[[nodiscard]] std::string encode_streamelements(const ServerFileConfiguration &file,
                                                std::string_view channel);

// Inside the caller's writer work: retain R (RCF1) then R2 (file bytes), both without a
// link. nullopt: both are inserted or already_present. retention_conflict: one differs; the
// caller abandons its work. SqliteWorkFailure and RetentionFailure propagate unchanged;
// nothing is committed here.
[[nodiscard]] std::optional<ServerFileRefusal>
retain_server_file(const SqliteWorkSession &session, const ServerFileConfiguration &file);

// 1305.2 D11: once a subathon has started, the application policy binds only the version
// its state was started with. nullopt: R equals `started_configuration_ref`, the policy
// binds R. Otherwise ApplicationUnavailable{"configuration.changed-after-start"}: the file
// changed after the first Start, and the input stays on the existing unavailable path.
// #1417 (owner DR part 3, 1417.2): the reason `configuration.changed-after-start` is shown to
// operators as message id `configuration.changed_after_start`.
[[nodiscard]] std::optional<ApplicationUnavailable>
server_file_policy_check(const ServerFileConfiguration &file,
                         std::string_view started_configuration_ref);

// The #1297 TimerStartSource over a retained R; the first Start of the program (#1468, 318.1)
// uses an in-memory source because W1 refuses a prior R (ST11). facts() answers nullopt, so
// admit_timer_start
// refuses configuration_unavailable, when: the file is unresolved; the view does not find R
// as kind configuration with exactly rules_document and no link; or the clock is
// unavailable. Otherwise:
//   configuration   = the retained document found for R
//   timer_ref       = timer.timer_ref
//   config          = timer.config
//   main_ms         = timer.initial_main_ms (> 0 by the file rules)
//   observed_utc_ms = the clock's sample, taken in this call
// issue_lineage() returns a fresh random version-4 UUID text (36 bytes) on each call.
// The resolution and the clock must outlive the source.
class ServerFileTimerStartSource final : public TimerStartSource {
  public:
    ServerFileTimerStartSource(const ServerFileResolution &resolution, CurrentSessionClock &clock);
    [[nodiscard]] std::optional<TimerStartFacts>
    facts(const ApplicationReferenceReadView &view) override;
    [[nodiscard]] std::optional<std::string> issue_lineage() override;

  private:
    const ServerFileResolution &resolution_;
    CurrentSessionClock &clock_;
};

// PER-SOURCE SETTLEMENT (#1103, MVP scope of #1303; advisor decision 1103.1). Contract: this
// header plus the examples table of the #1103 PR. The server file is the only source of a
// source's settlement policy; nothing here stores, edits or exposes it. Persistence through
// the writer, the management UI and the API exposure are cut to #1103's follow-up; no stub
// stands in for them. The answer is a captured local value for eligibility Correction 1, not
// a promise about a provider's refund coverage, and it never sets the settlement gate.
//
// resolve_source_settlement, inside the caller's writer work, read only. Check order, the
// first failing step wins:
//   1. `file` is ServerFileUnresolved                          -> configuration_unavailable
//   2. R2 is not found as kind configuration with exactly file_document and no link
//                                                              -> configuration_unavailable
//   3. origin.provider is not byte-exactly "streamelements"   -> source_not_configured
//   otherwise {providers.streamelements.settlement_policy, policy_ref = R2}.
// origin.source_account is not consulted: every revision holds one StreamElements
// settlement setting.
// No provider other than StreamElements has a setting in revision 1, and none gets a default;
// Twitch answers source_not_configured, and the Twitch caller does not consult this.
// There is no started_configuration_ref check: D11 (server_file_policy_check above) already
// makes application unavailable when the file changed after the first Start.
// The composer (#1306) resolves once per source, in a writer work after retain_server_file
// committed; the file is read once per process, so the answer holds for the process. A
// refusal means no file-policy capture: the composer composes no capture that claims a file
// policy, the input keeps the eligibility zero state (require_settlement_review, empty
// policy_ref), and a completed StreamElements tip stays held (settlement_review_required).
// SqliteWorkFailure and RetentionFailure propagate unchanged.
enum class SourceSettlementRefusal : std::uint8_t {
    configuration_unavailable = 0, // steps 1 and 2
    source_not_configured = 1      // step 3
};
struct SourceSettlementSetting {
    core::SettlementPolicy policy;
    std::string policy_ref; // R2
    bool operator==(const SourceSettlementSetting &) const = default;
};
using SourceSettlementResolution = std::variant<SourceSettlementSetting, SourceSettlementRefusal>;
[[nodiscard]] SourceSettlementResolution
resolve_source_settlement(const SqliteWorkSession &session, const ServerFileResolution &file,
                          const core::ReceiptOrigin &origin);

} // namespace subathon::server
