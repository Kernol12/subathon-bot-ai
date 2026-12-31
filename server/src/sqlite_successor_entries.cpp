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

// #738: the temporary old list of tests/qt/storage_035/old is the list of format 1 as it shipped.
// It shares the statements and projections below, and reserved IDs stay refused as in the program.
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
#error "The old list needs both definitions (K22 of sqlite-successor-catalog-v1.md)"
#endif
#undef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
#endif
// #738: the domain list of tests/qt/storage_035/format2/domain is release 1 as shipped, built from
// the statements and projections below, and then only reserved IDs (K23).
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
#error "The domain list needs the fixture definition and excludes the old list (K23)"
#endif
#include "successor_fixture_entries.inc"
#undef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
#endif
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

// v27, ACCESS-001a (#1387): docs/contracts/identity-storage-v1.md, the physical form of
// identity-enrollment-v1.md §2: the username directory, the enrollment control, the recovery sets
// and codes and the security audit, with their primary-key and unique autoindexes.
// clang-format off
constexpr std::string_view v27_statements[]{
    R"sql(CREATE TABLE subathon_identity_directory(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), username_key BLOB NOT NULL CHECK(typeof(username_key)='blob' AND length(username_key) BETWEEN 3 AND 32 AND instr(username_key,X'00')=0 AND CAST(username_key AS TEXT) GLOB '[a-z0-9]*' AND CAST(username_key AS TEXT) NOT GLOB '*[^a-z0-9._-]*'), normalization INTEGER NOT NULL CHECK(typeof(normalization)='integer' AND normalization=1), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), binding_ref BLOB NOT NULL CHECK(typeof(binding_ref)='blob' AND length(binding_ref) BETWEEN 1 AND 4096), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,username_key), UNIQUE(installation_ref,account_ref), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_accounts(installation_ref,account_ref)))sql",
    R"sql(CREATE TABLE subathon_identity_enrollment_control(installation_ref BLOB NOT NULL PRIMARY KEY CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), bootstrap INTEGER NOT NULL CHECK(typeof(bootstrap)='integer' AND bootstrap IN (0,1)), code_digest BLOB CHECK(code_digest IS NULL OR (typeof(code_digest)='blob' AND length(code_digest)=32)), code_issued_utc_ms INTEGER CHECK(code_issued_utc_ms IS NULL OR typeof(code_issued_utc_ms)='integer'), code_expires_utc_ms INTEGER CHECK(code_expires_utc_ms IS NULL OR typeof(code_expires_utc_ms)='integer'), CHECK((code_digest IS NULL)=(code_issued_utc_ms IS NULL) AND (code_digest IS NULL)=(code_expires_utc_ms IS NULL)), CHECK(code_digest IS NULL OR code_issued_utc_ms<code_expires_utc_ms), CHECK(bootstrap=0 OR code_digest IS NULL), FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
    R"sql(CREATE TABLE subathon_identity_recovery_sets(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,account_ref), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_accounts(installation_ref,account_ref)))sql",
    R"sql(CREATE TABLE subathon_identity_recovery_codes(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), selector BLOB NOT NULL CHECK(typeof(selector)='blob' AND length(selector)=6 AND instr(selector,X'00')=0 AND CAST(selector AS TEXT) NOT GLOB '*[^0-9A-HJKMNP-TV-Z]*'), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1), verifier BLOB NOT NULL CHECK(typeof(verifier)='blob' AND length(verifier) BETWEEN 1 AND 127), status INTEGER NOT NULL CHECK(typeof(status)='integer' AND status IN (0,1)), PRIMARY KEY(installation_ref,selector), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_identity_recovery_sets(installation_ref,account_ref)))sql",
    R"sql(CREATE TABLE subathon_identity_security_audit(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal>=1), category TEXT NOT NULL CHECK(typeof(category)='text' AND length(category) BETWEEN 1 AND 64), operation_ref BLOB NOT NULL CHECK(typeof(operation_ref)='blob' AND length(operation_ref) BETWEEN 1 AND 4096), actor_ref BLOB CHECK(actor_ref IS NULL OR (typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND 256)), target_ref BLOB CHECK(target_ref IS NULL OR (typeof(target_ref)='blob' AND length(target_ref) BETWEEN 1 AND 256)), subject_ref BLOB CHECK(subject_ref IS NULL OR (typeof(subject_ref)='blob' AND length(subject_ref) BETWEEN 1 AND 4096)), utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'), PRIMARY KEY(installation_ref,ordinal), FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
};
constexpr V23SchemaObject v27_objects[]{
    {"table", "subathon_identity_directory", "subathon_identity_directory", v27_statements[0]},
    {"index", "sqlite_autoindex_subathon_identity_directory_1", "subathon_identity_directory", std::nullopt},
    {"index", "sqlite_autoindex_subathon_identity_directory_2", "subathon_identity_directory", std::nullopt},
    {"table", "subathon_identity_enrollment_control", "subathon_identity_enrollment_control", v27_statements[1]},
    {"index", "sqlite_autoindex_subathon_identity_enrollment_control_1", "subathon_identity_enrollment_control", std::nullopt},
    {"table", "subathon_identity_recovery_sets", "subathon_identity_recovery_sets", v27_statements[2]},
    {"index", "sqlite_autoindex_subathon_identity_recovery_sets_1", "subathon_identity_recovery_sets", std::nullopt},
    {"table", "subathon_identity_recovery_codes", "subathon_identity_recovery_codes", v27_statements[3]},
    {"index", "sqlite_autoindex_subathon_identity_recovery_codes_1", "subathon_identity_recovery_codes", std::nullopt},
    {"table", "subathon_identity_security_audit", "subathon_identity_security_audit", v27_statements[4]},
    {"index", "sqlite_autoindex_subathon_identity_security_audit_1", "subathon_identity_security_audit", std::nullopt},
};
// clang-format on

