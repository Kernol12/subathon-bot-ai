// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007 (#776) fixture vN (advisor 776.60): the intended schema of
// docs/contracts/rule-chain-state-v1.md §3, followed by four test-only synthetic owner
// tables. Drift gate: when #776's implementation adds its production successor literal, a
// test asserts that literal's statements equal `vn_statements` (the non-synthetic prefix
// here); the implementation review and proof do not close without it (README.md).
#include <array>
#include <string_view>

// Column templates (refs are BLOB 1-4096 bytes, §3; receipt IDs are 8-byte nonzero BLOBs).
#define R7_REF(c)                                                                                  \
    #c " BLOB NOT NULL CHECK(typeof(" #c ")='blob' AND length(" #c ") BETWEEN 1 AND 4096)"
#define R7_OPTREF(c)                                                                               \
    #c " BLOB CHECK(" #c " IS NULL OR (typeof(" #c ")='blob' AND length(" #c                       \
       ") BETWEEN 1 AND 4096))"
#define R7_RECEIPT(c)                                                                              \
    #c " BLOB NOT NULL CHECK(typeof(" #c ")='blob' AND length(" #c ")=8 AND " #c                   \
       "<>X'0000000000000000')"
#define R7_OPTRECEIPT(c)                                                                           \
    #c " BLOB CHECK(" #c " IS NULL OR (typeof(" #c ")='blob' AND length(" #c ")=8 AND " #c         \
       "<>X'0000000000000000'))"
#define R7_INT(c, low, high)                                                                       \
    #c " INTEGER NOT NULL CHECK(typeof(" #c ")='integer' AND " #c " BETWEEN " #low " AND " #high ")"
#define R7_OPTINT(c)                                                                               \
    #c " INTEGER CHECK(" #c " IS NULL OR (typeof(" #c ")='integer' AND " #c " BETWEEN 0 AND "      \
       "4294967295))"
#define R7_DOC(c) #c " BLOB NOT NULL CHECK(typeof(" #c ")='blob' AND length(" #c ")>0)"
#define R7_CHAIN R7_REF(installation_ref) ", " R7_REF(root_ref) ", "
#define R7_KEY "installation_ref,root_ref"

