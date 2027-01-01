// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <subathon/server/scene_drafts.hpp>
#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server {
class SqliteSceneDraftRepository final : public SceneDraftRepository {
  public:
    SqliteSceneDraftRepository(SqliteWorkContext, QByteArray installation);
    std::unique_ptr<SceneDraftTransaction> begin() override;

  private:
    SqliteWorkContext context_;
    QByteArray installation_;
};

// The bounded reads behind the repository, in the caller's open transaction for its verified
// installation. Each gives nullopt only for proved absence, throws SceneDraftStorageError for a
// damaged row and passes writer failures on.
[[nodiscard]] std::optional<SceneDraftRecord> find_scene_draft(const SqliteWorkSession &,
                                                               const QByteArray &installation,
                                                               const SceneId &, const DraftId &);
[[nodiscard]] std::optional<SceneRevisionRecord> find_scene_revision(const SqliteWorkSession &,
                                                                     const QByteArray &installation,
                                                                     const SceneId &,
                                                                     const SceneRevisionId &);
// A publication without its frozen text. `which` is the trusted condition that selects one row.
struct StoredPublication {
    SceneId scene;
    PublicationId id;
    SceneRevisionId revision;
    std::variant<DraftId, PublicationId> from; // the published draft, or the restored publication
    std::optional<PublicationId> expected;
};
[[nodiscard]] std::optional<StoredPublication>
find_publication(const SqliteWorkSession &, const QString &which, const QVariantList &key);

// The live publication of a scene with its revision.
using SceneLiveHead = std::pair<PublicationId, SceneRevisionId>;
[[nodiscard]] std::optional<SceneLiveHead>
live_head(const SqliteWorkSession &, const QByteArray &installation, const SceneId &);

// No callback on refused admission. Monostate preserves the writer failure alone.
using DraftCompletion = std::function<void(
    SqliteWorkResult, std::variant<std::monostate, SceneDraftResult, SceneDraftStorageError>)>;
[[nodiscard]] StorageError enqueue_create(SqliteWriter &, QByteArray installation, CreateSceneDraft,
                                          DraftCompletion);
[[nodiscard]] StorageError enqueue_edit(SqliteWriter &, QByteArray installation, EditSceneDraft,
                                        DraftCompletion);
} // namespace subathon::server
