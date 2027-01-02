// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 (#776) host: part (a)'s state, successor advance (§3.4) and startup step 1, and
// RULES-008 (#1026) part (b): startup steps 2-3 (§6), the §5 unit protocol for first units,
// event passes and release units, the durable read-backs and the 153B capacity retry. Resets,
// replays, cancellations and the Recovery review decisions are part (c) RULES-009 and b2.
#include "modifier_capture_codec.hpp"
#include "rule_chain_host_p.hpp"
#include "rule_intake_p.hpp"
#include "sqlite_internal_receipts.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_receipt_read.hpp"
#include "sqlite_successor_catalog.hpp"
#include "tip_comparison_rates.hpp"
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_receipts.hpp>

#include <QDateTime>
#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/delivery_jobs.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <subathon/server/sqlite_application_plans.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

namespace subathon::server::rule_chain_state {
namespace {
namespace sd = detail;
using host::Captures;
using host::LoadedCapture;
using host::OpenChain;
using store::bytes;

bool rules007_identity(const sd::SuccessorEntry &entry) {
    const auto matches = [&](const sd::SuccessorIdentity &identity) {
        return entry.version == identity.version && entry.id == identity.id &&
               entry.step_sha256_hex == identity.step_sha256_hex;
    };
    return matches(sd::rules007_v25_identity) || matches(sd::rules007_fixture_vn_identity);
}

// The compiled list's RULES-007 step (the production v25 entry, or fixture vN in a rules_007
// fixture build), and whether it is the list's last entry, so its head is current.
struct Rules007Step {
    const MigrationStep *step = nullptr;
    bool last = false;
};
Rules007Step rules007_step() {
    const auto *compiled =
        std::get_if<sd::CompiledSuccessorCatalog>(&sd::compiled_successor_catalog());
    if (!compiled)
        return {};
    const auto entries = sd::sqlite_successor_catalog().entries;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto index = static_cast<qsizetype>(entries[i].version) - 1;
        if (index >= 0 && index < compiled->manifest.steps.size() && rules007_identity(entries[i]))
            return {&compiled->manifest.steps[index], i + 1 == entries.size()};
    }
    return {};
}

// [65] §6 step 1: the verified head must be one of RULES-007, v26, v27, v28, v29, v30, v31, v32,
// v33, v34, v35, v36, v37, v38, a release of format 2 and match the last entry in the successor
// list. Each later step adds its own exact witness.
bool current_head(const SqliteWorkSession &session) {
    if (sd::CatalogWriterAccess::verified_rules007(session))
        return rules007_step().last;
    const sd::SuccessorIdentity *head = nullptr;
    if (const auto *release = sd::CatalogWriterAccess::verified_release(session))
        head = release;
    else if (sd::CatalogWriterAccess::verified_v26(session))
        head = &sd::acct012_v26_identity;
    else if (sd::CatalogWriterAccess::verified_v27(session))
        head = &sd::access001a_v27_identity;
    else if (sd::CatalogWriterAccess::verified_v28(session))
        head = &sd::api882_v28_identity;
    else if (sd::CatalogWriterAccess::verified_v29(session))
        head = &sd::twitch963_v29_identity;
    else if (sd::CatalogWriterAccess::verified_v30(session))
        head = &sd::rule_intake_v30_identity;
    else if (sd::CatalogWriterAccess::verified_v31(session))
        head = &sd::overlay_v31_identity;
    else if (sd::CatalogWriterAccess::verified_v32(session))
        head = &sd::scene_v32_identity;
    else if (sd::CatalogWriterAccess::verified_v33(session))
        head = &sd::history_v33_identity;
    else if (sd::CatalogWriterAccess::verified_v34(session))
        head = &sd::rate_state_v34_identity;
    else if (sd::CatalogWriterAccess::verified_v35(session))
        head = &sd::setup_sections_v35_identity;
    else if (sd::CatalogWriterAccess::verified_v36(session))
        head = &sd::restore_review_v36_identity;
    else if (sd::CatalogWriterAccess::verified_v37(session))
        head = &sd::timer_adjustments_v37_identity;
    else if (sd::CatalogWriterAccess::verified_v38(session))
        head = &sd::scene_publications_v38_identity;
    else
        return false;
    const auto entries = sd::sqlite_successor_catalog().entries;
    return !entries.empty() && entries.back().version == head->version &&
           entries.back().id == head->id && entries.back().step_sha256_hex == head->step_sha256_hex;
}

// A refusal raised inside a unit transaction: the work rolls back and the unit closes with
// kind 0 (§5 step 2), with `reason` as its outcome.
struct UnitRefusal {
    ChainRefusal reason;
};
[[noreturn]] void refuse(ChainRefusal reason) { throw UnitRefusal{reason}; }

// ---- Reading one chain into the core (§6 selection, §4 Reads). ----

std::shared_ptr<LoadedCapture> decode_capture(const store::StoredCapture &row,
                                              const QByteArray &configuration) {
    auto capture = std::make_shared<LoadedCapture>();
    capture->configuration =
        std::make_shared<const core::RuleConfiguration>(decode_rule_configuration(configuration));
    capture->configuration_ref = row.configuration_ref;
    if (capture->configuration->data().configuration_ref != row.configuration_ref)
        throw codec::ChainDocumentFailure();
    capture->document = codec::decode_capture(row.document);
    capture->stored = true;
    return capture;
}

// A stored pass, decoded only under the format that names its codec: RCP1 is format 0
// (codec::pass_format); any other format is unreadable history, whatever its bytes (§3.1, C5,
// V1026b1-5).
codec::PassDocument decode_stored_pass(const store::StoredUnit &unit) {
    if (unit.pass_format != codec::pass_format)
        throw codec::ChainDocumentFailure();
    return codec::decode_pass(*unit.pass_document);
}

struct Selected {
    chain::ModeledHistory history;
    std::shared_ptr<Captures> captures;
};

// Rows that contradict each other or miss one that they name, which no foreign key prevents: no
// event, a gap in the ordinals, a milestone child without its occurrence row, a unit without its
// receipt row, or an attempt that both committed and closed. Such a chain is unreadable history:
// never complete and never run.
bool damaged(const store::StoredChain &stored) {
    for (std::size_t i = 0; i < stored.events.size(); ++i) {
        const auto &event = stored.events[i].event;
        if (event.ordinal != i)
            return true;
        const auto *cause = event.binding.cause
                                ? std::get_if<chain::MilestoneOccurrence>(&*event.binding.cause)
                                : nullptr;
        if (cause && std::ranges::none_of(stored.occurrences, [&](const auto &o) {
                return o.source_unit == cause->source && o.occurrence == cause->occurrence;
            }))
            return true;
    }
    return stored.events.empty() || std::ranges::any_of(stored.units, [&](const auto &u) {
               return !u.receipt_stored || std::ranges::any_of(stored.closures, [&](const auto &c) {
                   return c.unit == u.unit;
               });
           });
}

bool has_money(const codec::CaptureDocument &root, const core::ReceiptMoney &original) {
    return std::ranges::any_of(root.facts, [&](const auto &fact) {
        const auto *money = std::get_if<core::RuleMoney>(&fact);
        return money && money->value == original;
    });
}

// Whether this exact value resolves the root's original money with the root's own rates.
bool values_root(const codec::CaptureDocument &root,
                 const core::ExactRetainedValuationData &exact) {
    const auto *basis = std::get_if<core::SnapshotValuationBasis>(&exact.basis);
    return basis && root.arrival_rates &&
           basis->snapshot.data().snapshot_ref == exact.resolution_ref &&
           has_money(root, exact.original_money) &&
           core::encode_valuation_snapshot(basis->snapshot).document ==
               core::encode_valuation_snapshot(*root.arrival_rates).document;
}

// #1967: what a value entered by hand says to the rules of this event: its original money in one
// other currency. Empty for any other basis.
std::optional<core::RuleExplicitValuation>
entered_value(const core::ExactRetainedValuationData &exact, const std::string &event) {
    if (!std::holds_alternative<core::ManualValuationBasis>(exact.basis))
        return {};
    return core::RuleExplicitValuation{exact.resolution_ref,
                                       event,
                                       {core::RuleMoneyField::source_amount, exact.original_money},
                                       exact.comparison_currency,
                                       exact.effective_numerator,
                                       exact.effective_denominator};
}
bool same(const core::RuleExplicitValuation &a, const core::RuleExplicitValuation &b) {
    return a.resolution_ref == b.resolution_ref && a.event_ref == b.event_ref &&
           a.original.field == b.original.field && a.original.value == b.original.value &&
           a.comparison_currency == b.comparison_currency && a.numerator == b.numerator &&
           a.denominator == b.denominator;
}

// The stored chain as the core's ModeledHistory. Every document is bounded before any is
// decoded (resource_limit); a missing row, a gap or a document that does not decode is
// history_unavailable (C5, C16, A1).
std::variant<Selected, ChainRefusal> select_chain(const store::StoredChain &stored,
                                                  const ChainStoreLimits &limits) {
    if (!stored.root || damaged(stored))
        return ChainRefusal::history_unavailable;
    for (const auto &[ref, document] : stored.configurations)
        if (std::size_t(document.size()) > limits.configuration_bytes)
            return ChainRefusal::resource_limit;
    for (const auto &[ref, capture] : stored.captures)
        if (std::size_t(capture.document.size()) > limits.capture_bytes)
            return ChainRefusal::resource_limit;
    for (const auto &unit : stored.units)
        if (unit.pass_document && std::size_t(unit.pass_document->size()) > limits.pass_bytes)
            return ChainRefusal::resource_limit;

    Selected out;
    out.captures = std::make_shared<Captures>();
    auto &history = out.history;
    try {
        for (const auto &stored_event : stored.events) {
            const auto &ref = stored_event.event.binding.capture;
            if (out.captures->contains(ref))
                continue;
            const auto row = stored.captures.find(ref);
            if (row == stored.captures.end())
                return ChainRefusal::history_unavailable;
            const auto configuration = stored.configurations.find(row->second.configuration_ref);
            if (configuration == stored.configurations.end())
                return ChainRefusal::history_unavailable;
            (*out.captures)[ref] = decode_capture(row->second, configuration->second);
        }
        const auto &root_event = stored.events.front().event;
        for (const auto &[ref, capture] : *out.captures)
            if ((capture->document.arrival_rates || capture->document.by_hand) &&
                ref != root_event.binding.capture)
                return ChainRefusal::history_unavailable; // Only the root has rates (#1577).
        auto &loaded_root = *out.captures->at(root_event.binding.capture);
        const auto &root = loaded_root.document;
        if (root.by_hand) { // #1967: the plan of the first credit has the value, and only it.
            const auto *credit =
                stored.credit ? std::get_if<store::StoredCredit>(&*stored.credit) : nullptr;
            if (!credit)
                return ChainRefusal::history_unavailable;
            const auto exact = decode_retained_exact_valuation(credit->value);
            const auto &value = exact.data();
            loaded_root.by_hand = entered_value(value, root_event.binding.event);
            if (!loaded_root.by_hand || !has_money(root, value.original_money) ||
                credit->money != value.original_money ||
                credit->resolution != value.resolution_ref ||
                value.resolution_ref != rule_intake::manual(stored.events.front().receipt))
                return ChainRefusal::history_unavailable;
        }
        if (root.arrival_rates) { // They stay those of the plan of the first credit (#1962).
            if (!stored.credit)
                return ChainRefusal::history_unavailable;
            if (const auto *kept = std::get_if<store::StoredComparison>(&*stored.credit)) {
                // #1957: the same original money, and the whole context under its own key.
                if (!has_money(root, kept->money) ||
                    kept->key != sd::comparison_key(kept->document) ||
                    kept->document != core::encode_valuation_snapshot(*root.arrival_rates).document)
                    return ChainRefusal::history_unavailable;
            } else {
                // The cells of that plan say the same (#1971). Its snapshot is named as its
                // resolution.
                const auto &credit = std::get<store::StoredCredit>(*stored.credit);
                const auto exact = decode_retained_exact_valuation(credit.value);
                const auto &value = exact.data();
                if (!values_root(root, value) || credit.money != value.original_money ||
                    credit.resolution != value.resolution_ref ||
                    credit.snapshot != value.resolution_ref)
                    return ChainRefusal::history_unavailable;
            }
        }
        history.root = {root_event.binding, stored.root->normalized_occurrence};
        history.admission = stored.root->admission;
        history.admitted_profile = stored.root->profile;
        for (const auto &event : stored.events)
            history.events.push_back(event.event);
        const auto limits_of_root =
            (*out.captures)[root_event.binding.capture]->configuration->data().generation;
        std::optional<chain::Cutoff> cutoff;
        if (stored.cutoff) {
            const auto last = std::ranges::find_if(stored.events, [&](const auto &e) {
                return e.event.binding.event == stored.cutoff->last_event;
            });
            if (last == stored.events.end() || stored.cutoff->reason > 2)
                return ChainRefusal::history_unavailable;
            cutoff =
                chain::Cutoff{stored.key, root_event.binding.capture, last->event, limits_of_root,
                              static_cast<chain::CutoffReason>(stored.cutoff->reason)};
        }
        history.cutoff = cutoff;
        for (const auto &unit : stored.units) {
            chain::Publication publication;
            publication.identity = {unit.unit, stored.key, unit.anchor, unit.purpose};
            if (unit.pass_document) {
                auto document = decode_stored_pass(unit);
                publication.pass = std::move(document.pass);
                for (const auto &suppression : document.suppressions) {
                    if (!suppression.policy_exceeds_profile && !cutoff)
                        return ChainRefusal::history_unavailable;
                    publication.named_suppressions.push_back(
                        {suppression.action,
                         suppression.policy_exceeds_profile
                             ? chain::GenerationStop{chain::RetainedPolicyExceedsProfile{}}
                             : chain::GenerationStop{*cutoff}});
                }
            }
            for (const auto &event : stored.events)
                if (event.event.ordinal > 0 && event.unit == unit.unit)
                    publication.children.push_back(event.event);
            for (const auto &row : stored.occurrences) {
                if (row.unit != unit.unit)
                    continue;
                chain::OccurrenceDisposition record{
                    {row.source_unit, row.occurrence, row.ordinal}, row.parent, chain::Skipped{}};
                const auto binding = [&]() -> std::optional<chain::EventBinding> {
                    if (!row.capture)
                        return std::nullopt;
                    return chain::EventBinding{
                        stored.key, host::release_event_ref(row.source_unit, row.occurrence),
                        row.parent, *row.capture, record.occurrence};
                };
                if (row.disposition == 0) {
                    const auto event = std::ranges::find_if(stored.events, [&](const auto &e) {
                        return row.event && e.event.binding.event == *row.event;
                    });
                    if (event == stored.events.end())
                        return ChainRefusal::history_unavailable;
                    record.disposition = event->event;
                } else if (row.disposition == 2 || row.disposition == 3) {
                    if (row.disposition == 2 && !cutoff)
                        return ChainRefusal::history_unavailable;
                    record.disposition = chain::GenerationSuppressed{
                        row.disposition == 2
                            ? chain::GenerationStop{*cutoff}
                            : chain::GenerationStop{chain::RetainedPolicyExceedsProfile{}}};
                    record.suppressed_binding = binding();
                }
                publication.occurrences.push_back(std::move(record));
            }
            if (stored.cutoff && stored.cutoff->unit == unit.unit)
                publication.cutoff = cutoff;
            history.publications.push_back(std::move(publication));
        }
        for (const auto &attempt : stored.attempts) {
            const auto finished =
                std::ranges::any_of(stored.units,
                                    [&](const auto &u) { return u.unit == attempt.unit; }) ||
                std::ranges::any_of(stored.closures,
                                    [&](const auto &c) { return c.unit == attempt.unit; });
            if (!finished)
                history.blocked =
                    chain::BlockedUnit{{attempt.unit, stored.key, attempt.anchor, attempt.purpose},
                                       chain::BlockReason::unresolved};
        }
    } catch (const std::exception &) {
        return ChainRefusal::history_unavailable;
    }
    return out;
}

// An attempt with neither its unit nor a closure row: uncertain, never rolled back (§6).
bool has_open_attempt(const store::StoredChain &stored) {
    return std::ranges::any_of(stored.attempts, [&](const auto &attempt) {
        return std::ranges::none_of(stored.units,
                                    [&](const auto &u) { return u.unit == attempt.unit; }) &&
               std::ranges::none_of(stored.closures,
                                    [&](const auto &c) { return c.unit == attempt.unit; });
    });
}

// The first attempt with neither its unit nor a closure, if any.
std::optional<store::StoredAttempt> open_attempt_of(const store::StoredChain &stored) {
    for (const auto &attempt : stored.attempts)
        if (std::ranges::none_of(stored.units,
                                 [&](const auto &u) { return u.unit == attempt.unit; }) &&
            std::ranges::none_of(stored.closures,
                                 [&](const auto &c) { return c.unit == attempt.unit; }))
            return attempt;
    return std::nullopt;
}

// The chain's admitted events with neither a pass unit nor a cancellation, by ordinal (§6
// step 2: the pending work Recovery review lists).
std::vector<std::string> pending_events(const store::StoredChain &stored) {
    std::vector<std::string> out;
    for (const auto &event : stored.events) {
        const auto &ref = event.event.binding.event;
        if (std::ranges::none_of(stored.units,
                                 [&](const auto &u) {
                                     return u.purpose == chain::UnitPurpose::event_pass &&
                                            u.anchor == ref;
                                 }) &&
            std::ranges::none_of(stored.cancellations,
                                 [&](const auto &c) { return c.event == ref; }))
            out.push_back(ref);
    }
    return out;
}

// [75]: a first unit without a roots row whose automatic attempts stopped: its receipt and its
// last attempt's unit, the name Recovery review lists it by.
std::optional<std::pair<core::ReceiptId, std::string>>
stopped_first_unit(const host::HostState &st, const store::StoredChain &stored) {
    for (auto attempt = stored.attempts.rbegin(); attempt != stored.attempts.rend(); ++attempt)
        if (attempt->receipt && st.conflicted_receipts.contains(attempt->receipt->value))
            return std::pair{*attempt->receipt, attempt->unit};
    return std::nullopt;
}

// The groups each committed event-pass unit staged, by unit ref, read from the group owner by
// the unit's operation (1026.12 Q1026-GRP). An owner that cannot answer for any unit leaves the
// chain's groups unknown (nullopt): such a chain is not terminal, and it is blocked
// (group_work below, [84]).
using StagedGroupsByUnit = std::map<std::string, std::vector<StagedGroup>>;
std::optional<StagedGroupsByUnit> staged_groups(MilestonePort &owner, const SqliteWorkSession &s,
                                                const store::StoredChain &stored) {
    std::map<std::string, std::vector<StagedGroup>> out;
    for (const auto &unit : stored.units) {
        if (unit.purpose != chain::UnitPurpose::event_pass)
            continue;
        auto groups = owner.staged(s, unit.operation_scope, unit.operation_ref);
        if (!groups)
            return std::nullopt;
        out[unit.unit] = std::move(*groups);
    }
    return out;
}

// [84] (1026.28): the one rule for "the group owner blocks this chain's next work". next_work()
// reads a chain's staged groups before anything else it may run (§6 restart order: released or
// skipped groups, then pending event passes), so a typed nullopt holds the chain, whether or not
// its terminality is otherwise decided. next_work() takes its groups from here, and chain_item()
// lists groups_unavailable exactly when this answers nullopt and no higher hold reason applies.
std::optional<std::map<std::string, std::vector<StagedGroup>>>
group_work(MilestonePort &owner, const SqliteWorkSession &s, const store::StoredChain &stored) {
    return staged_groups(owner, s, stored);
}

// An `_ends` kind 0 row: the chain is terminal from its own rows, with no port read.
bool ended(const store::StoredChain &stored) {
    return std::ranges::any_of(stored.ends, [](const auto &end) { return end.kind == 0; });
}

// §6 step 3 from rows (R1026T-1): terminal with an `_ends` kind 0 row, or when every event has
// its pass unit or a cancellation, no attempt is open and every group of its source units has
// an occurrence row. Unknown groups and damaged rows are not terminal. The group owner is read
// last, and only for a chain that is not stopped (memory_stop(), V1026b2-17). `staged` gives the
// owner's answer: next_work() has read it already, the overload below asks.
template <class Staged> bool terminal(const store::StoredChain &stored, Staged staged) {
    if (ended(stored))
        return true;
    if (!stored.root || has_open_attempt(stored) || damaged(stored))
        return false;
    for (const auto &event : stored.events) {
        const auto passed = std::ranges::any_of(stored.units, [&](const auto &u) {
            return u.purpose == chain::UnitPurpose::event_pass &&
                   u.anchor == event.event.binding.event;
        });
        const auto cancelled = std::ranges::any_of(stored.cancellations, [&](const auto &c) {
            return c.event == event.event.binding.event;
        });
        if (!passed && !cancelled)
            return false;
    }
    const auto &groups = staged();
    if (!groups)
        return false;
    for (const auto &[unit, list] : *groups)
        for (const auto &group : list)
            if (std::ranges::none_of(stored.occurrences, [&](const auto &o) {
                    return o.source_unit == unit && o.occurrence == group.occurrence_ref;
                }))
                return false;
    return true;
}
bool terminal(MilestonePort &owner, const SqliteWorkSession &s, const store::StoredChain &stored) {
    return terminal(stored, [&] { return staged_groups(owner, s, stored); });
}

// The rooted chains that start() and review() read (#1622): every chain that its rows and the group
// owner do not prove terminal, so the cost does not grow with the completed ones. Each of them
// still gets terminal() from its full rows. A chain stopped in memory is among them: its stopped
// work left an event without a pass or a group without an occurrence row.
std::vector<std::string> unfinished(host::HostState &st, const SqliteWorkSession &s) {
    return store::unfinished_roots(s, st.installation,
                                   st.ports.milestones.uncertified_roots(s, st.installation));
}

// ---- Bound requests: the catalog of permission-rules-v1 (rule_action_authority.hpp, #1113). ----

core::PermissionRational rational(const std::string &decimal) {
    const auto value = core::parse_decimal(decimal).value();
    return {boost::multiprecision::numerator(value).str(),
            boost::multiprecision::denominator(value).str()};
}

core::RuleActionBinding bind(const core::RuleActionPayload &payload) {
    using core::PermissionRequest;
    const auto bound = [&](PermissionRequest request) {
        return core::RuleBoundAction{std::move(request), payload};
    };
    if (const auto *delta = std::get_if<core::RuleDeltaAction>(&payload)) {
        const auto *fixed = std::get_if<core::RuleFixedDelta>(&delta->delta);
        if (!fixed)
            return core::RuleActionRefusal::unresolved_input;
        // One operation per unit, since a quantity slot has one unit [D2]. A calculation stays
        // unresolved_input above and is never bound with an Any amount [D3, #1322].
        const std::string unit = delta->unit == core::RuleDeltaUnit::milliseconds   ? "milliseconds"
                                 : delta->unit == core::RuleDeltaUnit::micro_points ? "micro_points"
                                                                                    : "whole_count";
        return bound({"rule.delta." + unit,
                      {{"target", delta->target_ref}},
                      {{"amount", unit, rational(fixed->original_decimal)}}});
    }
    if (const auto *activate = std::get_if<core::RuleActivateModifier>(&payload))
        return bound(
            {"rule.modifier.activate", {{"definition", activate->definition_version_ref}}, {}});
    if (const auto *extend = std::get_if<core::RuleExtendModifier>(&payload))
        return bound({"rule.modifier.extend",
                      {{"modifier", extend->modifier_ref}},
                      {{"duration", "milliseconds", {std::to_string(extend->duration_ms), "1"}}}});
    if (const auto *terminate = std::get_if<core::RuleTerminateModifier>(&payload))
        return bound({"rule.modifier.terminate", {{"modifier", terminate->modifier_ref}}, {}});
    if (const auto *chat = std::get_if<core::RuleChatAction>(&payload)) {
        if (chat->sender == core::RuleChatSender::configured_default) // [D3, #1322]
            return core::RuleActionRefusal::unresolved_input;
        return bound(
            {"rule.chat",
             {{"route", chat->route_ref},
              {"sender", chat->sender == core::RuleChatSender::bot ? "bot" : "broadcaster"}},
             {}});
    }
    if (const auto *announcement = std::get_if<core::RuleAnnouncement>(&payload))
        return bound(
            {"rule.announcement", {{"presentation", announcement->presentation_version_ref}}, {}});
    if (const auto *animation = std::get_if<core::RuleAnimation>(&payload))
        return bound({"rule.animation", {{"animation", animation->animation_version_ref}}, {}});
    if (const auto *timer = std::get_if<core::RuleTimerControl>(&payload))
        return bound({"rule.timer",
                      {{"timer", timer->timer_ref}, {"command", timer->command_version_ref}},
                      {}});
    if (const auto *named = std::get_if<core::RuleNamedEvent>(&payload))
        return bound({"rule.emit", {{"name", named->event_name}}, {}});
    const auto &connector = std::get<core::RuleConnectorAction>(payload);
    return bound(
        {"rule.connector",
         {{"connection", connector.connection_ref}, {"operation", connector.operation_ref}},
         {}});
}

// ---- Rows written inside a unit (§5 step 3). ----

std::int64_t now_ms() { return QDateTime::currentMSecsSinceEpoch(); }

void write_configuration(const SqliteWorkSession &s, const std::string &installation,
                         const LoadedCapture &capture) {
    const auto document = encode_rule_configuration(*capture.configuration);
    (void)s.execute({"INSERT INTO main.subathon_rule_chain_configurations(installation_ref,"
                     "configuration_ref,document) VALUES(?,?,?) ON CONFLICT DO NOTHING",
                     {bytes(installation), bytes(capture.configuration_ref), document}});
    const auto stored = s.execute({"SELECT document FROM main.subathon_rule_chain_configurations "
                                   "WHERE installation_ref=? AND configuration_ref=?",
                                   {bytes(installation), bytes(capture.configuration_ref)}});
    if (stored.size() != 1 || stored.front()[0].toByteArray() != document)
        refuse(ChainRefusal::conflict); // The same ref holds other bytes (§3).
}

void write_capture(const SqliteWorkSession &s, const ChainStoreLimits &limits,
                   const chain::ChainKey &key, const std::string &ref, LoadedCapture &capture) {
    if (capture.stored)
        return;
    write_configuration(s, key.installation, capture);
    const auto document = codec::encode_capture(capture.document);
    if (std::size_t(document.size()) > limits.capture_bytes)
        refuse(ChainRefusal::resource_limit); // C16, A1.
    (void)s.execute({"INSERT INTO main.subathon_rule_chain_captures(installation_ref,root_ref,"
                     "capture_ref,configuration_ref,document) VALUES(?,?,?,?,?)",
                     {bytes(key.installation), bytes(key.root), bytes(ref),
                      bytes(capture.configuration_ref), document}});
    capture.stored = true;
}

// The retained RCF1 configuration in force (#944, under its configuration_ref) and this
// receipt's own MCA1 arrival-context record, which the internal receipt's arrival references
// (§3.3 Context). The child's modifier list stays in its capture document: an MCA1 without a
// cut carries none.
core::ReceiptArrival retained_arrival(const SqliteWorkSession &s,
                                      const core::ReceiptIdentity &identity,
                                      const IssuedModifierEvent &issued,
                                      const LoadedCapture &capture) {
    const SqliteRetainedContextStore retained(s);
    const auto configuration =
        retained.retain({{RetainedKind::configuration, capture.configuration_ref},
                         encode_rule_configuration(*capture.configuration),
                         std::nullopt});
    if (configuration != RetainDisposition::inserted &&
        configuration != RetainDisposition::already_present)
        refuse(ChainRefusal::conflict);
    const core::ReceiptArrival arrival{
        now_ms(), "", capture.configuration_ref,
        "rule-chain.context:" +
            keys::internal_receipt("rule-chain.context", issued.root_ref, issued.event_ref)};
    // Q1026-CTX (1026.12): a new MCA1 arrival-context record through the shipped encoder, from
    // what the host holds: the receipt identity and arrival and the issued event. The cut, the
    // decision, the original and the successor are absent, never defaulted.
    std::optional<RetainedDocument> context;
    try {
        core::ModifierStackLimits limits{262144, 262144, 65536}; // modifier_capture.cpp:401
        context = modifier_capture_detail::encode(identity, arrival, issued, nullptr, nullptr,
                                                  nullptr, nullptr, limits);
    } catch (...) {
        refuse(ChainRefusal::conflict);
    }
    const auto disposition = retained.retain(*context);
    if (disposition != RetainDisposition::inserted &&
        disposition != RetainDisposition::already_present)
        refuse(ChainRefusal::conflict);
    return arrival;
}

// [52]: the internal receipt of a child event (`child` is its event ref, `parent` its parent) or
// of a release unit (`child` is the unit ref, `parent` its anchor). A digest already stored is
// bound to another tuple (rows roll back with their unit), so it is a typed conflict (C36).
core::ReceiptId internal_receipt(const SqliteWorkSession &s, const chain::ChainKey &key,
                                 std::string_view ns, const std::string &child,
                                 const std::optional<std::string> &parent,
                                 const LoadedCapture &capture) {
    const core::ReceiptIdentity identity{
        {std::string(reserved_internal_provider), key.installation},
        std::string(ns),
        keys::internal_receipt(ns, key.root, child)};
    const auto written =
        write_internal_receipt(s, identity, {std::string(ns), 1, {}, {}, {}, {}, {}, {}},
                               retained_arrival(s, identity, {child, key.root, parent}, capture));
    if (written.status != InternalReceiptStatus::created)
        refuse(ChainRefusal::conflict);
    return written.id;
}

void write_event(const SqliteWorkSession &s, const chain::AdmittedEvent &event,
                 const std::string &unit, core::ReceiptId receipt) {
    const QVariant none(QMetaType::fromType<QByteArray>());
    const QVariant no_int(QMetaType::fromType<qint64>());
    const auto &b = event.binding;
    const auto *named = b.cause ? std::get_if<chain::NamedAction>(&*b.cause) : nullptr;
    const auto *milestone = b.cause ? std::get_if<chain::MilestoneOccurrence>(&*b.cause) : nullptr;
    (void)s.execute(
        {"INSERT INTO main.subathon_rule_chain_events(installation_ref,root_ref,event_ref,ordinal,"
         "depth,parent_ref,capture_ref,unit_ref,cause_kind,rule_ref,rule_version,action_ref,"
         "action_version,position,source_unit_ref,occurrence_ref,occurrence_ordinal,receipt_id) "
         "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
         {bytes(b.chain.installation), bytes(b.chain.root), bytes(b.event), qint64(event.ordinal),
          qint64(event.depth), b.parent ? QVariant(bytes(*b.parent)) : none, bytes(b.capture),
          bytes(unit),
          named       ? QVariant(qint64(0))
          : milestone ? QVariant(qint64(1))
                      : no_int,
          named ? QVariant(bytes(named->key.rule_ref)) : none,
          named ? QVariant(bytes(named->key.rule_version)) : none,
          named ? QVariant(bytes(named->key.action_ref)) : none,
          named ? QVariant(bytes(named->key.action_version)) : none,
          named ? QVariant(qint64(named->key.position)) : no_int,
          milestone ? QVariant(bytes(milestone->source)) : none,
          milestone ? QVariant(bytes(milestone->occurrence)) : none,
          milestone ? QVariant(qint64(milestone->ordinal)) : no_int,
          encode_receipt_uint64(receipt.value)}});
}

// #1336: the owner cannot give the unit's cut (UnitEffects::hold). The unit work catches it and
// rolls the unit back as an owner numeric_hold (advisor 1121.2).
struct OwnerHold {};

// The custody of a contribution that an operation ends: its phase before, and the root capture that
// the pass used. `child` is only the plan revision that a reviewed rate resolution confirmed.
struct Handover {
    int phase;
    const codec::CaptureDocument &root;
    const core::CapturedPlanRevision *child{};
};

// #1577: whether the root was compared with the rates that value its contribution. Only a
// valuation with a snapshot has them. It must also be the resolution of the original money.
// #1957: an identity valuation that needs frozen rates has exactly those in the root.
// #1967: a value entered by hand has a root that says so, and no other value has one.
bool same_rates(const codec::CaptureDocument &root, const core::PlanCapture &plan,
                const core::ContributionState &state) {
    if (sd::comparison_required(plan.valuation, state.conditions))
        return root.arrival_rates && sd::comparison_identity(plan.valuation, state.conditions) &&
               plan.event.facts.money == plan.valuation.historical->original_money &&
               has_money(root, plan.valuation.historical->original_money) &&
               plan.valuation.historical->snapshot_ref ==
                   sd::comparison_key(
                       core::encode_valuation_snapshot(*root.arrival_rates).document);
    const auto *exact = plan.valuation.exact ? &plan.valuation.exact->data() : nullptr;
    const auto *basis = exact ? std::get_if<core::SnapshotValuationBasis>(&exact->basis) : nullptr;
    const bool manual = exact && std::holds_alternative<core::ManualValuationBasis>(exact->basis);
    if (manual != root.by_hand)
        return false;
    if (!manual && (!basis || !root.arrival_rates))
        return !basis && !root.arrival_rates;
    const auto &value = state.conditions.valuation;
    return plan.valuation.state == core::PlanValuationState::resolved && !value.missing_rate &&
           plan.event.facts.money == exact->original_money &&
           value.original_money == exact->original_money &&
           value.resolution_ref == exact->resolution_ref &&
           (manual ? !root.arrival_rates && has_money(root, exact->original_money)
                   : values_root(root, *exact));
}

// #1577: whether the plan has the whole value that the receipt froze: the pair, the rate, the
// money, the resolution and the rates or their key. It does not read the rates in force.
// #1977: an identity value must also follow from the conditions of that receipt.
bool same_value(const SqliteWorkSession &s, const chain::ChainKey &key,
                const core::PlanCapture &plan) {
    const auto rows =
        s.execute({"SELECT e.provenance FROM main.subathon_rule_intake r "
                   "JOIN main.subathon_intake_entries e "
                   "USING(receipt_id,attempt_ordinal,installation,contribution_id) "
                   "WHERE r.receipt_id=? AND r.installation=?",
                   {encode_receipt_uint64(plan.event.receipt_id.value), bytes(key.installation)}});
    if (rows.size() != 1)
        return false;
    const auto kept = connector_intake::owner::load_capture(s, rows.front()[0].toByteArray(),
                                                            &plan.event.facts, &plan.event.arrival);
    return kept && kept->support.valuation == plan.valuation &&
           (!kept->support.valuation.historical ||
            sd::comparison_identity(kept->support.valuation, kept->support.conditions));
}

// #1576: the stored revision 2 is exactly the confirmed one, and that is revision 1 with a value,
// its state and an audit. The contribution has the same value. Gives revision 1.
core::PlanCapture confirmed(const SqliteWorkSession &s, core::ReceiptId receipt,
                            const core::CapturedPlanRevision &child,
                            const ApplicationBundleInputs &inputs) {
    const auto first = SqliteApplicationPlanStore(s).find_revision(rule_intake::plan(receipt), 1);
    if (!first || !child.override_decision || inputs.selected_plan != child ||
        rule_intake::valued(first->revision, child.captured.valuation, *child.override_decision) !=
            child ||
        inputs.current_contribution->contribution.state.conditions.valuation !=
            child.captured.contribution_state.conditions.valuation)
        refuse(ChainRefusal::conflict);
    return first->revision.captured;
}

// Only the first pass from the durable intake owns a contribution. Read the
// current dimensions and the original valuation in this same unit transaction.
// The valuation of every tip must also be the one of its receipt. The root decides that it is a
// tip, because the plan can be what is damaged (#1957).
void bind_contribution(const SqliteWorkSession &s, const chain::ChainKey &key,
                       core::PlanCapture &capture, const Handover &handover) {
    const auto receipt = capture.event.receipt_id;
    const auto rows =
        s.execute({"SELECT contribution_id FROM main.subathon_rule_intake WHERE installation=? "
                   "AND receipt_id=? AND phase=? AND capture_ref=?",
                   {bytes(key.installation), encode_receipt_uint64(receipt.value), handover.phase,
                    bytes(rule_intake::context(receipt))}});
    // Only a confirmed revision 2 can have a value entered by hand (#1967).
    if (key.root != rule_intake::root(receipt) || rows.size() != 1 ||
        (handover.root.by_hand && !handover.child))
        refuse(ChainRefusal::conflict);
    const auto cid = decode_contribution_id(rows.front()[0].toByteArray());
    const SqliteApplicationBundleStore bundles(s);
    const auto selected =
        bundles.read_inputs({rule_intake::plan(receipt), handover.child ? 2U : 1U},
                            ApplicationSubjectKind::contribution);
    if (!selected.inputs || !selected.inputs->current_contribution)
        refuse(ChainRefusal::unavailable);
    const auto &record = selected.inputs->current_contribution->contribution;
    const auto &plan = selected.inputs->selected_plan.captured;
    std::optional<core::PlanCapture> held;
    if (handover.child)
        held = confirmed(s, receipt, *handover.child, *selected.inputs);
    if (record.id != cid || record.original_receipt_id != receipt ||
        plan.event.receipt_id != receipt || plan.event.contribution_id != cid ||
        plan.event.identity != capture.event.identity || plan.event.facts != capture.event.facts ||
        plan.event.arrival != capture.event.arrival ||
        !same_rates(handover.root, plan, record.state) ||
        (handover.root.kind == core::RuleTriggerKind::payment_received &&
         !same_value(s, key, held ? *held : plan)) ||
        bundles.lookup_original_claim({ApplicationSubjectKind::contribution, receipt, cid}))
        refuse(ChainRefusal::conflict);
    if (!core::assess_contribution_eligibility(record.state).blockers.empty())
        throw OwnerHold{};
    capture.event.contribution_id = cid;
    capture.contribution_state = record.state;
    capture.valuation = plan.valuation;
}

// Route (a), 1026.3 Q2: the unit's operation through the shipped plan and bundle owners; it
// advances the application head to a new state token. Without a cut (the owner's default
// unit_effects) the operation carries no effect and the head. #1121, #1336: with a cut
// (base_token set, rule_chain_state.hpp UnitEffects) it carries the owner's requests, possibly
// none, in its plan and the owner's effects, cut and after state in its bundle, written by the
// same plan and bundle owners; a head that moved since the owner read it is a conflict, and an
// owner hold throws OwnerHold. The cutoff unit's operation carries the notice job ([63]), read
// back through SqliteDeliveryJobStore::lookup.
// `handover` is the custody that this operation moves to phase 4: from 2 for a live contribution,
// from 3 for an accepted one (#1619). Empty without a contribution.
void write_operation(const SqliteWorkSession &s, ActionOwner &owner, const chain::ChainKey &key,
                     const std::string &unit, const chain::EventBinding &anchor,
                     core::ReceiptId receipt, const std::optional<chain::Cutoff> &cutoff,
                     std::optional<Handover> handover) {
    const auto operation = keys::operation(key.root, unit);
    const auto record = read_receipt(s, receipt);
    if (!record)
        refuse(ChainRefusal::unavailable);
    auto folded = owner.unit_effects(s);
    if (folded.hold)
        throw OwnerHold{};
    const bool fold = !folded.base_token.empty();
    const auto plan_ref = "rule-chain.plan:" + operation;
    core::CapturedPlanRevision revision;
    revision.revision = 1;
    revision.captured.event = {anchor.event,
                               anchor.parent,
                               key.root,
                               receipt,
                               record->identity,
                               record->original_facts,
                               record->original_arrival,
                               std::nullopt};
    revision.captured.valuation = {core::PlanValuationState::not_applicable, std::nullopt,
                                   std::nullopt};
    if (handover)
        bind_contribution(s, key, revision.captured, *handover);
    if (fold)
        revision.captured.requested_effects = folded.requests;
    if (SqliteApplicationPlanStore(s).retain_initial(plan_ref, revision) !=
        SqlitePlanInitialDisposition::inserted)
        refuse(ChainRefusal::conflict);
    const auto head = SqliteApplicationBundleStore(s).read_state();
    if (!head)
        refuse(ChainRefusal::unavailable);
    if (fold && folded.base_token != head->token)
        refuse(ChainRefusal::conflict);
    auto after = fold ? std::move(folded.after) : *head;
    after.token = "rule-chain.state:" + operation;
    PreparedApplicationBundle bundle;
    bundle.intent = {{key.installation, operation},
                     ApplicationOperationKind::original,
                     ApplicationSubjectKind::receipt,
                     receipt,
                     std::nullopt,
                     {plan_ref, 1},
                     head->token,
                     std::nullopt,
                     {"rule-chain.unit.v1", QByteArray("", 0)},
                     std::nullopt};
    if (handover) {
        bundle.intent.subject_kind = ApplicationSubjectKind::contribution;
        bundle.intent.contribution_id = revision.captured.event.contribution_id;
        bundle.intent.expected_contribution_state = revision.captured.contribution_state;
    }
    bundle.advanced_before = fold ? std::move(folded.advanced_before) : *head;
    // l.575: an empty explanation reuses the head (the bundle stage checks same_state); an
    // advanced cut is staged under its own token, deterministic per operation.
    if (fold)
        bundle.advanced_before.token =
            folded.advance_explanation.empty() ? head->token : "rule-chain.advanced:" + operation;
    if (fold) {
        bundle.advance_explanation = std::move(folded.advance_explanation);
        bundle.effects = std::move(folded.effects);
        bundle.transitions = std::move(folded.transitions);
    }
    bundle.after = std::move(after);
    bundle.result = {"rule-chain.unit-result.v1", QByteArray("", 0)};
    bundle.audit = {
        std::nullopt, std::nullopt, std::nullopt, {"rule-chain.unit-audit.v1", QByteArray("", 0)}};
    std::vector<DeliveryCapture> captures;
    if (cutoff) {
        const auto notice = keys::cutoff_notice(key.root, cutoff->last.ordinal);
        // RCN1, job-internal (1026.12): the magic, the root ref and the cutoff's last event ref
        // each as a u32 big-endian length and its bytes, then that event's ordinal as a u32
        // big-endian. Lossless: every field is framed.
        review_detail::Encode framed;
        framed.raw(QByteArrayView("RCN1"));
        framed.b(key.root);
        framed.b(cutoff->last.binding.event);
        framed.u32(cutoff->last.ordinal);
        const auto document = framed.data;
        bundle.jobs.push_back(
            {notice, std::nullopt, std::nullopt, std::nullopt, {delivery_job_format, document}});
        captures.push_back({notice, "rule-chain.notice",
                            DeliverySenderSelection::configured_default, "server",
                            "rule-chain.cutoff-notice", "v1"});
    }
    if (SqliteDeliveryJobStore(s).stage(bundle, captures).disposition !=
        SqliteBundleStageDisposition::staged)
        refuse(ChainRefusal::conflict);
    if (handover) {
        (void)s.execute(
            {"UPDATE main.subathon_rule_intake SET phase=4 WHERE installation=? AND "
             "receipt_id=? AND phase=? AND contribution_id=?",
             {bytes(key.installation), encode_receipt_uint64(receipt.value), handover->phase,
              encode_contribution_id(*bundle.intent.contribution_id)}});
        const auto changed = s.execute({"SELECT changes()", {}});
        if (changed.size() != 1 || changed.front()[0].toLongLong() != 1)
            refuse(ChainRefusal::conflict);
    }
}

// ---- The capture view the core borrows (OwnerView). ----

chain::OwnerView owner_view(host::HostState &state, std::shared_ptr<Captures> captures) {
    return {[captures](const chain::EventBinding &binding) -> std::optional<chain::CaptureView> {
                const auto found = captures->find(binding.capture);
                if (found == captures->end())
                    return std::nullopt;
                const auto &c = *found->second;
                const auto &rates = c.document.arrival_rates;
                return chain::CaptureView{
                    std::cref(*c.configuration),
                    {binding.event, c.configuration_ref, c.document.kind, c.document.facts,
                     rates ? &*rates : nullptr,
                     rates ? std::optional(rates->data().snapshot_ref) : std::nullopt},
                    c.document.authors,
                    c.by_hand ? std::span(&*c.by_hand, 1)
                              : std::span<const core::RuleExplicitValuation>()};
            },
            [&state](const chain::ChainKey &self) {
                chain::CapacityUse use{};
                for (const auto &[root, open] : state.chains) {
                    if (open.key == self)
                        continue;
                    ++use.active_roots;
                    use.pending_events += open.pending;
                }
                return use;
            }};
}

std::uint32_t pending_of(const chain::ModeledHistory &history) {
    std::uint32_t passes = 0;
    for (const auto &publication : history.publications)
        passes += publication.pass ? 1 : 0;
    return std::uint32_t(history.events.size()) - passes;
}

// A read on its own owner work item; the session only reads and is rolled back. Its value is
// returned only after that read-only rollback is acknowledged, as start() requires; otherwise the
// read has no known end and returns nothing (V1026b1-3).
template <class F> auto read_work(SqliteWriter &writer, F body) {
    std::optional<std::invoke_result_t<F, const SqliteWorkSession &>> out;
    const auto result =
        writer.run_idle_owner_work([&](const SqliteWorkContext &context) -> QVariant {
            const auto session = context.begin();
            try {
                out.emplace(body(session));
            } catch (...) {
                out.reset();
            }
            session.rollback();
            return true;
        });
    if (result.error != WorkError::not_committed ||
        result.transaction != TransactionOutcome::rolled_back)
        out.reset();
    return out;
}

// A write on its own owner work item, committed when the body returns normally.
template <class F> SqliteWorkResult write_work(SqliteWriter &writer, F body) {
    return writer.run_idle_owner_work([&](const SqliteWorkContext &context) -> QVariant {
        const auto session = context.begin();
        body(session);
        session.commit();
        return true;
    });
}

// An operator decision, or a row an owner writes through this repository, on one work item in
// two explicit phases (1026.19, 1026.21; the failure inventory is in the PR body):
// 1. Read and classify: `read(session)` decides before anything is written and returns the
//    answer. `none` goes on to the work phase; any other answer rolls back with that answer. A
//    SqliteWorkFailure here (a read failed) answers `unavailable`; any other exception (a row or a
//    classification that does not read) answers `not_offered`. Nothing is written.
// 2. Work: `write(session)` writes the decision's rows, then COMMIT. A failure here rolls the
//    writes back and answers `conflict` (1026.8 (4)); an unknown outcome stops every chain turn
//    until a restart and answers `unavailable` (§5 step 4).
// A work item that does not start wrote nothing ([82], writer-transactions-v1 l.170-180): `busy`
// answers `unavailable`, `writer_unavailable` also stops every chain turn, any other `conflict`.
// The answer always comes from the phase the body left in; there is no default answer.
template <class Read, class Write>
ChainRefusal decide_work(host::HostState &st, Read read, Write write) {
    enum class Exit { read_answer, read_sql_failure, read_exception, work };
    std::optional<Exit> exit; // Set on every path out of the body once BEGIN succeeds.
    std::optional<ChainRefusal> read_answer;
    const auto result =
        st.writer.run_idle_owner_work([&](const SqliteWorkContext &context) -> QVariant {
            const auto session = context.begin();
            try {
                read_answer = read(session);
            } catch (const SqliteWorkFailure &) {
                exit = Exit::read_sql_failure;
                throw; // The writer settles the rollback of the failed statement.
            } catch (...) {
                exit = Exit::read_exception;
                session.rollback();
                return false;
            }
            if (*read_answer != ChainRefusal::none) {
                exit = Exit::read_answer;
                session.rollback();
                return false;
            }
            exit = Exit::work;
            write(session);
            session.commit();
            return true;
        });
    switch (result.transaction) {
    case TransactionOutcome::committed:
        return ChainRefusal::none; // Only the work phase commits.
    case TransactionOutcome::not_started:
        if (result.error == WorkError::busy)
            return ChainRefusal::unavailable;
        if (result.error != WorkError::writer_unavailable)
            return ChainRefusal::conflict;
        st.stopped = true;
        return ChainRefusal::unavailable;
    case TransactionOutcome::rolled_back:
        if (!exit)
            break; // A rollback with no recorded exit is a code error: fail closed below.
        switch (*exit) {
        case Exit::read_answer:
            return *read_answer;
        case Exit::read_sql_failure:
            return ChainRefusal::unavailable;
        case Exit::read_exception:
            return ChainRefusal::not_offered;
        case Exit::work:
            return ChainRefusal::conflict;
        }
        break;
    case TransactionOutcome::outcome_unknown:
        break;
    }
    st.stopped = true;
    return ChainRefusal::unavailable;
}

// [77]: the decision audit keeps the ref and the principal, memory-only until #1112.
// [80]: the release of stopped automatic attempts also records the stop's cause.
// [84] (1026.25): an End chain decision also records the reason review() listed the chain under.
void audit_decision(host::HostState &st, std::optional<chain::ChainKey> key,
                    const Decision &decision, std::optional<StopCause> cause = std::nullopt,
                    std::optional<HoldReason> reason = std::nullopt) {
    st.audits.push_back({AuditKind::decision, std::move(key), decision.decision_ref,
                         decision.principal, cause, reason});
}

} // namespace