// v28, API-882 (#882): docs/contracts/connector-intake-holds-v1.md §4, the review holds of both
// reasons and the payment-key registry, with the holds primary-key and UNIQUE(receipt_id)
// autoindexes, the registry primary-key autoindex and the two named partial indexes.
// clang-format off
constexpr std::string_view v28_statements[]{
    R"sql(CREATE TABLE subathon_intake_holds(
 installation BLOB NOT NULL, provider BLOB NOT NULL, account BLOB NOT NULL, stream BLOB NOT NULL,
 intake_ref BLOB NOT NULL CHECK(typeof(intake_ref)='blob' AND length(intake_ref) BETWEEN 1 AND 4096),
 reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)),
 receipt_id BLOB REFERENCES subathon_receipts(receipt_id),
 origin_provider BLOB, origin_account BLOB, identifier_namespace BLOB, opaque_id BLOB, payment_namespace BLOB, payment_opaque_id BLOB,
 arrival_ms INTEGER, connection_ref BLOB,
 configuration_ref BLOB REFERENCES subathon_retained_configurations(reference), modifier_context_ref BLOB REFERENCES subathon_retained_contexts(reference),
 currency BLOB, amount_length INTEGER, amount_head BLOB, amount_sha256 BLOB,
 PRIMARY KEY(installation,provider,account,stream,intake_ref), UNIQUE(receipt_id),
 FOREIGN KEY(installation,provider,account,stream) REFERENCES subathon_intake_sources(installation,provider,account,stream),
 CHECK((payment_namespace IS NULL AND payment_opaque_id IS NULL) OR
  (typeof(payment_namespace)='blob' AND length(payment_namespace) BETWEEN 1 AND 4096 AND
   typeof(payment_opaque_id)='blob' AND length(payment_opaque_id) BETWEEN 1 AND 4096)),
 CHECK((reason=0 AND typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'
   AND origin_provider IS NULL AND origin_account IS NULL AND identifier_namespace IS NULL AND opaque_id IS NULL AND payment_namespace IS NULL
   AND arrival_ms IS NULL AND connection_ref IS NULL AND configuration_ref IS NULL AND modifier_context_ref IS NULL AND currency IS NULL
   AND amount_length IS NULL AND amount_head IS NULL AND amount_sha256 IS NULL) OR
  (reason=1 AND receipt_id IS NULL
   AND typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096 AND typeof(origin_account)='blob'
   AND length(origin_account) BETWEEN 1 AND 4096 AND typeof(identifier_namespace)='blob'
   AND length(identifier_namespace) BETWEEN 1 AND 4096 AND typeof(opaque_id)='blob' AND length(opaque_id) BETWEEN 1 AND 4096
   AND typeof(arrival_ms)='integer' AND typeof(connection_ref)='blob' AND length(connection_ref)<=4096
   AND typeof(configuration_ref)='blob' AND length(configuration_ref) BETWEEN 1 AND 4096 AND typeof(modifier_context_ref)='blob'
   AND length(modifier_context_ref) BETWEEN 1 AND 4096 AND typeof(currency)='blob' AND length(currency) BETWEEN 1 AND 4096
   AND typeof(amount_length)='integer' AND amount_length BETWEEN 1 AND 262144
   AND typeof(amount_head)='blob' AND length(amount_head)=min(amount_length,512)
   AND typeof(amount_sha256)='blob' AND length(amount_sha256)=32))))sql",
    R"sql(CREATE UNIQUE INDEX subathon_intake_hold_identity ON subathon_intake_holds(
  origin_provider,origin_account,identifier_namespace,opaque_id) WHERE reason=1)sql",
    R"sql(CREATE INDEX subathon_intake_hold_budget ON subathon_intake_holds(installation,provider,account,stream) WHERE reason=1)sql",
    R"sql(CREATE TABLE subathon_intake_payment_keys(
 origin_provider BLOB NOT NULL CHECK(typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096),
 origin_account BLOB NOT NULL CHECK(typeof(origin_account)='blob' AND length(origin_account) BETWEEN 1 AND 4096),
 payment_namespace BLOB NOT NULL CHECK(typeof(payment_namespace)='blob' AND length(payment_namespace) BETWEEN 1 AND 4096),
 payment_opaque_id BLOB NOT NULL CHECK(typeof(payment_opaque_id)='blob' AND length(payment_opaque_id) BETWEEN 1 AND 4096),
 receipt_id BLOB REFERENCES subathon_receipts(receipt_id),
 installation BLOB, provider BLOB, account BLOB, stream BLOB, intake_ref BLOB,
 PRIMARY KEY(origin_provider,origin_account,payment_namespace,payment_opaque_id),
 FOREIGN KEY(installation,provider,account,stream,intake_ref)
   REFERENCES subathon_intake_holds(installation,provider,account,stream,intake_ref),
 CHECK((typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'
   AND installation IS NULL AND provider IS NULL AND account IS NULL AND stream IS NULL AND intake_ref IS NULL) OR
  (receipt_id IS NULL AND installation IS NOT NULL AND provider IS NOT NULL AND account IS NOT NULL AND stream IS NOT NULL AND intake_ref IS NOT NULL))))sql",
};
constexpr V23SchemaObject v28_objects[]{
    {"table", "subathon_intake_holds", "subathon_intake_holds", v28_statements[0]},
    {"index", "sqlite_autoindex_subathon_intake_holds_1", "subathon_intake_holds", std::nullopt},
    {"index", "sqlite_autoindex_subathon_intake_holds_2", "subathon_intake_holds", std::nullopt},
    {"index", "subathon_intake_hold_identity", "subathon_intake_holds", v28_statements[1]},
    {"index", "subathon_intake_hold_budget", "subathon_intake_holds", v28_statements[2]},
    {"table", "subathon_intake_payment_keys", "subathon_intake_payment_keys", v28_statements[3]},
    {"index", "sqlite_autoindex_subathon_intake_payment_keys_1", "subathon_intake_payment_keys", std::nullopt},
};
// clang-format on

