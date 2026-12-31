// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// MODIFIER-006 A (#225): the saved live bonus at a restart, docs/contracts/modifier-restart-v1.md.
// Each case gets a fresh store whose W1 is staged. Timer facts and clock mode come from the test's
// clock owner and never from stored fields. Every expected value is worked out by hand.
#include "../modifier_005/fixture.hpp"

#include <array>

#if __has_include(<subathon/server/modifier_recovery.hpp>)
#include <subathon/server/modifier_recovery.hpp>
#endif

namespace modifier_006_fixture {
namespace activation = modifier_005_fixture::activation;
namespace finance = modifier_005_fixture::finance;
namespace review = modifier_005_fixture::review;
namespace core = subathon::core;
using namespace subathon::server;
using modifier_005_fixture::Case;
using qt_test_support::require;
using Input = core::DowntimeRecoveryInput;
using Policy = core::DowntimePolicy;
using Mode = core::ModifierClockMode;
using Events = std::vector<core::ModifierRuleCandidate>;
constexpr auto Active = Mode::ActiveSubathon, Real = Mode::RealElapsed;

enum class Refusal { missing, invalid, stale, core_invalid_input, core_review_pending };
struct Projection {
    core::ModifierInstance saved;
    std::optional<std::int64_t> remaining;
    std::optional<Mode> mode;
    Events events{};
    bool review_pending{}, unknown{};
};
using Answer = std::variant<Projection, Refusal>;

#if __has_include(<subathon/server/modifier_recovery.hpp>)
using Binding = ModifierRestartBinding;
inline Answer ask(const SqliteWorkSession &s, const Input &input, const Binding &binding) {
    const auto result = preview_modifier_restart(s, input, binding);
    if (const auto *refused = std::get_if<ModifierRestartRefusal>(&result))
        return *refused == ModifierRestartRefusal::invalid ? Refusal::invalid : Refusal::stale;
    if (const auto *refused = std::get_if<core::RecoveryPreviewRefusal>(&result)) {
        require(*refused != core::RecoveryPreviewRefusal::InputLimit, "No case is over a limit");
        return *refused == core::RecoveryPreviewRefusal::InvalidInput
                   ? Refusal::core_invalid_input
                   : Refusal::core_review_pending;
    }
    const auto &p = std::get<ModifierRestartProposal>(result);
    return Projection{p.projection.value.revision, p.projection.value.remaining_ms,
                      p.projection.value.mode,     p.projection.events,
                      p.timer_review_pending,      p.remaining_unknown};
}
#else
// Before the operation exists: only the raw saved head and its remaining time, or its absence.
struct Binding {
    core::RecoveryBasis basis;
    std::string definition_ref;
    std::string definition_revision_ref;
    ModifierInstanceKey instance;
    std::optional<Mode> mode;
};
inline Answer ask(const SqliteWorkSession &s, const Input &, const Binding &binding) {
    const auto head = SqliteModifierActivationStore(s).live_instance(binding.definition_ref);
    if (!head)
        return Refusal::missing;
    return Projection{head->instance, head->instance.remaining_ms, {}};
}
#endif

// UTC 1000 to `restart` with a qualified gap and complete, empty schedule coverage.
inline Input facts(Policy policy, std::int64_t restart = 61000, std::int64_t main = 3540000) {
    return {.basis = {"lineage-A", "checkpoint-A", "cfg-apply-A", "facts-A"},
            .policy = policy,
            .timer = finance::timer(finance::Life::Active, main),
            .config = {core::TimerEndMode::Grace, 120000, core::GraceReuse::Fresh, {}},
            .pause = {},
            .checkpoint = {"offline-checkpoint", core::RecoveryUtcInstant{1000}},
            .restart = {"restart", core::RecoveryUtcInstant{restart}},
            .gap = core::RecoveryContinuousGap{"gap-A", {1000}, {restart}},
            .schedule = core::RecoveryScheduleCoverage{"schedule-A", "delivery-A", {}, {}, {}}};
}
inline Binding bind(std::optional<Mode> mode, ModifierInstanceKey instance = {"I", "j1"},
                    std::string definition_revision = "z-old") {
    return {facts(Policy::Freeze).basis, "D", std::move(definition_revision), std::move(instance),
            mode};
}

inline Answer read(Case &c, const Input &input, const Binding &binding) {
    return c.read([&](const auto &s) { return ask(s, input, binding); });
}
inline void refused(const Answer &answer, Refusal expected, const std::string &what) {
    require(std::holds_alternative<Refusal>(answer), what + ": refused without a projection");
    require(std::get<Refusal>(answer) == expected, what + ": the expected refusal");
}
struct Flags {
    bool review_pending{}, unknown{};
};
// The remaining time is compared first, then the whole saved revision, mode, events and flags.
inline void projected(const Answer &answer, std::optional<std::int64_t> remaining, Mode mode,
                      const std::string &what, Flags flags = {}, const Events &events = {},
                      const core::ModifierInstance &saved = activation::checkpointed_instance) {
    const auto text = [](const auto &ms) { return ms ? std::to_string(*ms) : "unknown"; };
    const auto *p = std::get_if<Projection>(&answer);
    require(p, what + ": projected");
    require(p->remaining == remaining,
            what + ": remaining " + text(p->remaining) + ", expected " + text(remaining));
    require(p->saved == saved, what + ": the whole captured revision stays as saved");
    require(p->mode == mode && p->events == events, what + ": clock mode and events");
    require(p->review_pending == flags.review_pending && p->unknown == flags.unknown,
            what + ": timer review and unknown duration are separate");
}
inline std::optional<SqliteModifierInstanceRevision> live(Case &c) {
    return c.read(
        [](const auto &s) { return SqliteModifierActivationStore(s).live_instance("D"); });
}

inline void counts_a_minute(Case &c) {
    c.config("cfg-A");
    c.live_original();
    const auto arrival = modifier_005_fixture::arrival_a();
    (void)c.original(arrival, modifier_005_fixture::award());
    const auto context = c.retained("ctx-A");
    const auto input = facts(Policy::CountElapsed);
    c.db.restart();
    projected(read(c, input, bind(Active)), 120000, Active, "first read");
    projected(read(c, input, bind(Active)), 120000, Active, "second read");
    c.db.restart();
    projected(read(c, input, bind(Active)), 120000, Active, "next restart");
    require(live(c)->instance == activation::checkpointed_instance, "The saved 180000 remains");
    const auto receipt = c.receipt(arrival.identity);
    require(receipt && receipt->attempts.size() == 1, "One original receipt attempt");
    require(context && c.retained("ctx-A") == context, "The arrival context keeps its bytes");
}

inline void restore_with_freeze(Case &c) {
    c.live_original();
    c.db.write([](const auto &s) {
        (void)SqliteModifierActivationStore(s).append_definition(activation::new_definition,
                                                                 "z-old");
    });
    c.db.restart();
    const auto input = facts(Policy::Freeze);
    projected(read(c, input, bind(Real)), 120000, Real, "real time");
    projected(read(c, input, bind(Active)), 180000, Active, "active time");
}

// Main 10000 and Grace 120000 progress for 130000 of the 200000 offline.
inline void through_grace(Case &c) {
    c.live_original();
    c.db.restart();
    const auto input = facts(Policy::CountElapsed, 201000, 10000);
    projected(read(c, input, bind(Active)), 50000, Active, "active time");
    projected(read(c, input, bind(Real)), 0, Real, "real time", {},
              {{core::ModifierRuleEvent::Expired,
                {"lineage-A", "restart", 201000},
                "I",
                "j1",
                core::RecoveryUtcInstant{181000}}});
}

inline void review_of_a_known_gap(Case &c) {
    c.live_original();
    c.db.restart();
    const auto input = facts(Policy::Review);
    projected(read(c, input, bind(Real)), 120000, Real, "real time", {.review_pending = true});
    projected(read(c, input, bind(Active)), 180000, Active, "active time",
              {.review_pending = true});
}

inline void unknown_gap_with_freeze(Case &c) {
    c.live_original();
    c.db.restart();
    auto input = facts(Policy::Freeze);
    input.gap = core::RecoveryGapUnavailable::Discontinuous;
    projected(read(c, input, bind(Real)), {}, Real, "real time", {.unknown = true});
    projected(read(c, input, bind(Active)), 180000, Active, "active time");
}

inline void count_without_schedule(Case &c) {
    c.live_original();
    c.db.restart();
    auto input = facts(Policy::CountElapsed);
    input.schedule = core::RecoveryScheduleUnavailable::Coverage;
    const Flags pending{.review_pending = true};
    projected(read(c, input, bind(Real)), 120000, Real, "real time", pending);
    projected(read(c, input, bind(Active)), 180000, Active, "active time", pending);
    input.gap = core::RecoveryGapUnavailable::Unknown;
    projected(read(c, input, bind(Real)), {}, Real, "real time, unknown gap", {true, true});
    projected(read(c, input, bind(Active)), 180000, Active, "active time, unknown gap", pending);
}

inline void old_or_terminal(Case &c) {
    c.live_original();
    c.db.restart();
    const auto input = facts(Policy::CountElapsed);
    const auto stale = [&](const Binding &binding, const std::string &what) {
        refused(read(c, input, binding), Refusal::stale, what);
    };
    stale(bind(Active, {"I", "j0"}), "older revision");
    stale(bind(Active, {"J", "j1"}), "other instance");
    stale(bind(Active, {"I", "j1"}, "a-new"), "other captured definition");
    c.replace();
    c.db.restart();
    stale(bind(Active), "replaced instance");
    projected(read(c, input, bind(Active, {"J", "k0"}, "a-new")), 540000, Active, "replacement", {},
              {}, activation::k0);
    c.expire();
    c.db.restart();
    stale(bind(Active, {"J", "k0"}, "a-new"), "revision before expiry");
    stale(bind(Active, {"J", "k1"}, "a-new"), "terminal zero");
}

inline void basis_shape_and_preview(Case &c) {
    c.live_original();
    c.db.restart();
    const auto input = facts(Policy::CountElapsed);
    const std::array<std::string &(*)(Binding &), 8> refs{
        [](Binding &b) -> std::string & { return b.basis.timer_lineage; },
        [](Binding &b) -> std::string & { return b.basis.checkpoint_ref; },
        [](Binding &b) -> std::string & { return b.basis.configuration_revision; },
        [](Binding &b) -> std::string & { return b.basis.facts_bundle_ref; },
        [](Binding &b) -> std::string & { return b.definition_ref; },
        [](Binding &b) -> std::string & { return b.definition_revision_ref; },
        [](Binding &b) -> std::string & { return b.instance.instance_ref; },
        [](Binding &b) -> std::string & { return b.instance.revision_ref; }};
    const auto with = [&](std::size_t field, std::string value) {
        auto binding = bind(Active);
        refs[field](binding) = std::move(value);
        return read(c, input, binding);
    };
    for (std::size_t field = 0; field < refs.size(); ++field) {
        const auto name = "reference " + std::to_string(field);
        if (field < 4)
            refused(with(field, "other"), Refusal::stale, name + " differs");
        refused(with(field, ""), Refusal::invalid, name + " empty");
        refused(with(field, std::string(4096, 'r')), Refusal::stale, name + " at the bound");
        refused(with(field, std::string(4097, 'r')), Refusal::invalid, name + " over the bound");
    }
    refused(read(c, input, bind({})), Refusal::invalid, "absent mode");
    refused(read(c, input, bind(Mode(2))), Refusal::invalid, "unknown mode");
    auto endpoint = input;
    endpoint.gap = core::RecoveryContinuousGap{"gap-A", {1001}, {61000}};
    refused(read(c, endpoint, bind(Active)), Refusal::core_invalid_input, "gap endpoint");
    auto pending = input;
    pending.pause.reasons = {core::PauseReason::RecoveryReview};
    refused(read(c, pending, bind(Active)), Refusal::core_review_pending, "pending review");
}

inline void damaged_definition(Case &c) {
    c.live_original();
    c.db.write([](const auto &s) {
        (void)s.execute({"DELETE FROM main.subathon_modifier_targets WHERE ordinal=2", {}});
    });
    c.db.restart();
    std::optional<SqliteModifierStorageReason> reason;
    const auto [result, failure] = modifier_005_fixture::run(c.db, [&](auto ctx) {
        const auto s = ctx.begin();
        (void)SqliteModifierActivationStore(s).append_definition(activation::independent_definition,
                                                                 {});
        try {
            (void)ask(s, facts(Policy::CountElapsed), bind(Active));
        } catch (const SqliteModifierStorageFailure &error) {
            reason = error.reason();
        }
    });
    require(!failure && reason == SqliteModifierStorageReason::invalid_stored_data,
            "The selected head fails as invalid stored data");
    require(result.transaction == TransactionOutcome::rolled_back &&
                result.error == WorkError::not_committed && !result.value,
            "The caught failure has already ended the caller's unit");
    c.db.restart();
    require(c.db.rows("SELECT revision_ref FROM main.subathon_modifier_definition_revisions") ==
                SqlRows{{QByteArray("z-old")}},
            "The definition staged beside the read is gone");
}

inline void writer_limit(Case &c) {
    c.live_original();
    auto limits = review::profile();
    limits.result_rows = 1;
    c.db.restart(limits);
    std::optional<WorkError> error;
    const auto [result, failure] = modifier_005_fixture::run(c.db, [&](auto ctx) {
        const auto s = ctx.begin();
        try {
            (void)ask(s, facts(Policy::CountElapsed), bind(Active));
        } catch (const SqliteWorkFailure &limit) {
            error = limit.error();
            throw;
        }
    });
    require(failure && error == WorkError::result_limit, "The writer's own limit comes back");
    require(result.transaction == TransactionOutcome::rolled_back &&
                result.error == WorkError::result_limit && !result.value,
            "The read ends the unit without a payload");
    c.db.restart();
    require(live(c)->instance == activation::checkpointed_instance, "I/j1 is intact");
}

struct Row {
    const char *name;
    void (*run)(Case &);
};
inline constexpr std::array rows{Row{"A01-active-minute", counts_a_minute},
                                 Row{"A02-restore-freeze", restore_with_freeze},
                                 Row{"A03-through-grace", through_grace},
                                 Row{"A04-review-known-gap", review_of_a_known_gap},
                                 Row{"A05-freeze-unknown-gap", unknown_gap_with_freeze},
                                 Row{"A06-no-schedule-coverage", count_without_schedule},
                                 Row{"A07-old-or-terminal", old_or_terminal},
                                 Row{"A08-basis-shape-preview", basis_shape_and_preview},
                                 Row{"A09-damaged-definition", damaged_definition},
                                 Row{"A10-writer-limit", writer_limit}};
} // namespace modifier_006_fixture
