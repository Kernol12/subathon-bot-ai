// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/time_setup_model.hpp"

#include <QUrl>
#include <memory>

namespace subathon::desktop {

std::unique_ptr<TimeSetupTransport> makeTimeSetupHttp(const QUrl &origin);

} // namespace subathon::desktop