// v29, #963: docs/contracts/twitch-management-audit-v1.md §7, the Correction C4 statement byte for
// byte (963.6): the management audit relation and its primary-key autoindex.
// clang-format off
constexpr std::string_view v29_statements[]{
    R"sql(CREATE TABLE subathon_twitch_management_audit(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 connector_ref BLOB NOT NULL CHECK(typeof(connector_ref)='blob' AND length(connector_ref) BETWEEN 1 AND 4096),
 ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal>=1),
 operation TEXT NOT NULL CHECK(typeof(operation)='text' AND operation IN ('configure_application','link_grant','disconnect_grant')),
 principal_ref BLOB NOT NULL CHECK(typeof(principal_ref)='blob' AND length(principal_ref) BETWEEN 1 AND 4096),
 decision_ref BLOB NOT NULL CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096),
 role TEXT CHECK(role IS NULL OR (typeof(role)='text' AND role IN ('broadcaster','bot'))),
 outcome TEXT NOT NULL CHECK(typeof(outcome)='text' AND outcome IN ('application_configured','grant_linked','grant_replaced','grant_disconnected')),
 PRIMARY KEY(installation_ref,connector_ref,ordinal),
 CHECK((operation='configure_application' AND role IS NULL AND outcome='application_configured') OR
  (operation='link_grant' AND role IS NOT NULL AND outcome IN ('grant_linked','grant_replaced')) OR
  (operation='disconnect_grant' AND role IS NOT NULL AND outcome='grant_disconnected'))))sql",
};
constexpr V23SchemaObject v29_objects[]{
    {"table", "subathon_twitch_management_audit", "subathon_twitch_management_audit", v29_statements[0]},
    {"index", "sqlite_autoindex_subathon_twitch_management_audit_1", "subathon_twitch_management_audit", std::nullopt},
};
// clang-format on

// v30, #1470: the two custody statements from #1466, plus the primary-key and
// two UNIQUE autoindexes in SQLite's projection.
// clang-format off
constexpr std::string_view v30_statements[]{
    R"sql(CREATE TABLE subathon_rule_intake(
  receipt_id BLOB NOT NULL PRIMARY KEY
    CHECK(typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>zeroblob(8)),
  attempt_ordinal INTEGER NOT NULL CHECK(typeof(attempt_ordinal)='integer' AND attempt_ordinal=1),
  installation BLOB NOT NULL CHECK(typeof(installation)='blob' AND length(installation) BETWEEN 1 AND 4096),
  capture_ref BLOB NOT NULL UNIQUE CHECK(typeof(capture_ref)='blob' AND length(capture_ref) BETWEEN 1 AND 4096),
  phase INTEGER NOT NULL CHECK(typeof(phase)='integer' AND phase BETWEEN 0 AND 4),
  contribution_id BLOB UNIQUE,
  CHECK((phase=0 AND contribution_id IS NULL) OR
        (phase BETWEEN 1 AND 4 AND typeof(contribution_id)='blob' AND length(contribution_id)=8)),
  FOREIGN KEY(receipt_id,attempt_ordinal) REFERENCES subathon_intake_entries(receipt_id,attempt_ordinal),
  FOREIGN KEY(capture_ref) REFERENCES subathon_retained_contexts(reference),
  FOREIGN KEY(contribution_id) REFERENCES subathon_contributions(contribution_id)
))sql",
    R"sql(CREATE INDEX subathon_rule_intake_work ON subathon_rule_intake(installation,phase,receipt_id))sql",
};
constexpr V23SchemaObject v30_objects[]{
    {"table", "subathon_rule_intake", "subathon_rule_intake", v30_statements[0]},
    {"index", "sqlite_autoindex_subathon_rule_intake_1", "subathon_rule_intake", std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_intake_2", "subathon_rule_intake", std::nullopt},
    {"index", "sqlite_autoindex_subathon_rule_intake_3", "subathon_rule_intake", std::nullopt},
    {"index", "subathon_rule_intake_work", "subathon_rule_intake", v30_statements[1]},
};

// #484, overlay-grants-v1 §3.
constexpr std::string_view v31_statements[]{
    R"sql(CREATE TABLE subathon_overlay_grants(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 projection INTEGER NOT NULL CHECK(typeof(projection)='integer' AND projection IN (1,2)),
 generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1),
 digest BLOB NOT NULL CHECK(typeof(digest)='blob' AND length(digest)=32),
 PRIMARY KEY(installation_ref,projection),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
    R"sql(CREATE TABLE subathon_overlay_grant_audit(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 projection INTEGER NOT NULL CHECK(typeof(projection)='integer' AND projection IN (1,2)),
 generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1),
 actor_kind TEXT NOT NULL CHECK(typeof(actor_kind)='text' AND actor_kind='local-console'),
 operation TEXT NOT NULL CHECK(typeof(operation)='text' AND ((generation=1 AND operation='create') OR (generation>1 AND operation='replace'))),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 PRIMARY KEY(installation_ref,projection,generation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
};
constexpr V23SchemaObject v31_objects[]{
    {"table", "subathon_overlay_grants", "subathon_overlay_grants", v31_statements[0]},
    {"index", "sqlite_autoindex_subathon_overlay_grants_1", "subathon_overlay_grants", std::nullopt},
    {"table", "subathon_overlay_grant_audit", "subathon_overlay_grant_audit", v31_statements[1]},
    {"index", "sqlite_autoindex_subathon_overlay_grant_audit_1", "subathon_overlay_grant_audit", std::nullopt},
};

