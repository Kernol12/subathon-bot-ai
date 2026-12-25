// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/elements_setup_model.hpp"
#include "subathon/desktop/http_transport.hpp"

#include <memory>

namespace subathon::desktop {
std::unique_ptr<ElementsSetupTransport>
makeElementsSetupHttp(const QUrl &origin,
                      std::chrono::milliseconds timeout = QtHttpTransport::kRequestTimeout);
} // namespace subathon::desktop
