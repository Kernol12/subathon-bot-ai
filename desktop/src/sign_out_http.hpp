// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/http_transport.hpp"

#include <memory>

namespace subathon::desktop {
std::unique_ptr<SignOutTransport>
makeSignOutHttp(const QUrl &origin,
                std::chrono::milliseconds timeout = QtHttpTransport::kRequestTimeout);
} // namespace subathon::desktop