RuleChainHost::RuleChainHost(SqliteWriter &writer, std::string installation_ref, HostPorts ports,
                             ChainStoreLimits limits)
    : state_(std::make_unique<State>(writer, std::move(installation_ref), ports, limits)) {}
RuleChainHost::~RuleChainHost() = default;

// §3.4: the RULES-007 step through the shared successor mechanism (#943). advance() is a pure
// delegate ([65], 730.9): the port applies every entry above the head; after an applied advance
// the writer's owner reopens the writer (#943 r5 §8 row 1, I776FR-5).
ChainRefusal RuleChainHost::advance(SuccessorCatalogPort &port) {
    const auto step = rules007_step();
    if (!step.step)
        return ChainRefusal::invalid_manifest;
    return port.advance(state_->writer, *step.step);
}

namespace {
// §4 Reads for one chain's rows, as load() answers: the select refusal (resource_limit or
// history_unavailable), capacity_hold or history_unavailable when the core will not open it, or
// none. Review() lists a chain the host has not opened with this answer ([81]). `alone` leaves the
// other open chains out of the capacity.
ChainRefusal load_answer(host::HostState &st, const store::StoredChain &stored,
                         bool alone = false) {
    auto selected = select_chain(stored, st.limits);
    if (const auto *refused = std::get_if<ChainRefusal>(&selected))
        return *refused;
    auto &chosen = std::get<Selected>(selected);
    auto owner = owner_view(st, chosen.captures);
    if (alone)
        owner.other_usage = [](const chain::ChainKey &) { return chain::CapacityUse{}; };
    const auto opened =
        chain::open_chain(chosen.history.root, st.limits.profile, chosen.history, std::move(owner));
    if (const auto *open = std::get_if<chain::OpenRefusal>(&opened))
        return *open == chain::OpenRefusal::capacity_hold ? ChainRefusal::capacity_hold
                                                          : ChainRefusal::history_unavailable;
    return ChainRefusal::none;
}

// One chain's stored rows, read only by the Recovery listing (review(): its chains through
// chain_item, and its pending intakes; V1026b2-3, 1026.19). Rows that do not read (a non-SQL
// exception, [81]) are nullopt: chain_item lists them as history_unavailable, and the intake
// loop leaves that root to its chain item. A SqliteWorkFailure, a writer or session failure,
// propagates, so the whole listing is unavailable. It writes nothing; decisions read strictly.
std::optional<store::StoredChain> read_rows(const SqliteWorkSession &s,
                                            const chain::ChainKey &key) {
    try {
        return store::read_chain(s, key);
    } catch (const SqliteWorkFailure &) {
        throw;
    } catch (const std::exception &) {
        return std::nullopt;
    }
}

// [81]: a rooted chain's answer as review() classifies it: a chain open in the host by its stored
// history alone, any other chain as load() answers.
ChainRefusal current_answer(host::HostState &st, const std::string &root,
                            const store::StoredChain &stored) {
    if (!st.chains.contains(root))
        return load_answer(st, stored);
    const auto selected = select_chain(stored, st.limits);
    if (const auto *refused = std::get_if<ChainRefusal>(&selected))
        return *refused;
    return ChainRefusal::none;
}

// The classification step of a read phase (1026.20, 1026.21): current_answer, except that a
// non-SQL exception (a chain that cannot be classified) is history_unavailable, so nothing is
// offered for it; a SqliteWorkFailure propagates, so the read is unavailable.
ChainRefusal classify(host::HostState &st, const std::string &root,
                      const store::StoredChain &stored) {
    try {
        return current_answer(st, root, stored);
    } catch (const SqliteWorkFailure &) {
        throw;
    } catch (...) {
        return ChainRefusal::history_unavailable;
    }
}

// Opens one stored chain in the core and keeps it open in the host (§6 step 3, and the keyed
// reopen after a decision, §4 Held chains). False when it does not select or open.
bool open_stored(host::HostState &st, const store::StoredChain &stored) {
    auto selected = select_chain(stored, st.limits);
    auto *chosen = std::get_if<Selected>(&selected);
    if (!chosen)
        return false;
    auto opened = chain::open_chain(chosen->history.root, st.limits.profile, chosen->history,
                                    owner_view(st, chosen->captures));
    auto *open = std::get_if<chain::OpenedChain>(&opened);
    if (!open)
        return false;
    OpenChain entry{stored.key,
                    chosen->history.root,
                    chosen->captures,
                    std::move(open->chain),
                    pending_of(chosen->history),
                    false,
                    false,
                    false,
                    {},
                    {},
                    std::nullopt};
    st.chains.insert_or_assign(stored.key.root, std::move(entry));
    return true;
}
} // namespace

