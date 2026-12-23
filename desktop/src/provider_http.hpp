// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/provider_status_model.hpp"

#include <QUrl>
#include <memory>

namespace subathon::desktop {
std::unique_ptr<ProviderTransport> makeProviderHttp(const QUrl &origin);
} // namespace subathon::desktop
