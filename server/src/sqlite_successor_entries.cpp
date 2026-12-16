// SPDX-License-Identifier: GPL-3.0-or-later
// Sealed successor literals, docs/contracts/sqlite-successor-catalog-v1.md (r5) §3 and §8 B1.
// This leaf has exactly two strong external definitions, sqlite_successor_catalog() and
// check_successor_literals() (B3); everything else has internal linkage. Built with
// SUBATHON_SUCCESSOR_FIXTURE_CATALOG (server_storage_035_fixture, and under K18/K20 the named
// rules_007 executables, each for its own list), it returns that test fixture list in place of
// the production literals.
#include "sqlite_catalog_inspection.hpp"
#include "sqlite_successor_catalog.hpp"
#include "sqlite_v22_catalog.hpp"

#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
#include "successor_fixture_entries.inc"
#endif

#include <QCryptographicHash>
#include <QSet>
#include <algorithm>
#include <array>
#include <tuple>

namespace subathon::server::detail {
namespace {

#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
// v24, RATES-015 (#872): docs/contracts/rate-sync-publication-v1.md "DDL" and "The v24 step
// entry". The statement is the reviewed DDL without its terminal ";\n" (812 UTF-8 bytes).
// clang-format off
constexpr std::string_view v24_statements[]{
    R"sql(CREATE TABLE subathon_rate_sync_publication_occurrences(
    decision_ref BLOB PRIMARY KEY NOT NULL
        REFERENCES subathon_rate_decisions(decision_ref)
        CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 256),
    revision_ref BLOB NOT NULL UNIQUE
        REFERENCES subathon_rate_revisions(snapshot_ref)
        CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 256),
    observation_ref BLOB NOT NULL
        REFERENCES subathon_rate_observations(observation_ref)
        CHECK(typeof(observation_ref)='blob' AND length(observation_ref) BETWEEN 1 AND 256),
    format BLOB NOT NULL
        CHECK(typeof(format)='blob' AND length(format) BETWEEN 1 AND 128),
    body BLOB NOT NULL
        CHECK(typeof(body)='blob' AND length(body) BETWEEN 4 AND 32768)
))sql"};
// clang-format on
constexpr std::string_view v24_table = "subathon_rate_sync_publication_occurrences";
constexpr V23SchemaObject v24_objects[]{
    {"table", v24_table, v24_table, v24_statements[0]},
    {"index", "sqlite_autoindex_subathon_rate_sync_publication_occurrences_1", v24_table,
     std::nullopt},
    {"index", "sqlite_autoindex_subathon_rate_sync_publication_occurrences_2", v24_table,
     std::nullopt}};