// #1262, sqlite-scene-drafts-v1 §2.
constexpr std::string_view v32_statements[]{
R"sql(CREATE TABLE subathon_scene_drafts(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 scene_id BLOB NOT NULL CHECK(typeof(scene_id)='blob' AND length(scene_id) BETWEEN 1 AND 65536),
 draft_id BLOB NOT NULL CHECK(typeof(draft_id)='blob' AND length(draft_id) BETWEEN 1 AND 65536),
 head_id BLOB NOT NULL CHECK(typeof(head_id)='blob' AND length(head_id) BETWEEN 1 AND 65536),
 base_id BLOB CHECK(base_id IS NULL OR (typeof(base_id)='blob' AND length(base_id) BETWEEN 1 AND 65536)),
 PRIMARY KEY(installation_ref,scene_id,draft_id),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref),
 FOREIGN KEY(installation_ref,scene_id,draft_id,head_id) REFERENCES subathon_scene_revisions(installation_ref,scene_id,draft_id,revision_id)))sql",
R"sql(CREATE TABLE subathon_scene_revisions(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 scene_id BLOB NOT NULL CHECK(typeof(scene_id)='blob' AND length(scene_id) BETWEEN 1 AND 65536),
 revision_id BLOB NOT NULL CHECK(typeof(revision_id)='blob' AND length(revision_id) BETWEEN 1 AND 65536),
 draft_id BLOB NOT NULL CHECK(typeof(draft_id)='blob' AND length(draft_id) BETWEEN 1 AND 65536),
 parent_id BLOB CHECK(parent_id IS NULL OR (typeof(parent_id)='blob' AND length(parent_id) BETWEEN 1 AND 65536 AND parent_id<>revision_id)),
 content BLOB NOT NULL CHECK(typeof(content)='blob' AND length(content) BETWEEN 1 AND 18874368),
 PRIMARY KEY(installation_ref,scene_id,revision_id),
 UNIQUE(installation_ref,scene_id,draft_id,revision_id),
 FOREIGN KEY(installation_ref,scene_id,draft_id) REFERENCES subathon_scene_drafts(installation_ref,scene_id,draft_id) DEFERRABLE INITIALLY DEFERRED,
 FOREIGN KEY(installation_ref,scene_id,draft_id,parent_id) REFERENCES subathon_scene_revisions(installation_ref,scene_id,draft_id,revision_id)))sql"
};
constexpr V23SchemaObject v32_objects[]{
    {"table", "subathon_scene_drafts", "subathon_scene_drafts", v32_statements[0]},
    {"index", "sqlite_autoindex_subathon_scene_drafts_1", "subathon_scene_drafts", std::nullopt},
    {"table", "subathon_scene_revisions", "subathon_scene_revisions", v32_statements[1]},
    {"index", "sqlite_autoindex_subathon_scene_revisions_1", "subathon_scene_revisions", std::nullopt},
    {"index", "sqlite_autoindex_subathon_scene_revisions_2", "subathon_scene_revisions", std::nullopt},
};