// §6 on one read-only session that is rolled back ([66]). Step 1: the head must be in [65]'s
// exact set and the list's last entry (current_head), or unsupported_version. Step 2: an uncleared
// restore marker holds generation and dispatch. Step 3: open every non-terminal chain with no open
// attempt whose history reads; terminal, held and unreadable chains stay closed and are reported
// per chain, never as a startup refusal. start() reads no ArrivalPort (C1026T-3): pending intakes
// become VerifiedNew candidates turn by turn. `unavailable` means only that startup did not
// complete.
ChainRefusal RuleChainHost::start() {
    auto &st = *state_;
    // Startup runs once per host. Only a restart, a new host on a reopened writer, clears the
    // stopped latch and the holds (1026.11, I1026-RB c): a second start() changes nothing.
    if (st.started)
        return ChainRefusal::unavailable;
    auto refusal = ChainRefusal::unavailable;
    st.chains.clear();
    const auto result =
        st.writer.run_idle_owner_work([&](const SqliteWorkContext &context) -> QVariant {
            const auto session = context.begin();
            try {
                if (!current_head(session)) {
                    refusal = ChainRefusal::unsupported_version;
                } else {
                    st.marker_hold = store::uncleared_marker(session);
                    // Without a roots row there is no chain to open (select_chain) and no `_ends`
                    // row, so first attempts are not read here. Only pending intakes run them.
                    for (const auto &root : unfinished(st, session)) {
                        const auto stored = store::read_chain(session, {st.installation, root});
                        if (terminal(st.ports.milestones, session, stored) ||
                            has_open_attempt(stored))
                            continue;
                        // Unreadable, over a bound or a capacity hold: reported by load().
                        (void)open_stored(st, stored);
                    }
                    refusal = ChainRefusal::none;
                }
            } catch (...) {
                st.chains.clear();
                refusal = ChainRefusal::unavailable;
            }
            session.rollback();
            return true;
        });
    // The session must end as this host's own read-only rollback. A port or body that ended it
    // otherwise (C776A-1) leaves startup incomplete.
    const bool read_only_end = result.error == WorkError::not_committed &&
                               result.transaction == TransactionOutcome::rolled_back;
    if (!read_only_end) {
        st.chains.clear();
        return ChainRefusal::unavailable;
    }
    st.started = refusal == ChainRefusal::none;
    return refusal;
}