// v25, RULES-007 (#776): docs/contracts/rule-chain-state-v1.md §3 as fixture vN encodes it
// (tests/qt/rules_007/successor/rule_chain_vn_ddl.hpp, without the synthetic owner tables). The
// drift gate keeps these statements equal to `vn_statements` (K18, K19, 776.60).
// clang-format off
constexpr std::string_view v25_statements[]{
    R"sql(CREATE TABLE subathon_rule_chain_roots(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), normalized_occurrence_ref BLOB NOT NULL CHECK(typeof(normalized_occurrence_ref)='blob' AND length(normalized_occurrence_ref) BETWEEN 1 AND 4096), admission_ref BLOB NOT NULL CHECK(typeof(admission_ref)='blob' AND length(admission_ref) BETWEEN 1 AND 4096), profile_depth INTEGER NOT NULL CHECK(typeof(profile_depth)='integer' AND profile_depth BETWEEN 32 AND 64), profile_count INTEGER NOT NULL CHECK(typeof(profile_count)='integer' AND profile_count BETWEEN 256 AND 1024), profile_active_roots INTEGER NOT NULL CHECK(typeof(profile_active_roots)='integer' AND profile_active_roots BETWEEN 1 AND 4294967295), profile_pending_events INTEGER NOT NULL CHECK(typeof(profile_pending_events)='integer' AND profile_pending_events BETWEEN 1 AND 4294967295), profile_owned_bytes INTEGER NOT NULL CHECK(typeof(profile_owned_bytes)='integer' AND profile_owned_bytes BETWEEN 1 AND 9223372036854775807), first_unit_ref BLOB NOT NULL CHECK(typeof(first_unit_ref)='blob' AND length(first_unit_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,root_ref), UNIQUE(installation_ref,normalized_occurrence_ref), UNIQUE(installation_ref,admission_ref), FOREIGN KEY(installation_ref,root_ref,first_unit_ref) REFERENCES subathon_rule_chain_units(installation_ref,root_ref,unit_ref) DEFERRABLE INITIALLY DEFERRED))sql",
    R"sql(CREATE TABLE subathon_rule_chain_events(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), event_ref BLOB NOT NULL CHECK(typeof(event_ref)='blob' AND length(event_ref) BETWEEN 1 AND 4096), ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal BETWEEN 0 AND 4294967295), depth INTEGER NOT NULL CHECK(typeof(depth)='integer' AND depth BETWEEN 0 AND 4294967295), parent_ref BLOB CHECK(parent_ref IS NULL OR (typeof(parent_ref)='blob' AND length(parent_ref) BETWEEN 1 AND 4096)), capture_ref BLOB NOT NULL CHECK(typeof(capture_ref)='blob' AND length(capture_ref) BETWEEN 1 AND 4096), unit_ref BLOB NOT NULL CHECK(typeof(unit_ref)='blob' AND length(unit_ref) BETWEEN 1 AND 4096), cause_kind INTEGER CHECK(cause_kind IS NULL OR (typeof(cause_kind)='integer' AND cause_kind BETWEEN 0 AND 1)), rule_ref BLOB CHECK(rule_ref IS NULL OR (typeof(rule_ref)='blob' AND length(rule_ref) BETWEEN 1 AND 4096)), rule_version BLOB CHECK(rule_version IS NULL OR (typeof(rule_version)='blob' AND length(rule_version) BETWEEN 1 AND 4096)), action_ref BLOB CHECK(action_ref IS NULL OR (typeof(action_ref)='blob' AND length(action_ref) BETWEEN 1 AND 4096)), action_version BLOB CHECK(action_version IS NULL OR (typeof(action_version)='blob' AND length(action_version) BETWEEN 1 AND 4096)), position INTEGER CHECK(position IS NULL OR (typeof(position)='integer' AND position BETWEEN 0 AND 4294967295)), source_unit_ref BLOB CHECK(source_unit_ref IS NULL OR (typeof(source_unit_ref)='blob' AND length(source_unit_ref) BETWEEN 1 AND 4096)), occurrence_ref BLOB CHECK(occurrence_ref IS NULL OR (typeof(occurrence_ref)='blob' AND length(occurrence_ref) BETWEEN 1 AND 4096)), occurrence_ordinal INTEGER CHECK(occurrence_ordinal IS NULL OR (typeof(occurrence_ordinal)='integer' AND occurrence_ordinal BETWEEN 0 AND 4294967295)), receipt_id BLOB NOT NULL CHECK(typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'), CHECK((ordinal=0)=(depth=0) AND (ordinal=0)=(parent_ref IS NULL) AND (ordinal=0)=(cause_kind IS NULL) AND (ordinal=0)=(event_ref=root_ref)), CHECK((coalesce(cause_kind,-1)=0)=(rule_ref IS NOT NULL AND rule_version IS NOT NULL AND action_ref IS NOT NULL AND action_version IS NOT NULL AND position IS NOT NULL)), CHECK(coalesce(cause_kind,-1)=0 OR (rule_ref IS NULL AND rule_version IS NULL AND action_ref IS NULL AND action_version IS NULL AND position IS NULL)), CHECK((coalesce(cause_kind,-1)=1)=(source_unit_ref IS NOT NULL AND occurrence_ref IS NOT NULL AND occurrence_ordinal IS NOT NULL)), CHECK(coalesce(cause_kind,-1)=1 OR (source_unit_ref IS NULL AND occurrence_ref IS NULL AND occurrence_ordinal IS NULL)), PRIMARY KEY(installation_ref,root_ref,event_ref), UNIQUE(installation_ref,root_ref,ordinal), UNIQUE(receipt_id), FOREIGN KEY(installation_ref,root_ref) REFERENCES subathon_rule_chain_roots(installation_ref,root_ref) DEFERRABLE INITIALLY DEFERRED, FOREIGN KEY(installation_ref,root_ref,parent_ref) REFERENCES subathon_rule_chain_events(installation_ref,root_ref,event_ref), FOREIGN KEY(installation_ref,root_ref,capture_ref) REFERENCES subathon_rule_chain_captures(installation_ref,root_ref,capture_ref) DEFERRABLE INITIALLY DEFERRED, FOREIGN KEY(installation_ref,root_ref,unit_ref) REFERENCES subathon_rule_chain_units(installation_ref,root_ref,unit_ref) DEFERRABLE INITIALLY DEFERRED, FOREIGN KEY(receipt_id) REFERENCES subathon_receipts(receipt_id)))sql",
    R"sql(CREATE UNIQUE INDEX subathon_rule_chain_events_named ON subathon_rule_chain_events(installation_ref,root_ref,parent_ref,rule_ref,rule_version,action_ref,action_version,position) WHERE cause_kind=0)sql",
    R"sql(CREATE UNIQUE INDEX subathon_rule_chain_events_milestone ON subathon_rule_chain_events(installation_ref,root_ref,source_unit_ref,occurrence_ref) WHERE cause_kind=1)sql",
    R"sql(CREATE TABLE subathon_rule_chain_attempts(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), unit_ref BLOB NOT NULL CHECK(typeof(unit_ref)='blob' AND length(unit_ref) BETWEEN 1 AND 4096), purpose INTEGER NOT NULL CHECK(typeof(purpose)='integer' AND purpose BETWEEN 0 AND 1), anchor_ref BLOB NOT NULL CHECK(typeof(anchor_ref)='blob' AND length(anchor_ref) BETWEEN 1 AND 4096), receipt_id BLOB CHECK(receipt_id IS NULL OR (typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000')), normalized_occurrence_ref BLOB CHECK(normalized_occurrence_ref IS NULL OR (typeof(normalized_occurrence_ref)='blob' AND length(normalized_occurrence_ref) BETWEEN 1 AND 4096)), CHECK((receipt_id IS NULL)=(normalized_occurrence_ref IS NULL)), PRIMARY KEY(installation_ref,root_ref,unit_ref), FOREIGN KEY(receipt_id) REFERENCES subathon_receipts(receipt_id)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_closures(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), unit_ref BLOB NOT NULL CHECK(typeof(unit_ref)='blob' AND length(unit_ref) BETWEEN 1 AND 4096), kind INTEGER NOT NULL CHECK(typeof(kind)='integer' AND kind BETWEEN 0 AND 2), decision_ref BLOB CHECK(decision_ref IS NULL OR (typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096)), CHECK((kind=0)=(decision_ref IS NULL)), PRIMARY KEY(installation_ref,root_ref,unit_ref), FOREIGN KEY(installation_ref,root_ref,unit_ref) REFERENCES subathon_rule_chain_attempts(installation_ref,root_ref,unit_ref)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_units(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), unit_ref BLOB NOT NULL CHECK(typeof(unit_ref)='blob' AND length(unit_ref) BETWEEN 1 AND 4096), sequence INTEGER NOT NULL CHECK(typeof(sequence)='integer' AND sequence BETWEEN 0 AND 4294967295), purpose INTEGER NOT NULL CHECK(typeof(purpose)='integer' AND purpose BETWEEN 0 AND 1), anchor_ref BLOB NOT NULL CHECK(typeof(anchor_ref)='blob' AND length(anchor_ref) BETWEEN 1 AND 4096), receipt_id BLOB NOT NULL CHECK(typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'), operation_scope BLOB NOT NULL CHECK(typeof(operation_scope)='blob' AND length(operation_scope) BETWEEN 1 AND 4096), operation_ref BLOB NOT NULL CHECK(typeof(operation_ref)='blob' AND length(operation_ref) BETWEEN 1 AND 4096), pass_format INTEGER CHECK(pass_format IS NULL OR (typeof(pass_format)='integer' AND pass_format>=0)), pass_document BLOB CHECK(pass_document IS NULL OR (typeof(pass_document)='blob' AND length(pass_document)>0)), CHECK((purpose=0)=(pass_document IS NOT NULL) AND (pass_format IS NULL)=(pass_document IS NULL)), PRIMARY KEY(installation_ref,root_ref,unit_ref), UNIQUE(installation_ref,root_ref,sequence), UNIQUE(receipt_id), FOREIGN KEY(installation_ref,root_ref,unit_ref) REFERENCES subathon_rule_chain_attempts(installation_ref,root_ref,unit_ref), FOREIGN KEY(installation_ref,root_ref,anchor_ref) REFERENCES subathon_rule_chain_events(installation_ref,root_ref,event_ref) DEFERRABLE INITIALLY DEFERRED, FOREIGN KEY(operation_scope,operation_ref) REFERENCES subathon_app_operations(operation_scope,operation_ref)))sql",
    R"sql(CREATE UNIQUE INDEX subathon_rule_chain_units_pass ON subathon_rule_chain_units(installation_ref,root_ref,anchor_ref) WHERE purpose=0)sql",
    R"sql(CREATE TABLE subathon_rule_chain_occurrences(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), source_unit_ref BLOB NOT NULL CHECK(typeof(source_unit_ref)='blob' AND length(source_unit_ref) BETWEEN 1 AND 4096), occurrence_ref BLOB NOT NULL CHECK(typeof(occurrence_ref)='blob' AND length(occurrence_ref) BETWEEN 1 AND 4096), ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal BETWEEN 0 AND 4294967295), parent_ref BLOB NOT NULL CHECK(typeof(parent_ref)='blob' AND length(parent_ref) BETWEEN 1 AND 4096), unit_ref BLOB NOT NULL CHECK(typeof(unit_ref)='blob' AND length(unit_ref) BETWEEN 1 AND 4096), disposition INTEGER NOT NULL CHECK(typeof(disposition)='integer' AND disposition BETWEEN 0 AND 3), event_ref BLOB CHECK(event_ref IS NULL OR (typeof(event_ref)='blob' AND length(event_ref) BETWEEN 1 AND 4096)), capture_ref BLOB CHECK(capture_ref IS NULL OR (typeof(capture_ref)='blob' AND length(capture_ref) BETWEEN 1 AND 4096)), CHECK((disposition=0)=(event_ref IS NOT NULL)), PRIMARY KEY(installation_ref,root_ref,source_unit_ref,occurrence_ref), UNIQUE(installation_ref,root_ref,source_unit_ref,ordinal), UNIQUE(installation_ref,occurrence_ref), FOREIGN KEY(occurrence_ref) REFERENCES subathon_milestone_groups(occurrence_ref), FOREIGN KEY(installation_ref,root_ref,source_unit_ref) REFERENCES subathon_rule_chain_units(installation_ref,root_ref,unit_ref), FOREIGN KEY(installation_ref,root_ref,unit_ref) REFERENCES subathon_rule_chain_units(installation_ref,root_ref,unit_ref), FOREIGN KEY(installation_ref,root_ref,event_ref) REFERENCES subathon_rule_chain_events(installation_ref,root_ref,event_ref) DEFERRABLE INITIALLY DEFERRED))sql",
    R"sql(CREATE TABLE subathon_rule_chain_cutoffs(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), last_event_ref BLOB NOT NULL CHECK(typeof(last_event_ref)='blob' AND length(last_event_ref) BETWEEN 1 AND 4096), reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason BETWEEN 0 AND 2), unit_ref BLOB NOT NULL CHECK(typeof(unit_ref)='blob' AND length(unit_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,root_ref), FOREIGN KEY(installation_ref,root_ref,last_event_ref) REFERENCES subathon_rule_chain_events(installation_ref,root_ref,event_ref), FOREIGN KEY(installation_ref,root_ref,unit_ref) REFERENCES subathon_rule_chain_units(installation_ref,root_ref,unit_ref)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_configurations(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), configuration_ref BLOB NOT NULL CHECK(typeof(configuration_ref)='blob' AND length(configuration_ref) BETWEEN 1 AND 4096), document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document)>0), PRIMARY KEY(installation_ref,configuration_ref)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_captures(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), capture_ref BLOB NOT NULL CHECK(typeof(capture_ref)='blob' AND length(capture_ref) BETWEEN 1 AND 4096), configuration_ref BLOB NOT NULL CHECK(typeof(configuration_ref)='blob' AND length(configuration_ref) BETWEEN 1 AND 4096), document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document)>0), PRIMARY KEY(installation_ref,root_ref,capture_ref), FOREIGN KEY(installation_ref,configuration_ref) REFERENCES subathon_rule_chain_configurations(installation_ref,configuration_ref)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_ends(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), kind INTEGER NOT NULL CHECK(typeof(kind)='integer' AND kind BETWEEN 0 AND 1), decision_ref BLOB CHECK(decision_ref IS NULL OR (typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096)), unit_ref BLOB CHECK(unit_ref IS NULL OR (typeof(unit_ref)='blob' AND length(unit_ref) BETWEEN 1 AND 4096)), CHECK((kind=0)=(decision_ref IS NOT NULL)), PRIMARY KEY(installation_ref,root_ref,kind), FOREIGN KEY(installation_ref,root_ref) REFERENCES subathon_rule_chain_roots(installation_ref,root_ref)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_cancellations(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), root_ref BLOB NOT NULL CHECK(typeof(root_ref)='blob' AND length(root_ref) BETWEEN 1 AND 4096), event_ref BLOB NOT NULL CHECK(typeof(event_ref)='blob' AND length(event_ref) BETWEEN 1 AND 4096), kind INTEGER NOT NULL CHECK(typeof(kind)='integer' AND kind BETWEEN 0 AND 2), unit_ref BLOB CHECK(unit_ref IS NULL OR (typeof(unit_ref)='blob' AND length(unit_ref) BETWEEN 1 AND 4096)), decision_ref BLOB NOT NULL CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096), CHECK((kind=0)=(unit_ref IS NOT NULL)), PRIMARY KEY(installation_ref,root_ref,event_ref,kind), FOREIGN KEY(installation_ref,root_ref,event_ref) REFERENCES subathon_rule_chain_events(installation_ref,root_ref,event_ref), FOREIGN KEY(installation_ref,root_ref,unit_ref) REFERENCES subathon_rule_chain_units(installation_ref,root_ref,unit_ref)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_replays(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), milestone_ref BLOB NOT NULL CHECK(typeof(milestone_ref)='blob' AND length(milestone_ref) BETWEEN 1 AND 4096), reset_ref BLOB NOT NULL CHECK(typeof(reset_ref)='blob' AND length(reset_ref) BETWEEN 1 AND 4096), decision_ref BLOB NOT NULL CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,milestone_ref,reset_ref)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_reearnings(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096), occurrence_ref BLOB NOT NULL CHECK(typeof(occurrence_ref)='blob' AND length(occurrence_ref) BETWEEN 1 AND 4096), reset_ref BLOB NOT NULL CHECK(typeof(reset_ref)='blob' AND length(reset_ref) BETWEEN 1 AND 4096), authorized INTEGER NOT NULL CHECK(typeof(authorized)='integer' AND authorized BETWEEN 0 AND 1), PRIMARY KEY(installation_ref,occurrence_ref)))sql",
    R"sql(CREATE TABLE subathon_restore_markers(marker_ref BLOB NOT NULL CHECK(typeof(marker_ref)='blob' AND length(marker_ref) BETWEEN 1 AND 4096), PRIMARY KEY(marker_ref)))sql",
    R"sql(CREATE TABLE subathon_rule_chain_clearances(marker_ref BLOB NOT NULL CHECK(typeof(marker_ref)='blob' AND length(marker_ref) BETWEEN 1 AND 4096), decision_ref BLOB NOT NULL CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096), PRIMARY KEY(marker_ref), FOREIGN KEY(marker_ref) REFERENCES subathon_restore_markers(marker_ref)))sql",
};
// clang-format on
constexpr V23SchemaObject v25_objects[]{
    {"table", "subathon_rule_chain_roots", "subathon_rule_chain_roots", v25_statements[0]},
    {"index", "sqlite_autoindex_subathon_rule_chain_roots_1", "subathon_rule_chain_roots",
     std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_chain_roots_2", "subathon_rule_chain_roots",
     std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_chain_roots_3", "subathon_rule_chain_roots",
     std::nullopt},
    {"table", "subathon_rule_chain_events", "subathon_rule_chain_events", v25_statements[1]},
    {"index", "sqlite_autoindex_subathon_rule_chain_events_1", "subathon_rule_chain_events",
     std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_chain_events_2", "subathon_rule_chain_events",
     std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_chain_events_3", "subathon_rule_chain_events",
     std::nullopt},
    {"index", "subathon_rule_chain_events_named", "subathon_rule_chain_events", v25_statements[2]},
    {"index", "subathon_rule_chain_events_milestone", "subathon_rule_chain_events",
     v25_statements[3]},
    {"table", "subathon_rule_chain_attempts", "subathon_rule_chain_attempts", v25_statements[4]},
    {"index", "sqlite_autoindex_subathon_rule_chain_attempts_1", "subathon_rule_chain_attempts",
     std::nullopt},
    {"table", "subathon_rule_chain_closures", "subathon_rule_chain_closures", v25_statements[5]},
    {"index", "sqlite_autoindex_subathon_rule_chain_closures_1", "subathon_rule_chain_closures",
     std::nullopt},
    {"table", "subathon_rule_chain_units", "subathon_rule_chain_units", v25_statements[6]},
    {"index", "sqlite_autoindex_subathon_rule_chain_units_1", "subathon_rule_chain_units",
     std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_chain_units_2", "subathon_rule_chain_units",
     std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_chain_units_3", "subathon_rule_chain_units",
     std::nullopt},
    {"index", "subathon_rule_chain_units_pass", "subathon_rule_chain_units", v25_statements[7]},
    {"table", "subathon_rule_chain_occurrences", "subathon_rule_chain_occurrences",
     v25_statements[8]},
    {"index", "sqlite_autoindex_subathon_rule_chain_occurrences_1",
     "subathon_rule_chain_occurrences", std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_chain_occurrences_2",
     "subathon_rule_chain_occurrences", std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_chain_occurrences_3",
     "subathon_rule_chain_occurrences", std::nullopt},
    {"table", "subathon_rule_chain_cutoffs", "subathon_rule_chain_cutoffs", v25_statements[9]},
    {"index", "sqlite_autoindex_subathon_rule_chain_cutoffs_1", "subathon_rule_chain_cutoffs",
     std::nullopt},
    {"table", "subathon_rule_chain_configurations", "subathon_rule_chain_configurations",
     v25_statements[10]},
    {"index", "sqlite_autoindex_subathon_rule_chain_configurations_1",
     "subathon_rule_chain_configurations", std::nullopt},
    {"table", "subathon_rule_chain_captures", "subathon_rule_chain_captures", v25_statements[11]},
    {"index", "sqlite_autoindex_subathon_rule_chain_captures_1", "subathon_rule_chain_captures",
     std::nullopt},
    {"table", "subathon_rule_chain_ends", "subathon_rule_chain_ends", v25_statements[12]},
    {"index", "sqlite_autoindex_subathon_rule_chain_ends_1", "subathon_rule_chain_ends",
     std::nullopt},
    {"table", "subathon_rule_chain_cancellations", "subathon_rule_chain_cancellations",
     v25_statements[13]},
    {"index", "sqlite_autoindex_subathon_rule_chain_cancellations_1",
     "subathon_rule_chain_cancellations", std::nullopt},
    {"table", "subathon_rule_chain_replays", "subathon_rule_chain_replays", v25_statements[14]},
    {"index", "sqlite_autoindex_subathon_rule_chain_replays_1", "subathon_rule_chain_replays",
     std::nullopt},
    {"table", "subathon_rule_chain_reearnings", "subathon_rule_chain_reearnings",
     v25_statements[15]},
    {"index", "sqlite_autoindex_subathon_rule_chain_reearnings_1", "subathon_rule_chain_reearnings",
     std::nullopt},
    {"table", "subathon_restore_markers", "subathon_restore_markers", v25_statements[16]},
    {"index", "sqlite_autoindex_subathon_restore_markers_1", "subathon_restore_markers",
     std::nullopt},
    {"table", "subathon_rule_chain_clearances", "subathon_rule_chain_clearances",
     v25_statements[17]},
    {"index", "sqlite_autoindex_subathon_rule_chain_clearances_1", "subathon_rule_chain_clearances",
     std::nullopt},
};