// #1574, sqlite-historical-display-v1 §2.
constexpr std::string_view v33_statements[]{
R"sql(CREATE TABLE subathon_reporting_currency(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>=1),
 currency BLOB NOT NULL CHECK(typeof(currency)='blob' AND length(currency)=3 AND CAST(currency AS TEXT) GLOB '[A-Z][A-Z][A-Z]'),
 actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 256),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 operation BLOB NOT NULL CHECK(typeof(operation)='blob' AND length(operation) BETWEEN 1 AND 256),
 PRIMARY KEY(installation_ref,revision),
 UNIQUE(installation_ref,operation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
R"sql(CREATE TABLE subathon_manual_history(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 day INTEGER NOT NULL CHECK(typeof(day)='integer'),
 src BLOB NOT NULL CHECK(typeof(src)='blob' AND length(src) BETWEEN 1 AND 64),
 dst BLOB NOT NULL CHECK(typeof(dst)='blob' AND length(dst) BETWEEN 1 AND 64 AND dst<>src),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>=1),
 decimal BLOB CHECK(decimal IS NULL OR (typeof(decimal)='blob' AND length(decimal) BETWEEN 1 AND 512)),
 actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 256),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 operation BLOB NOT NULL CHECK(typeof(operation)='blob' AND length(operation) BETWEEN 1 AND 256),
 PRIMARY KEY(installation_ref,day,src,dst,revision),
 UNIQUE(installation_ref,operation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
R"sql(CREATE TABLE subathon_history_days(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 provider BLOB NOT NULL CHECK(typeof(provider)='blob' AND length(provider) BETWEEN 1 AND 256),
 configuration BLOB NOT NULL CHECK(typeof(configuration)='blob' AND length(configuration) BETWEEN 1 AND 256),
 requested_day INTEGER NOT NULL CHECK(typeof(requested_day)='integer'),
 batch BLOB NOT NULL CHECK(typeof(batch)='blob' AND length(batch) BETWEEN 1 AND 532480),
 PRIMARY KEY(installation_ref,provider,configuration,requested_day),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql"
};
constexpr V23SchemaObject v33_objects[]{
    {"table", "subathon_reporting_currency", "subathon_reporting_currency", v33_statements[0]},
    {"index", "sqlite_autoindex_subathon_reporting_currency_1", "subathon_reporting_currency", std::nullopt},
    {"index", "sqlite_autoindex_subathon_reporting_currency_2", "subathon_reporting_currency", std::nullopt},
    {"table", "subathon_manual_history", "subathon_manual_history", v33_statements[1]},
    {"index", "sqlite_autoindex_subathon_manual_history_1", "subathon_manual_history", std::nullopt},
    {"index", "sqlite_autoindex_subathon_manual_history_2", "subathon_manual_history", std::nullopt},
    {"table", "subathon_history_days", "subathon_history_days", v33_statements[2]},
    {"index", "sqlite_autoindex_subathon_history_days_1", "subathon_history_days", std::nullopt},
};

// #1616, sqlite-rate-sync-state-v1 §2.
constexpr std::string_view v34_statements[]{
R"sql(CREATE TABLE subathon_rate_sync_state(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document) BETWEEN 1 AND 65536),
 PRIMARY KEY(installation_ref),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql"
};
constexpr V23SchemaObject v34_objects[]{
    {"table", "subathon_rate_sync_state", "subathon_rate_sync_state", v34_statements[0]},
    {"index", "sqlite_autoindex_subathon_rate_sync_state_1", "subathon_rate_sync_state", std::nullopt},
};

// #1682, sqlite-setup-sections-v1 §2.
constexpr std::string_view v35_statements[]{
R"sql(CREATE TABLE subathon_setup_sections(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 section TEXT NOT NULL CHECK(typeof(section)='text' AND length(CAST(section AS BLOB)) BETWEEN 1 AND 64),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),
 document TEXT NOT NULL CHECK(typeof(document)='text' AND length(CAST(document AS BLOB)) BETWEEN 1 AND 262144),
 account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 4096),
 saved_utc_ms INTEGER NOT NULL CHECK(typeof(saved_utc_ms)='integer' AND saved_utc_ms>=0),
 PRIMARY KEY(installation_ref,section,revision),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql"
};
constexpr V23SchemaObject v35_objects[]{
    {"table", "subathon_setup_sections", "subathon_setup_sections", v35_statements[0]},
    {"index", "sqlite_autoindex_subathon_setup_sections_1", "subathon_setup_sections", std::nullopt},
};

// #1875, storage-007-restore-v1 §2.
constexpr std::string_view v36_statements[]{
R"sql(CREATE TABLE subathon_restores(
 ordinal INTEGER PRIMARY KEY CHECK(typeof(ordinal)='integer' AND ordinal>0),
 restore_ref BLOB NOT NULL CHECK(typeof(restore_ref)='blob' AND length(restore_ref)=32),
 restored_utc_ms INTEGER NOT NULL CHECK(typeof(restored_utc_ms)='integer'),
 highest_receipt BLOB CHECK(highest_receipt IS NULL OR (typeof(highest_receipt)='blob' AND length(highest_receipt)=8 AND highest_receipt<>zeroblob(8))),
 highest_group INTEGER NOT NULL CHECK(typeof(highest_group)='integer' AND highest_group>=0),
 decision_ref BLOB CHECK(decision_ref IS NULL OR (typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096)),
 actor_ref BLOB CHECK(actor_ref IS NULL OR (typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND 256)),
 decided_utc_ms INTEGER CHECK(decided_utc_ms IS NULL OR typeof(decided_utc_ms)='integer'),
 UNIQUE(restore_ref),
 CHECK((decision_ref IS NULL)=(actor_ref IS NULL) AND (decision_ref IS NULL)=(decided_utc_ms IS NULL)),
 FOREIGN KEY(restore_ref) REFERENCES subathon_restore_markers(marker_ref)))sql"
};
constexpr V23SchemaObject v36_objects[]{
    {"table", "subathon_restores", "subathon_restores", v36_statements[0]},
    {"index", "sqlite_autoindex_subathon_restores_1", "subathon_restores", std::nullopt},
};