namespace {

// A root's first unit: its pending intake and the admission it opens with (§6 VerifiedNew).
struct FirstUnit {
    Arrival arrival;
    std::string admission;
};

// The rows of a first unit before its operation: root capture, root and event.
void write_root(const SqliteWorkSession &s, const ChainStoreLimits &limits, const OpenChain &oc,
                const FirstUnit &first, const std::string &unit) {
    const std::string ref(host::root_capture_ref);
    write_capture(s, limits, oc.key, ref, *oc.captures->at(ref));
    const auto &p = limits.profile;
    (void)s.execute(
        {"INSERT INTO main.subathon_rule_chain_roots VALUES(?,?,?,?,?,?,?,?,?,?)",
         {bytes(oc.key.installation), bytes(oc.key.root),
          bytes(first.arrival.normalized_occurrence), bytes(first.admission),
          qint64(p.maximum.maximum_depth), qint64(p.maximum.maximum_generated_events),
          qint64(p.active_roots), qint64(p.pending_events), qint64(p.owned_bytes), bytes(unit)}});
    write_event(s, {oc.root.event, 0, 0}, unit, first.arrival.receipt);
}

// The unit row with its pass, after its operation.
void write_unit(const SqliteWorkSession &s, const ChainStoreLimits &limits,
                const chain::ChainKey &key, const std::string &unit, chain::UnitPurpose purpose,
                const std::string &anchor, core::ReceiptId receipt,
                const chain::Publication &publication) {
    QVariant document(QMetaType::fromType<QByteArray>());
    if (publication.pass) {
        codec::PassDocument pass{*publication.pass, {}};
        for (const auto &suppression : publication.named_suppressions)
            pass.suppressions.push_back(
                {suppression.action,
                 std::holds_alternative<chain::RetainedPolicyExceedsProfile>(suppression.stop)});
        const auto encoded = codec::encode_pass(pass);
        if (std::size_t(encoded.size()) > limits.pass_bytes)
            refuse(ChainRefusal::resource_limit);
        document = encoded;
    }
    (void)s.execute(
        {"INSERT INTO main.subathon_rule_chain_units(installation_ref,root_ref,unit_ref,"
         "sequence,purpose,anchor_ref,receipt_id,operation_scope,operation_ref,"
         "pass_format,pass_document) VALUES(?,?,?,?,?,?,?,?,?,?,?)",
         {bytes(key.installation), bytes(key.root), bytes(unit), qint64(store::unit_count(s, key)),
          qint64(purpose == chain::UnitPurpose::event_pass ? 0 : 1), bytes(anchor),
          encode_receipt_uint64(receipt.value), bytes(key.installation),
          bytes(keys::operation(key.root, unit)),
          publication.pass ? QVariant(qint64(codec::pass_format))
                           : QVariant(QMetaType::fromType<qint64>()),
          document}});
}

OccurrenceDisposition stored_disposition(const chain::CommittedOccurrence &disposition) {
    if (std::holds_alternative<chain::AdmittedEvent>(disposition))
        return OccurrenceDisposition::admitted;
    if (std::holds_alternative<chain::Skipped>(disposition))
        return OccurrenceDisposition::skipped;
    return std::holds_alternative<chain::Cutoff>(
               std::get<chain::GenerationSuppressed>(disposition).stop)
               ? OccurrenceDisposition::cutoff
               : OccurrenceDisposition::retained_policy;
}

chain::OccurrenceState occurrence_state(std::optional<GroupState> state) {
    if (!state)
        return chain::OccurrenceState::awaiting_release;
    switch (*state) {
    case GroupState::released:
        return chain::OccurrenceState::released;
    case GroupState::skip:
    case GroupState::stopped:
    case GroupState::reset:
        return chain::OccurrenceState::skipped;
    default:
        return chain::OccurrenceState::awaiting_release;
    }
}

std::shared_ptr<LoadedCapture> in_force_capture(host::HostState &st, const SqliteWorkSession &s,
                                                core::RuleTriggerKind kind,
                                                std::vector<core::RuleCapturedFact> facts) {
    auto in_force = st.ports.arrivals.in_force(s);
    if (!in_force)
        return nullptr;
    auto capture = std::make_shared<LoadedCapture>();
    capture->configuration =
        std::make_shared<const core::RuleConfiguration>(std::move(in_force->configuration));
    capture->configuration_ref = capture->configuration->data().configuration_ref;
    capture->document = {kind, std::move(facts), std::move(in_force->authors),
                         st.ports.actions.modifiers(s)};
    return capture;
}

// One evaluator through prepare_unit. A live turn publishes its result itself, an Accept through
// publish_first().
void evaluate_event(host::HostState &st, const SqliteWorkSession &s, OpenChain &oc,
                    const chain::EventBinding &anchor, chain::Unit &unit, ActionOwner &actions,
                    std::optional<chain::UnitResult> &prepared,
                    std::optional<core::RuleStagedPass> &staged, bool &owner_hold,
                    FirstTrial *trial = nullptr) {
    bool owner_fault = false; // An owner result no non-named action can have (C17).
    const auto anchor_capture = oc.captures->at(anchor.capture);
    const auto plan = chain::plan_event(unit, [trial](const core::RuleActionKey &,
                                                      const core::RuleActionPayload &p,
                                                      const core::RuleCapturedInput &) {
        if (trial && std::holds_alternative<core::RuleNamedEvent>(p))
            trial->result = FirstTrial::Result::unsupported;
        return bind(p);
    });
    if (trial && trial->result == FirstTrial::Result::unsupported)
        return;
    core::RuleActionChecks checks;
    checks.authority =
        [&](std::string_view author, const core::RuleActionKey &,
            const core::RuleBoundAction &bound) -> std::optional<core::RuleActionAuthorityFacts> {
        if (!st.ports.authority) // [69]: no port is authority_unavailable.
            return std::nullopt;
        auto facts = st.ports.authority->facts(s, author, bound.request);
        if (trial && facts)
            trial->snapshots.push_back(facts->snapshot);
        return facts;
    };
    checks.execution = [&](const core::RuleBoundAction &bound, std::string_view snapshot) {
        return actions.execution(bound, snapshot);
    };
    // 1026.6: no target check unless the owner has one (core: unresolved_input).
    if (actions.checks_target())
        checks.valid_target = [&](const core::RuleBoundAction &bound) {
            return actions.valid_target(bound);
        };
    checks.capability = [&](const core::RuleBoundAction &bound) {
        return actions.capability(bound);
    };
    const auto propose = [&](const core::RuleActionKey &key, const core::RuleNamedEvent &named) {
        const auto event = host::child_event_ref(anchor.event, key);
        const auto ref = host::capture_ref(event);
        if (!oc.captures->contains(ref))
            if (auto capture = in_force_capture(
                    st, s, core::RuleTriggerKind::named_event,
                    {core::RuleText{core::RuleTextField::event_name, named.event_name}}))
                (*oc.captures)[ref] = std::move(capture);
        return chain::EventBinding{oc.key, event, anchor.event, ref, chain::NamedAction{key}};
    };
    const auto submit_named = [](const chain::AdmittedEvent &child, const core::RuleNamedEvent &,
                                 std::string_view) -> chain::NamedOutcome {
        return core::RuleOwnerResult{core::RuleOwnerAcceptance{core::RuleEventLineage{
            child.binding.event, child.binding.parent, child.binding.chain.root,
            std::get<chain::NamedAction>(*child.binding.cause).key}}};
    };
    const auto submit_other = [&](const core::RuleEventLineage &, const core::RuleActionKey &key,
                                  const core::RuleBoundAction &bound,
                                  std::string_view) -> core::RuleOwnerResult {
        auto applied = actions.apply(
            s, {anchor, key, bound.payload, anchor_capture->document.context_modifiers});
        // Only a named action generates an event: an owner that reports a lineage
        // here gave an invalid result, which blocks the unit as a conflict, as the
        // core's invalid_owner_result does for a named child.
        const auto *accepted = std::get_if<core::RuleOwnerAcceptance>(&applied);
        if (accepted && std::holds_alternative<core::RuleEventLineage>(accepted->observed))
            owner_fault = true;
        return applied;
    };
    auto pass = core::consume_rule_actions(
        plan, checks, chain::chain_action_submit(unit, propose, submit_named, submit_other));
    if (auto *complete = std::get_if<core::RuleStagedPass>(&pass))
        staged = std::move(*complete);
    owner_hold = std::holds_alternative<core::RulePassFailure>(pass);
    prepared = owner_fault ? chain::UnitResult{chain::Conflict{}}
               : staged    ? chain::prepare_unit(unit, staged)
                           : chain::UnitResult{chain::RolledBack{}};
}

// §5 for one unit of `oc`: commit the attempt, run the unit in one queue turn and commit its
// rows with its operation, or roll it back and close the attempt with kind 0.
Turn run_unit(host::HostState &st, OpenChain &oc, chain::UnitPurpose purpose,
              const chain::EventBinding &anchor, const FirstUnit *first,
              const std::string &source_unit) {
    Turn turn{TurnOutcome::stopped, oc.key, anchor.event, purpose, false};
    const auto count = read_work(
        st.writer, [&](const SqliteWorkSession &s) { return store::attempt_count(s, oc.key); });
    if (!count) {
        st.stopped = true;
        return turn;
    }
    const auto unit_ref = "U" + std::to_string(*count + 1);
    auto begun = purpose == chain::UnitPurpose::event_pass
                     ? chain::begin_event(*oc.core, anchor, unit_ref)
                     : chain::begin_occurrences(*oc.core, anchor.event, unit_ref);
    if (const auto *refused = std::get_if<chain::BeginDisposition>(&begun)) {
        switch (*refused) {
        case chain::BeginDisposition::capacity_hold:
            // §4 Reads, C18: retried once the owner reports capacity, never a conflict.
            oc.capacity = true;
            turn.outcome = TurnOutcome::held;
            return turn;
        case chain::BeginDisposition::conflict:
            oc.conflict = true;
            oc.stopped_attempt = anchor.event;
            oc.stop_cause = StopCause::conflict;
            turn.outcome = TurnOutcome::conflict;
            return turn;
        default:
            // history_unavailable, in_flight_hold, not_admitted or duplicate_event for work
            // the rows say is pending: the chain cannot be trusted to run. It is held, with no
            // conflict audit, until a restart re-reads it or an operator's resume releases one
            // attempt (R1026b1-1, [75], [80]).
            oc.unavailable = true;
            oc.stopped_attempt = anchor.event;
            oc.stop_cause = StopCause::begin_unavailable;
            turn.outcome = TurnOutcome::held;
            return turn;
        }
    }
    auto unit = std::get<chain::Unit>(std::move(begun));

    // §5 step 1: the attempt is committed before the unit's work.
    const auto attempt = write_work(st.writer, [&](const SqliteWorkSession &s) {
        store::insert_attempt(s, oc.key, unit_ref, purpose, anchor.event,
                              first ? std::optional{first->arrival.receipt} : std::nullopt,
                              first ? std::optional{first->arrival.normalized_occurrence}
                                    : std::nullopt);
    });
    if (attempt.transaction != TransactionOutcome::committed) {
        (void)chain::finish_unit(std::move(unit), {}, core::RuleCompletion::rolled_back);
        st.stopped = attempt.transaction == TransactionOutcome::outcome_unknown;
        turn.outcome = st.stopped ? TurnOutcome::stopped : TurnOutcome::rolled_back;
        return turn;
    }
    if (st.unit_fault) {
        (void)server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
            st.writer, *std::exchange(st.unit_fault, std::nullopt));
    }

    // V1026b1-1: the captures this unit adds, and the `stored` marks it sets, are speculative
    // until its COMMIT is acknowledged. Any other end restores the chain's captures as they were,
    // so a retry captures the configuration and modifiers in force at the retry and writes its
    // own capture rows.
    const auto saved_captures = *oc.captures;
    std::vector<std::pair<std::shared_ptr<LoadedCapture>, bool>> saved_marks;
    for (const auto &[ref, capture] : saved_captures)
        saved_marks.emplace_back(capture, capture->stored);
    const auto discard_speculative = [&] {
        *oc.captures = saved_captures;
        for (const auto &[capture, stored] : saved_marks)
            capture->stored = stored;
    };

