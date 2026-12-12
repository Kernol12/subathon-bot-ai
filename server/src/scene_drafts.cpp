// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/scene_drafts.hpp>

namespace subathon::server {
// Tests-stage stub (#433 T2): every call refuses with a fault value outside the declared
// faults and touches no repository, so every T2 draft case fails at its assertion. The
// implementation stage replaces it.
SceneDraftResult SceneDrafts::create(const CreateSceneDraft &) {
    static_cast<void>(repository_);
    return SceneDraftRefusal{static_cast<SceneDraftFault>(0xff)};
}
SceneDraftResult SceneDrafts::edit(const EditSceneDraft &) {
    return SceneDraftRefusal{static_cast<SceneDraftFault>(0xff)};
}
} // namespace subathon::server