// #1588, sqlite-timer-adjustments-v1.
constexpr std::string_view v37_statements[]{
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
R"sql(CREATE TRIGGER subathon_timer_adjustments_no_replace BEFORE INSERT ON subathon_timer_adjustments WHEN EXISTS(SELECT 1 FROM subathon_timer_adjustments WHERE root_revision=NEW.root_revision) OR EXISTS(SELECT 1 FROM subathon_timer_adjustments WHERE installation_ref=NEW.installation_ref AND timer_ref=NEW.timer_ref AND actor_ref=NEW.actor_ref AND operation_ref=NEW.operation_ref) BEGIN SELECT RAISE(ABORT,'timer adjustment exists'); END)sql"
};
constexpr V23SchemaObject v37_objects[]{
    {"table", "subathon_timer_adjustments", "subathon_timer_adjustments", v37_statements[0]},
    {"index", "sqlite_autoindex_subathon_timer_adjustments_1", "subathon_timer_adjustments", std::nullopt},
    {"index", "subathon_timer_adjustments_latest", "subathon_timer_adjustments", v37_statements[1]},
    {"trigger", "subathon_timer_adjustments_no_update", "subathon_timer_adjustments", v37_statements[2]},
    {"trigger", "subathon_timer_adjustments_no_delete", "subathon_timer_adjustments", v37_statements[3]},
    {"trigger", "subathon_timer_adjustments_no_replace", "subathon_timer_adjustments", v37_statements[4]},
};

// #445, sqlite-scene-publications-v1.
constexpr std::string_view v38_statements[]{
R"sql(CREATE TABLE subathon_scene_publications(
 ordinal INTEGER PRIMARY KEY NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal>0),
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 scene_id BLOB NOT NULL CHECK(typeof(scene_id)='blob' AND length(scene_id) BETWEEN 1 AND 256),
 publication_id BLOB NOT NULL CHECK(typeof(publication_id)='blob' AND length(publication_id) BETWEEN 1 AND 256),
 revision_id BLOB NOT NULL CHECK(typeof(revision_id)='blob' AND length(revision_id) BETWEEN 1 AND 256),
 route INTEGER NOT NULL CHECK(typeof(route)='integer' AND route IN (1,2)),
 draft_id BLOB CHECK(draft_id IS NULL OR (typeof(draft_id)='blob' AND length(draft_id) BETWEEN 1 AND 256)),
 source_id BLOB CHECK(source_id IS NULL OR (typeof(source_id)='blob' AND length(source_id) BETWEEN 1 AND 256 AND source_id<>publication_id)),
 expected_id BLOB CHECK(expected_id IS NULL OR (typeof(expected_id)='blob' AND length(expected_id) BETWEEN 1 AND 256 AND expected_id<>publication_id)),
 actor_ref BLOB NOT NULL CHECK(typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND 256),
 operation_ref BLOB NOT NULL CHECK(typeof(operation_ref)='blob' AND length(operation_ref) BETWEEN 1 AND 256),
 permission_revision BLOB NOT NULL CHECK(typeof(permission_revision)='blob' AND length(permission_revision)=8 AND permission_revision<>zeroblob(8)),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 projections INTEGER NOT NULL CHECK(typeof(projections)='integer' AND projections BETWEEN 0 AND 7),
 byte_length INTEGER NOT NULL CHECK(typeof(byte_length)='integer' AND byte_length=length(frozen)),
 sha256 BLOB NOT NULL CHECK(typeof(sha256)='blob' AND length(sha256)=32),
 frozen BLOB NOT NULL CHECK(typeof(frozen)='blob' AND length(frozen) BETWEEN 1 AND 8388608),
 UNIQUE(installation_ref,scene_id,ordinal),
 UNIQUE(installation_ref,scene_id,publication_id),
 UNIQUE(installation_ref,scene_id,publication_id,revision_id),
 UNIQUE(installation_ref,actor_ref,route,operation_ref),
 CHECK((route=1 AND draft_id IS NOT NULL AND source_id IS NULL) OR (route=2 AND draft_id IS NULL AND source_id IS NOT NULL AND expected_id IS NOT NULL)),
 FOREIGN KEY(installation_ref,scene_id,revision_id) REFERENCES subathon_scene_revisions(installation_ref,scene_id,revision_id),
 FOREIGN KEY(installation_ref,scene_id,draft_id,revision_id) REFERENCES subathon_scene_revisions(installation_ref,scene_id,draft_id,revision_id),
 FOREIGN KEY(installation_ref,scene_id,expected_id) REFERENCES subathon_scene_publications(installation_ref,scene_id,publication_id),
 FOREIGN KEY(installation_ref,scene_id,source_id,revision_id) REFERENCES subathon_scene_publications(installation_ref,scene_id,publication_id,revision_id)))sql",