    std::optional<chain::UnitResult> prepared;
    std::optional<core::RuleStagedPass> staged;
    std::optional<ChainRefusal> refused;
    // #1121 (advisor 1121.2): the pass failed with an action owner's numeric_hold. The host's
    // named submit always accepts, so only ActionOwner::apply gives a RulePassFailure here.
    // #1336: also set when unit_effects() holds (UnitEffects::hold, OwnerHold).
    bool owner_hold = false;
    bool paused_hold = false;    // #1783: a pause caused that numeric_hold of this pass.
    bool groups_unknown = false; // The group owner cannot answer inside the unit (1026.12).
    const auto result = st.writer.run_idle_owner_work([&](const SqliteWorkContext &context)
                                                          -> QVariant {
        const auto s = context.begin();
        st.ports.actions.begin_unit(s); // #1121: the owner's ledger starts empty for this unit.
        if (std::exchange(st.fail_unit, false)) // ChainStoreAccess::fail_next_unit.
            (void)s.execute(
                {"INSERT INTO main.subathon_rule_chain_seam_failure DEFAULT VALUES", {}});
        try {
            std::shared_ptr<LoadedCapture> release_capture;
            if (purpose == chain::UnitPurpose::event_pass) {
                evaluate_event(st, s, oc, anchor, unit, st.ports.actions, prepared, staged,
                               owner_hold);
                paused_hold = owner_hold && st.ports.actions.paused_hold();
            } else {
                // A release unit offers the source unit's groups in rank order, up to the
                // first one still awaiting release (§6 restart order, §3.1 ranks).
                const auto stored = store::read_chain(s, oc.key, true, false);
                const auto unit_row = std::ranges::find_if(
                    stored.units, [&](const auto &u) { return u.unit == source_unit; });
                if (unit_row == stored.units.end())
                    refuse(ChainRefusal::history_unavailable);
                const auto owned = st.ports.milestones.staged(s, unit_row->operation_scope,
                                                              unit_row->operation_ref);
                if (!owned) {
                    // The group owner cannot answer: the chain is held, never a conflict
                    // (1026.12, V1026b1-6). The unit rolls back with no other row.
                    groups_unknown = true;
                    s.rollback();
                    return false;
                }
                const auto &staged_list = *owned;
                for (std::uint32_t rank = 0; rank < staged_list.size(); ++rank) {
                    const auto &group = staged_list[rank];
                    if (std::ranges::any_of(stored.occurrences, [&](const auto &o) {
                            return o.source_unit == source_unit &&
                                   o.occurrence == group.occurrence_ref;
                        }))
                        continue;
                    const auto state =
                        occurrence_state(st.ports.milestones.state(s, group.occurrence_ref));
                    const chain::MilestoneOccurrence occurrence{source_unit, group.occurrence_ref,
                                                                rank};
                    std::optional<chain::EventBinding> binding;
                    if (state == chain::OccurrenceState::released) {
                        const auto event =
                            host::release_event_ref(source_unit, group.occurrence_ref);
                        const auto ref = host::capture_ref(event);
                        if (!oc.captures->contains(ref))
                            if (auto capture = in_force_capture(
                                    st, s, core::RuleTriggerKind::milestone_completion,
                                    {core::RuleText{core::RuleTextField::milestone_ref,
                                                    group.milestone_ref}}))
                                (*oc.captures)[ref] = std::move(capture);
                        binding = chain::EventBinding{oc.key, event, anchor.event, ref, occurrence};
                    }
                    const auto decision =
                        chain::offer_occurrence_child(unit, occurrence, binding, state);
                    if (std::holds_alternative<chain::AwaitingRelease>(decision))
                        break;
                }
                release_capture = in_force_capture(st, s, core::RuleTriggerKind::named_event, {});
                if (!release_capture)
                    refuse(ChainRefusal::history_unavailable);
                prepared = chain::prepare_unit(unit, std::nullopt);
            }
            const auto *publication = std::get_if<chain::Publication>(&*prepared);
            if (!publication) {
                s.rollback();
                return false;
            }
            if (publication->occurrences.empty() &&
                purpose == chain::UnitPurpose::released_occurrences)
                refuse(ChainRefusal::conflict); // §4: no release unit without an occurrence.

            // §5 step 3: every row derived from the publication, with its operation.
            core::ReceiptId unit_receipt{0};
            if (first) {
                write_root(s, st.limits, oc, *first, unit_ref);
                unit_receipt = first->arrival.receipt;
            } else if (purpose == chain::UnitPurpose::event_pass) {
                const auto rows = s.execute(
                    {"SELECT receipt_id FROM main.subathon_rule_chain_events WHERE "
                     "installation_ref=? AND root_ref=? AND event_ref=?",
                     {bytes(oc.key.installation), bytes(oc.key.root), bytes(anchor.event)}});
                if (rows.size() != 1)
                    refuse(ChainRefusal::history_unavailable);
                unit_receipt = {decode_receipt_uint64(rows.front()[0].toByteArray())};
            } else {
                unit_receipt = internal_receipt(s, oc.key, internal_release_namespace, unit_ref,
                                                anchor.event, *release_capture);
            }
            for (const auto &child : publication->children) {
                auto &capture = *oc.captures->at(child.binding.capture);
                write_capture(s, st.limits, oc.key, child.binding.capture, capture);
                write_event(s, child, unit_ref,
                            internal_receipt(s, oc.key, internal_event_namespace,
                                             child.binding.event, child.binding.parent, capture));
            }
            const bool handover =
                first && dynamic_cast<rule_intake::PagedArrivals *>(&st.ports.arrivals);
            write_operation(
                s, st.ports.actions, oc.key, unit_ref, anchor, unit_receipt, publication->cutoff,
                handover ? std::optional(Handover{2, oc.captures->at(anchor.capture)->document})
                         : std::nullopt);
            write_unit(s, st.limits, oc.key, unit_ref, purpose, anchor.event, unit_receipt,
                       *publication);
            const QVariant none(QMetaType::fromType<QByteArray>());
            for (const auto &record : publication->occurrences) {
                const auto *admitted = std::get_if<chain::AdmittedEvent>(&record.disposition);
                std::optional<std::string> capture;
                if (admitted)
                    capture = admitted->binding.capture;
                else if (record.suppressed_binding)
                    capture = record.suppressed_binding->capture;
                (void)s.execute(
                    {"INSERT INTO main.subathon_rule_chain_occurrences(installation_ref,"
                     "root_ref,source_unit_ref,occurrence_ref,ordinal,parent_ref,unit_ref,"
                     "disposition,event_ref,capture_ref) VALUES(?,?,?,?,?,?,?,?,?,?)",
                     {bytes(oc.key.installation), bytes(oc.key.root),
                      bytes(record.occurrence.source), bytes(record.occurrence.occurrence),
                      qint64(record.occurrence.ordinal), bytes(record.parent), bytes(unit_ref),
                      qint64(int(stored_disposition(record.disposition))),
                      admitted ? QVariant(bytes(admitted->binding.event)) : none,
                      capture ? QVariant(bytes(*capture)) : none}});
            }
            if (publication->cutoff)
                (void)s.execute(
                    {"INSERT INTO main.subathon_rule_chain_cutoffs(installation_ref,root_ref,"
                     "last_event_ref,reason,unit_ref) VALUES(?,?,?,?,?)",
                     {bytes(oc.key.installation), bytes(oc.key.root),
                      bytes(publication->cutoff->last.binding.event),
                      qint64(int(publication->cutoff->reason)), bytes(unit_ref)}});
            // The group owner stages the source event's groups under this unit's operation,
            // once that operation and the unit row exist (1026.12 Q1026-GRP, T1026b1-9); they
            // are read back through MilestonePort::staged().
            if (purpose == chain::UnitPurpose::event_pass)
                (void)st.ports.milestones.stage(s, anchor);
        } catch (const UnitRefusal &refusal) {
            refused = refusal.reason;
            s.rollback();
            return false;
        } catch (const OwnerHold &) {
            owner_hold = true; // #1336: as an owner numeric_hold (advisor 1121.2).
            s.rollback();
            return false;
        } catch (const SqliteWorkFailure &) {
            throw; // The writer reports its own rollback (§5 step 4).
        } catch (...) {
            // An owner or codec refusal is deterministic, whatever its type: the unit closes as
            // a conflict instead of being retried (§5 step 2, 1026.8 (4), V1026b1-4).
            refused = ChainRefusal::conflict;
            try {
                s.rollback();
            } catch (...) {
            }
            return false;
        }
        s.commit();
        return true;
    });

    // §5 step 4. After an acknowledged COMMIT nothing is written. A failure here leaves the
    // turn's result unknown to the host, so it fails closed: every chain turn stops until a
    // restart, and the failure reaches the caller unchanged (I1026-EXC, advisor 1026.11).
    if (result.transaction == TransactionOutcome::committed && !refused) {
        try {
            auto outcome =
                chain::finish_unit(std::move(unit), staged, core::RuleCompletion::committed);
            const auto *publication = std::get_if<chain::Publication>(&outcome);
            if (!publication) {
                // A latch after an acknowledged commit. §5 step 4 would call reconcile_unit, but
                // this is unreachable while prepare_unit returns what finish_unit(committed)
                // returns for the same unit and pass (core rule_chain.cpp, prepare_unit), which
                // decided this commit; the host fails closed instead: no turn until a restart,
                // which re-reads the committed rows (R1026b1-10).
                st.stopped = true;
                return turn;
            }
            oc.pending = oc.pending + std::uint32_t(publication->children.size()) -
                         (publication->pass ? 1 : 0);
            // [78]: dispatch waits under an uncleared marker, and while the owner's recovery read
            // is pending (it has not answered since startup or a clearance): the job stays queued
            // and goes out from that read, in committed order (R1026b2-3).
            if (publication->pass && !st.marker_hold && !st.redispatch)
                for (const auto &rule : publication->pass->rules)
                    for (const auto &accepted : rule.accepted)
                        if (const auto *job =
                                std::get_if<core::RuleDeliveryObservation>(&accepted.observed))
                            st.ports.actions.dispatch(job->job_ref);
        } catch (...) {
            st.stopped = true;
            throw;
        }
        oc.writer_rollback.clear();
        turn.outcome = TurnOutcome::committed;
        return turn;
    }
    if (result.transaction != TransactionOutcome::rolled_back) {
        discard_speculative();
        st.stopped = true; // outcome_unknown fail-closes until a restart runs §6 (C3, C24).
        return turn;
    }
    // A known rollback is the positive witness: the core clears the unit (no reconcile_unit).
    (void)chain::finish_unit(std::move(unit), staged, core::RuleCompletion::rolled_back);
    discard_speculative();
    const auto conflict =
        refused || (prepared && std::holds_alternative<chain::Conflict>(*prepared));
    // An owner's numeric_hold is writer-rollback-class, not 153B (advisor 1121.2): one automatic
    // retry, then automatic_attempts_stopped until Resume. The end of a pause also releases an
    // intake first unit that the pause stopped (#1783).
    const auto capacity = !conflict && !owner_hold && prepared &&
                          !std::holds_alternative<chain::Publication>(*prepared);
    std::uint32_t closures = 0;
    const auto closed = write_work(st.writer, [&](const SqliteWorkSession &s) {
        store::insert_closure(s, oc.key, unit_ref, 0, std::nullopt);
        closures = store::closure_count(s, oc.key);
    });
    if (closed.transaction != TransactionOutcome::committed) {
        st.stopped = true; // The attempt stays open; the operator decides (C17).
        return turn;
    }
    if (closures == st.limits.closure_rows + 1) // §4: one notice per upward crossing.
        st.notices.push_back({NoticeKind::closure_ceiling, oc.key, 0});
    if (conflict) {
        oc.conflict = true;
        oc.stopped_attempt = unit_ref;
        oc.stop_cause = StopCause::conflict;
        st.audits.push_back( // I1026-AUD: memory only.
            {AuditKind::conflict, oc.key, unit_ref, std::nullopt, std::nullopt, std::nullopt});
        turn.outcome = TurnOutcome::conflict;
    } else if (groups_unknown) {
        // T1026b1-14: held as an unavailable begin is, with its kind 0 closure and no I1026-RB
        // retry, until a restart or an operator's resume ([75], [80]).
        oc.unavailable = true;
        oc.stopped_attempt = unit_ref;
        oc.stop_cause = StopCause::groups_unavailable;
        turn.outcome = TurnOutcome::held;
    } else {
        oc.capacity = capacity; // 153B: retried once after the owner reports capacity (C18).
        // A writer-reported rollback is retried automatically once; the same work rolled back
        // again waits for a restart, so automatic attempts stay bounded (§4 closure rows).
        if (!capacity) {
            oc.conflict = oc.writer_rollback == anchor.event;
            if (oc.conflict) {
                oc.stopped_attempt = unit_ref;
                oc.stop_cause = StopCause::writer_rollback;
            }
            oc.writer_rollback = anchor.event;
            oc.paused = paused_hold;
        }
        turn.outcome = TurnOutcome::rolled_back;
    }
    return turn;
}

// Why an open chain gets no next work this turn, in next_work()'s own order (round 6, the owner's;
// V1026b2-14, 1026.29). next_work() acts on it, and chain_item() maps it to a review item, so the
// scheduler and Recovery review cannot drift:
// - stopped: automatic attempts stopped (a conflict, I1026-RB, an unavailable begin or group
// owner);
// - capacity: a 153B capacity hold, retried after capacity_reported() (C18), not a review item;
// - history: the stored history no longer selects (C5, 1026.11, V1026b1-5 b), held before any
//   attempt, as load() reports it (T1026b1-2);
// - groups: the group owner answers staged() with a typed nullopt and blocks the chain's next
//   work ([84], 1026.28).
// `oc` is the chain's open state, or null for a chain the host has not opened. `groups`, when
// given, receives the group owner's answer for next_work().
enum class WorkHold { none, stopped, capacity, history, groups };
// The stop is the chain's in-memory state, so item_of() checks it before a restore marker and
// without reading the group owner (V1026b2-15, 1026.31).
bool stopped_hold(const OpenChain *oc) { return oc && (oc->conflict || oc->unavailable); }

// The uncleared-marker read of one session (§6 step 2), made at most once and only when a
// classification needs it, so it never runs before a chain's cannot-open, open-attempt and stop
// classifications (round 8; round 9, V1026b2-18).
class MarkerRead {
  public:
    explicit MarkerRead(const SqliteWorkSession &s) : s_(s) {}
    bool operator()() {
        if (!value_)
            value_ = store::uncleared_marker(s_);
        return *value_;
    }

  private:
    const SqliteWorkSession &s_;
    std::optional<bool> value_;
};

// The chain's in-memory stop, known without any read (round 8, the owner's; V1026b2-17, 1026.30,
// 1026.33). A stopped chain is not terminal: its stopped work did not commit, so its event has no
// pass or its released groups have no occurrence row (§6 step 3). item_of() and end_chains()
// therefore ask terminal(), which reads the group owner, only for a chain that is not stopped.
// Terminality needs no marker read (round 9, V1026b2-18): a marker hold needs a pending event, and
// terminal() answers a chain with a pending event from its rows, before the group owner read. So
// item_of() reads the marker only after the cannot-open, open-attempt and stop checks.
bool memory_stop(const host::HostState &st, const chain::ChainKey &key) {
    const auto open = st.chains.find(key.root);
    return stopped_hold(open == st.chains.end() ? nullptr : &open->second);
}
// terminal(), asked only for a chain that is not stopped; a stopped chain is terminal only by an
// `_ends` row.
bool terminal_unless_stopped(host::HostState &st, const SqliteWorkSession &s,
                             const store::StoredChain &stored, bool stopped) {
    return stopped ? ended(stored) : terminal(st.ports.milestones, s, stored);
}
WorkHold next_work_hold(host::HostState &st, const OpenChain *oc, const SqliteWorkSession &s,
                        const store::StoredChain &stored,
                        std::optional<StagedGroupsByUnit> *groups = nullptr) {
    if (stopped_hold(oc))
        return WorkHold::stopped;
    if (oc && oc->capacity)
        return WorkHold::capacity;
    if (!std::holds_alternative<Selected>(select_chain(stored, st.limits)))
        return WorkHold::history;
    auto answer = group_work(st.ports.milestones, s, stored);
    const bool blocked = !answer;
    if (groups)
        *groups = std::move(answer);
    return blocked ? WorkHold::groups : WorkHold::none;
}

// Keep just one page alive. Legacy ports supply one complete vector. On the
// durable path an exhausted writer budget propagates through read_work so a
// partial listing can never appear complete or idle.
class Pending {
  public:
    Pending(ArrivalPort &port, const SqliteWorkSession &session)
        : paged_(dynamic_cast<rule_intake::PagedArrivals *>(&port)), session_(session),
          page_(port.pending(session)) {}

    bool next() {
        if (next_ == page_.size()) {
            if (!paged_ || page_.empty())
                return false;
            const auto after = page_.back().receipt;
            page_ = paged_->page_after(session_, after);
            if (page_.empty())
                return false;
            if (page_.front().receipt.value <= after.value)
                refuse(ChainRefusal::conflict);
            next_ = 0;
        }
        ++next_;
        return true;
    }
    const Arrival &current() const { return page_[next_ - 1]; }

  private:
    rule_intake::PagedArrivals *paged_;
    const SqliteWorkSession &session_;
    std::vector<Arrival> page_;
    std::size_t next_ = 0;
};

// The next unit of work in §6 restart order, read on a rolled-back session: per open chain,
// released or skipped groups by rank after their source unit, then pending passes by ordinal;
// then pending intakes that are VerifiedNew. `finished` gets the open chains that are terminal
// (§6 step 3), also under a restore marker. step() drops them once this read has succeeded (#1624).
struct NextWork {
    enum class Kind { none, release, pass, first, conflict } kind = Kind::none;
    std::string root;
    chain::EventBinding anchor;
    std::string source_unit;
    std::optional<Arrival> arrival;
    std::optional<RootCapture> capture;
};

