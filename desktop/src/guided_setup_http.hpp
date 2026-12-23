// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/guided_setup_model.hpp"

#include <QUrl>

namespace subathon::desktop {
std::unique_ptr<GuidedSetupTransport> makeGuidedSetupHttp(const QUrl &origin);
} // namespace subathon::desktop
