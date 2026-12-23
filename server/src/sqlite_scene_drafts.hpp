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

// No callback on refused admission. Monostate preserves the writer failure alone.
using DraftCompletion = std::function<void(
    SqliteWorkResult, std::variant<std::monostate, SceneDraftResult, SceneDraftStorageError>)>;
[[nodiscard]] StorageError enqueue_create(SqliteWriter &, QByteArray installation, CreateSceneDraft,
                                          DraftCompletion);
[[nodiscard]] StorageError enqueue_edit(SqliteWriter &, QByteArray installation, EditSceneDraft,
                                        DraftCompletion);
} // namespace subathon::server
