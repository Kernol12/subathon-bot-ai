// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// In-memory SceneDraftRepository for the #433 S1 tests (case table "Repo"). It is a
// primitive store and classifies nothing: SceneDrafts decides every outcome. A
// transaction works on a copy of the committed store, sees its own writes and replaces
// the committed store only at commit(); destruction without commit discards the copy.
// `fail` injects one known uncommitted failure (advisor 433.11, N-4): the named step
// throws SceneDraftStorageError before it changes anything.
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <subathon/server/scene_drafts.hpp>
#include <utility>

namespace subathon::tests::scene {
using namespace subathon::server;

// The whole stored state: drafts by (scene, draft), revisions by (scene, revision).
struct SceneDraftStore {
    std::map<std::pair<SceneId, DraftId>, SceneDraftRecord> drafts;
    std::map<std::pair<SceneId, SceneRevisionId>, SceneRevisionRecord> revisions;
    void put(const SceneDraftRecord &draft) {
        drafts.insert_or_assign({draft.scene, draft.draft}, draft);
    }
    void put(const SceneRevisionRecord &revision) {
        revisions.insert_or_assign({revision.content.scene, revision.content.revision}, revision);
    }
    bool operator==(const SceneDraftStore &) const = default;
};

enum class FailAt { nothing, insert_revision, put_draft, commit };

class FakeSceneDraftRepository final : public SceneDraftRepository {
  public:
    SceneDraftStore committed;
    FailAt fail = FailAt::nothing;
    // Primitive writes (insert_revision, put_draft) made by any transaction, committed or
    // not; commit() is no write. A refusal or a replay makes none (l.93-94, l.116-117).
    std::size_t writes = 0;
    // What a create finds live. The row gives it; it is no part of the compared store.
    SceneDraftBase live = KnownNoLive{};

    std::unique_ptr<SceneDraftTransaction> begin() override {
        return std::make_unique<Transaction>(*this);
    }

  private:
    class Transaction final : public SceneDraftTransaction {
      public:
        explicit Transaction(FakeSceneDraftRepository &owner)
            : owner_(owner), work_(owner.committed) {}
        std::optional<SceneDraftRecord> find_draft(const SceneId &scene,
                                                   const DraftId &draft) override {
            const auto found = work_.drafts.find({scene, draft});
            return found == work_.drafts.end() ? std::nullopt : std::optional{found->second};
        }
        std::optional<SceneRevisionRecord> find_revision(const SceneId &scene,
                                                         const SceneRevisionId &revision) override {
            const auto found = work_.revisions.find({scene, revision});
            return found == work_.revisions.end() ? std::nullopt : std::optional{found->second};
        }
        SceneDraftBase live_base(const SceneId &) override { return owner_.live; }
        void insert_revision(const SceneRevisionRecord &revision) override {
            ++owner_.writes;
            fail_at(FailAt::insert_revision);
            work_.put(revision);
        }
        void put_draft(const SceneDraftRecord &draft) override {
            ++owner_.writes;
            fail_at(FailAt::put_draft);
            work_.put(draft);
        }
        void commit() override {
            fail_at(FailAt::commit);
            owner_.committed = work_;
        }

      private:
        void fail_at(FailAt step) const {
            if (owner_.fail == step) {
                throw SceneDraftStorageError("injected storage failure");
            }
        }
        FakeSceneDraftRepository &owner_;
        SceneDraftStore work_;
    };
};
} // namespace subathon::tests::scene
