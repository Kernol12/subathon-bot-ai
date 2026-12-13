// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-018 (#1297) rows E1-E10: establish_keyed_review_authority on a disposable v22 store.
// One method per row of the #1297 examples table; expected values come from that table, the
// contract header (server/include/subathon/server/timer_command_authority.hpp) and core's
// comparison (bound_to_review, core/src/downtime_recovery.cpp), never from the implementation.
#include "fixture.hpp"

#include <subathon/core/downtime_recovery_keyed.hpp>

using namespace session_018;
namespace {
using core::RecoveryKeyedReviewAccess;
using core::RecoveryKeyedReviewAuthorization;
using core::RecoveryOfflineChoice;
using core::RecoveryReviewAccessRefusal;

// The base review command: op O, episode E, revision R, facts F, choice Freeze, no correction,
// reason absent, expected record (Rec, 1).
core::RecoveryKeyedReviewCommand base_command() {
    return {{"O", "E", "R", "F", RecoveryOfflineChoice::Freeze, std::nullopt, std::nullopt},
            {"Rec", core::recovery_keyed_version_v1}};
}
// The base request: session s, timer T, current revision R, decision observation B.
KeyedReviewAuthorityRequest base_request() { return {session_s(), "T", base_command(), "R", "B"}; }

RecoveryKeyedReviewAccess establish(Store &store, Rig &rig,
                                    const KeyedReviewAuthorityRequest &request) {
    return store.run<RecoveryKeyedReviewAccess>([&](const SqliteWorkSession &session) {
        return establish_keyed_review_authority(session, request, rig.ports);
    });
}

RecoveryKeyedReviewAccess establish_unchanged(Store &store, Rig &rig,
                                              const KeyedReviewAuthorityRequest &request) {
    const auto before = store.seal();
    auto access = establish(store, rig, request);
    require(store.seal() == before, "The store file is unchanged");
    return access;
}

const RecoveryKeyedReviewAuthorization &echo_of(const RecoveryKeyedReviewAccess &access) {
    const auto *echo = std::get_if<RecoveryKeyedReviewAuthorization>(&access);
    require(echo != nullptr, "An authorization echo is produced");
    return *echo;
}

void expect_refused(const RecoveryKeyedReviewAccess &access, RecoveryReviewAccessRefusal want) {
    const auto *refusal = std::get_if<RecoveryReviewAccessRefusal>(&access);
    require(refusal != nullptr, "Expected an access refusal, got an authorization echo");
    require(*refusal == want, QString("Expected access refusal %1, got %2")
                                  .arg(static_cast<int>(want))
                                  .arg(static_cast<int>(*refusal)));
}

bool same_command(const core::RecoveryReviewCommand &a, const core::RecoveryReviewCommand &b) {
    const bool same_correction =
        a.correction.has_value() == b.correction.has_value() &&
        (!a.correction || (a.correction->requested_ms == b.correction->requested_ms &&
                           a.correction->negative_policy == b.correction->negative_policy));
    return a.operation_ref == b.operation_ref && a.expected_episode_ref == b.expected_episode_ref &&
           a.expected_revision == b.expected_revision &&
           a.expected_facts_bundle_ref == b.expected_facts_bundle_ref && a.choice == b.choice &&
           a.reason == b.reason && same_correction;
}

bool same_access(const std::optional<core::TimerEditorialAccess> &a,
                 const std::optional<core::TimerEditorialAccess> &b) {
    return a.has_value() == b.has_value() &&
           (!a || (a->state == b->state && a->permission_revision == b->permission_revision));
}

bool same_authorization(const core::RecoveryReviewAuthorization &a,
                        const core::RecoveryReviewAuthorization &b) {
    return same_command(a.command, b.command) && a.revision == b.revision &&
           a.observation_ref == b.observation_ref && a.actor_ref == b.actor_ref &&
           a.permission_revision == b.permission_revision &&
           same_access(a.correction_access, b.correction_access);
}

// A keyed episode under policy Review whose record, snapshot and command are bound to
// revision R, episode E, facts F and decision observation B (the shape of the CORE-009 keyed
// resolve baseline, tests/acceptance/downtime_recovery_keyed_records_tests.cpp context()).
// The record holds core's own v1 preview of the input, as a stored record does.
struct Episode {
    static core::RecoveryUtcInstant at(std::int64_t offset) { return {1'767'225'600'000 + offset}; }
    core::TimerConfig config{core::TimerEndMode::Grace, 3'000, core::GraceReuse::Fresh,
                             std::nullopt};
    core::RecoveryKeyedInput input{
        core::recovery_keyed_version_v1,
        {{"L", "C", "V", "F"},
         core::DowntimePolicy::Review,
         {core::TimerLifecycle::Active, core::CountdownPhase::Main, 3'500, 3'000, false},
         config,
         {},
         {"o-checkpoint", at(0)},
         {"o-restart", at(8'500)},
         core::RecoveryContinuousGap{"gap", at(0), at(8'500)},
         core::RecoveryScheduleCoverage{"facts", "deliveries", std::nullopt, {}, {}}},
        {"D", "Z", 0, at(0), std::nullopt}};
    core::RecoveryKeyedRecord record;
    core::RecoveryKeyedReviewSnapshot snapshot;

    Episode() {
        auto preview = core::preview_keyed_downtime_recovery(input);
        auto *admitted = std::get_if<core::RecoveryKeyedPreview>(&preview);
        require(admitted != nullptr, "Setup: core previews the Review episode");
        record = {{"Rec", core::recovery_keyed_version_v1}, std::move(*admitted)};
        snapshot = {{"E",
                     "L",
                     "F",
                     {"R", {record.preview.preview.freeze.timer, 0, std::nullopt, config}},
                     {.reasons = {core::PauseReason::RecoveryReview}},
                     {"B", at(9'000)}},
                    record.ref};
    }
};
} // namespace

class Session018EchoTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qt_test_support::fail_on_sql_warnings(); }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // E1 (AC3): the base echo copies the command and binds R, B, actor A and review "P2".
    void e1BaseEchoBindsTheEstablishedAuthority() {
        row([] {
            Store store;
            Rig rig;
            const auto request = base_request();
            const auto access = establish_unchanged(store, rig, request);
            const auto &echo = echo_of(access);
            require(same_command(echo.authorization.command, request.command.command),
                    "The echo copies every command field");
            require(echo.authorization.revision == "R", "Revision R");
            require(echo.authorization.observation_ref == "B", "Observation B");
            require(echo.authorization.actor_ref == "A", "The resolved actor A");
            require(echo.authorization.permission_revision == "P2", "Review permission P2");
            require(!echo.authorization.correction_access, "No correction access");
            require(echo.record.record_ref == "Rec" &&
                        echo.record.version == core::recovery_keyed_version_v1,
                    "Record (Rec, 1)");
            require(rig.permission.calls.size() == 1 &&
                        rig.permission.calls[0].operation ==
                            TimerCommandOperation::recovery_review &&
                        rig.permission.calls[0].timer == "T" &&
                        rig.permission.calls[0].installation == "I" &&
                        rig.permission.calls[0].account == "A",
                    "One recovery_review check for timer T by the resolved actor A on I");
        });
    }

    // E2 (AC4): core accepts the echo unchanged.
    void e2CoreAcceptsTheEcho() {
        row([] {
            Store store;
            Rig rig;
            const Episode episode;
            const auto request = base_request();
            const auto access = establish(store, rig, request);
            const auto &echo = echo_of(access);
            const auto resolved = core::resolve_keyed_recovery_review(
                episode.input, episode.record, episode.snapshot, request.command, access);
            const auto *resolution = std::get_if<core::RecoveryKeyedReviewResolution>(&resolved);
            require(resolution != nullptr, "Core accepts the resolution");
            require(same_authorization(resolution->resolution.authorization, echo.authorization),
                    "The resolution's authorization is E1's echo");
        });
    }

    // E3 (AC4): an echo produced for Freeze does not authorize a CountElapsed command.
    void e3EchoForAnotherChoiceIsStale() {
        row([] {
            Store store;
            Rig rig;
            const Episode episode;
            const auto access = establish(store, rig, base_request());
            (void)echo_of(access);
            auto command = base_command();
            command.command.choice = RecoveryOfflineChoice::CountElapsed;
            const auto resolved = core::resolve_keyed_recovery_review(
                episode.input, episode.record, episode.snapshot, command, access);
            const auto *refusal = std::get_if<core::RecoveryKeyedReviewRefusal>(&resolved);
            require(refusal != nullptr && *refusal == core::RecoveryKeyedReviewRefusal::StaleReview,
                    "Core refuses StaleReview");
        });
    }

    // E4 (AC3): a correction with correction permission Allowed "P3".
    void e4AllowedCorrectionAccess() {
        row([] {
            Store store;
            Rig rig;
            auto request = base_request();
            request.command.command.correction = core::TimerSignedDelta{-60'000, std::nullopt};
            const auto access = establish(store, rig, request);
            const auto &echo = echo_of(access);
            require(echo.authorization.correction_access &&
                        echo.authorization.correction_access->state ==
                            core::TimerEditorialAccessState::allowed &&
                        echo.authorization.correction_access->permission_revision == "P3",
                    "Correction access {allowed, P3}");
            require(rig.permission.count(TimerCommandOperation::recovery_correction) == 1,
                    "One recovery_correction check");
        });
    }

    // E5 (AC3): a correction with correction permission Denied still yields the echo.
    void e5DeniedCorrectionAccess() {
        row([] {
            Store store;
            Rig rig;
            rig.permission.answers[TimerCommandOperation::recovery_correction] =
                ApplicationAccessDenied{};
            auto request = base_request();
            request.command.command.correction = core::TimerSignedDelta{-60'000, std::nullopt};
            const auto access = establish(store, rig, request);
            const auto &echo = echo_of(access);
            require(echo.authorization.correction_access &&
                        echo.authorization.correction_access->state ==
                            core::TimerEditorialAccessState::denied &&
                        !echo.authorization.correction_access->permission_revision,
                    "Correction access {denied, absent}");
        });
    }

    // E6 (AC3): review permission Denied refuses before the correction check.
    void e6ReviewDeniedRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.permission.answers[TimerCommandOperation::recovery_review] =
                ApplicationAccessDenied{};
            auto request = base_request();
            request.command.command.correction = core::TimerSignedDelta{-60'000, std::nullopt};
            expect_refused(establish_unchanged(store, rig, request),
                           RecoveryReviewAccessRefusal::Denied);
            require(rig.permission.count(TimerCommandOperation::recovery_correction) == 0,
                    "The correction permission is not checked");
        });
    }

    // E7 (AC3): review permission Unknown.
    void e7ReviewUnknownRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.permission.answers[TimerCommandOperation::recovery_review] =
                ApplicationAccessUnknown{};
            expect_refused(establish(store, rig, base_request()),
                           RecoveryReviewAccessRefusal::Unknown);
        });
    }

    // E8 (AC3): an expired session is denied before any permission check.
    void e8ExpiredSessionIsDenied() {
        row([] {
            Store store;
            Rig rig;
            rig.clock.next = SessionClockSample{86'401'000};
            expect_refused(establish(store, rig, base_request()),
                           RecoveryReviewAccessRefusal::Denied);
            require(rig.permission.calls.empty(), "The permission port is not called");
        });
    }

    // E9 (AC3): the session source cannot answer (its clock is unavailable).
    void e9SessionSourceUnavailableIsUnknown() {
        row([] {
            Store store;
            Rig rig;
            rig.clock.next = SessionSourceUnavailable{};
            expect_refused(establish(store, rig, base_request()),
                           RecoveryReviewAccessRefusal::Unknown);
        });
    }

    // E10 (AC3): an empty current revision refuses before any port is called.
    void e10EmptyRevisionIsUnknown() {
        row([] {
            Store store;
            Rig rig;
            auto request = base_request();
            request.current_revision.clear();
            expect_refused(establish(store, rig, request), RecoveryReviewAccessRefusal::Unknown);
            require(rig.clock.calls == 0 && rig.permission.calls.empty() &&
                        rig.source.facts_calls == 0 && rig.source.lineage_calls == 0,
                    "No port is called");
        });
    }
};

QTEST_GUILESS_MAIN(Session018EchoTests)
#include "echo_tests.moc"
