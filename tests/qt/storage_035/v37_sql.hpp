// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string_view>

// #1588. sqlite-timer-adjustments-v1.md: the exact statements of step 37, for the suites that
// build or remove it.
namespace timer_adjustments_v37 {
inline constexpr std::string_view id = "timer-adjustments-v1";
inline constexpr std::string_view digest =
    "8ee1a8bfe2abbf95074d6a2167ff299c70dd6973320cd3381df63ca7cab2cf9c";
inline constexpr std::string_view table = "subathon_timer_adjustments";
// clang-format off
inline constexpr std::string_view statements[]{
R"sql(CREATE TABLE subathon_timer_adjustments(
 root_revision INTEGER PRIMARY KEY CHECK(typeof(root_revision)='integer' AND root_revision>0),
 root_ordinal INTEGER NOT NULL CHECK(typeof(root_ordinal)='integer' AND root_ordinal=0),
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 timer_ref BLOB NOT NULL CHECK(typeof(timer_ref)='blob' AND length(timer_ref) BETWEEN 1 AND 4096),
 actor_ref BLOB NOT NULL CHECK(typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND 256),
 operation_ref BLOB NOT NULL CHECK(typeof(operation_ref)='blob' AND length(operation_ref) BETWEEN 1 AND 256),
 revision_before BLOB NOT NULL CHECK(typeof(revision_before)='blob' AND length(revision_before) BETWEEN 1 AND 256),
 revision_after BLOB NOT NULL CHECK(typeof(revision_after)='blob' AND length(revision_after) BETWEEN 1 AND 256),
 permission_revision BLOB NOT NULL CHECK(typeof(permission_revision)='blob' AND length(permission_revision)=8 AND permission_revision<>zeroblob(8)),
 observed_utc_ms INTEGER NOT NULL CHECK(typeof(observed_utc_ms)='integer'),
 reason BLOB CHECK(reason IS NULL OR (typeof(reason)='blob' AND length(reason)<=256)),
 requested_ms INTEGER NOT NULL CHECK(typeof(requested_ms)='integer'),
 negative_policy INTEGER,
 cap_ms INTEGER CHECK(cap_ms IS NULL OR (typeof(cap_ms)='integer' AND cap_ms>=0)),
 main_ms_before INTEGER NOT NULL CHECK(typeof(main_ms_before)='integer' AND main_ms_before>=0),
 grace_ms_before INTEGER NOT NULL CHECK(typeof(grace_ms_before)='integer' AND grace_ms_before>=0),
 debt_ms_before INTEGER NOT NULL CHECK(typeof(debt_ms_before)='integer' AND debt_ms_before>=0),
 phase_before INTEGER NOT NULL CHECK(typeof(phase_before)='integer' AND phase_before IN (0,1)),
 waiting_before INTEGER NOT NULL CHECK(typeof(waiting_before)='integer' AND waiting_before IN (0,1)),
 lifecycle_before INTEGER NOT NULL CHECK(typeof(lifecycle_before)='integer' AND lifecycle_before=1),
 main_ms_after INTEGER NOT NULL CHECK(typeof(main_ms_after)='integer' AND main_ms_after>=0),
 grace_ms_after INTEGER NOT NULL CHECK(typeof(grace_ms_after)='integer' AND grace_ms_after>=0),
 debt_ms_after INTEGER NOT NULL CHECK(typeof(debt_ms_after)='integer' AND debt_ms_after>=0),
 phase_after INTEGER NOT NULL CHECK(typeof(phase_after)='integer' AND phase_after IN (0,1)),
 waiting_after INTEGER NOT NULL CHECK(typeof(waiting_after)='integer' AND waiting_after IN (0,1)),
 lifecycle_after INTEGER NOT NULL CHECK(typeof(lifecycle_after)='integer' AND lifecycle_after IN (1,2)),
 transitions BLOB NOT NULL CHECK(typeof(transitions)='blob' AND length(transitions) BETWEEN 2 AND 20485),
 main_adjustment_ms INTEGER NOT NULL CHECK(typeof(main_adjustment_ms)='integer'),
 debt_repaid_ms INTEGER NOT NULL CHECK(typeof(debt_repaid_ms)='integer' AND debt_repaid_ms>=0),
 debt_added_ms INTEGER NOT NULL CHECK(typeof(debt_added_ms)='integer' AND debt_added_ms>=0),
 cap_limited_ms INTEGER NOT NULL CHECK(typeof(cap_limited_ms)='integer' AND cap_limited_ms>=0),
 unapplied_ms INTEGER NOT NULL CHECK(typeof(unapplied_ms)='integer'),
 UNIQUE(installation_ref,timer_ref,actor_ref,operation_ref),
 CHECK(revision_after<>revision_before),
 CHECK((requested_ms<0 AND typeof(negative_policy)='integer' AND negative_policy IN (0,1,2)) OR (requested_ms>=0 AND negative_policy IS NULL)),
 FOREIGN KEY(root_revision,root_ordinal) REFERENCES subathon_clock_evidence(revision,ordinal)))sql",
R"sql(CREATE INDEX subathon_timer_adjustments_latest ON subathon_timer_adjustments(installation_ref,timer_ref,root_revision DESC))sql",
R"sql(CREATE TRIGGER subathon_timer_adjustments_no_update BEFORE UPDATE ON subathon_timer_adjustments BEGIN SELECT RAISE(ABORT,'timer adjustment update'); END)sql",
R"sql(CREATE TRIGGER subathon_timer_adjustments_no_delete BEFORE DELETE ON subathon_timer_adjustments BEGIN SELECT RAISE(ABORT,'timer adjustment delete'); END)sql",
R"sql(CREATE TRIGGER subathon_timer_adjustments_no_replace BEFORE INSERT ON subathon_timer_adjustments WHEN EXISTS(SELECT 1 FROM subathon_timer_adjustments WHERE root_revision=NEW.root_revision) OR EXISTS(SELECT 1 FROM subathon_timer_adjustments WHERE installation_ref=NEW.installation_ref AND timer_ref=NEW.timer_ref AND actor_ref=NEW.actor_ref AND operation_ref=NEW.operation_ref) BEGIN SELECT RAISE(ABORT,'timer adjustment exists'); END)sql"};
// clang-format on
} // namespace timer_adjustments_v37