namespace rules_007_successor {

inline constexpr std::string_view vn_id = "fixture-rule-chain-state-v1";

// Insert-only rows (§3); cycle-closing FKs inside one unit are DEFERRABLE INITIALLY DEFERRED.
inline constexpr std::array<std::string_view, 18> vn_statements{
    "CREATE TABLE subathon_rule_chain_roots(" R7_CHAIN
        R7_REF(normalized_occurrence_ref) ", " R7_REF(admission_ref) ", " R7_INT(profile_depth, 32, 64) ", " R7_INT(
            profile_count, 256,
            1024) ", " R7_INT(profile_active_roots, 1,
                              4294967295) ", " R7_INT(profile_pending_events, 1,
                                                      4294967295) ", " R7_INT(profile_owned_bytes,
                                                                              1,
                                                                              9223372036854775807) ", " R7_REF(first_unit_ref) ", PRIMARY KEY(" R7_KEY
                                                                                                                               "), UNIQUE(installation_ref,normalized_occurrence_ref), "
                                                                                                                               "UNIQUE(installation_ref,admission_ref), FOREIGN KEY(" R7_KEY
                                                                                                                               ",first_unit_ref) REFERENCES "
                                                                                                                               "subathon_rule_chain_units(" R7_KEY
                                                                                                                               ",unit_ref) DEFERRABLE INITIALLY DEFERRED)",

    "CREATE TABLE subathon_rule_chain_events(" R7_CHAIN R7_REF(event_ref) ", " R7_INT(ordinal, 0, 4294967295) ", " R7_INT(
        depth,
        0, 4294967295) ", " R7_OPTREF(parent_ref) ", " R7_REF(capture_ref) ", " R7_REF(unit_ref) ","
                                                                                                 " "
                                                                                                 "c"
                                                                                                 "a"
                                                                                                 "u"
                                                                                                 "s"
                                                                                                 "e"
                                                                                                 "_"
                                                                                                 "k"
                                                                                                 "i"
                                                                                                 "n"
                                                                                                 "d"
                                                                                                 " "
                                                                                                 "I"
                                                                                                 "N"
                                                                                                 "T"
                                                                                                 "E"
                                                                                                 "G"
                                                                                                 "E"
                                                                                                 "R"
                                                                                                 " "
                                                                                                 "C"
                                                                                                 "H"
                                                                                                 "E"
                                                                                                 "C"
                                                                                                 "K"
                                                                                                 "("
                                                                                                 "c"
                                                                                                 "a"
                                                                                                 "u"
                                                                                                 "s"
                                                                                                 "e"
                                                                                                 "_"
                                                                                                 "k"
                                                                                                 "i"
                                                                                                 "n"
                                                                                                 "d"
                                                                                                 " "
                                                                                                 "I"
                                                                                                 "S"
                                                                                                 " "
                                                                                                 "N"
                                                                                                 "U"
                                                                                                 "L"
                                                                                                 "L"
                                                                                                 " "
                                                                                                 "O"
                                                                                                 "R"
                                                                                                 " "
                                                                                                 "("
                                                                                                 "t"
                                                                                                 "y"
                                                                                                 "p"
                                                                                                 "e"
                                                                                                 "o"
                                                                                                 "f"
                                                                                                 "("
                                                                                                 "c"
                                                                                                 "a"
                                                                                                 "u"
                                                                                                 "s"
                                                                                                 "e"
                                                                                                 "_"
                                                                                                 "k"
                                                                                                 "i"
                                                                                                 "n"
                                                                                                 "d"
                                                                                                 ")"
                                                                                                 "="
                                                                                                 "'"
                                                                                                 "i"
                                                                                                 "n"
                                                                                                 "t"
                                                                                                 "e"
                                                                                                 "g"
                                                                                                 "e"
                                                                                                 "r"
                                                                                                 "'"
                                                                                                 " "
                                                                                                 "A"
                                                                                                 "N"
                                                                                                 "D"
                                                                                                 " "
                                                                                                 "c"
                                                                                                 "a"
                                                                                                 "u"
                                                                                                 "s"
                                                                                                 "e"
                                                                                                 "_"
                                                                                                 "k"
                                                                                                 "i"
                                                                                                 "n"
                                                                                                 "d"
                                                                                                 " "
                                                                                                 "B"
                                                                                                 "E"
                                                                                                 "T"
                                                                                                 "W"
                                                                                                 "E"
                                                                                                 "E"
                                                                                                 "N"
                                                                                                 " "
                                                                                                 "0"
                                                                                                 " "
                                                                                                 "A"
                                                                                                 "N"
                                                                                                 "D"
                                                                                                 " "
                                                                                                 "1"
                                                                                                 ")"
                                                                                                 ")"
                                                                                                 ","
                                                                                                 " " R7_OPTREF(rule_ref) ", " R7_OPTREF(rule_version) ", " R7_OPTREF(action_ref) ", " R7_OPTREF(action_version) ", " R7_OPTINT(
                                                                                                     position) ", " R7_OPTREF(source_unit_ref) ", " R7_OPTREF(occurrence_ref) ", " R7_OPTINT(occurrence_ordinal) ", " R7_RECEIPT(receipt_id) ", CHECK((ordinal=0)=(depth=0) AND (ordinal=0)=(parent_ref IS NULL) AND (ordinal=0)=(cause_kind "
                                                                                                                                                                                                                                             "IS NULL) AND (ordinal=0)=(event_ref=root_ref)), CHECK((coalesce(cause_kind,-1)=0)=(rule_ref IS "
                                                                                                                                                                                                                                             "NOT NULL AND rule_version IS NOT NULL AND action_ref IS NOT NULL AND action_version IS NOT NULL "
                                                                                                                                                                                                                                             "AND position IS NOT NULL)), CHECK(coalesce(cause_kind,-1)=0 OR (rule_ref IS NULL AND "
                                                                                                                                                                                                                                             "rule_version IS NULL AND action_ref IS NULL AND action_version IS NULL AND position IS NULL)), "
                                                                                                                                                                                                                                             "CHECK((coalesce(cause_kind,-1)=1)=(source_unit_ref IS NOT NULL AND occurrence_ref IS NOT NULL "
                                                                                                                                                                                                                                             "AND occurrence_ordinal IS NOT NULL)), CHECK(coalesce(cause_kind,-1)=1 OR (source_unit_ref IS "
                                                                                                                                                                                                                                             "NULL AND occurrence_ref IS NULL AND occurrence_ordinal IS NULL)), PRIMARY KEY(" R7_KEY
                                                                                                                                                                                                                                             ",event_ref), UNIQUE(" R7_KEY ",ordinal), UNIQUE(receipt_id), FOREIGN KEY(" R7_KEY ") REFERENCES subathon_rule_chain_roots(" R7_KEY ") DEFERRABLE INITIALLY DEFERRED, FOREIGN KEY(" R7_KEY ",parent_ref) REFERENCES subathon_rule_chain_events(" R7_KEY ",event_ref), FOREIGN KEY(" R7_KEY
                                                                                                                                                                                                                                             ",capture_ref) REFERENCES subathon_rule_chain_captures(" R7_KEY
                                                                                                                                                                                                                                             ",capture_ref) DEFERRABLE INITIALLY DEFERRED, FOREIGN KEY(" R7_KEY
                                                                                                                                                                                                                                             ",unit_ref) REFERENCES subathon_rule_chain_units(" R7_KEY
                                                                                                                                                                                                                                             ",unit_ref) DEFERRABLE INITIALLY DEFERRED, FOREIGN KEY(receipt_id) REFERENCES "
                                                                                                                                                                                                                                             "subathon_receipts(receipt_id))",

    "CREATE UNIQUE INDEX subathon_rule_chain_events_named ON subathon_rule_chain_events(" R7_KEY ","
                                                                                                 "p"
                                                                                                 "a"
                                                                                                 "r"
                                                                                                 "e"
                                                                                                 "n"
                                                                                                 "t"
                                                                                                 "_"
                                                                                                 "r"
                                                                                                 "e"
                                                                                                 "f"
                                                                                                 ","
                                                                                                 "r"
                                                                                                 "u"
                                                                                                 "l"
                                                                                                 "e"
                                                                                                 "_"
                                                                                                 "r"
                                                                                                 "e"
                                                                                                 "f"
                                                                                                 ","
                                                                                                 "r"
                                                                                                 "u"
                                                                                                 "l"
                                                                                                 "e"
                                                                                                 "_"
                                                                                                 "v"
                                                                                                 "e"
                                                                                                 "r"
                                                                                                 "s"
                                                                                                 "i"
                                                                                                 "o"
                                                                                                 "n"
                                                                                                 ","
                                                                                                 "a"
                                                                                                 "c"
                                                                                                 "t"
                                                                                                 "i"
                                                                                                 "o"
                                                                                                 "n"
                                                                                                 "_"
                                                                                                 "r"
                                                                                                 "e"
                                                                                                 "f"
                                                                                                 ","
                                                                                                 "a"
                                                                                                 "c"
                                                                                                 "t"
                                                                                                 "i"
                                                                                                 "o"
                                                                                                 "n"
                                                                                                 "_"
                                                                                                 "v"
                                                                                                 "e"
                                                                                                 "r"
                                                                                                 "s"
                                                                                                 "i"
                                                                                                 "o"
                                                                                                 "n"
                                                                                                 ","
                                                                                                 "p"
                                                                                                 "o"
                                                                                                 "s"
                                                                                                 "i"
                                                                                                 "t"
                                                                                                 "i"
                                                                                                 "o"
                                                                                                 "n"
                                                                                                 ")"
                                                                                                 " "
                                                                                                 "W"
                                                                                                 "H"
                                                                                                 "E"
                                                                                                 "R"
                                                                                                 "E"
                                                                                                 " "
                                                                                                 "c"
                                                                                                 "a"
                                                                                                 "u"
                                                                                                 "s"
                                                                                                 "e"
                                                                                                 "_"
                                                                                                 "k"
                                                                                                 "i"
                                                                                                 "n"
                                                                                                 "d"
                                                                                                 "="
                                                                                                 "0",

    "CREATE UNIQUE INDEX subathon_rule_chain_events_milestone ON subathon_rule_chain_events(" R7_KEY
    ",source_unit_ref,occurrence_ref) WHERE cause_kind=1",

    "CREATE TABLE subathon_rule_chain_attempts(" R7_CHAIN
        R7_REF(unit_ref) ", " R7_INT(purpose, 0, 1) ", " R7_REF(anchor_ref) ", " R7_OPTRECEIPT(
            receipt_id) ", " R7_OPTREF(normalized_occurrence_ref) ", CHECK((receipt_id IS "
                                                                  "NULL)=(normalized_occurrence_"
                                                                  "ref IS NULL)), PRIMARY "
                                                                  "KEY(" R7_KEY
                                                                  ",unit_ref), FOREIGN "
                                                                  "KEY(receipt_id) REFERENCES "
                                                                  "subathon_receipts(receipt_id))",

    "CREATE TABLE subathon_rule_chain_closures(" R7_CHAIN R7_REF(unit_ref) ", " R7_INT(
        kind, 0,
        2) ", " R7_OPTREF(decision_ref) ", CHECK((kind=0)=(decision_ref IS NULL)), PRIMARY "
                                        "KEY(" R7_KEY ",unit_ref), FOREIGN KEY(" R7_KEY
                                        ",unit_ref) REFERENCES subathon_rule_chain_attempts(" R7_KEY
                                        ",unit_ref))",

    "CREATE TABLE subathon_rule_chain_units(" R7_CHAIN R7_REF(unit_ref) ", " R7_INT(sequence, 0, 4294967295) ", " R7_INT(purpose, 0, 1) ", " R7_REF(anchor_ref) ", " R7_RECEIPT(
        receipt_id) ", " R7_REF(operation_scope) ", " R7_REF(operation_ref) ", pass_format INTEGER "
                                                                            "CHECK(pass_format IS "
                                                                            "NULL OR "
                                                                            "(typeof(pass_format)='"
                                                                            "integer' AND "
                                                                            "pass_format>=0)), "
                                                                            "pass_document BLOB "
                                                                            "CHECK(pass_document "
                                                                            "IS NULL OR "
                                                                            "(typeof(pass_document)"
                                                                            "='blob' AND "
                                                                            "length(pass_document)>"
                                                                            "0)), "
                                                                            "CHECK((purpose=0)=("
                                                                            "pass_document "
                                                                            "IS NOT NULL) AND "
                                                                            "(pass_format IS "
                                                                            "NULL)=(pass_document "
                                                                            "IS NULL)), PRIMARY "
                                                                            "KEY(" R7_KEY
                                                                            ",unit_ref), "
                                                                            "UNIQUE(" R7_KEY
                                                                            ",sequence), "
                                                                            "UNIQUE(receipt_id), "
                                                                            "FOREIGN KEY(" R7_KEY
                                                                            ",unit_ref) REFERENCES "
                                                                            "subathon_rule_chain_"
                                                                            "attempts(" R7_KEY
                                                                            ",unit_ref), FOREIGN "
                                                                            "KEY(" R7_KEY
                                                                            ",anchor_ref) "
                                                                            "REFERENCES "
                                                                            "subathon_rule_chain_"
                                                                            "events(" R7_KEY
                                                                            ",event_ref) "
                                                                            "DEFERRABLE INITIALLY "
                                                                            "DEFERRED, FOREIGN "
                                                                            "KEY(operation_scope,"
                                                                            "operation_ref) "
                                                                            "REFERENCES "
                                                                            "subathon_app_"
                                                                            "operations(operation_"
                                                                            "scope,operation_ref))",

    "CREATE UNIQUE INDEX subathon_rule_chain_units_pass ON subathon_rule_chain_units(" R7_KEY
    ",anchor_ref) WHERE purpose=0",

    "CREATE TABLE subathon_rule_chain_occurrences(" R7_CHAIN
        R7_REF(source_unit_ref) ", " R7_REF(occurrence_ref) ", " R7_INT(
            ordinal,
            0, 4294967295) ", " R7_REF(parent_ref) ", " R7_REF(unit_ref) ", " R7_INT(disposition,
                                                                                     0, 3) ","
                                                                                           " " R7_OPTREF(event_ref) ", " R7_OPTREF(capture_ref) ", CHECK((disposition=0)=(event_ref IS NOT NULL)), PRIMARY KEY(" R7_KEY ",source_unit_ref,occurrence_ref), UNIQUE(" R7_KEY ",source_unit_ref,ordinal), UNIQUE(installation_ref,occurrence_ref), FOREIGN "
                                                                                                                                                "KEY(occurrence_ref) REFERENCES subathon_milestone_groups(occurrence_ref), FOREIGN KEY(" R7_KEY
                                                                                                                                                ",source_unit_ref) REFERENCES subathon_rule_chain_units(" R7_KEY
                                                                                                                                                ",unit_ref), FOREIGN KEY(" R7_KEY
                                                                                                                                                ",unit_ref) REFERENCES subathon_rule_chain_units(" R7_KEY
                                                                                                                                                ",unit_ref), FOREIGN KEY(" R7_KEY
                                                                                                                                                ",event_ref) REFERENCES subathon_rule_chain_events(" R7_KEY
                                                                                                                                                ",event_ref) DEFERRABLE INITIALLY DEFERRED)",

    "CREATE TABLE subathon_rule_chain_cutoffs(" R7_CHAIN R7_REF(last_event_ref) ", " R7_INT(
        reason, 0,
        2) ", " R7_REF(unit_ref) ", PRIMARY KEY(" R7_KEY "), FOREIGN KEY(" R7_KEY
                                 ",last_event_ref) REFERENCES subathon_rule_chain_events(" R7_KEY
                                 ",event_ref), FOREIGN KEY(" R7_KEY
                                 ",unit_ref) REFERENCES subathon_rule_chain_units(" R7_KEY
                                 ",unit_ref))",

    "CREATE TABLE subathon_rule_chain_configurations(" R7_REF(installation_ref) ", " R7_REF(
        configuration_ref) ", " R7_DOC(document) ", PRIMARY "
                                                 "KEY(installation_ref,configuration_ref))",

    "CREATE TABLE subathon_rule_chain_captures(" R7_CHAIN
        R7_REF(capture_ref) ", " R7_REF(configuration_ref) ", " R7_DOC(
            document) ", PRIMARY KEY(" R7_KEY
                      ",capture_ref), FOREIGN KEY(installation_ref,configuration_ref) REFERENCES "
                      "subathon_rule_chain_configurations(installation_ref,configuration_ref))",

    "CREATE TABLE subathon_rule_chain_ends(" R7_CHAIN
        R7_INT(kind, 0, 1) ", " R7_OPTREF(decision_ref) ", " R7_OPTREF(
            unit_ref) ", CHECK((kind=0)=(decision_ref IS NOT NULL)), PRIMARY KEY(" R7_KEY
                      ",kind), FOREIGN KEY(" R7_KEY ") REFERENCES subathon_rule_chain_roots(" R7_KEY
                      "))",

    "CREATE TABLE subathon_rule_chain_cancellations(" R7_CHAIN
        R7_REF(event_ref) ", " R7_INT(kind, 0, 2) ", " R7_OPTREF(unit_ref) ", " R7_REF(
            decision_ref) ", CHECK((kind=0)=(unit_ref IS NOT NULL)), PRIMARY KEY(" R7_KEY
                          ",event_ref,kind), FOREIGN KEY(" R7_KEY
                          ",event_ref) REFERENCES subathon_rule_chain_events(" R7_KEY
                          ",event_ref), FOREIGN KEY(" R7_KEY
                          ",unit_ref) REFERENCES subathon_rule_chain_units(" R7_KEY ",unit_ref))",

    "CREATE TABLE subathon_rule_chain_replays(" R7_REF(installation_ref) ", " R7_REF(
        milestone_ref) ", " R7_REF(reset_ref) ", " R7_REF(decision_ref) ", PRIMARY "
                                                                        "KEY(installation_ref,"
                                                                        "milestone_ref,reset_ref))",

    "CREATE TABLE subathon_rule_chain_reearnings(" R7_REF(installation_ref) ", " R7_REF(
        occurrence_ref) ", " R7_REF(reset_ref) ", " R7_INT(authorized, 0, 1) ", PRIMARY "
                                                                             "KEY(installation_ref,"
                                                                             "occurrence_ref))",

    "CREATE TABLE subathon_restore_markers(" R7_REF(marker_ref) ", PRIMARY KEY(marker_ref))",

    "CREATE TABLE subathon_rule_chain_clearances(" R7_REF(marker_ref) ", " R7_REF(
        decision_ref) ", PRIMARY KEY(marker_ref), FOREIGN KEY(marker_ref) REFERENCES "
                      "subathon_restore_markers(marker_ref))",
};

// Test-only synthetic owners (776.60 (2)): the fakes' state commits or rolls back with the
// RULES-007 unit through the writer session. They are not part of RULES-007's schema.
inline constexpr std::array<std::string_view, 4> synthetic_statements{
    "CREATE TABLE rules007_effects(rule BLOB NOT NULL, event BLOB NOT NULL, ms INTEGER NOT NULL "
    "CHECK(ms<>13))",
    "CREATE TABLE rules007_modifiers(name BLOB NOT NULL, active INTEGER NOT NULL)",
    "CREATE TABLE rules007_jobs(job BLOB NOT NULL)",
    "CREATE TABLE rules007_groups(source BLOB NOT NULL, occurrence BLOB NOT NULL, milestone BLOB "
    "NOT NULL, queue_order INTEGER NOT NULL, state INTEGER NOT NULL)"};

// Each table with the number of PRIMARY KEY/UNIQUE constraints SQLite backs with an
// sqlite_autoindex_<table>_<n> object; partial indexes are listed separately.
struct VnTable {
    std::string_view name;
    int autoindexes;
};
inline constexpr std::array<VnTable, 19> vn_tables{{{"subathon_rule_chain_roots", 3},
                                                    {"subathon_rule_chain_events", 3},
                                                    {"subathon_rule_chain_attempts", 1},
                                                    {"subathon_rule_chain_closures", 1},
                                                    {"subathon_rule_chain_units", 3},
                                                    {"subathon_rule_chain_occurrences", 3},
                                                    {"subathon_rule_chain_cutoffs", 1},
                                                    {"subathon_rule_chain_configurations", 1},
                                                    {"subathon_rule_chain_captures", 1},
                                                    {"subathon_rule_chain_ends", 1},
                                                    {"subathon_rule_chain_cancellations", 1},
                                                    {"subathon_rule_chain_replays", 1},
                                                    {"subathon_rule_chain_reearnings", 1},
                                                    {"subathon_restore_markers", 1},
                                                    {"subathon_rule_chain_clearances", 1},
                                                    {"rules007_effects", 0},
                                                    {"rules007_modifiers", 0},
                                                    {"rules007_jobs", 0},
                                                    {"rules007_groups", 0}}};
struct VnIndex {
    std::string_view name;
    std::string_view table;
};
inline constexpr std::array<VnIndex, 3> vn_indexes{
    {{"subathon_rule_chain_events_named", "subathon_rule_chain_events"},
     {"subathon_rule_chain_events_milestone", "subathon_rule_chain_events"},
     {"subathon_rule_chain_units_pass", "subathon_rule_chain_units"}}};

} // namespace rules_007_successor