// v26, ACCT-012 (#1046): docs/contracts/sqlite-contributions-v1.md C1046-L (advisor 1046.14).
// One side table per SQL carrier of the settlement admission (current state, support
// conditions, plan revision, bundle snapshot), keyed by and FK'd to its parent row. A row exists
// only for a non-default admission; the last CHECK of each table refuses the default encoding.
// clang-format off
constexpr std::string_view v26_statements[]{
    R"sql(CREATE TABLE subathon_contribution_settlements(contribution_id BLOB NOT NULL CHECK(typeof(contribution_id)='blob' AND length(contribution_id)=8), policy INTEGER NOT NULL CHECK(typeof(policy)='integer' AND policy IN (0,1,2)), policy_ref BLOB NOT NULL CHECK(typeof(policy_ref)='blob'), reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)), decision_choice INTEGER, decision_ref BLOB, decision_actor_ref BLOB, CHECK((decision_choice IS NULL AND decision_ref IS NULL AND decision_actor_ref IS NULL) OR (typeof(decision_choice)='integer' AND decision_choice IN (0,1) AND typeof(decision_ref)='blob' AND typeof(decision_actor_ref)='blob')), CHECK(NOT (policy=0 AND length(policy_ref)=0 AND reason=0 AND decision_choice IS NULL)), PRIMARY KEY(contribution_id), FOREIGN KEY(contribution_id) REFERENCES subathon_contributions(contribution_id)))sql",
    R"sql(CREATE TABLE subathon_observation_settlements(receipt_id BLOB NOT NULL CHECK(typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'), policy INTEGER NOT NULL CHECK(typeof(policy)='integer' AND policy IN (0,1,2)), policy_ref BLOB NOT NULL CHECK(typeof(policy_ref)='blob'), reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)), decision_choice INTEGER, decision_ref BLOB, decision_actor_ref BLOB, CHECK((decision_choice IS NULL AND decision_ref IS NULL AND decision_actor_ref IS NULL) OR (typeof(decision_choice)='integer' AND decision_choice IN (0,1) AND typeof(decision_ref)='blob' AND typeof(decision_actor_ref)='blob')), CHECK(NOT (policy=0 AND length(policy_ref)=0 AND reason=0 AND decision_choice IS NULL)), PRIMARY KEY(receipt_id), FOREIGN KEY(receipt_id) REFERENCES subathon_contribution_observations(receipt_id)))sql",
    R"sql(CREATE TABLE subathon_plan_revision_settlements(plan_ref BLOB NOT NULL CHECK(typeof(plan_ref)='blob' AND length(plan_ref)>0), revision BLOB NOT NULL CHECK(typeof(revision)='blob' AND length(revision)=8 AND revision<>X'0000000000000000'), policy INTEGER NOT NULL CHECK(typeof(policy)='integer' AND policy IN (0,1,2)), policy_ref BLOB NOT NULL CHECK(typeof(policy_ref)='blob'), reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)), decision_choice INTEGER, decision_ref BLOB, decision_actor_ref BLOB, CHECK((decision_choice IS NULL AND decision_ref IS NULL AND decision_actor_ref IS NULL) OR (typeof(decision_choice)='integer' AND decision_choice IN (0,1) AND typeof(decision_ref)='blob' AND typeof(decision_actor_ref)='blob')), CHECK(NOT (policy=0 AND length(policy_ref)=0 AND reason=0 AND decision_choice IS NULL)), PRIMARY KEY(plan_ref,revision), FOREIGN KEY(plan_ref,revision) REFERENCES subathon_plan_revisions(plan_ref,revision)))sql",
    R"sql(CREATE TABLE subathon_app_contribution_settlements(operation_scope BLOB NOT NULL CHECK(typeof(operation_scope)='blob' AND length(operation_scope)>0), operation_ref BLOB NOT NULL CHECK(typeof(operation_ref)='blob' AND length(operation_ref)>0), policy INTEGER NOT NULL CHECK(typeof(policy)='integer' AND policy IN (0,1,2)), policy_ref BLOB NOT NULL CHECK(typeof(policy_ref)='blob'), reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)), decision_choice INTEGER, decision_ref BLOB, decision_actor_ref BLOB, CHECK((decision_choice IS NULL AND decision_ref IS NULL AND decision_actor_ref IS NULL) OR (typeof(decision_choice)='integer' AND decision_choice IN (0,1) AND typeof(decision_ref)='blob' AND typeof(decision_actor_ref)='blob')), CHECK(NOT (policy=0 AND length(policy_ref)=0 AND reason=0 AND decision_choice IS NULL)), PRIMARY KEY(operation_scope,operation_ref), FOREIGN KEY(operation_scope,operation_ref) REFERENCES subathon_app_contributions(operation_scope,operation_ref)))sql",
};
constexpr V23SchemaObject v26_objects[]{
    {"table", "subathon_contribution_settlements", "subathon_contribution_settlements", v26_statements[0]},
    {"index", "sqlite_autoindex_subathon_contribution_settlements_1", "subathon_contribution_settlements", std::nullopt},
    {"table", "subathon_observation_settlements", "subathon_observation_settlements", v26_statements[1]},
    {"index", "sqlite_autoindex_subathon_observation_settlements_1", "subathon_observation_settlements", std::nullopt},
    {"table", "subathon_plan_revision_settlements", "subathon_plan_revision_settlements", v26_statements[2]},
    {"index", "sqlite_autoindex_subathon_plan_revision_settlements_1", "subathon_plan_revision_settlements", std::nullopt},
    {"table", "subathon_app_contribution_settlements", "subathon_app_contribution_settlements", v26_statements[3]},
    {"index", "sqlite_autoindex_subathon_app_contribution_settlements_1", "subathon_app_contribution_settlements", std::nullopt},
};
// clang-format on
#endif

