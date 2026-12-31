// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string_view>

// #445. sqlite-scene-publications-v1.md: the exact statements of step 38, for the suites that
// build or remove it.
namespace scene_publications_v38 {
inline constexpr std::string_view id = "scene-publications-v1";
inline constexpr std::string_view digest =
    "54a78ca9ee5c48689e60e3e14f45882b4d46a7b5d9264da213daa781fdd24c7b";
inline constexpr std::string_view table = "subathon_scene_publications";
// clang-format off
inline constexpr std::string_view statements[]{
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
R"sql(CREATE TRIGGER subathon_scene_publications_no_replace BEFORE INSERT ON subathon_scene_publications WHEN EXISTS(SELECT 1 FROM subathon_scene_publications WHERE ordinal=NEW.ordinal) OR EXISTS(SELECT 1 FROM subathon_scene_publications WHERE installation_ref=NEW.installation_ref AND scene_id=NEW.scene_id AND publication_id=NEW.publication_id) OR EXISTS(SELECT 1 FROM subathon_scene_publications WHERE installation_ref=NEW.installation_ref AND actor_ref=NEW.actor_ref AND route=NEW.route AND operation_ref=NEW.operation_ref) BEGIN SELECT RAISE(ABORT,'scene publication exists'); END)sql"};
// clang-format on
} // namespace scene_publications_v38
