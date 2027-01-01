// SPDX-License-Identifier: GPL-3.0-or-later
#include "scene_freeze.hpp"
#include "json_text.hpp"
#include <QCryptographicHash>

namespace subathon::server {
namespace {
constexpr std::size_t reference_bytes = 256, frozen_bytes = 8388608;

std::string hex(const auto &id) {
    return '"' + QByteArray::fromStdString(id.bytes).toHex().toStdString() + '"';
}
bool bounded(const auto &...ids) {
    return ((!ids.bytes.empty() && ids.bytes.size() <= reference_bytes) && ...);
}
// The actual structure, not what the scene declares. Without an external reference the closure of
// bindings and files is proved empty, and no projection is needed.
bool empty_browser(const SceneContent &c) {
    return c.intended_outputs == std::vector{SceneOutput::browser} && c.required_features.empty() &&
           c.roots.empty() && c.nodes.empty() && c.styles.empty() &&
           c.external_references.empty() && c.media_attachments.empty();
}
} // namespace

std::variant<SceneFreezeRefusal, FrozenScene>
freeze_scene(const SceneContent &c, const PublicationId &publication, SceneProfile profile) {
    if (profile == SceneProfile::missing)
        return SceneFreezeRefusal::unavailable;
    if (profile != SceneProfile::empty_browser || !empty_browser(c))
        return SceneFreezeRefusal::unsupported;
    if (!bounded(c.scene, c.revision, publication))
        return SceneFreezeRefusal::resource_limit;
    constexpr const char *fits[]{"aspect-fit", "crop", "stretch"};
    const auto model =
        R"("modelVersion":)" + quote(c.model_version) + R"(,"sceneId":)" + hex(c.scene);
    const auto text =
        R"({"version":"subathon.overlay-scene.v1","publication":{"kind":"publication",)" + model +
        R"(,"publicationId":)" + hex(publication) + R"(,"targetRevisionId":)" + hex(c.revision) +
        R"(},"content":{)" + model + R"(,"revisionId":)" + hex(c.revision) + R"(,"label":)" +
        quote(c.label) +
        R"(,"intendedOutputs":["browser"],"requiredFeatures":[],"canvas":{"width":)" +
        quote(c.canvas.width.spelling) + R"(,"height":)" + quote(c.canvas.height.spelling) +
        R"(,"fit":")" + fits[std::size_t(c.canvas.fit)] + R"(","alignX":)" +
        quote(c.canvas.align_x.spelling) + R"(,"alignY":)" + quote(c.canvas.align_y.spelling) +
        R"(,"clip":)" + (c.canvas.clip ? "true" : "false") +
        R"(},"roots":[],"nodes":[],"styles":[],"externalReferences":[],"mediaAttachments":[]},)"
        R"("bindings":{"version":)" +
        quote(scene_bindings_version) + R"(,"definitions":[]},"assets":{"version":)" +
        quote(scene_assets_version) + R"(,"revisions":[]}})";
    if (text.size() > frozen_bytes)
        return SceneFreezeRefusal::resource_limit;
    const auto frozen = QByteArray::fromStdString(text);
    return FrozenScene{frozen, QCryptographicHash::hash(frozen, QCryptographicHash::Sha256)};
}
} // namespace subathon::server