NextWork next_work(host::HostState &st, const SqliteWorkSession &s,
                   std::vector<std::string> &finished) {
    for (auto &[root, oc] : st.chains) {
        if (oc.conflict || oc.unavailable || oc.capacity)
            continue; // next_work_hold's first two reasons, checked before any read.
        const auto stored = store::read_chain(s, oc.key);
        std::optional<StagedGroupsByUnit> groups;
        if (next_work_hold(st, &oc, s, stored, &groups) != WorkHold::none)
            continue; // Held this turn: unreadable history or the group owner ([84]).
        for (const auto &unit : stored.units) {
            const auto found = groups->find(unit.unit);
            if (found == groups->end())
                continue;
            for (const auto &group : found->second) {
                if (std::ranges::any_of(stored.occurrences, [&](const auto &o) {
                        return o.source_unit == unit.unit && o.occurrence == group.occurrence_ref;
                    }))
                    continue;
                if (occurrence_state(st.ports.milestones.state(s, group.occurrence_ref)) ==
                    chain::OccurrenceState::awaiting_release)
                    break;
                const auto anchor = std::ranges::find_if(stored.events, [&](const auto &e) {
                    return e.event.binding.event == unit.anchor;
                });
                return {NextWork::Kind::release, root, anchor->event.binding, unit.unit, {}, {}};
            }
        }
        if (terminal(stored, [&]() -> const auto & { return groups; })) {
            finished.push_back(root);
            continue;
        }
        if (st.marker_hold) // §6 step 2: generation waits for the clearance (C19).
            continue;
        for (const auto &event : stored.events) {
            const auto passed = std::ranges::any_of(stored.units, [&](const auto &u) {
                return u.purpose == chain::UnitPurpose::event_pass &&
                       u.anchor == event.event.binding.event;
            });
            if (!passed)
                return {NextWork::Kind::pass, root, event.event.binding, {}, {}, {}};
        }
    }
    for (Pending pending(st.ports.arrivals, s); pending.next();) {
        const auto &arrival = pending.current();
        if (st.held_receipts.contains(arrival.receipt.value) ||
            st.conflicted_receipts.contains(arrival.receipt.value) ||
            st.chains.contains(arrival.root_ref))
            continue;
        const auto stored = store::read_chain(s, {st.installation, arrival.root_ref});
        if (stored.root || store::receipt_has_operation(s, arrival.receipt) ||
            store::receipt_has_open_attempt(s, st.installation, arrival.receipt) ||
            has_open_attempt(stored))
            continue; // Started, Unavailable (C6) or held (C24), also if the open attempt of this
                      // root names another receipt (C18 of the contribution review).
        // C8, or rates without a contribution, whose root no later start would accept (#1971).
        if (store::root_for_occurrence(s, st.installation, arrival.normalized_occurrence) ||
            (arrival.arrival_rates &&
             !dynamic_cast<rule_intake::PagedArrivals *>(&st.ports.arrivals)))
            return {NextWork::Kind::conflict, arrival.root_ref, {}, {}, arrival, {}};
        auto resolved = st.ports.arrivals.resolve(s, arrival.receipt);
        if (resolved.status != Resolution::resolved || !resolved.capture)
            continue; // C27: held, no credit decided.
        return {NextWork::Kind::first,      arrival.root_ref, {}, {}, arrival,
                std::move(resolved.capture)};
    }
    return {};
}

// [78] (1026.14 Q1026-WD; specification l.144): the owner's jobs still queued, read through its
// recovery read, are dispatched once each, in the owner's committed order, keeping only jobs of
// committed RULES-007 units (a `_units` row exists); claimed jobs are not among them. The
// startup rebuild and the clearance both come here, never while a marker is uncleared (§6 step
// 2, C25). An owner that cannot answer holds dispatch (listed in review()) and is asked again
// next turn. False when the read itself fails: the host stops. A dispatch failure stops the host
// and reaches the caller (I1026-EXC).
bool dispatch_queued(host::HostState &st) {
    auto jobs = read_work(st.writer, [&](const SqliteWorkSession &s) {
        std::optional<std::vector<std::string>> out;
        const auto listed = st.ports.actions.undispatched(s);
        if (!listed)
            return out;
        out.emplace();
        for (const auto &job : *listed)
            if (job.chain.installation == st.installation &&
                !s.execute(
                      {"SELECT 1 FROM main.subathon_rule_chain_units WHERE installation_ref=? "
                       "AND root_ref=? AND unit_ref=?",
                       {bytes(job.chain.installation), bytes(job.chain.root), bytes(job.unit)}})
                     .isEmpty())
                out->push_back(job.job_ref);
        return out;
    });
    if (!jobs) {
        st.stopped = true;
        return false;
    }
    if (!*jobs)
        return true; // Held until the owner answers.
    st.redispatch = false;
    try {
        for (const auto &job : **jobs)
            st.ports.actions.dispatch(job);
    } catch (...) {
        st.stopped = true;
        throw;
    }
    return true;
}

std::string admission_ref(core::ReceiptId receipt) {
    return "rule-chain.admission:" + std::to_string(receipt.value);
}

} // namespace

struct FirstCredit {
    FirstUnit first;
    OpenChain oc;
    std::string unit_ref;
    std::optional<chain::Unit> unit{};
    std::optional<core::RuleStagedPass> staged{};
    std::optional<chain::UnitResult> prepared{};

    // Private to the trial: no other chain of the host sees this one.
    chain::UnitResult finish(core::RuleCompletion completion) {
        auto ending = std::exchange(unit, std::nullopt);
        return chain::finish_unit(std::move(*ending), staged, completion);
    }
    ~FirstCredit() {
        try {
            if (unit)
                (void)finish(core::RuleCompletion::rolled_back);
        } catch (...) {
        }
    }
};

// The proof of first_attempts() without its veto for a stopped receipt.
static std::optional<FirstAttempts>
first_history(const host::HostState &st, const SqliteWorkSession &s, const Arrival &arrival) {
    FirstAttempts out;
    const auto id = arrival.receipt;
    const chain::ChainKey key{st.installation, arrival.root_ref};
    const auto installation = bytes(key.installation);
    const auto root = bytes(key.root);
    const auto receipt = encode_receipt_uint64(id.value);
    if (!st.started || st.stopped || st.chains.contains(key.root) ||
        store::receipt_has_operation(s, id) ||
        !s.execute({"SELECT 1 FROM main.subathon_rule_chain_roots WHERE installation_ref=? AND "
                    "(root_ref=? OR normalized_occurrence_ref=? OR admission_ref=?) LIMIT 1",
                    {installation, root, bytes(arrival.normalized_occurrence),
                     bytes(admission_ref(id))}})
             .empty() ||
        !s.execute({"SELECT 1 FROM main.subathon_rule_chain_units WHERE receipt_id=? OR "
                    "(installation_ref=? AND root_ref=?) LIMIT 1",
                    {receipt, installation, root}})
             .empty())
        return {};

    // Before first publication only contiguous first attempts can exist. Never copy
    // arbitrary history out of SQLite. A single last attempt may still be open.
    auto rows = s.execute({R"(WITH attempts AS (
 SELECT a.root_ref=? AND a.purpose=0 AND a.anchor_ref=? AND a.receipt_id=?
        AND a.normalized_occurrence_ref=? AS paired,
        CASE WHEN typeof(a.unit_ref)='blob' AND length(a.unit_ref) BETWEEN 2 AND 11
             THEN a.unit_ref END AS unit,
        CASE WHEN c.unit_ref IS NULL THEN -1
             WHEN c.kind=0 AND c.decision_ref IS NULL THEN 0
             WHEN c.kind=1 AND typeof(c.decision_ref)='blob'
                  AND length(c.decision_ref) BETWEEN 1 AND 4096 THEN 1 END AS closure,
        CASE WHEN c.kind=1 AND typeof(c.decision_ref)='blob'
                  AND length(c.decision_ref) BETWEEN 1 AND 4096 THEN c.decision_ref END AS decision,
        row_number() OVER (ORDER BY length(a.unit_ref),a.unit_ref) AS n
 FROM main.subathon_rule_chain_attempts a
 LEFT JOIN main.subathon_rule_chain_closures c USING(installation_ref,root_ref,unit_ref)
 WHERE a.installation_ref=? AND (a.root_ref=? OR a.receipt_id=? OR a.normalized_occurrence_ref=?))
 SELECT count(*), count(CASE WHEN paired AND unit=CAST('U'||n AS BLOB)
                             AND closure IS NOT NULL THEN 1 END),
 count(CASE WHEN closure>=0 THEN 1 END), min(CASE WHEN closure=-1 THEN n END),
 (SELECT CAST(unit||':'||decision AS BLOB) FROM attempts WHERE closure=1 ORDER BY n DESC LIMIT 1)
 FROM attempts)",
                           {root, root, receipt, bytes(arrival.normalized_occurrence), installation,
                            root, receipt, bytes(arrival.normalized_occurrence)}});
    if (rows.size() != 1)
        return {};
    const auto &row = rows.front();
    const auto count = row[0].toLongLong();
    if (count != row[1].toLongLong() || count > UINT32_MAX || row[0].isNull())
        return {};
    out.count = std::uint32_t(count);
    out.last_resume = row[4].toByteArray().toStdString();
    out.open = count != row[2].toLongLong();
    if (out.open && (count != row[2].toLongLong() + 1 || row[3].toLongLong() != count ||
                     !store::receipt_has_open_attempt(s, st.installation, id)))
        return {};
    return out;
}

std::optional<FirstAttempts> RuleChainHost::first_attempts(const SqliteWorkSession &s,
                                                           const Arrival &arrival) const {
    if (state_->conflicted_receipts.contains(arrival.receipt.value))
        return {};
    return first_history(*state_, s, arrival);
}

bool RuleChainHost::running() const { return state_->started && !state_->stopped; }

std::optional<FirstStop> RuleChainHost::first_stop(const SqliteWorkSession &s,
                                                   const Arrival &arrival) const {
    const auto &st = *state_;
    const auto id = arrival.receipt.value;
    const auto history = first_history(st, s, arrival);
    review_detail::require(history.has_value());
    if (history->open)
        return {};
    if (st.held_receipts.contains(id))
        return FirstStop::capacity;
    if (const auto stop = st.conflicted_receipts.find(id); stop != st.conflicted_receipts.end()) {
        if (stop->second == StopCause::conflict)
            return FirstStop::conflict;
        if (stop->second == StopCause::begin_unavailable)
            return FirstStop::begin_unavailable;
        review_detail::require(stop->second == StopCause::writer_rollback);
        return st.paused_receipts.contains(id) ? FirstStop::paused : FirstStop::writer_rollback;
    }
    const auto resolved = st.ports.arrivals.resolve(s, arrival.receipt);
    if (resolved.status == Resolution::none_resolves)
        return FirstStop::no_root_capture;
    review_detail::require(resolved.status == Resolution::resolved && resolved.capture);
    return {};
}

void RuleChainHost::first_closed(const chain::ChainKey &key, std::uint32_t closures,
                                 const Decision *resume) {
    auto &st = *state_;
    if (closures == st.limits.closure_rows + 1) // §4: one notice per upward crossing.
        st.notices.push_back({NoticeKind::closure_ceiling, key, 0});
    if (resume)
        audit_decision(st, key, *resume);
}

void RuleChainHost::publish_first(const SqliteWorkSession &s, const FirstCredit &credit,
                                  ActionOwner &actions) const {
    publish(s, credit, actions, nullptr);
}
void RuleChainHost::publish_valued(const SqliteWorkSession &s, const FirstCredit &credit,
                                   ActionOwner &actions,
                                   const core::CapturedPlanRevision &child) const {
    publish(s, credit, actions, &child);
}
void RuleChainHost::publish(const SqliteWorkSession &s, const FirstCredit &credit,
                            ActionOwner &actions, const core::CapturedPlanRevision *child) const {
    const auto &limits = state_->limits;
    const auto &key = credit.oc.key;
    const auto &root = credit.oc.root.event;
    const auto receipt = credit.first.arrival.receipt;
    const auto &capture = *credit.oc.captures->at(root.capture);
    if (capture.by_hand) { // #1967: the pass used exactly the value that is stored with it.
        const auto *exact =
            child && child->captured.valuation.exact ? &*child->captured.valuation.exact : nullptr;
        const auto entered = exact ? entered_value(exact->data(), root.event) : std::nullopt;
        if (!entered || !same(*entered, *capture.by_hand))
            refuse(ChainRefusal::conflict);
    }
    write_root(s, limits, credit.oc, credit.first, credit.unit_ref);
    write_operation(s, actions, key, credit.unit_ref, root, receipt, {},
                    Handover{3, capture.document, child});
    write_unit(s, limits, key, credit.unit_ref, chain::UnitPurpose::event_pass, root.event, receipt,
               std::get<chain::Publication>(*credit.prepared));
    (void)state_->ports.milestones.stage(s, root); // As in run_unit (#1771).
}

ChainRefusal RuleChainHost::stored_answer(const SqliteWorkSession &s,
                                          const chain::ChainKey &key) const {
    return load_answer(*state_, store::read_chain(s, key, false), true);
}

bool RuleChainHost::first_finished(FirstCredit &credit, TransactionOutcome outcome) {
    if (outcome == TransactionOutcome::outcome_unknown)
        credit.unit.reset();
    if (outcome != TransactionOutcome::committed)
        return false;
    // As after a live COMMIT (run_unit): a chain that cannot finish stops the host.
    try {
        const auto done = credit.finish(core::RuleCompletion::committed);
        if (std::holds_alternative<chain::Publication>(done))
            return true;
    } catch (...) {
    }
    state_->stopped = true;
    return false;
}

FirstTrial RuleChainHost::trial(const SqliteWorkSession &s, const Arrival &arrival,
                                const RootCapture &capture, ActionOwner &actions, std::uint32_t own,
                                const core::RuleExplicitValuation *by_hand) const {
    using Result = FirstTrial::Result;
    auto &st = *state_;
    FirstTrial out;
    const auto id = arrival.receipt;
    const chain::ChainKey key{st.installation, arrival.root_ref};
    const auto history = first_attempts(s, arrival);
    if (!history || (own && (!history->open || history->count != own)))
        return out;
    out.last_resume = history->last_resume;
    if (history->open && !own) {
        out.result = Result::needs_resume;
        return out;
    }
    // The last possible number is never stored: nothing could follow it.
    if (!own && history->count >= UINT32_MAX - 1)
        return out;
    const auto number = own ? own : history->count + 1;
    out.recovery = st.marker_hold || store::uncleared_marker(s);
    if (st.held_receipts.contains(id.value)) {
        out.result = Result::capacity;
        return out;
    }
    auto captures = std::make_shared<Captures>();
    auto loaded = std::make_shared<LoadedCapture>();
    loaded->configuration = std::make_shared<const core::RuleConfiguration>(capture.configuration);
    loaded->configuration_ref = capture.configuration.data().configuration_ref;
    loaded->document = {arrival.kind,          arrival.facts,
                        capture.authors,       arrival.context_modifiers,
                        arrival.arrival_rates, by_hand != nullptr};
    if (by_hand)
        loaded->by_hand = *by_hand;
    if (std::size_t(codec::encode_capture(loaded->document).size()) > st.limits.capture_bytes ||
        std::size_t(encode_rule_configuration(capture.configuration).size()) >
            st.limits.configuration_bytes)
        return out;
    const chain::EventBinding anchor{key, key.root, {}, std::string(host::root_capture_ref), {}};
    captures->emplace(anchor.capture, loaded);
    const chain::RootBinding binding{anchor, arrival.normalized_occurrence};
    auto opened =
        chain::open_chain(binding, st.limits.profile, chain::VerifiedNew{admission_ref(id)},
                          owner_view(st, captures));
    if (auto *r = std::get_if<chain::OpenRefusal>(&opened)) {
        if (*r == chain::OpenRefusal::capacity_hold)
            out.result = Result::capacity;
        return out;
    }
    OpenChain oc{key, binding, captures, std::move(std::get<chain::OpenedChain>(opened).chain),
                 1,   false,   false,    false,
                 {},  {},      {}};
    const std::shared_ptr<FirstCredit> credit(
        new FirstCredit{{arrival, admission_ref(id)}, std::move(oc), "U" + std::to_string(number)});
    auto begun = chain::begin_event(*credit->oc.core, anchor, credit->unit_ref);
    if (auto *r = std::get_if<chain::BeginDisposition>(&begun)) {
        if (*r == chain::BeginDisposition::capacity_hold)
            out.result = Result::capacity;
        return out;
    }
    auto &unit = credit->unit.emplace(std::get<chain::Unit>(std::move(begun)));
    auto &prepared = credit->prepared;
    auto &staged = credit->staged;
    bool held = false;
    evaluate_event(st, s, credit->oc, anchor, unit, actions, prepared, staged, held, &out);
    if (!prepared)
        return out;
    if (held)
        out.result = Result::numeric;
    else if (auto *p = std::get_if<chain::Publication>(&*prepared)) {
        if (!p->pass || !p->children.empty() || !p->occurrences.empty() ||
            !p->named_suppressions.empty() || p->cutoff ||
            std::size_t(codec::encode_pass({*p->pass, {}}).size()) > st.limits.pass_bytes ||
            !std::ranges::all_of(staged->rules, [](const auto &rule) {
                return std::ranges::all_of(rule.accepted, [](const auto &a) {
                    return std::holds_alternative<core::RuleEffectObservation>(a.observed);
                });
            }))
            out.result = Result::unsupported;
        else {
            out.result = Result::prepared;
            out.pass = *staged;
            out.attempt = number;
            if (own)
                out.credit = credit;
        }
    } else if (std::holds_alternative<chain::RolledBack>(*prepared))
        out.result = Result::capacity;
    return out;
}

