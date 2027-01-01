// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <subathon/server/scene_document.hpp>

namespace subathon::server {
// What is proved about the outputs of this release (#445). `empty_browser` is internal and covers
// only an empty scene for the browser alone. No page, route or capability may claim more from it.
enum class SceneProfile : std::uint8_t { missing, none, empty_browser };

enum class SceneFreezeRefusal : std::uint8_t { unavailable, unsupported, resource_limit };
struct FrozenScene {
    QByteArray text, sha256;
    int projections = 0; // 1 timer, 2 progress, 4 presentation
};
// SceneFrozen of http-api-overlay-scenes-v1 §4, for content that scene_storage::decode returned.
// Without evidence it is unavailable. Anything outside a proved profile is unsupported.
[[nodiscard]] std::variant<SceneFreezeRefusal, FrozenScene>
freeze_scene(const SceneContent &, const PublicationId &, SceneProfile);
} // namespace subathon::server
