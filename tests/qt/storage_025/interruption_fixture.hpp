// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-025 (#750) PR2b: setup helpers copied unchanged from
// tests/qt/storage_027/commands_tests.cpp lines 93-279 (release helpers, the edit and
// playback ports, BonusProducer and BonusPorts), where they are file-local. Only this
// header comment, the command_fixture.hpp include, the enclosing namespace and its
// `using namespace storage_027_fixture;` line are added.
#include "../storage_027/command_fixture.hpp"

namespace storage_025_interruption {
using namespace storage_027_fixture;

void release_application(Populated &f) {
    const auto release = finance::completed<MilestoneReleaseCompletion>([&](auto done) {
        return release_milestone_head(f.db.writer(), f.app_occurrence, std::move(done));
    });
    finance::normal(release.work);
    require(release.disposition == MilestoneReleaseDisposition::released,
            "Application releases through its owning overload");
}

struct EditRelease final : MilestoneEditReleaseAuthority {
    bool allows(const SqliteWorkSession &, const MilestoneTrackKey &track,
                const MilestoneOccurrenceKey &occurrence) override {
        return track == edit::track && occurrence == edit::b;
    }
};

void release_edit(Populated &f) {
    const auto release = finance::completed<MilestoneReleaseCompletion>([&](auto done) {
        return release_milestone_head(f.db.writer(), f.edit_occurrence,
                                      std::make_shared<EditRelease>(), std::move(done));
    });
    finance::normal(release.work);
    require(release.disposition == MilestoneReleaseDisposition::released,
            "Edit releases through its owning exact-authority overload");
}

struct Dispatch final : MilestoneEditDispatchAuthority {
    int selected{};
    bool allow_retry{};
    bool allows(const MilestoneEditJob &job) override {
        ++selected;
        return job.key.occurrence == edit::b && job.capture.sender_ref == "edit-sender";
    }
    std::optional<std::string> retry_policy(const MilestoneEditJob &) override {
        return allow_retry ? std::optional<std::string>{"exact-retry-grant"} : std::nullopt;
    }
};
struct SuccessorDispatch final : ReplacementDispatchAuthority {
    int calls{};
    bool allows(const ReplacementJob &job) override {
        ++calls;
        return job.target.track == edit::track && job.target.occurrence == edit::b &&
               job.version.ordinal == 1 && job.payload == QByteArray::fromHex("0082") &&
               job.route == "local/new-route" && job.qualified_sender == "new-sender";
    }
};

struct PlaybackOwner final : PlaybackAuthority {
    bool proves_current(const SqliteWorkSession &, const LatePlayback &requested) override {
        return requested.track == edit::track && requested.instance.target.track == edit::track &&
               requested.instance.target.occurrence == edit::b &&
               requested.instance.adapter == "audio-adapter" &&
               requested.instance.runtime_generation == "runtime-1" &&
               requested.instance.capability == StopCapability::supported;
    }
};

struct BonusProducer : predecessor::Populated {
    const MilestoneOccurrenceKey app_occurrence{"active-bonus-origin"};
    const MilestoneOccurrenceKey occurrence;
    const MilestoneAction action{MilestoneActionKind::bonus, "award", "award-30"};
    ApplicationOperationKey original;
    std::optional<MilestoneEditKey> edit_operation;
    ContributionReceipt original_effect, replacement_effect;