// One authoritative queue turn (§5, §6 restart order), or idle. No turn runs until start() has
// completed ([66], V1026b1-2): that is `stopped` without the latch, so a later start() lets
// turns run.
Turn RuleChainHost::step() {
    auto &st = *state_;
    if (st.stopped || !st.started)
        return {TurnOutcome::stopped, {}, {}};
    if (st.redispatch && !st.marker_hold && !dispatch_queued(st))
        return {TurnOutcome::stopped, {}, {}};
    std::vector<std::string> finished;
    auto work = read_work(st.writer,
                          [&](const SqliteWorkSession &s) { return next_work(st, s, finished); });
    if (!work) {
        st.stopped = true;
        return {TurnOutcome::stopped, {}, {}};
    }
    // A finished chain frees its place before a new arrival is opened (C22).
    for (const auto &root : finished)
        st.chains.erase(root);
    switch (work->kind) {
    case NextWork::Kind::none:
        return {TurnOutcome::idle, {}, {}};
    case NextWork::Kind::conflict:
        st.conflicted_receipts.insert_or_assign(work->arrival->receipt.value, StopCause::conflict);
        return {TurnOutcome::conflict, chain::ChainKey{st.installation, work->root}, work->root};
    case NextWork::Kind::release:
    case NextWork::Kind::pass: {
        auto &oc = st.chains.at(work->root);
        return run_unit(st, oc,
                        work->kind == NextWork::Kind::pass
                            ? chain::UnitPurpose::event_pass
                            : chain::UnitPurpose::released_occurrences,
                        work->anchor, nullptr, work->source_unit);
    }
    case NextWork::Kind::first:
        break;
    }
    const auto &arrival = *work->arrival;
    const chain::ChainKey key{st.installation, arrival.root_ref};
    auto captures = std::make_shared<Captures>();
    auto root_capture = std::make_shared<LoadedCapture>();
    root_capture->configuration =
        std::make_shared<const core::RuleConfiguration>(work->capture->configuration);
    root_capture->configuration_ref = root_capture->configuration->data().configuration_ref;
    root_capture->document = {arrival.kind, arrival.facts, work->capture->authors,
                              arrival.context_modifiers, arrival.arrival_rates};
    (*captures)[std::string(host::root_capture_ref)] = root_capture;
    const chain::EventBinding binding{key, arrival.root_ref, std::nullopt,
                                      std::string(host::root_capture_ref), std::nullopt};
    const chain::RootBinding root{binding, arrival.normalized_occurrence};
    const FirstUnit first{arrival, admission_ref(arrival.receipt)};
    auto opened = chain::open_chain(root, st.limits.profile, chain::VerifiedNew{first.admission},
                                    owner_view(st, captures));
    if (const auto *refusal = std::get_if<chain::OpenRefusal>(&opened)) {
        if (*refusal == chain::OpenRefusal::capacity_hold)
            st.held_receipts.insert(arrival.receipt.value);
        else
            st.conflicted_receipts.insert_or_assign(arrival.receipt.value, StopCause::conflict);
        return {TurnOutcome::held, key, arrival.root_ref};
    }
    OpenChain oc{key, root,  captures,    std::move(std::get<chain::OpenedChain>(opened).chain),
                 1,   false, false,       false,
                 {},  {},    std::nullopt};
    auto turn = run_unit(st, oc, chain::UnitPurpose::event_pass, binding, &first, {});
    if (turn.outcome == TurnOutcome::committed)
        st.chains.emplace(arrival.root_ref, std::move(oc));
    else if (oc.capacity)
        st.held_receipts.insert(arrival.receipt.value);
    else if (oc.conflict || oc.unavailable ||
             !st.writer_rolled_receipts.insert(arrival.receipt.value).second) {
        st.conflicted_receipts.insert_or_assign( // A second writer rollback waits.
            arrival.receipt.value, oc.stop_cause.value_or(StopCause::writer_rollback));
        // #1783: the cause of the rollback that set the stop decides, not an earlier one.
        if (oc.paused && dynamic_cast<rule_intake::PagedArrivals *>(&st.ports.arrivals))
            st.paused_receipts.insert(arrival.receipt.value);
    }
    return turn;
}

bool RuleChainHost::has_paused() const { return !state_->paused_receipts.empty(); }
// writer_rolled_receipts keeps the spent retry, so a released receipt that is rolled back again
// stops at once. A stopped host runs no turn and keeps its list for Recovery review.
void RuleChainHost::release_paused() {
    if (state_->stopped)
        return;
    for (const auto receipt : std::exchange(state_->paused_receipts, {}))
        state_->conflicted_receipts.erase(receipt);
}

// §6 selection for one receipt: its chain's history, VerifiedNew for a pending intake with no
// roots row, operation or open attempt, otherwise Unavailable (C5, C6, C7, C20, C24).
chain::OwnerSelection RuleChainHost::select(core::ReceiptId receipt) const {
    auto &st = *state_;
    auto selection = read_work(st.writer, [&](const SqliteWorkSession &s) -> chain::OwnerSelection {
        // A committed handover is no longer pending. On exact selection after
        // reopen, verify its original claim before returning the stored history.
        if (dynamic_cast<rule_intake::PagedArrivals *>(&st.ports.arrivals) &&
            (sd::CatalogWriterAccess::verified_release(s) ||
             sd::CatalogWriterAccess::verified_v30(s) || sd::CatalogWriterAccess::verified_v31(s) ||
             sd::CatalogWriterAccess::verified_v32(s) || sd::CatalogWriterAccess::verified_v33(s) ||
             sd::CatalogWriterAccess::verified_v34(s) || sd::CatalogWriterAccess::verified_v35(s) ||
             sd::CatalogWriterAccess::verified_v36(s) || sd::CatalogWriterAccess::verified_v37(s) ||
             sd::CatalogWriterAccess::verified_v38(s))) {
            using connector_intake::owner::Credit;
            const auto credit =
                connector_intake::owner::credit_for(s, receipt, bytes(st.installation));
            if (credit == Credit::inconsistent)
                return chain::Unavailable{};
            if (credit == Credit::committed) {
                const auto stored =
                    store::read_chain(s, {st.installation, rule_intake::root(receipt)});
                auto selected = select_chain(stored, st.limits);
                if (auto *chosen = std::get_if<Selected>(&selected))
                    return std::move(chosen->history);
                return chain::Unavailable{};
            }
        }
        for (Pending pending(st.ports.arrivals, s); pending.next();) {
            const auto &arrival = pending.current();
            if (arrival.receipt != receipt)
                continue;
            const auto stored = store::read_chain(s, {st.installation, arrival.root_ref});
            if (stored.root) {
                auto selected = select_chain(stored, st.limits);
                if (auto *chosen = std::get_if<Selected>(&selected))
                    return std::move(chosen->history);
                return chain::Unavailable{};
            }
            if (store::receipt_has_operation(s, receipt) ||
                store::receipt_has_open_attempt(s, st.installation, receipt) ||
                store::root_for_occurrence(s, st.installation, arrival.normalized_occurrence))
                return chain::Unavailable{};
            return chain::VerifiedNew{admission_ref(receipt)};
        }
        return chain::Unavailable{};
    });
    return selection ? std::move(*selection) : chain::OwnerSelection{chain::Unavailable{}};
}

// The durable rows of one chain, including the attempts and closures of a first unit without a
// roots row. A chain whose stored documents do not all decode (captures, their configurations
// and passes), or whose rows do not link up, has no rows: it is history_unavailable or over a
// bound to load() (C5, C16), and unknown never becomes a known value (advisor 1026.9). A chain
// without a roots row has no admitted profile or limits; ChainRows says how to read those.
std::optional<ChainRows> RuleChainHost::rows(const chain::ChainKey &key) const {
    auto &st = *state_;
    auto read = read_work(st.writer, [&](const SqliteWorkSession &s) {
        auto chain_rows = store::read_chain(s, key, true, false);
        const auto done = terminal(st.ports.milestones, s, chain_rows);
        return std::pair{std::move(chain_rows), done};
    });
    const auto *stored = read ? &read->first : nullptr;
    if (!stored || (!stored->root && stored->attempts.empty()))
        return std::nullopt;
    ChainRows out;
    out.key = key;
    out.terminal = read->second;
    if (stored->root)
        out.admitted_profile = stored->root->profile;
    try {
        std::map<std::string, codec::CaptureDocument> documents;
        for (const auto &[ref, row] : stored->captures) {
            // Every capture's configuration must read too, a child's in-force one included.
            const auto configuration = stored->configurations.find(row.configuration_ref);
            if (configuration == stored->configurations.end())
                return std::nullopt;
            (void)decode_rule_configuration(configuration->second);
            documents.emplace(ref, codec::decode_capture(row.document));
        }
        if (!stored->events.empty()) {
            const auto &root_capture = stored->events.front().event.binding.capture;
            const auto row = stored->captures.find(root_capture);
            if (row == stored->captures.end())
                return std::nullopt;
            const auto configuration = stored->configurations.find(row->second.configuration_ref);
            if (configuration == stored->configurations.end())
                return std::nullopt;
            out.limits = decode_rule_configuration(configuration->second).data().generation;
        }
        for (const auto &event : stored->events) {
            const auto document = documents.find(event.event.binding.capture);
            if (document == documents.end())
                return std::nullopt;
            out.events.push_back({event.event, event.receipt, document->second.context_modifiers});
        }
        for (const auto &unit : stored->units) {
            std::optional<core::RuleCommittedPass> pass;
            if (unit.pass_document)
                pass = decode_stored_pass(unit).pass;
            out.units.push_back({unit.unit, unit.sequence, unit.purpose, unit.anchor, unit.receipt,
                                 unit.operation_ref, std::move(pass)});
        }
    } catch (const std::exception &) {
        return std::nullopt;
    }
    for (const auto &attempt : stored->attempts)
        out.attempts.push_back({attempt.unit, attempt.anchor, attempt.receipt});
    for (const auto &closure : stored->closures)
        out.closures.push_back(
            {closure.unit, static_cast<ClosureKind>(closure.kind), closure.decision});
    for (const auto &end : stored->ends)
        out.ends.push_back({static_cast<EndKind>(end.kind), end.decision});
    for (const auto &c : stored->cancellations)
        out.cancellations.push_back({c.event, static_cast<CancellationKind>(c.kind), c.unit});
    for (const auto &o : stored->occurrences)
        out.occurrences.push_back({{o.source_unit, o.occurrence, o.ordinal},
                                   static_cast<OccurrenceDisposition>(o.disposition),
                                   o.event});
    if (stored->cutoff) {
        const auto last = std::ranges::find_if(stored->events, [&](const auto &e) {
            return e.event.binding.event == stored->cutoff->last_event;
        });
        if (last == stored->events.end() || stored->cutoff->reason > 2)
            return std::nullopt;
        out.cutoff =
            chain::Cutoff{key, stored->events.front().event.binding.capture, last->event,
                          out.limits, static_cast<chain::CutoffReason>(stored->cutoff->reason)};
    }
    return out;
}

// §4 Reads: preflight one chain's documents, then open it in a scratch core. `none` when it
// opens; capacity_hold, resource_limit or history_unavailable otherwise (C5, C16, A1).
ChainRefusal RuleChainHost::load(const chain::ChainKey &key) const {
    auto &st = *state_;
    auto refusal = read_work(st.writer, [&](const SqliteWorkSession &s) {
        return load_answer(st, store::read_chain(s, key));
    });
    return refusal.value_or(ChainRefusal::unavailable);
}

std::vector<chain::ChainKey> RuleChainHost::open_chains() const {
    std::vector<chain::ChainKey> out;
    for (const auto &[root, oc] : state_->chains)
        out.push_back(oc.key);
    return out;
}

// I1026-AUD: cutoff notices are derived from `_cutoffs` rows (their delivery jobs carry them,
// [63]); ceiling notices are kept in memory until the durable follow-up. A failed read is
// nullopt, never an empty list ([73]).
std::optional<std::vector<Notice>> RuleChainHost::notices() const {
    auto &st = *state_;
    auto derived = read_work(st.writer, [&](const SqliteWorkSession &s) {
        std::vector<Notice> out;
        for (const auto &root : store::chain_roots(s, st.installation)) {
            const auto stored = store::read_chain(s, {st.installation, root}, true, false);
            if (!stored.cutoff)
                continue;
            const auto last = std::ranges::find_if(stored.events, [&](const auto &e) {
                return e.event.binding.event == stored.cutoff->last_event;
            });
            if (last == stored.events.end())
                continue; // An unlinked cutoff has no known ordinal (R1026b1-6).
            out.push_back({NoticeKind::cutoff, stored.key, last->event.ordinal});
        }
        return out;
    });
    if (!derived)
        return std::nullopt;
    auto out = std::move(*derived);
    out.insert(out.end(), st.notices.begin(), st.notices.end());
    return out;
}

// I1026-AUD: one cutoff audit per `_cutoffs` row and one decision audit per closure or `_ends`
// row with a decision_ref, from rows; conflict audits and the decision audits with their
// principal ([77]) are kept in memory. A decision this process made is listed once, from memory,
// with its principal; after a restart only its row is left, without one. A failed read is
// nullopt, never an empty list ([73]).
std::optional<std::vector<Audit>> RuleChainHost::audits() const {
    auto &st = *state_;
    auto derived = read_work(st.writer, [&](const SqliteWorkSession &s) {
        std::vector<Audit> out;
        for (const auto &root : store::chain_roots(s, st.installation)) {
            const auto stored = store::read_chain(s, {st.installation, root}, true, false);
            if (stored.cutoff)
                out.push_back({AuditKind::cutoff, stored.key, stored.cutoff->last_event,
                               std::nullopt, std::nullopt, std::nullopt});
            const auto decision = [&](const std::string &ref) {
                const bool kept = std::ranges::any_of(st.audits, [&](const Audit &a) {
                    return a.kind == AuditKind::decision && a.chain == stored.key && a.ref == ref;
                });
                if (!kept)
                    out.push_back({AuditKind::decision, stored.key, ref, std::nullopt, std::nullopt,
                                   std::nullopt});
            };
            for (const auto &closure : stored.closures)
                if (closure.decision)
                    decision(*closure.decision);
            for (const auto &end : stored.ends)
                if (end.decision)
                    decision(*end.decision);
        }
        return out;
    });
    if (!derived)
        return std::nullopt;
    auto out = std::move(*derived);
    out.insert(out.end(), st.audits.begin(), st.audits.end());
    return out;
}

// The core's view of one event, on a scratch copy of the chain opened from its rows, so the
// live chain is never touched. An event that could begin is nullopt ([74], 1026.12 Q1026-BD):
// its trial unit is finished rolled_back and nothing is kept.
std::optional<chain::BeginDisposition>
RuleChainHost::begin_disposition(const chain::ChainKey &key, const std::string &event) const {
    auto &st = *state_;
    using Answer = std::optional<chain::BeginDisposition>;
    auto disposition = read_work(st.writer, [&](const SqliteWorkSession &s) -> Answer {
        const auto stored = store::read_chain(s, key);
        auto selected = select_chain(stored, st.limits);
        auto *chosen = std::get_if<Selected>(&selected);
        if (!chosen)
            return chain::BeginDisposition::history_unavailable;
        auto opened = chain::open_chain(chosen->history.root, st.limits.profile, chosen->history,
                                        owner_view(st, chosen->captures));
        auto *open = std::get_if<chain::OpenedChain>(&opened);
        if (!open) // As load(): a capacity hold stays one (R1026b1-4 (ii)).
            return std::get<chain::OpenRefusal>(opened) == chain::OpenRefusal::capacity_hold
                       ? chain::BeginDisposition::capacity_hold
                       : chain::BeginDisposition::history_unavailable;
        const auto found = std::ranges::find_if(
            chosen->history.events, [&](const auto &e) { return e.binding.event == event; });
        if (found == chosen->history.events.end())
            return chain::BeginDisposition::not_admitted;
        auto begun = chain::begin_event(open->chain, found->binding, "rule-chain.probe");
        if (const auto *refused = std::get_if<chain::BeginDisposition>(&begun))
            return *refused;
        (void)chain::finish_unit(std::get<chain::Unit>(std::move(begun)), {},
                                 core::RuleCompletion::rolled_back);
        return std::nullopt;
    });
    return disposition.value_or(Answer{chain::BeginDisposition::history_unavailable});
}