constexpr std::string_view reserved_prefix = "fixture-";
#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
constexpr bool fixture_build = true;
#else
constexpr bool fixture_build = false;
#endif

QString text(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

// A raw SHA-256 digest from exactly 64 lowercase hex digits, or empty.
QByteArray digest(std::string_view hex) {
    if (hex.size() != 64)
        return {};
    for (const char c : hex)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return {};
    return QByteArray::fromHex(QByteArray(hex.data(), 64));
}

// The encoded_objects key (sqlite_catalog_inspection.cpp): bytewise on type, name, table,
// SQL presence, then SQL.
auto canonical_key(const V23SchemaObject &o) {
    return std::tuple{o.type, o.name, o.table_name, o.sql.has_value(),
                      o.sql.value_or(std::string_view{})};
}

bool check(const SuccessorCatalog &list) {
    const auto &v22 = sqlite_v22_catalog();
    const auto &v23 = sqlite_v23_step_data();
    QSet<QString> ids;
    QCryptographicHash prefix(QCryptographicHash::Sha256);
    for (const auto &step : v22.steps) {
        const auto raw = digest(step.content_sha256_hex);
        if (raw.isEmpty())
            return false;
        ids.insert(text(step.id));
        prefix.addData(raw);
    }
    const auto v23_raw = digest(v23.step_sha256_hex);
    if (v23_raw.isEmpty())
        return false;
    ids.insert(text(v23.id));
    prefix.addData(v23_raw);

    int version = v23.version;
    for (const auto &entry : list.entries) {
        const auto id = text(entry.id);
        const bool reserved = entry.id.starts_with(reserved_prefix);
        if (entry.version != ++version || !valid_id(id, 128) || ids.contains(id) ||
            reserved != fixture_build)
            return false;
        ids.insert(id);
        // L4 (943.8): every projection is in canonical order, without duplicates.
        for (std::size_t i = 1; i < entry.projection.size(); ++i)
            if (!(canonical_key(entry.projection[i - 1]) < canonical_key(entry.projection[i])))
                return false;
        const auto raw = digest(entry.step_sha256_hex);
        const auto chained = digest(entry.prefix_sha256_hex);
        if (raw.isEmpty() || chained.isEmpty())
            return false;
        prefix.addData(raw);
        if (prefix.result() != chained)
            return false;
    }
    return true;
}

#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
// L1: the full catalog projection, the sealed v23 projection plus v24_objects in canonical
// order (L4). A v23 projection of another size leaves the array short, and the list then
// refuses at its recomputed digest (L3).
std::array<V23SchemaObject, 297> v24_projection() {
    const auto v23 = sqlite_v23_step_data().projection;
    std::array<V23SchemaObject, 297> projection{};
    if (v23.size() + std::size(v24_objects) != projection.size())
        return projection;
    const auto rest = std::ranges::copy(v23, projection.begin()).out;
    std::ranges::copy(v24_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

// L1 for v25: the full v24 projection plus v25_objects in canonical order (L4).
std::array<V23SchemaObject, 338> v25_projection(const std::array<V23SchemaObject, 297> &p24) {
    std::array<V23SchemaObject, 338> projection{};
    const auto rest = std::ranges::copy(p24, projection.begin()).out;
    std::ranges::copy(v25_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

// L1 for v26: the full v25 projection plus v26_objects in canonical order (L4).
std::array<V23SchemaObject, 346> v26_projection(const std::array<V23SchemaObject, 338> &p25) {
    std::array<V23SchemaObject, 346> projection{};
    const auto rest = std::ranges::copy(p25, projection.begin()).out;
    std::ranges::copy(v26_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

// The production list: v24 (RATES-015), v25 (RULES-007) and v26 (ACCT-012), placed by L2. Its
// `sealed` limits and allowance are the re-sealed values at N = 26 (#943 §4, §5; K17), and
// `fresh` is §8a's.
const SuccessorCatalog &production_catalog() noexcept {
    static const auto p24 = v24_projection();
    static const auto p25 = v25_projection(p24);
    static const auto p26 = v26_projection(p25);
    static const SuccessorEntry entries[]{
        {rates_v24_identity.version, rates_v24_identity.id, v24_statements, p24,
         rates_v24_identity.step_sha256_hex,
         "de2ac39f12d110fc9d2f1cb8ac61ea23b812c735118e41aef3491573d259dbc7"},
        {rules007_v25_identity.version, rules007_v25_identity.id, v25_statements, p25,
         rules007_v25_identity.step_sha256_hex,
         "06ebb0f084f1ee6cc5af7480e7590ab1015cfd37378fc9f5940895f51fa5351d"},
        {acct012_v26_identity.version, acct012_v26_identity.id, v26_statements, p26,
         acct012_v26_identity.step_sha256_hex,
         "3d80a364d8bb6f7f5a3d6c488ca43f7e6f4cc2557cae3aacfc4a2a6fb7b977e3"}};
    // #1304 §8a FS6: the fresh-store allowance at N = 26, the 609.16 empty-store profile
    // (advisor 1304.1): statements 4 + 3 + (168 + 26) + 6, width 8,804 (the widest v6
    // statement), rows 2 + (346 + 26 + 3), value bytes 23 + 405,839.
    static const SuccessorCatalog catalog{entries,
                                          {{26, 55, 346, 2'610'902}, {41, 3'564, 1'676, 1'898'879}},
                                          SuccessorAllowance{207, 8'804, 377, 405'862}};
    return catalog;
}
#endif

} // namespace

#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return fixture_successor_catalog(); }
#else
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return production_catalog(); }
#endif

// L4: consecutive versions from 24, IDs valid and unique against v1-v23 and each other, the
// prefix chain over the literal digests, canonical projection order and the reserved prefix
// (refused in production, required in the fixture build). A strict subset of compilation.
bool check_successor_literals(const SuccessorCatalog &list) noexcept {
    try {
        return check(list);
    } catch (...) {
        return false;
    }
}

} // namespace subathon::server::detail
