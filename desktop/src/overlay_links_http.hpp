// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/overlay_links_model.hpp"

#include <QUrl>

namespace subathon::desktop {
std::unique_ptr<OverlayLinksTransport> makeOverlayLinksHttp(const QUrl &origin);
} // namespace subathon::desktop