    explicit BonusProducer(bool use_edit) : occurrence(use_edit ? edit::b : app_occurrence) {
        install_protected(*this);
        install();
        const auto entry = seed("dense-bonus-origin", Case::positive());
        auto review = service();
        const auto cmd = bind("dense-bonus-origin", {entry}, preview(review, {entry}));
        const auto result = execute(review, cmd);
        expected_row(reply(result), 1, ReviewDisposition::committed, ReviewStatus::applied);
        original = *reply(result).rows.front().outcome->facts->bundle;
        const core::MilestoneCompletion achieved{"target-95", "bonus-track-v1", 95, 97, "ctx"};
        db.write([&](const auto &s) {
            const auto actions = use_edit ? std::vector<MilestoneAction>{} : std::vector{action};
            SqliteMilestoneGroupStore(s).stage(original,
                                               {{{achieved, actions, {}, app_occurrence}, {}}});
            SqliteMilestoneGroupDecisions(s).record_acceptance(
                original, {PausedAcceptanceMode::normal,
                           {"operator", "actual-award-decision"},
                           {{app_occurrence, MilestoneActionChoice::run}}});
            MilestoneTrackSeed track{
                edit::track,
                "cfg",
                "bonus-definition",
                "bonus-prefix",
                {{"target-95", 95}},
                std::vector<MilestoneTrackSeed::Member>{{achieved, original, app_occurrence}}};
            if (use_edit)
                track.targets.push_back({"B", 200});
            require(initialize_milestone_track(s, track),
                    "Real authority track anchors the exact credited group");
            if (!use_edit)
                return;
            edit::Authority owner;
            owner.facts.captures = {{"B", occurrence, {action}, {}, {}}};
            const auto edit = milestone_target_edit_fixture::single(
                "bonus-edit", {"B", 96}, {{occurrence, MilestoneActionChoice::run}});
            const auto preview =
                preview_milestone_target_edit(s, owner, milestone_target_edit_fixture::actor, edit);
            milestone_target_edit_fixture::File::confirmable(preview);
            const auto saved = confirm_milestone_target_edit(
                s, owner, milestone_target_edit_fixture::actor, edit, *preview.confirmation);
            require(saved.result && saved.result->achievements.size() == 1 &&
                        saved.result->achievements[0].order == 2,
                    "Actual target edit commits the exact immutable bonus successor lane");
            edit_operation = edit.key;
        });
        const auto released = finance::completed<MilestoneReleaseCompletion>([&](auto done) {
            return release_milestone_head(db.writer(), app_occurrence, std::move(done));
        });
        finance::normal(released.work);
        require(released.disposition == MilestoneReleaseDisposition::released,
                "Actual protected application release precedes either bonus contender");
        if (use_edit) {
            const auto second = finance::completed<MilestoneReleaseCompletion>([&](auto done) {
                return release_milestone_head(db.writer(), occurrence,
                                              std::make_shared<EditRelease>(), std::move(done));
            });
            finance::normal(second.work);
            require(second.disposition == MilestoneReleaseDisposition::released,
                    "The second protected release selects the exact edit bonus");
        }
        original_effect = intake("bonus-original-effect");
        replacement_effect = intake("bonus-replacement-effect");
    }

    Occurrence target() const {
        using Origin = decltype(Occurrence::origin);
        return {edit::track, occurrence,
                edit_operation ? Origin{*edit_operation} : Origin{original}};
    }

    qint64 main() {
        return db
            .rows("SELECT s.main_remaining_ms FROM subathon_app_head h "
                  "JOIN subathon_app_states s ON h.token=s.token")[0][0]
            .toLongLong();
    }
};

struct BonusPorts final : MilestoneBonusAuthority, MilestoneBonusEffect, ReplacementBonusEffect {
    BonusProducer &f;
    bool cap{};
    explicit BonusPorts(BonusProducer &fixture, bool capped) : f(fixture), cap(capped) {}

    bool allows(const MilestoneBonusKey &key, const MilestoneAction &selected) override {
        return key.occurrence == f.occurrence && key.action_ordinal == 1 && selected == f.action;
    }

    static Actual record(const SqliteWorkSession &s, const ContributionReceipt &receipt,
                         const char *id, qint64 requested, bool capped) {
        auto bundle = finance::File::receipt_application(s, receipt, id);
        const auto prior = bundle.after.timer.main_remaining_ms;
        require(bundle.after.timer.lifecycle == core::TimerLifecycle::Active &&
                    bundle.after.time_debt_ms == 0,
                "Bonus budget witness uses a real Active head with zero debt");
        const auto actual = capped ? qint64(0) : requested;
        finance::File::retain_plan(
            s, bundle.intent.plan,
            finance::File::plain_capture(
                receipt, {}, {finance::request(finance::Unit::milliseconds, requested, "main")}));
        auto effect = finance::addition(requested, actual, 0, requested - actual);
        if (capped)
            effect.maximum_main_ms = prior;
        bundle.effects.push_back(std::move(effect));
        bundle.after.timer.main_remaining_ms += actual;
        require(SqliteApplicationBundleStore(s).stage(bundle).disposition ==
                    SqliteBundleStageDisposition::staged,
                "Owning bundle writes exactly the actual effect and retained provenance");
        return {id, actual};
    }

    std::string apply(const SqliteWorkSession &s, const MilestoneBonusKey &,
                      const MilestoneAction &) override {
        return record(s, f.original_effect, "bonus-original", 30000, cap).effect_ref;
    }

    Actual apply(const SqliteWorkSession &s, const Occurrence &target,
                 const SelectedVersion &version, qint64 requested_ms) override {
        require(target.occurrence == f.occurrence && version.ordinal == 1 && requested_ms == 20000,
                "The effect owner receives only the exact successor's retained 20 seconds");
        return record(s, f.replacement_effect, "bonus-replacement", requested_ms, false);
    }
};

} // namespace storage_025_interruption
