// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/http_transport.hpp"
#include "subathon/desktop/twitch_setup_model.hpp"

#include <memory>

namespace subathon::desktop {
std::unique_ptr<TwitchSetupTransport>
makeTwitchSetupHttp(const QUrl &origin,
                    std::chrono::milliseconds timeout = QtHttpTransport::kRequestTimeout);
} // namespace subathon::desktop