R"sql(CREATE TRIGGER subathon_scene_publications_no_update BEFORE UPDATE ON subathon_scene_publications BEGIN SELECT RAISE(ABORT,'scene publication update'); END)sql",
R"sql(CREATE TRIGGER subathon_scene_publications_no_delete BEFORE DELETE ON subathon_scene_publications BEGIN SELECT RAISE(ABORT,'scene publication delete'); END)sql",
R"sql(CREATE TRIGGER subathon_scene_publications_no_replace BEFORE INSERT ON subathon_scene_publications WHEN EXISTS(SELECT 1 FROM subathon_scene_publications WHERE ordinal=NEW.ordinal) OR EXISTS(SELECT 1 FROM subathon_scene_publications WHERE installation_ref=NEW.installation_ref AND scene_id=NEW.scene_id AND publication_id=NEW.publication_id) OR EXISTS(SELECT 1 FROM subathon_scene_publications WHERE installation_ref=NEW.installation_ref AND actor_ref=NEW.actor_ref AND route=NEW.route AND operation_ref=NEW.operation_ref) BEGIN SELECT RAISE(ABORT,'scene publication exists'); END)sql"
};
constexpr V23SchemaObject v38_objects[]{
    {"table", "subathon_scene_publications", "subathon_scene_publications", v38_statements[0]},
    {"index", "sqlite_autoindex_subathon_scene_publications_1", "subathon_scene_publications", std::nullopt},
    {"index", "sqlite_autoindex_subathon_scene_publications_2", "subathon_scene_publications", std::nullopt},
    {"index", "sqlite_autoindex_subathon_scene_publications_3", "subathon_scene_publications", std::nullopt},
    {"index", "sqlite_autoindex_subathon_scene_publications_4", "subathon_scene_publications", std::nullopt},
    {"trigger", "subathon_scene_publications_no_update", "subathon_scene_publications", v38_statements[1]},
    {"trigger", "subathon_scene_publications_no_delete", "subathon_scene_publications", v38_statements[2]},
    {"trigger", "subathon_scene_publications_no_replace", "subathon_scene_publications", v38_statements[3]},
};
// clang-format on
#endif

constexpr std::string_view reserved_prefix = "fixture-";
#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
constexpr bool fixture_build = true;
#else
constexpr bool fixture_build = false;
#endif

