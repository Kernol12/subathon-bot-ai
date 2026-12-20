// SPDX-License-Identifier: GPL-3.0-or-later
// #1468 (API-009a-3) shared seeds of the Start rows, used by api-009a-3 and api-009a-3-host on a
// stopped store (their own writer, never the product's). Every seed is a shipped owner in one
// committed work; nothing here runs the program's Start.
// - started(): an independent W1 in the 318.1 shape (clock_start_checkpoint.hpp:29-35, issue
//   #1468 scope): the server file's timer Active in Main at initial_main_ms with the configured
//   Grace, observation UTC `utc`, R as an unlinked configuration document, policy revision R,
//   balances {score, track_ref, 0} (TL G4), then retain_server_file (R present, R2 inserted).
// - pending_pair(): a pending keyed pair over the stored head, admitted by the keyed recovery
//   owner as storage_836's x3 (tests/qt/storage_836/fixture.hpp:363-372), with the input
//   placeholders of storage_041's input_of (tests/qt/storage_041/fixture.hpp:276-314).
//   checkpoint_utc is the slot's checkpoint UTC: W1 writes 0 (clock_start_checkpoint.cpp:77),
//   and the store binds the slot's checkpoint, so the gap must start there.
#pragma once
#include "../support/sqlite_account_sessions_fixture.hpp"
#include "clock_start_checkpoint.hpp"
#include "keyed_recovery_store.hpp"
#include "timer_lifecycle_routes.hpp"

#include <QTest>
#include <subathon/server/server_file_configuration.hpp>

namespace api009a_seed {
using namespace subathon::server;
namespace sd = subathon::server::detail;
namespace core = subathon::core;
using account_sessions_fixture::require;

// The W1 operation key of a Start whose operation_id decodes to `ref` (TL §3).
inline ApplicationOperationKey start_key(std::string ref) {
    return {std::string(timer_lifecycle::start_scope), std::move(ref)};
}

// One committed work on a writer of its own at `db`.
inline void commit(const QString &db, const std::function<void(const SqliteWorkSession &)> &body) {
    SqliteWriter writer;
    require(writer.open(db, account_sessions_fixture::limits()) == StorageError::none,
            "SEED: writer opens the stopped store");
    (void)account_sessions_fixture::run(writer, [&](SqliteWorkContext context) -> QVariant {
        auto session = context.begin();
        body(session);
        session.commit();
        return 1;
    });
}

// `retain_file` false omits retain_server_file (R stays, R2 is missing), as api_009a's B09.
inline void started(const QString &db, const ServerFileConfiguration &file, std::int64_t utc,
                    const std::string &operation_ref = "\x01", bool retain_file = true) {
    commit(db, [&](const SqliteWorkSession &session) {
        const auto &t = file.timer;
        const core::TimerState timer{core::TimerLifecycle::Active, core::CountdownPhase::Main,
                                     t.initial_main_ms, t.config.grace_duration_ms, false};
        const auto &r = file.configuration_ref;
        sd::TimerStartStage stage{{"I", t.timer_ref, "L", start_key(operation_ref), r, timer, utc},
                                  {"seed-observation", "seed-lineage", utc},
                                  {{RetainedKind::configuration, r}, file.rules_document, {}},
                                  r,
                                  {{ApplicationBalanceKind::score, file.milestones.track_ref, 0}}};
        const auto staged = sd::stage_timer_start(session, stage);
        require(std::get<sd::TimerStartStageResult>(staged) == sd::TimerStartStageResult::staged,
                "SEED: W1 staged");
        if (retain_file)
            require(!retain_server_file(session, file), "SEED: R present, R2 inserted");
    });
}

inline void pending_pair(const QString &db, const core::TimerState &timer,
                         const core::TimerConfig &config, std::int64_t checkpoint_utc) {
    core::RecoveryKeyedInput input;
    input.original.basis = {"placeholder", "placeholder", "placeholder", "placeholder"};
    input.original.policy = core::DowntimePolicy::Review;
    input.original.timer = timer;
    input.original.config = config;
    input.original.checkpoint = {"O", core::RecoveryUtcInstant{checkpoint_utc}};
    input.original.restart = {"R", core::RecoveryUtcInstant{checkpoint_utc + 11'000}};
    input.original.gap =
        core::RecoveryContinuousGap{"G", {checkpoint_utc}, {checkpoint_utc + 11'000}};
    input.original.schedule = core::RecoveryScheduleCoverage{"F", "D", std::nullopt, {}, {}};
    input.delivery = {"B", "E", 0, std::nullopt, std::nullopt};
    SqliteWriter writer;
    require(writer.open(db, account_sessions_fixture::limits()) == StorageError::none,
            "SEED: writer opens the started store");
    auto out = std::make_shared<std::optional<sd::KeyedOutcome>>();
    require(sd::KeyedRecoveryStore::restore(
                writer,
                {std::make_shared<const sd::KeyedInputStorage>(sd::KeyedInputStorage::copy(input)),
                 {"S", "R1"}},
                [out](sd::KeyedOutcome o) { *out = std::move(o); }) == StorageError::none &&
                QTest::qWaitFor([out] { return out->has_value(); }, 10000),
            "SEED: keyed restore completes");
    const auto &o = **out;
    require(o.transaction == TransactionOutcome::committed && o.error == WorkError::none &&
                o.admitted && o.review_hold,
            QString("SEED: the keyed owner admits the pending pair (transaction %1, error %2, "
                    "step %3, w6 %4, replay %5, preview %6)")
                .arg(int(o.transaction))
                .arg(int(o.error))
                .arg(int(o.refused))
                .arg(int(o.w6))
                .arg(o.replay ? int(*o.replay) : -1)
                .arg(o.preview ? int(*o.preview) : -1));
}

} // namespace api009a_seed
