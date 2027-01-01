// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #445: publish a saved draft or restore an earlier publication, in one writer transaction.
// Contract: sqlite-scene-publications-v1.md, "Writer · revision 2". No route uses it yet.
#include "scene_freeze.hpp"
#include <functional>
#include <subathon/server/session_resolution.hpp>
#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server::program {
// The caller has checked that every reference has 1 to 256 bytes. The table refuses any other.
struct ScenePublicationRequest {
    std::string operation;
    SceneId scene;
    std::variant<DraftId, PublicationId> from; // publish this draft, or restore this publication
    SceneRevisionId revision;                  // exactly its saved head, or exactly its content
    std::optional<PublicationId> expected;     // the live publication, or none for proved absence
    SessionLookupRequest session;
};
struct ScenePublicationPorts { // borrowed until the completion
    SqliteWriter &writer;
    CurrentSessionClock &clock;           // sampled on the writer's thread
    std::function<bool()> current;        // the pinned policy, asked again before the answer
    std::function<PublicationId()> fresh; // 16 new bytes, random_publication_id in production
    SceneProfile profile;
};
[[nodiscard]] PublicationId random_publication_id();

// HTTP 401, 403, 409, 422, 413, 503 and 503. The first five change nothing. After outcome_unknown,
// or unavailable because the policy changed before the answer, a row may exist. The same request
// finds it then.
enum class ScenePublicationFailure : std::uint8_t {
    unauthorized,
    denied,
    conflict,
    unsupported,
    resource_limit,
    unavailable,
    outcome_unknown
};
struct PublishedScene {
    PublicationId publication;
    SceneRevisionId revision;
    bool replayed; // the stored answer of an identical earlier request
};
using ScenePublicationResult = std::variant<ScenePublicationFailure, PublishedScene>;
using ScenePublicationCompletion =
    std::function<void(const SqliteWorkResult &, ScenePublicationResult)>;
// No callback on refused admission. It never repeats a request by itself.
[[nodiscard]] StorageError enqueue_scene_publication(ScenePublicationPorts, ScenePublicationRequest,
                                                     ScenePublicationCompletion);
} // namespace subathon::server::program