// K14: only a test list has reserved IDs, and all its IDs are reserved. The domain list alone
// starts with exactly release 1, in format 2 (K23).
bool permitted_id(const SuccessorCatalog &list, const SuccessorEntry &entry) {
    const bool reserved = entry.id.starts_with(reserved_prefix);
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    if (&entry != list.entries.data())
        return reserved;
    return list.catalog_format == 2 && entry.version == release_v1_identity.version &&
           entry.id == release_v1_identity.id &&
           entry.step_sha256_hex == release_v1_identity.step_sha256_hex;
#else
    (void)list;
    return reserved == fixture_build;
#endif
}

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
    QSet<QString> ids;
    QCryptographicHash prefix(QCryptographicHash::Sha256);
    int version = 0;
    if (list.catalog_format == 1) {
        const auto &v23 = sqlite_v23_step_data();
        for (const auto &step : sqlite_v22_catalog().steps) {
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
        version = v23.version;
    } else if (list.catalog_format != 2 || list.entries.empty() || !list.fresh) {
        return false;
    }
    for (const auto &entry : list.entries) {
        const auto id = text(entry.id);
        if (entry.version != ++version || !valid_id(id, 128) || ids.contains(id) ||
            !permitted_id(list, entry))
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

// L1 for v27: the full v26 projection plus v27_objects in canonical order (L4).
std::array<V23SchemaObject, 357> v27_projection(const std::array<V23SchemaObject, 346> &p26) {
    std::array<V23SchemaObject, 357> projection{};
    const auto rest = std::ranges::copy(p26, projection.begin()).out;
    std::ranges::copy(v27_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

// L1 for v28: the full v27 projection plus v28_objects in canonical order (L4).
std::array<V23SchemaObject, 364> v28_projection(const std::array<V23SchemaObject, 357> &p27) {
    std::array<V23SchemaObject, 364> projection{};
    const auto rest = std::ranges::copy(p27, projection.begin()).out;
    std::ranges::copy(v28_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

// L1 for v29: the full v28 projection plus v29_objects in canonical order (L4).
std::array<V23SchemaObject, 366> v29_projection(const std::array<V23SchemaObject, 364> &p28) {
    std::array<V23SchemaObject, 366> projection{};
    const auto rest = std::ranges::copy(p28, projection.begin()).out;
    std::ranges::copy(v29_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

// L1 and L4: preserve the entire v29 projection in canonical order with the five new objects.
std::array<V23SchemaObject, 371> v30_projection(const std::array<V23SchemaObject, 366> &p29) {
    std::array<V23SchemaObject, 371> projection{};
    const auto rest = std::ranges::copy(p29, projection.begin()).out;
    std::ranges::copy(v30_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

std::array<V23SchemaObject, 375> v31_projection(const std::array<V23SchemaObject, 371> &p30) {
    std::array<V23SchemaObject, 375> projection{};
    const auto rest = std::ranges::copy(p30, projection.begin()).out;
    std::ranges::copy(v31_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

std::array<V23SchemaObject, 380> v32_projection(const std::array<V23SchemaObject, 375> &p31) {
    std::array<V23SchemaObject, 380> projection{};
    const auto rest = std::ranges::copy(p31, projection.begin()).out;
    std::ranges::copy(v32_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

std::array<V23SchemaObject, 388> v33_projection(const std::array<V23SchemaObject, 380> &p32) {
    std::array<V23SchemaObject, 388> projection{};
    const auto rest = std::ranges::copy(p32, projection.begin()).out;
    std::ranges::copy(v33_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

std::array<V23SchemaObject, 390> v34_projection(const std::array<V23SchemaObject, 388> &p33) {
    std::array<V23SchemaObject, 390> projection{};
    const auto rest = std::ranges::copy(p33, projection.begin()).out;
    std::ranges::copy(v34_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

std::array<V23SchemaObject, 392> v35_projection(const std::array<V23SchemaObject, 390> &p34) {
    std::array<V23SchemaObject, 392> projection{};
    const auto rest = std::ranges::copy(p34, projection.begin()).out;
    std::ranges::copy(v35_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

std::array<V23SchemaObject, 394> v36_projection(const std::array<V23SchemaObject, 392> &p35) {
    std::array<V23SchemaObject, 394> projection{};
    const auto rest = std::ranges::copy(p35, projection.begin()).out;
    std::ranges::copy(v36_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

std::array<V23SchemaObject, 400> v37_projection(const std::array<V23SchemaObject, 394> &p36) {
    std::array<V23SchemaObject, 400> projection{};
    const auto rest = std::ranges::copy(p36, projection.begin()).out;
    std::ranges::copy(v37_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

std::array<V23SchemaObject, 408> v38_projection(const std::array<V23SchemaObject, 400> &p37) {
    std::array<V23SchemaObject, 408> projection{};
    const auto rest = std::ranges::copy(p37, projection.begin()).out;
    std::ranges::copy(v38_objects, rest);
    std::ranges::sort(projection, {}, canonical_key);
    return projection;
}

#ifndef SUBATHON_SUCCESSOR_OLD_LIST
// The rows that a new store starts with, as the versions 5, 11 and 17 of format 1 wrote them.
constexpr std::string_view release_seeds[]{
    "INSERT INTO subathon_receipt_allocator(singleton,last_allocated) VALUES (1,NULL)",
    "INSERT INTO subathon_contribution_allocator(singleton,last_allocated) VALUES (1,NULL)",
    "INSERT INTO subathon_rate_revisions VALUES(X'45',NULL,X'"
    "7375626174686f6e2e696e7465726e616c2e76616c756174696f6e2d736e617073686f742e7631',"
    "X'525356310000000145000000000000000000000000000000000000')",
    "INSERT INTO subathon_rate_head VALUES(X'48',X'45')"};

// Every table, then index, then trigger of the projection except the two tables of bootstrap(),
// then the seeds. Another number of objects gives another digest, and the list refuses (L3).
std::array<std::string_view, 195> release_statements(const std::array<V23SchemaObject, 408> &all) {
    std::array<std::string_view, 195> statements{};
    std::size_t next = 0;
    for (const std::string_view type : {"table", "index", "trigger"})
        for (const auto &o : all)
            if (o.type == type && o.sql && o.name != "subathon_catalog" &&
                o.name != "subathon_migration_history" && next < 191)
                statements[next++] = *o.sql;
    std::ranges::copy(release_seeds, statements.begin() + 191);
    return statements;
}
#endif

// The production list: release 1, the one step of catalog format 2 (#738). Its projection is that
// of v38, built from the steps of format 1. Version 2 appends one entry with its ordered
// statements, full projection, own ID, digest and prefix, adds its identity to `releases`, and
// re-seals the limits and both allowances (§4, §5, §8a).
const SuccessorCatalog &production_catalog() noexcept {
    static const auto p24 = v24_projection();
    static const auto p25 = v25_projection(p24);
    static const auto p26 = v26_projection(p25);
    static const auto p27 = v27_projection(p26);
    static const auto p28 = v28_projection(p27);
    static const auto p29 = v29_projection(p28);
    static const auto p30 = v30_projection(p29);
    static const auto p31 = v31_projection(p30);
    static const auto p32 = v32_projection(p31);
    static const auto p33 = v33_projection(p32);
    static const auto p34 = v34_projection(p33);
    static const auto p35 = v35_projection(p34);
    static const auto p36 = v36_projection(p35);
    static const auto p37 = v37_projection(p36);
    static const auto p38 = v38_projection(p37);
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
#include "successor_fixture_entries.inc"
#else
    static const auto statements = release_statements(p38);
    static const SuccessorEntry entries[]{
        {release_v1_identity.version, release_v1_identity.id, statements, p38,
         release_v1_identity.step_sha256_hex,
         "da48dda1a347a3e6ab834a96e0cf5893a273a7ee1d1a104a5ad9ba72fbd2fa48"}};
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    const auto &catalog = domain_catalog(entries[0]);
#else
    static constexpr SuccessorIdentity releases[]{release_v1_identity};
    // The advance only verifies: two inspections of 6 statements, 412 rows and 470,676 bytes.
    // FS6: 4 + 3 + (195 + 1) + 6 statements, 2 extra rows and 23 extra bytes.
    static const SuccessorCatalog catalog{entries,
                                          {{1, 20, 408, 396'372}, {12, 187, 824, 941'352}},
                                          SuccessorAllowance{209, 8'804, 414, 470'699},
                                          2,
                                          releases};
#endif
#endif
    return catalog;
}
#endif

} // namespace

#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return fixture_successor_catalog(); }
#else
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return production_catalog(); }
#endif

// L4: a known format; consecutive versions from 24, or from 1 in a nonempty format-2 list with a
// fresh allowance; IDs valid and unique against the earlier versions and each other, the
// prefix chain over the literal digests, canonical projection order and the reserved prefix
// (refused in production, required in the fixture build, K23 for the domain list). A strict subset
// of compilation.
bool check_successor_literals(const SuccessorCatalog &list) noexcept {
    try {
        return check(list);
    } catch (...) {
        return false;
    }
}

} // namespace subathon::server::detail