namespace {
// One chain's Recovery review item, or none when it is not held (§6, [75], [76], [81], [84]).
// Two classifiers share it (round 6, the owner's; 1026.21, 1026.23, 1026.27):
// - listing (strict = false), for review() only: rows that do not read and a classification that
//   throws become items (1026.20, [76], [81]);
// - strict (strict = true), for every decision's read phase (resume, end_chains): nothing is
//   caught, so decide_work answers a non-SQL exception not_offered and a SqliteWorkFailure
//   unavailable, with nothing written (1026.21).
// Precedence: rows that do not read; a rooted chain the host cannot open; an open attempt; a stop
// (the in-memory state); an uncleared marker with pending events; then, through next_work_hold, a
// capacity hold (no item, 1026.29) and the group owner blocking the next work ([84], 1026.28).
// The stop is known before any port read (memory_stop()), so terminal() reads the group owner
// only for a chain that is not stopped; the marker is read only after the cannot-open,
// open-attempt and stop checks, and next_work_hold() reads the group owner only for a chain
// neither holds (V1026b2-15, V1026b2-17, V1026b2-18; 1026.31, 1026.33). Read only; a
// SqliteWorkFailure always propagates.
// The attempts of a reviewed contribution (phase 3) are not listed (store::first_units). By
// its chain key such a root gives an item without a chain, which no decision takes. Only the
// reviewer's Resume offers and closes it (#1611, 1330.7).
std::optional<HeldItem> item_of(host::HostState &st, const SqliteWorkSession &s,
                                const chain::ChainKey &key, MarkerRead &marker, bool strict) {
    const auto read = strict ? std::optional{store::read_chain(s, key)} : read_rows(s, key);
    if (!read) // Its rows do not read, so load() itself is unavailable ([81]).
        return HeldItem{key, std::nullopt, HoldReason::history_unavailable, {}, {},
                        {},  std::nullopt, ChainRefusal::unavailable};
    const auto &stored = *read;
    const bool chain_stopped = memory_stop(st, key);
    if (terminal_unless_stopped(st, s, stored, chain_stopped))
        return std::nullopt;
    if (stored.root) {
        // [81] (R1026b2-2): classified as load() does. A chain open in the host is checked for
        // readable history only (it is not reopened); any other chain is also opened in a
        // scratch core, so one the core refuses is listed, never left out.
        const auto answer =
            strict ? current_answer(st, key.root, stored) : classify(st, key.root, stored);
        if (answer != ChainRefusal::none)
            return HeldItem{key,
                            std::nullopt,
                            HoldReason::history_unavailable,
                            {Offer::end_chain},
                            {},
                            {},
                            std::nullopt,
                            answer};
    }
    const auto attempt = open_attempt_of(stored);
    if (!stored.root) {
        // An intake root names the one receipt of its attempts. Any other or missing receipt is
        // damage: closing such an attempt could release another live event (1611.5). The item
        // names the root and offers nothing.
        if (key.root.starts_with("rule-intake:") &&
            std::ranges::any_of(stored.attempts, [&](const auto &a) {
                return !a.receipt || rule_intake::root(*a.receipt) != key.root;
            }))
            return HeldItem{
                std::nullopt, std::nullopt, HoldReason::history_unavailable,  {}, key.root,
                {},           std::nullopt, ChainRefusal::history_unavailable};
        if (attempt)
            return HeldItem{std::nullopt,    attempt->receipt,  HoldReason::first_unit,
                            {Offer::resume}, attempt->unit,     {},
                            std::nullopt,    ChainRefusal::none};
        if (const auto stopped = stopped_first_unit(st, stored))
            return HeldItem{std::nullopt,
                            stopped->first,
                            HoldReason::automatic_attempts_stopped,
                            {Offer::resume},
                            stopped->second,
                            {},
                            st.conflicted_receipts.at(stopped->first.value),
                            ChainRefusal::none};
        return std::nullopt;
    }
    auto pending = pending_events(stored);
    if (attempt)
        return HeldItem{key,
                        attempt->receipt,
                        HoldReason::open_attempt,
                        {Offer::resume, Offer::end_chain},
                        attempt->unit,
                        std::move(pending),
                        std::nullopt,
                        ChainRefusal::none};
    const auto open = st.chains.find(key.root);
    const OpenChain *oc = open == st.chains.end() ? nullptr : &open->second;
    if (chain_stopped)
        return HeldItem{key,
                        std::nullopt,
                        HoldReason::automatic_attempts_stopped,
                        {Offer::resume, Offer::end_chain},
                        oc->stopped_attempt,
                        std::move(pending),
                        oc->stop_cause,
                        ChainRefusal::none};
    if (!pending.empty() && marker()) // The marker's only read on this path (V1026b2-18).
        return HeldItem{
            key,          std::nullopt,      HoldReason::restore_marker, {}, {}, std::move(pending),
            std::nullopt, ChainRefusal::none};
    // 1026.29: a capacity hold retries automatically (C18) and is not a review item. [84]
    // (1026.28): the group owner blocks the next work.
    if (next_work_hold(st, oc, s, stored) == WorkHold::groups)
        return HeldItem{key,
                        std::nullopt,
                        HoldReason::groups_unavailable,
                        {Offer::end_chain},
                        {},
                        {},
                        std::nullopt,
                        ChainRefusal::none};
    return std::nullopt;
}
std::optional<HeldItem> chain_item(host::HostState &st, const SqliteWorkSession &s,
                                   const chain::ChainKey &key, MarkerRead &marker) {
    return item_of(st, s, key, marker, false);
}
std::optional<HeldItem> strict_item(host::HostState &st, const SqliteWorkSession &s,
                                    const chain::ChainKey &key, MarkerRead &marker) {
    return item_of(st, s, key, marker, true);
}
} // namespace

// Recovery review (§6): the held work, one item per non-terminal chain or first unit, read on
// one rolled-back session. An open attempt offers resume and, with a roots row, end_chain (C4,
// C24: a first unit offers only resume). Under an uncleared marker a chain with pending events
// lists them by ordinal (C25). A pending intake whose root configuration does not resolve is
// held with no offer (C27). A chain whose history does not read is its own history_unavailable
// item ([76]): end_chain is offered when it has a roots row, since `_ends` and kind 2 closures
// need only raw refs; a chain whose rows do not read at all offers nothing. nullopt only when
// the listing read fails ([73]).
std::optional<std::vector<HeldItem>> RuleChainHost::review() const {
    auto &st = *state_;
    return read_work(st.writer, [&](const SqliteWorkSession &s) {
        std::vector<HeldItem> out;
        MarkerRead marker(s);
        const auto rooted = unfinished(st, s);
        const auto rootless = store::first_units(s, st.installation);
        std::set<std::string> roots(rooted.begin(), rooted.end()); // In key order.
        roots.insert(rootless.begin(), rootless.end());
        // First units that gave no item: every attempt is closed and none is stopped (#1885). One
        // that is still pending is listed below if its arrival does not resolve.
        std::set<std::string> closed;
        for (const auto &root : roots)
            if (auto item = chain_item(st, s, {st.installation, root}, marker))
                out.push_back(std::move(*item));
            else if (std::ranges::binary_search(rootless, root))
                closed.insert(root);
        if (!st.ports.actions.undispatched(s)) // [78]: dispatch is held.
            out.push_back({std::nullopt,
                           std::nullopt,
                           HoldReason::dispatch_unavailable,
                           {},
                           {},
                           {},
                           std::nullopt,
                           ChainRefusal::none});
        for (Pending pending(st.ports.arrivals, s); pending.next();) {
            const auto &arrival = pending.current();
            const bool unlisted = closed.contains(arrival.root_ref);
            if (roots.contains(arrival.root_ref) && !unlisted)
                continue; // Classified above. No second read (#1611).
            const auto first = unlisted ? std::optional(store::StoredChain{})
                                        : read_rows(s, {st.installation, arrival.root_ref});
            if (!first || first->root || !first->attempts.empty() ||
                store::receipt_has_operation(s, arrival.receipt))
                continue; // Listed above with its chain or attempts.
            if (st.conflicted_receipts.contains(arrival.receipt.value)) {
                out.push_back({std::nullopt,
                               arrival.receipt,
                               HoldReason::automatic_attempts_stopped,
                               {Offer::resume},
                               arrival.root_ref,
                               {},
                               st.conflicted_receipts.at(arrival.receipt.value),
                               ChainRefusal::none});
                continue;
            }
            const auto resolved = st.ports.arrivals.resolve(s, arrival.receipt);
            if (resolved.status != Resolution::resolved || !resolved.capture)
                out.push_back({std::nullopt,
                               arrival.receipt,
                               HoldReason::no_root_capture,
                               {},
                               {},
                               {},
                               std::nullopt,
                               ChainRefusal::none});
        }
        return out;
    });
}

namespace {} // namespace

// Resume (§6, C4, C28) acts on the held item as review() lists it now ([79], [83]): a chain by its
// key, a first unit without a roots row by its receipt, and the attempt by its unit ref (refs are
// per chain, §3). One decision, dispatched by the item's current strict classification (round 6,
// the owner's; 1026.21, 1026.23, 1026.27):
// - an open attempt (open_attempt, or first_unit): closure kind 1 with the decision ref; the chain
//   reopens by keyed lookup and the work runs once as a fresh attempt, or a first unit becomes
//   VerifiedNew again (C4, C28);
// - a stopped hold (automatic_attempts_stopped, [75], [80]): nothing durable is written; after
//   COMMIT exactly one further automatic attempt is released and the decision's audit, with its
//   cause, is kept in memory (I1026-AUD). The I1026-RB anchor is kept, so that attempt rolled back
//   holds the unit again;
// - anything else is not_offered. A classification that throws is not_offered and a
//   SqliteWorkFailure unavailable (decide_work's read phase); a refusal never leads into another
//   write path.
ChainRefusal RuleChainHost::resume(const HeldItem &item, const Decision &decision) {
    auto &st = *state_;
    enum class Path { closure, release_chain, release_first_unit };
    std::optional<Path> path;
    std::optional<chain::ChainKey> target;
    std::optional<StopCause> cause;
    std::optional<store::StoredChain> after;
    const auto read = [&](const SqliteWorkSession &s) {
        MarkerRead marker(s);
        const auto take = [&](const HeldItem &now, const chain::ChainKey &key) {
            if (now.attempt_unit != item.attempt_unit)
                return;
            if (now.reason == HoldReason::open_attempt || now.reason == HoldReason::first_unit)
                path = Path::closure;
            else if (now.reason == HoldReason::automatic_attempts_stopped)
                path = now.chain ? Path::release_chain : Path::release_first_unit;
            else
                return;
            target = key;
            cause = now.cause;
        };
        if (item.chain) {
            if (item.chain->installation != st.installation)
                return ChainRefusal::not_offered;
            if (const auto now = strict_item(st, s, *item.chain, marker); now && now->chain)
                take(*now, *item.chain);
        } else if (item.receipt) {
            for (const auto &root : store::first_units(s, st.installation)) {
                const chain::ChainKey key{st.installation, root};
                if (const auto now = strict_item(st, s, key, marker);
                    now && !now->chain && now->receipt == item.receipt) {
                    take(*now, key);
                    break;
                }
            }
            // A stopped first unit that wrote no attempt is listed by its receipt and root ref.
            if (!path && st.conflicted_receipts.contains(item.receipt->value))
                for (Pending pending(st.ports.arrivals, s); pending.next();) {
                    const auto &arrival = pending.current();
                    if (arrival.receipt == *item.receipt && arrival.root_ref == item.attempt_unit) {
                        const auto first =
                            store::read_chain(s, {st.installation, arrival.root_ref});
                        if (!first.root && first.attempts.empty()) {
                            path = Path::release_first_unit;
                            cause = st.conflicted_receipts.at(item.receipt->value);
                        }
                    }
                }
        }
        return path ? ChainRefusal::none : ChainRefusal::not_offered;
    };
    const auto write = [&](const SqliteWorkSession &s) {
        if (*path != Path::closure)
            return; // A release writes nothing durable.
        store::insert_closure(s, *target, item.attempt_unit, 1, decision.decision_ref);
        after = store::read_chain(s, *target);
    };
    const auto resumed = decide_work(st, read, write);
    if (resumed != ChainRefusal::none)
        return resumed;
    switch (*path) {
    case Path::closure:
        audit_decision(st, after->key, decision);
        if (after->root)
            (void)open_stored(st, *after);
        break;
    case Path::release_chain: {
        auto &oc = st.chains.at(target->root);
        oc.conflict = false;
        oc.unavailable = false;
        audit_decision(st, oc.key, decision, cause);
        break;
    }
    case Path::release_first_unit:
        audit_decision(st, std::nullopt, decision, cause);
        st.conflicted_receipts.erase(item.receipt->value);
        st.paused_receipts.erase(item.receipt->value);
        break;
    }
    return ChainRefusal::none;
}

// End chain (§6, [21], [40]; C4, C31): in one transaction for the whole batch, each chain's open
// attempt gets closure kind 2 and the chain an `_ends` kind 0 row, both with the one decision
// ref; committed effects stay. The batch is not_offered, and writes nothing, when a key names no
// chain with a roots row (a first unit, C24), a chain already terminal, or a chain whose rows do
// not read. Every write needs only raw refs ([76]). Ended chains leave the host.
ChainRefusal RuleChainHost::end_chains(std::span<const chain::ChainKey> keys,
                                       const Decision &decision) {
    auto &st = *state_;
    if (keys.empty())
        return ChainRefusal::not_offered;
    // Read phase: every key is checked, and its open attempts collected, before any write.
    struct Planned {
        chain::ChainKey key;
        std::vector<std::string> open;    // Its open attempts, closed with kind 2.
        std::optional<HoldReason> reason; // [84] (1026.25): as review() lists it now, or none.
    };
    std::vector<Planned> plan;
    const auto read = [&](const SqliteWorkSession &s) {
        plan.clear();
        MarkerRead marker(s);
        for (const auto &key : keys) {
            if (key.installation != st.installation)
                return ChainRefusal::not_offered;
            // V1026b2-8 (T1026b2-F21): a key named twice is not endable the second time (the
            // first makes the chain terminal), so the batch is refused here, in the read phase,
            // before any write; the work phase keeps its conflict answer for a write that fails.
            if (std::ranges::any_of(plan,
                                    [&](const Planned &planned) { return planned.key == key; }))
                return ChainRefusal::not_offered;
            // Strict (round 6): a read or classification that throws is not_offered for the
            // whole batch, a SqliteWorkFailure unavailable; nothing is written (1026.21).
            const auto rows = std::optional{store::read_chain(s, key, true, false)};
            // A stopped chain is classified before the group owner is read, so a failing owner
            // read cannot refuse it (V1026b2-17, 1026.33). The marker is read only in
            // strict_item(), after the open-attempt and stop checks (V1026b2-18).
            if (!rows->root || terminal_unless_stopped(st, s, *rows, memory_stop(st, key)))
                return ChainRefusal::not_offered;
            std::vector<std::string> open;
            for (const auto &attempt : rows->attempts)
                if (std::ranges::none_of(rows->units,
                                         [&](const auto &u) { return u.unit == attempt.unit; }) &&
                    std::ranges::none_of(rows->closures,
                                         [&](const auto &c) { return c.unit == attempt.unit; }))
                    open.push_back(attempt.unit);
            const auto item = strict_item(st, s, key, marker);
            plan.push_back(
                {key, std::move(open), item ? std::optional{item->reason} : std::nullopt});
        }
        return ChainRefusal::none;
    };
    const auto write = [&](const SqliteWorkSession &s) {
        for (const auto &planned : plan) {
            for (const auto &unit : planned.open)
                store::insert_closure(s, planned.key, unit, 2, decision.decision_ref);
            (void)s.execute({"INSERT INTO main.subathon_rule_chain_ends(installation_ref,root_ref,"
                             "kind,decision_ref,unit_ref) VALUES(?,?,0,?,NULL)",
                             {bytes(planned.key.installation), bytes(planned.key.root),
                              bytes(decision.decision_ref)}});
        }
    };
    const auto ended = decide_work(st, read, write);
    if (ended != ChainRefusal::none)
        return ended;
    for (const auto &planned : plan) {
        st.chains.erase(planned.key.root);
        audit_decision(st, planned.key, decision, std::nullopt, planned.reason);
    }
    return ChainRefusal::none;
}

// §6 step 2 (C19, C25): the restore owner records its marker through this repository; from
// then on generation and dispatch are held, in this process at once.
ChainRefusal RuleChainHost::record_marker(const std::string &marker_ref) {
    auto &st = *state_;
    const auto recorded = decide_work(
        st, [](const SqliteWorkSession &) { return ChainRefusal::none; }, // Nothing to read.
        [&](const SqliteWorkSession &s) {
            (void)s.execute({"INSERT INTO main.subathon_restore_markers(marker_ref) VALUES(?)",
                             {bytes(marker_ref)}});
        });
    if (recorded == ChainRefusal::none)
        st.marker_hold = true;
    return recorded;
}

// Recovery review clears a marker with an audited decision ([77]): a marker that does not exist
// or is already cleared is not_offered. The hold lifts when no uncleared marker remains.
ChainRefusal RuleChainHost::clear_marker(const std::string &marker_ref, const Decision &decision) {
    auto &st = *state_;
    bool held = true;
    const auto read = [&](const SqliteWorkSession &s) {
        const auto rows =
            s.execute({"SELECT (SELECT count(*) FROM main.subathon_rule_chain_clearances c WHERE "
                       "c.marker_ref=m.marker_ref) FROM main.subathon_restore_markers m WHERE "
                       "m.marker_ref=?",
                       {bytes(marker_ref)}});
        return rows.size() == 1 && rows.front()[0].toLongLong() == 0 ? ChainRefusal::none
                                                                     : ChainRefusal::not_offered;
    };
    const auto write = [&](const SqliteWorkSession &s) {
        (void)s.execute({"INSERT INTO main.subathon_rule_chain_clearances(marker_ref,"
                         "decision_ref) VALUES(?,?)",
                         {bytes(marker_ref), bytes(decision.decision_ref)}});
        held = store::uncleared_marker(s);
    };
    const auto cleared = decide_work(st, read, write);
    if (cleared != ChainRefusal::none)
        return cleared;
    st.marker_hold = held;
    if (!held)
        st.redispatch = true; // [78]: the withheld jobs dispatch once, from the recovery read.
    audit_decision(st, std::nullopt, decision);
    return ChainRefusal::none;
}

// The owner reports capacity: each chain or first unit held by a 153B rollback gets one more
// automatic attempt (C18).
void RuleChainHost::capacity_reported() {
    for (auto &[root, oc] : state_->chains)
        oc.capacity = false;
    state_->held_receipts.clear();
}

} // namespace subathon::server::rule_chain_state
