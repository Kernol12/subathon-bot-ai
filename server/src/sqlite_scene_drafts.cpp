// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_scene_drafts.hpp"

namespace subathon::server {
SqliteSceneDraftRepository::SqliteSceneDraftRepository(SqliteWorkContext, QByteArray) {}
std::unique_ptr<SceneDraftTransaction> SqliteSceneDraftRepository::begin() {
    throw SceneDraftStorageError("Scene draft storage unavailable");
}
StorageError enqueue_create(SqliteWriter &, QByteArray, CreateSceneDraft, DraftCompletion) {
    return StorageError::feature_not_implemented;
}
StorageError enqueue_edit(SqliteWriter &, QByteArray, EditSceneDraft, DraftCompletion) {
    return StorageError::feature_not_implemented;
}
} // namespace subathon::server
