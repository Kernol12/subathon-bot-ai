// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/scene_document.hpp>

namespace subathon::server {
// Tests-stage stub (#433 T1): it returns a fault value outside the declared faults,
// so every T1 case fails at its assertion. The implementation stage replaces it.
std::optional<SceneContentRefusal> validate_scene_content(const SceneContent &) {
    return SceneContentRefusal{static_cast<SceneContentFault>(0xff)};
}
} // namespace subathon::server
