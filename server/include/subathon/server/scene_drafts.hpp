// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include <optional>
#include <stdexcept>
#include <subathon/server/scene_document.hpp>
#include <variant>

// Scene drafts over immutable content revisions (SCENE-001 S1, #433).
// Contract: docs/contracts/scene-document-v1.md §6 (cited "doc"). Durable storage is
// outside S1: a SQLite adapter implements the port later, and the tests use an
// in-memory fake. Publication and restore belong to #445, undo/redo to #439.
namespace subathon::server {

// The live state a draft was based on: a known PublicationId or an explicit known
// absence (doc:254-256). There is no "unknown" alternative: an unknown current
// publication is not known-no-live. The server-side caller supplies the value; S1
// cannot check it against a live head (N-10, pending advisor).
struct KnownNoLive {
    bool operator==(const KnownNoLive &) const = default;
};
using SceneDraftBase = std::variant<KnownNoLive, PublicationId>;

// One editing workspace within one scene (doc:33). Its base is fixed at creation; edits
// move only the head (doc:254-257, doc:271-272).
struct SceneDraftRecord {
    SceneId scene;
    DraftId draft;
    SceneRevisionId head;
    SceneDraftBase base;
    bool operator==(const SceneDraftRecord &) const = default;
};

// One immutable stored revision (doc:254). draft and parent record how it was made:
// parent is the head the accepted edit expected, nullopt for a draft's first revision.
// They serve replay recognition (N-3, pending advisor).
struct SceneRevisionRecord {
    SceneContent content;
    DraftId draft;
    std::optional<SceneRevisionId> parent;
    bool operator==(const SceneRevisionRecord &) const = default;
};

class SceneDraftStorageError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// One writer-owned transaction over a primitive store. It classifies nothing:
// SceneDrafts decides every outcome. Destruction without commit rolls back; a known
// uncommitted failure throws SceneDraftStorageError without partial writes (N-4).
class SceneDraftTransaction {
  public:
    virtual ~SceneDraftTransaction() = default;
    [[nodiscard]] virtual std::optional<SceneDraftRecord> find_draft(const SceneId &scene,
                                                                     const DraftId &draft) = 0;
    // Revisions are scoped by scene: equal revision bytes in another scene are unrelated.
    [[nodiscard]] virtual std::optional<SceneRevisionRecord>
    find_revision(const SceneId &scene, const SceneRevisionId &revision) = 0;
    // Family/variant first recorded for a NodeId anywhere in this scene's history
    // (N-1, pending advisor).
    [[nodiscard]] virtual std::optional<SceneNodeKind> find_node_kind(const SceneId &scene,
                                                                      const NodeId &node) = 0;
    virtual void insert_revision(const SceneRevisionRecord &revision) = 0;
    virtual void record_node_kind(const SceneId &scene, const NodeId &node, SceneNodeKind kind) = 0;
    // Inserts a new draft or replaces the head of an existing one.
    virtual void put_draft(const SceneDraftRecord &draft) = 0;
    virtual void commit() = 0;
};

class SceneDraftRepository {
  public:
    virtual ~SceneDraftRepository() = default;
    [[nodiscard]] virtual std::unique_ptr<SceneDraftTransaction> begin() = 0;
};

// Creates a draft whose first head is the fresh revision content.revision.
struct CreateSceneDraft {
    SceneId scene;
    DraftId draft;
    SceneDraftBase base;
    SceneContent content;
};

// Moves the draft head from expected_head to the fresh revision content.revision.
// Undo/redo arrives as an ordinary edit with restored content (doc:257-259).
struct EditSceneDraft {
    SceneId scene;
    DraftId draft;
    SceneRevisionId expected_head;
    SceneContent content;
};

// replayed is true when an identical earlier request is recognised and its stored
// outcome is returned without a new write (N-3, pending advisor).
struct SceneDraftAccepted {
    SceneDraftRecord draft;
    bool replayed;
    bool operator==(const SceneDraftAccepted &) const = default;
};

// Operation refusals, checked after content validation (val:204-207 in
// scene-schema-validation-v1.md). Order among them is pending advisor (N-5).
enum class SceneDraftFault : std::uint8_t {
    scene_mismatch,         // content.scene differs from the request scene (doc:30)
    draft_exists,           // create names a DraftId already used in the scene
    draft_not_found,        // edit names no draft of the scene
    stale_head,             // expected head is not the current head (doc:268-271)
    revision_id_reused,     // revision bytes already used in the scene (doc:38, doc:258)
    node_identity_conflict, // NodeId reused for a different node (doc:39-40; N-1)
};

struct SceneDraftRefusal {
    SceneDraftFault fault;
    bool operator==(const SceneDraftRefusal &) const = default;
};

// Exactly one of: accepted, invalid content, or an operation refusal. A refusal
// writes nothing.
using SceneDraftResult = std::variant<SceneDraftAccepted, SceneContentRefusal, SceneDraftRefusal>;

// Called by the authoritative writer with owned values and caller-supplied fresh
// identities; it generates no IDs (doc:43, advisor 433.3). Each call runs in one
// transaction and returns only after commit. Live selection is never changed here.
class SceneDrafts final {
  public:
    explicit SceneDrafts(SceneDraftRepository &repository) : repository_(repository) {}
    [[nodiscard]] SceneDraftResult create(const CreateSceneDraft &request);
    [[nodiscard]] SceneDraftResult edit(const EditSceneDraft &request);

  private:
    SceneDraftRepository &repository_;
};
} // namespace subathon::server
