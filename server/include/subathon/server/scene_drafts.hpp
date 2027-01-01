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
// publication is not known-no-live. The server-side caller supplies the value. A fresh
// create compares it with the live publication (live_base); edits and replays keep the
// base fixed at creation (doc:279-282; advisor 433.11, N-10; #445).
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
// They serve replay recognition (advisor 433.11, N-3; see SceneDrafts).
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
// SceneDrafts decides every outcome. Destruction without commit rolls back. A known
// uncommitted failure throws SceneDraftStorageError: nothing is committed and no
// accepted result is returned (advisor 433.11, N-4; receipt_intake.hpp l.14-16).
class SceneDraftTransaction {
  public:
    virtual ~SceneDraftTransaction() = default;
    [[nodiscard]] virtual std::optional<SceneDraftRecord> find_draft(const SceneId &scene,
                                                                     const DraftId &draft) = 0;
    // Revisions are scoped by scene: equal revision bytes in another scene are unrelated.
    [[nodiscard]] virtual std::optional<SceneRevisionRecord>
    find_revision(const SceneId &scene, const SceneRevisionId &revision) = 0;
    // The live publication of the scene, or its proved absence. An unknown or damaged one
    // throws SceneDraftStorageError (#445).
    [[nodiscard]] virtual SceneDraftBase live_base(const SceneId &scene) = 0;
    virtual void insert_revision(const SceneRevisionRecord &revision) = 0;
    // Inserts a new draft or replaces the head of an existing one.
    virtual void put_draft(const SceneDraftRecord &draft) = 0;
    virtual void commit() = 0;
};

class SceneDraftRepository {
  public:
    virtual ~SceneDraftRepository() = default;
    [[nodiscard]] virtual std::unique_ptr<SceneDraftTransaction> begin() = 0;
};

// Creates a draft whose first head is the fresh revision content.revision. A fresh create always
// stores a new revision: a revision id already used in the scene is revision_id_reused, even with
// equal content (advisor 433.11, N-9). A replay returns the original outcome and writes nothing
// (doc:276-278; advisor 433.11, N-3). S1 does not validate request identities; the caller supplies
// identities that satisfy doc:20-22 and val:167-168 (advisor 433.29). See #1286.
struct CreateSceneDraft {
    SceneId scene;
    DraftId draft;
    SceneDraftBase base;
    SceneContent content;
};
// Moves the draft head from expected_head to the fresh revision content.revision. Undo/redo arrives
// as an ordinary edit with restored content (doc:257-259). Request identities: as above.
struct EditSceneDraft {
    SceneId scene;
    DraftId draft;
    SceneRevisionId expected_head;
    SceneContent content;
};

// replayed is true when an identical committed request is recognised and its original
// outcome is returned without a new write (advisor 433.11, N-3; doc:276-278).
struct SceneDraftAccepted {
    SceneDraftRecord draft;
    bool replayed;
    bool operator==(const SceneDraftAccepted &) const = default;
};

// Operation refusals, checked after content validation (val:204-207 in
// scene-schema-validation-v1.md), in the order given on SceneDrafts.
enum class SceneDraftFault : std::uint8_t {
    scene_mismatch,     // content.scene differs from the request scene (doc:30)
    draft_exists,       // create names a DraftId already used in the scene
    draft_not_found,    // edit names no draft of the scene
    stale_head,         // edit: not the draft's head, create: base not live (doc:268-271)
    revision_id_reused, // revision bytes already used in the scene (doc:38, doc:258)
};

struct SceneDraftRefusal {
    SceneDraftFault fault;
    bool operator==(const SceneDraftRefusal &) const = default;
};

// Exactly one of: accepted, invalid content, or an operation refusal. A refusal
// writes nothing.
using SceneDraftResult = std::variant<SceneDraftAccepted, SceneContentRefusal, SceneDraftRefusal>;

// Called by the authoritative writer with owned values and caller-supplied fresh
// identities; it generates no IDs (doc:43, advisor 433.3). Validation and scene_mismatch need
// no store and return before any transaction is begun; doc:275-276 fixes no transaction design.
// Replay, the other refusals and the write run in one repository transaction
// (SceneDraftTransaction, the writer-owned port at l.50-53). S1 places it here, as
// doc:275-276 fixes no transaction design, and the writer commits and reports the outcome
// (val:204-206). Only an accepted fresh write commits, and it returns only after commit
// (val:204-206). A replay or refusal commits nothing and writes nothing (replay: doc:276-278,
// advisor 433.11 N-3; stale_head: doc:270-271). Live selection is never changed here.
//
// Each call first validates the content (validate_scene_content). Operation refusals
// then apply in this order (advisor 433.11, N-5):
//   1. scene_mismatch: content.scene differs from the request scene;
//   2. replay: an identical committed request returns its original outcome with
//      replayed = true and writes nothing. In both cases the stored revision
//      content.revision belongs to this draft and its content is byte-equal. For a
//      create it has no parent and the draft's base equals the request base; for an
//      edit its parent is expected_head (N-3);
//   3. draft_exists (create) or draft_not_found (edit);
//   4. stale_head: expected_head is not the current head (edit), or the request base is
//      not the live publication of the scene (create);
//   5. revision_id_reused: content.revision is already used in the scene.
//
// Stated limit (advisor 433.11, N-1 = D): cross-revision NodeId reuse is not detected.
// Not reusing a retired NodeId for a different node (doc:39-40) is an obligation of
// the downstream ID generator (doc:43).
class SceneDrafts final {
  public:
    explicit SceneDrafts(SceneDraftRepository &repository) : repository_(repository) {}
    [[nodiscard]] SceneDraftResult create(const CreateSceneDraft &request);
    [[nodiscard]] SceneDraftResult edit(const EditSceneDraft &request);

  private:
    SceneDraftRepository &repository_;
};
} // namespace subathon::server
