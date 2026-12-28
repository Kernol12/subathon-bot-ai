// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/milestone_setup_model.hpp"
#include "subathon/desktop/milestone_view_model.hpp"

#include <QUrl>
#include <memory>

namespace subathon::desktop {

std::unique_ptr<MilestoneTransport> makeMilestoneHttp(const QUrl &origin);
std::unique_ptr<MilestoneSetupTransport> makeMilestoneSetupHttp(const QUrl &origin);

} // namespace subathon::desktop
