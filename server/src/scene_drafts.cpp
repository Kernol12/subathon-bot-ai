// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/scene_drafts.hpp>

#include <optional>
#include <utility>

// SceneDrafts (SCENE-001 S1, #433): validation, then the operation refusals in the order
// of scene_drafts.hpp. Validation and scene_mismatch need no store and return before the
// transaction; replay, the other refusals and the write run inside one repository
// transaction. A refusal or replay returns before any write, so the transaction rolls back
// on destruction.
namespace subathon::server {
namespace {
SceneDraftResult refuse(SceneDraftFault fault) { return SceneDraftRefusal{fault}; }

// The draft a request names, when its stored revision content.revision is the one this
// request committed earlier: same draft, the given parent and byte-equal content
// (advisor 433.11, N-3).
std::optional<SceneDraftRecord> replayed_draft(SceneDraftTransaction &tx, const SceneId &scene,
                                               const DraftId &draft, const SceneContent &content,
                                               const std::optional<SceneRevisionId> &parent) {
    const auto revision = tx.find_revision(scene, content.revision);
    if (!revision || revision->draft != draft || revision->parent != parent ||
        revision->content != content) {
        return std::nullopt;
    }
    return tx.find_draft(scene, draft);
}

SceneDraftAccepted store(SceneDraftTransaction &tx, SceneRevisionRecord revision,
                         SceneDraftRecord draft) {
    tx.insert_revision(revision);
    tx.put_draft(draft);
    tx.commit();
    return {std::move(draft), false};
}
} // namespace

SceneDraftResult SceneDrafts::create(const CreateSceneDraft &request) {
    const auto &content = request.content;
    if (const auto refusal = validate_scene_content(content)) {
        return *refusal;
    }
    if (content.scene != request.scene) {
        return refuse(SceneDraftFault::scene_mismatch);
    }
    const auto tx = repository_.begin();
    // A create replay also needs the draft's base to equal the request base.
    const auto replay = replayed_draft(*tx, request.scene, request.draft, content, std::nullopt);
    if (replay && replay->base == request.base) {
        return SceneDraftAccepted{{request.scene, request.draft, content.revision, request.base},
                                  true};
    }
    if (tx->find_draft(request.scene, request.draft)) {
        return refuse(SceneDraftFault::draft_exists);
    }
    if (tx->live_base(request.scene) != request.base) {
        return refuse(SceneDraftFault::stale_head);
    }
    if (tx->find_revision(request.scene, content.revision)) {
        return refuse(SceneDraftFault::revision_id_reused);
    }
    return store(*tx, {content, request.draft, std::nullopt},
                 {request.scene, request.draft, content.revision, request.base});
}

SceneDraftResult SceneDrafts::edit(const EditSceneDraft &request) {
    const auto &content = request.content;
    if (const auto refusal = validate_scene_content(content)) {
        return *refusal;
    }
    if (content.scene != request.scene) {
        return refuse(SceneDraftFault::scene_mismatch);
    }
    const auto tx = repository_.begin();
    // An edit replay returns the head it produced on the base fixed at creation.
    if (const auto replay =
            replayed_draft(*tx, request.scene, request.draft, content, request.expected_head)) {
        return SceneDraftAccepted{{request.scene, request.draft, content.revision, replay->base},
                                  true};
    }
    const auto draft = tx->find_draft(request.scene, request.draft);
    if (!draft) {
        return refuse(SceneDraftFault::draft_not_found);
    }
    if (draft->head != request.expected_head) {
        return refuse(SceneDraftFault::stale_head);
    }
    if (tx->find_revision(request.scene, content.revision)) {
        return refuse(SceneDraftFault::revision_id_reused);
    }
    return store(*tx, {content, request.draft, request.expected_head},
                 {request.scene, request.draft, content.revision, draft->base});
}
} // namespace subathon::server
